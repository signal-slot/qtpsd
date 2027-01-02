#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 2 ]]; then
  echo "Usage: $0 <input.slint> <output.png>" >&2
  exit 2
fi

if [[ -z "${DISPLAY:-}" ]]; then
  echo "DISPLAY is not set. Run this script under Xvfb or a desktop session." >&2
  exit 1
fi

input_slint="$1"
output_png="$2"
viewer_bin="${SLINT_VIEWER_BIN:-slint-viewer}"
capture_delay="${SLINT_CAPTURE_DELAY:-0.25}"

# A capture from an earlier run must not survive a failed one
rm -f "${output_png}"

if ! command -v "${viewer_bin}" >/dev/null 2>&1; then
  echo "slint-viewer is not found: ${viewer_bin}" >&2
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

if command -v magick >/dev/null 2>&1; then
  identify_cmd=(magick identify)
elif command -v identify >/dev/null 2>&1; then
  identify_cmd=(identify)
else
  echo "ImageMagick 'identify' is required" >&2
  exit 1
fi

mkdir -p "$(dirname "${output_png}")"

# The limits below keep the worst case well under the 120 s per-capture limit of
# docker/similarity/run_similarity.sh
window_timeout=15  # seconds to wait for a window, per start
start_attempts=2
grab_tries=20      # grabs compared with the previous one, per pass
grab_timeout=30    # seconds for all grabs together

work_dir="$(mktemp -d "${TMPDIR:-/tmp}/slint2png-XXXXXX")"
log_file="${work_dir}/viewer.log"
frame_png="${work_dir}/frame.png"
viewer_pid=""
window_id=""

stop_viewer() {
  if [[ -n "${viewer_pid}" ]]; then
    kill "${viewer_pid}" >/dev/null 2>&1 || true
    wait "${viewer_pid}" >/dev/null 2>&1 || true
    viewer_pid=""
  fi
}
cleanup() {
  stop_viewer
  rm -rf "${work_dir}"
}
trap cleanup EXIT

fail() {
  echo "$1: ${input_slint}" >&2
  echo "slint-viewer log:" >&2
  cat "${log_file}" >&2 || true
  exit 1
}

# Starts the viewer and waits for its window
start_viewer() {
  "${viewer_bin}" "${input_slint}" >"${log_file}" 2>&1 &
  viewer_pid=$!
  window_id=""
  local deadline=$(( SECONDS + window_timeout ))
  while (( SECONDS < deadline )); do
    window_id="$(xdotool search --onlyvisible --pid "${viewer_pid}" 2>/dev/null | head -n1 || true)"
    [[ -n "${window_id}" ]] && return 0
    kill -0 "${viewer_pid}" >/dev/null 2>&1 || break
    sleep 0.05
  done
  return 1
}

# Grabs the window into frame_png until two consecutive grabs have the same pixels.
# Pixel signatures are compared, not 'compare -metric AE': that reports no
# difference between a grayscale grab (all white, say) and a later coloured one.
grab_stable() {
  local try signature previous=""
  for ((try = 0; try <= grab_tries && SECONDS < grab_deadline; try++)); do
    (( try == 0 )) || sleep 0.3
    signature=""
    if timeout -k 2 10 import -window "${window_id}" "${frame_png}" 2>>"${log_file}"; then
      signature="$("${identify_cmd[@]}" -format '%wx%h %#' "${frame_png}" 2>>"${log_file}" || true)"
    fi
    [[ -n "${signature}" && "${signature}" == "${previous}" ]] && return 0
    previous="${signature}"
  done
  return 1
}

for ((attempt = 1; ; attempt++)); do
  if start_viewer; then
    break
  fi
  echo "No slint-viewer window (attempt ${attempt}/${start_attempts}): ${input_slint}" >&2
  (( attempt < start_attempts )) || fail "Failed to detect slint-viewer window"
  stop_viewer
done

sleep "${capture_delay}"
grab_deadline=$(( SECONDS + grab_timeout ))
grab_stable || fail "No stable capture of the slint-viewer window"

# Two grabs of a window that has not drawn yet are identical too. A uniform frame
# can also be a correct export, so look once more later and keep what that gives.
if [[ "$("${identify_cmd[@]}" -format '%k' "${frame_png}" 2>/dev/null || true)" == "1" ]]; then
  sleep 1
  grab_stable || fail "No stable capture of the slint-viewer window"
fi

mv "${frame_png}" "${output_png}"
