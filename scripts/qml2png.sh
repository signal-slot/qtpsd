#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 2 ]]; then
  echo "Usage: $0 <input.qml> <output.png>" >&2
  exit 2
fi

if [[ -z "${DISPLAY:-}" ]]; then
  echo "DISPLAY is not set. Run this script under Xvfb or a desktop session." >&2
  exit 1
fi

input_qml="$1"
output_png="$2"
capture_delay="${QML_CAPTURE_DELAY:-0.25}"

viewer_bin="${QML_VIEWER_BIN:-}"
if [[ -z "${viewer_bin}" ]]; then
  for candidate in qml6 qml; do
    if command -v "${candidate}" >/dev/null 2>&1; then
      viewer_bin="${candidate}"
      break
    fi
  done
fi

if [[ -z "${viewer_bin}" ]]; then
  echo "No QML previewer found (tried qml6, qml)" >&2
  exit 1
fi

if ! command -v xdotool >/dev/null 2>&1; then
  echo "xdotool is required" >&2
  exit 1
fi

if ! command -v import >/dev/null 2>&1; then
  echo "ImageMagick 'import' is required" >&2
  exit 1
fi

mkdir -p "$(dirname "${output_png}")"

# Canvases larger than the screen cannot be screen-grabbed (the window is clamped
# to the screen). For those, load the file in a wrapper window and render the
# root item offscreen in strips (Item.grabToImage on a strip-sized container,
# so no strip exceeds the maximum texture size), then stitch the strips.
# Normal-size canvases keep the screen-grab path below.
root_size="$(awk '
  /^[ \t]*(import|\/\/)/ || /^[ \t]*$/ { next }
  !started { if ($0 ~ /^Item[ \t]*\{/) { started = 1; next } else { print "notitem"; exit } }
  /^    width:/  { w = $2 }
  /^    height:/ { h = $2 }
  END { if (started) print w, h }' "${input_qml}" 2>/dev/null || true)"
screen_size="$(xdotool getdisplaygeometry 2>/dev/null || true)"
if [[ "${root_size}" =~ ^([0-9]+)\ ([0-9]+)$ && "${screen_size}" =~ ^([0-9]+)\ ([0-9]+)$ ]]; then
  root_w="${root_size% *}"; root_h="${root_size#* }"
  screen_w="${screen_size% *}"; screen_h="${screen_size#* }"
  if (( root_w > screen_w || root_h > screen_h )); then
    command -v magick >/dev/null 2>&1 || { echo "ImageMagick 'magick' is required for large canvases" >&2; exit 1; }
    work_dir="$(mktemp -d "${TMPDIR:-/tmp}/qml-large-$$-XXXXXX")"
    trap 'rm -rf "${work_dir}"' EXIT
    strip_px="${QML_STRIP_SIZE:-2048}"
    input_abs="$(cd "$(dirname "${input_qml}")" && pwd)/$(basename "${input_qml}")"
    cat >"${work_dir}/capture.qml" <<QML
import QtQuick
import QtQuick.Window

Window {
    id: win
    visible: true
    width: Math.min(${strip_px}, ${root_w})
    height: Math.min(${strip_px}, ${root_h})
    color: "transparent"
    property int rootW: ${root_w}
    property int rootH: ${root_h}
    property int stripPx: ${strip_px}
    property int cols: Math.ceil(rootW / stripPx)
    property int rows: Math.ceil(rootH / stripPx)
    property int index: 0
    Item {
        id: holder
        clip: true
        Loader {
            id: loader
            source: "file://${input_abs}"
        }
    }
    function step() {
        if (index >= cols * rows) { Qt.quit(); return }
        var c = index % cols, r = Math.floor(index / cols)
        var sw = Math.min(stripPx, rootW - c * stripPx)
        var sh = Math.min(stripPx, rootH - r * stripPx)
        holder.width = sw
        holder.height = sh
        loader.x = -c * stripPx
        loader.y = -r * stripPx
        holder.grabToImage(function(result) {
            result.saveToFile("${work_dir}/strip_" + r + "_" + c + ".png")
            win.index++
            step()
        })
    }
    Timer {
        interval: Math.round(${capture_delay} * 1000)
        running: loader.status === Loader.Ready
        onTriggered: win.step()
    }
}
QML
    # The default ImageMagick policy caps images at 32 kpx per side.
    cat >"${work_dir}/policy.xml" <<'XML'
<policymap>
  <policy domain="resource" name="width" value="1GP"/>
  <policy domain="resource" name="height" value="1GP"/>
  <policy domain="resource" name="area" value="4GP"/>
  <policy domain="resource" name="memory" value="4GiB"/>
  <policy domain="resource" name="disk" value="8GiB"/>
</policymap>
XML
    # Force xcb: an inherited QT_QPA_PLATFORM=offscreen shows no window.
    QT_QPA_PLATFORM=xcb "${viewer_bin}" "${work_dir}/capture.qml" >"${work_dir}/log" 2>&1 || true
    cols=$(( (root_w + strip_px - 1) / strip_px ))
    rows=$(( (root_h + strip_px - 1) / strip_px ))
    row_files=()
    for ((r = 0; r < rows; r++)); do
      cells=()
      for ((c = 0; c < cols; c++)); do
        f="${work_dir}/strip_${r}_${c}.png"
        [[ -f "${f}" ]] || { echo "Missing capture strip ${r},${c}" >&2; cat "${work_dir}/log" >&2; exit 1; }
        cells+=("${f}")
      done
      MAGICK_CONFIGURE_PATH="${work_dir}" magick "${cells[@]}" +append "${work_dir}/row_${r}.png"
      row_files+=("${work_dir}/row_${r}.png")
    done
    MAGICK_CONFIGURE_PATH="${work_dir}" magick "${row_files[@]}" -append "${output_png}"
    exit 0
  fi
fi

# The window is mapped before its first frame is drawn. Until then a grab gets
# the unpainted window (a flat placeholder), and two such grabs are identical,
# so comparing frames cannot tell. Ask Qt to log each frame and grab only after
# one has been rendered and swapped. The basic render loop does that on the GUI
# thread and logs the line after the swap.
frame_timeout="${QML_FRAME_TIMEOUT:-45}"
attempts="${QML_CAPTURE_ATTEMPTS:-2}"
log_file="${TMPDIR:-/tmp}/qml-preview-$$.log"
prev_png="${TMPDIR:-/tmp}/qml-preview-$$-prev.png"
viewer_pid=""
window_id=""

stop_viewer() {
  if [[ -n "${viewer_pid}" ]]; then
    kill "${viewer_pid}" >/dev/null 2>&1 || true
    wait "${viewer_pid}" >/dev/null 2>&1 || true
    viewer_pid=""
  fi
}
trap 'stop_viewer; rm -f "${log_file}" "${prev_png}"' EXIT

# Starts the viewer and waits for its window and first rendered frame
start_viewer() {
  : >"${log_file}"  # exists before the first grep below
  # Force xcb: an inherited QT_QPA_PLATFORM=offscreen shows no window.
  QT_QPA_PLATFORM=xcb QSG_RENDER_LOOP=basic QT_FORCE_STDERR_LOGGING=1 \
    QT_LOGGING_RULES="${QT_LOGGING_RULES:+${QT_LOGGING_RULES};}qt.scenegraph.time.renderloop.debug=true" \
    "${viewer_bin}" "${input_qml}" >"${log_file}" 2>&1 &
  viewer_pid=$!
  window_id=""
  local deadline=$(( SECONDS + frame_timeout ))
  while (( SECONDS < deadline )); do
    if grep -qi 'frame rendered' "${log_file}"; then
      window_id="$(xdotool search --onlyvisible --pid "${viewer_pid}" 2>/dev/null | head -n1 || true)"
      [[ -n "${window_id}" ]] && return 0
    fi
    kill -0 "${viewer_pid}" >/dev/null 2>&1 || break
    sleep 0.05
  done
  return 1
}

# A capture from an earlier run must not survive a failed one
rm -f "${output_png}"
for ((attempt = 1; ; attempt++)); do
  if start_viewer; then
    break
  fi
  echo "No rendered frame from the QML previewer (attempt ${attempt}/${attempts}): ${input_qml}" >&2
  if (( attempt >= attempts )); then
    echo "QML capture failed. Last previewer log:" >&2
    cat "${log_file}" >&2 || true
    exit 1
  fi
  stop_viewer
done

sleep "${capture_delay}"

# Async image loading can take further frames after the first one.
# Capture repeatedly until two consecutive screenshots are identical.
import -window "${window_id}" "${output_png}"
for _ in $(seq 1 20); do
  sleep 0.3
  mv "${output_png}" "${prev_png}"
  import -window "${window_id}" "${output_png}"
  diff_count="$( (magick compare -metric AE "${prev_png}" "${output_png}" null: 2>&1 || true) | awk '{print $1; exit}')"
  if [[ "${diff_count}" == "0" ]]; then
    break
  fi
done
