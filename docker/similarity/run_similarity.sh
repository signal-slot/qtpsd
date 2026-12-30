#!/usr/bin/env bash
set -euo pipefail

source_id="${1:-psd-zoo}"
workspace_root="${2:-/workspace}"
export_root="${workspace_root}/docs/exports/${source_id}"
qtquick_output_root="${workspace_root}/docs/images/qtquick/${source_id}"
slint_output_root="${workspace_root}/docs/images/slint/${source_id}"
flutter_output_root="${workspace_root}/docs/images/flutter/${source_id}"
lvgl_output_root="${workspace_root}/docs/images/lvgl/${source_id}"
qml_capture_script="${workspace_root}/scripts/qml2png.sh"
slint_capture_script="${workspace_root}/scripts/slint2png.sh"
flutter_capture_script="${workspace_root}/scripts/flutter2png.sh"
lvgl_capture_script="${workspace_root}/scripts/lvgl2png.sh"
managed_xvfb=0
xvfb_display=""
xvfb_num=""
xvfb_log=""
xvfb_pid=""
compmgr_pid=""

# Ubuntu Qt6 tools are often installed under /usr/lib/qt6/bin.
if [[ -d "/usr/lib/qt6/bin" ]]; then
  export PATH="/usr/lib/qt6/bin:${PATH}"
fi

if [[ ! -d "${export_root}" ]]; then
  echo "Missing export directory: ${export_root}" >&2
  exit 1
fi

if [[ ! -x "${qml_capture_script}" ]]; then
  echo "Missing script: ${qml_capture_script}" >&2
  exit 1
fi

if [[ ! -x "${slint_capture_script}" ]]; then
  echo "Missing script: ${slint_capture_script}" >&2
  exit 1
fi

if [[ ! -x "${flutter_capture_script}" ]]; then
  echo "Missing script: ${flutter_capture_script}" >&2
  exit 1
fi

if [[ ! -x "${lvgl_capture_script}" ]]; then
  echo "Missing script: ${lvgl_capture_script}" >&2
  exit 1
fi

start_xvfb() {
  Xvfb "${xvfb_display}" -screen 0 8192x8192x24 -nolisten tcp +extension Composite +extension GLX >"${xvfb_log}" 2>&1 &
  xvfb_pid=$!
  for _ in $(seq 1 200); do
    if [[ -S "/tmp/.X11-unix/X${xvfb_num}" ]]; then
      return 0
    fi
    sleep 0.05
  done
  echo "Failed to start Xvfb on ${xvfb_display}" >&2
  sed -n '1,80p' "${xvfb_log}" >&2 || true
  return 1
}

stop_xvfb() {
  if [[ -n "${compmgr_pid}" ]]; then
    kill "${compmgr_pid}" >/dev/null 2>&1 || true
    wait "${compmgr_pid}" >/dev/null 2>&1 || true
    compmgr_pid=""
  fi
  if [[ -n "${xvfb_pid}" ]]; then
    kill "${xvfb_pid}" >/dev/null 2>&1 || true
    wait "${xvfb_pid}" >/dev/null 2>&1 || true
    xvfb_pid=""
  fi
}

ensure_xvfb_running() {
  if [[ "${managed_xvfb}" -eq 0 ]]; then
    return 0
  fi
  if [[ -n "${xvfb_pid}" ]] && kill -0 "${xvfb_pid}" >/dev/null 2>&1 && [[ -S "/tmp/.X11-unix/X${xvfb_num}" ]]; then
    return 0
  fi
  stop_xvfb
  start_xvfb
}

if [[ -z "${DISPLAY:-}" ]]; then
  if ! command -v Xvfb >/dev/null 2>&1; then
    echo "Xvfb is required in the container" >&2
    exit 1
  fi
  managed_xvfb=1
  xvfb_display="${QTPSD_XVFB_DISPLAY:-:99}"
  xvfb_num="${xvfb_display#:}"
  xvfb_log="${TMPDIR:-/tmp}/xvfb-${xvfb_num}.log"
  start_xvfb
  trap stop_xvfb EXIT
  export DISPLAY="${xvfb_display}"
  if command -v xcompmgr >/dev/null 2>&1; then
    xcompmgr >/dev/null 2>&1 &
    compmgr_pid=$!
    sleep 0.3
  fi
fi

capture_one() {
  local input="$1"
  local output="$2"
  local script="$3"
  mkdir -p "$(dirname "${output}")"
  # An image left by an earlier run must not pass for this capture
  rm -f "${output}"
  # timeout makes itself leader of a new process group (pgid == its pid) and
  # signals that group on expiry. Run it as a background job so its pid is
  # known, then SIGKILL the group afterwards: a child that ignores SIGTERM,
  # or a viewer / LVGL binary that outlives the script, must not stay behind
  # and keep the job-draining loop (or the output pipe) waiting.
  local rc=0 pid
  timeout --kill-after="${capture_kill_after}" "${capture_timeout}" \
    "${script}" "${input}" "${output}" &
  pid=$!
  wait "${pid}" || rc=$?
  kill -KILL -- "-${pid}" >/dev/null 2>&1 || true
  if [[ "${rc}" -eq 0 && -s "${output}" ]]; then
    return 0
  fi
  rm -f "${output}"
  if [[ "${rc}" -eq 124 || "${rc}" -eq 137 ]]; then
    echo "TIMEOUT: capture exceeded ${capture_timeout}s and was killed: ${input}" >&2
  fi
  return 1
}

