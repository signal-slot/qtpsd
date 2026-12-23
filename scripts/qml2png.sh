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

log_file="${TMPDIR:-/tmp}/qml-preview-$$.log"
# Force xcb: an inherited QT_QPA_PLATFORM=offscreen shows no window.
QT_QPA_PLATFORM=xcb "${viewer_bin}" "${input_qml}" >"${log_file}" 2>&1 &
viewer_pid=$!

cleanup() {
  kill "${viewer_pid}" >/dev/null 2>&1 || true
  wait "${viewer_pid}" >/dev/null 2>&1 || true
  rm -f "${log_file}"
}
trap cleanup EXIT

window_id=""
for _ in $(seq 1 200); do
  window_id="$(xdotool search --onlyvisible --pid "${viewer_pid}" 2>/dev/null | head -n1 || true)"
  if [[ -n "${window_id}" ]]; then
    break
  fi
  sleep 0.05
done

if [[ -z "${window_id}" ]]; then
  echo "Failed to detect QML preview window" >&2
  echo "QML previewer log:" >&2
  cat "${log_file}" >&2 || true
  exit 1
fi

sleep "${capture_delay}"

# Shader compilation and async image loading can take a while (especially
# under parallel capture load), and an early grab records a stale frame.
# Capture repeatedly until two consecutive screenshots are identical.
prev_png="${TMPDIR:-/tmp}/qml-preview-$$-prev.png"
trap 'rm -f "${prev_png}"; cleanup' EXIT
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