max_capture_jobs="${QTPSD_CAPTURE_JOBS:-8}"
# Per-capture limit in seconds (timeout duration syntax is accepted too)
capture_timeout="${QTPSD_CAPTURE_TIMEOUT:-120}"
capture_kill_after="${QTPSD_CAPTURE_KILL_AFTER:-10}"
run_capture() {
  local kind="$1" input="$2" output="$3" script="$4" rel="$5"
  if ! capture_one "${input}" "${output}" "${script}"; then
    echo "FAILED: [${kind}] ${rel}" >&2
    return 1
  fi
}

# Captures are counted from the exit status of their own PIDs. A plain
# `wait -n` also returns for other children (Xvfb, xcompmgr, the `find` of a
# process substitution), which loses count of the captures.
capture_pids=()
total_ok=0
total_fail=0

# Reaps the finished captures, then returns once fewer than $1 are running
wait_for_captures() {
  local limit="$1" pid running
  while :; do
    running=()
    for pid in ${capture_pids[@]+"${capture_pids[@]}"}; do
      if kill -0 "${pid}" >/dev/null 2>&1; then
        running+=("${pid}")
      elif wait "${pid}"; then
        total_ok=$((total_ok + 1))
      else
        total_fail=$((total_fail + 1))
      fi
    done
    capture_pids=(${running[@]+"${running[@]}"})
    if [[ "${#capture_pids[@]}" -lt "${limit}" ]]; then
      return 0
    fi
    sleep 0.1
  done
}

echo "Export root: ${export_root}"
echo "QtQuick png output: ${qtquick_output_root}"
echo "Slint png output: ${slint_output_root}"
echo "Flutter png output: ${flutter_output_root}"
echo "LVGL png output: ${lvgl_output_root}"
echo "Max parallel capture jobs: ${max_capture_jobs}"
echo "Per-capture timeout: ${capture_timeout}s (kill after ${capture_kill_after}s)"

export QT_QPA_PLATFORM=xcb
export QML_VIEWER_BIN="${QML_VIEWER_BIN:-qml}"
# Rasterize text natively: distance-field antialiasing differs visibly from
# Photoshop's grayscale AA and dominates the diff on text-heavy designs
export QML_DISABLE_DISTANCE_FIELD=1
# qml2png.sh grabs only after a rendered frame; give async loading time to
# settle before the first grab
export QML_CAPTURE_DELAY=2
# Enable Mesa software OpenGL (LLVMpipe) for ShaderEffect rendering in Xvfb
export LIBGL_ALWAYS_SOFTWARE=1
export QSG_RHI_BACKEND=opengl

# Create the Flutter template project before the parallel captures start:
# otherwise they all wait for it inside their own per-capture timeout
if [[ -n "$(find "${export_root}" -type f -path "*/Flutter/main_window.dart" -print -quit)" ]]; then
  echo "Preparing the Flutter capture template"
  if ! "${flutter_capture_script}" --prepare; then
    echo "Failed to prepare the Flutter capture template" >&2
    exit 1
  fi
fi

for capture_args in \
  "QtQuick|MainWindow.ui.qml|${qtquick_output_root}|${qml_capture_script}" \
  "Slint|MainWindow.slint|${slint_output_root}|${slint_capture_script}" \
  "Flutter|main_window.dart|${flutter_output_root}|${flutter_capture_script}" \
  "LVGL|main_screen.c|${lvgl_output_root}|${lvgl_capture_script}"; do
  IFS='|' read -r kind input_name output_root_dir script <<< "${capture_args}"

  while IFS= read -r input_path; do
    rel_no_ext="${input_path#"${export_root}/"}"
    rel_no_ext="${rel_no_ext%/${kind}/${input_name}}"
    output_path="${output_root_dir}/${rel_no_ext}.png"

    echo "[${kind}] ${rel_no_ext}"
    run_capture "${kind}" "${input_path}" "${output_path}" "${script}" "${rel_no_ext}" &
    capture_pids+=("$!")
    wait_for_captures "${max_capture_jobs}"
  done < <(find "${export_root}" -type f -path "*/${kind}/${input_name}" | sort)
done
# Drain the remaining captures (not a bare 'wait': it blocks on Xvfb too)
wait_for_captures 1

echo "Captured ${total_ok} screenshots (${total_fail} failed)."
if [[ "${total_fail}" -gt 0 ]]; then
  exit 1
fi
