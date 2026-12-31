#!/usr/bin/env bash
# Headless similarity measurement of the psd-zoo exports (Slint, LVGL, React
# Native, and QtQuick/Flutter when their tools exist) against the Photoshop-merged
# composite ("Image Data") stored in the same PSD file.
#
# Needs neither Docker nor any file under docs/: the Image Data PNGs, the
# exports, the captures and the scores all live in the build tree. Scores are
# computed by tests/auto/psdexporter/similarity/tst_psdexporter_similarity (same
# metric as docs/similarity_report_psd-zoo.md), run in report-only mode over the
# captures made here.
set -euo pipefail

usage() {
  cat <<'EOF'
Usage:
  scripts/measure_exporter_similarity.sh [--build-dir <dir>] [--out <dir>] [--exporters <list>]
                                         [--filter <glob|listfile>] [--jobs <n>] [--timeout <sec>]
  scripts/measure_exporter_similarity.sh --compare <old.tsv> <new.tsv> [--threshold 0.05]

Measure options:
  --build-dir <dir>   Build directory with psdexporter, the exporter plugins and the
                      tests (default: build/check; configure with -DQT_BUILD_TESTS=ON)
  --out <dir>         Output directory (default: <build-dir>/similarity/psd-zoo-exporters)
  --exporters <list>  Comma separated: slint,lvgl (default), qtquick, flutter, reactnative
  --filter <x>        Only (re)measure files whose psd-zoo relative path matches the
                      bash glob <x> (e.g. 'blend_mode/*'), or is listed in the file <x>
                      (one relative path per line). Into an --out without a TSV only
                      those files are listed. Otherwise every file gets a line: the
                      others keep the line of the previous TSV, and files it lacks
                      get the score of a capture still in --out, or FAIL.
                      Without --filter everything is run.
  --files <listfile>  Restrict the measured files AND the printed averages / TSV lines to the
                      psd-zoo relative paths listed in <listfile> (one per line). Applies
                      before --filter; implies --all's file universe for the lookup.
  --files-from-report <commit>
                      Same, with the list taken from docs/similarity_report_psd-zoo.md at
                      <commit> (git show <commit>:docs/similarity_report_psd-zoo.md).
  --all               Measure every psd/psb of the submodule. Default: only the files listed in
                      docs/similarity_report_psd-zoo.md (the original 337), read-only, so the
                      averages are comparable with the committed report.
  --jobs <n>          Parallel export/capture jobs (default: nproc)
  --timeout <sec>     Per export and per capture timeout (default: 120)

Output (in --out):
  <exporter>_scores.tsv   relative path <TAB> score in percent | FAIL
                          (FAIL = no export, no capture, or no Image Data)
  <exporter>_strict_scores.tsv
                          same format; the same formula without the one-pixel neighbour
                          tolerance of the official score, which accepts a pixel matching
                          any neighbour in the Image Data and so can rate missing or
                          misplaced thin text highly. Use it to judge such changes; it
                          works with --compare and is not part of any report under docs/.
  <exporter>_bake.tsv     relative path <TAB> none | partial | baked
                          (partial = images/*_baked.*, baked = images/merged.png)
  exports/ images/ logs/  the exports, the captures (and diffs) and the logs
The averages per exporter (official and strict; FAIL counts as 0, as in the
report) and the bake counts are printed at the end.

Compare options:
  --compare <old> <new>   Per-file deltas; exit 1 if any file dropped by more than --threshold
  --threshold <pct>       Allowed drop in percentage points (default: 0.05)

Capture tools (environment variables; see tools/slint_capture/README.md):
  CONNECTED_DEPS_DIR      Where missing tools are looked for / built when it is set
                          (otherwise <build-dir>).
  SLINT_CAPTURE_BIN       Headless renderer (tools/slint_capture). Default: built with
                          cargo into <deps>/slint_capture_target when not found.
  SLINT_CAPTURE_MODE      auto (default) | headless | viewer. "viewer" runs
                          scripts/slint2png.sh (SLINT_VIEWER_BIN, xdotool, import and
                          an X display or xvfb-run); auto uses it only when all exist.
  LVGL_CAPTURE_ENV        capture_env.sh of tools/lvgl_capture. Default:
                          <deps>/lvgl_capture_build/capture_env.sh, built when missing.
  QTPSD_QML_CAPTURE_SCRIPT, QTPSD_FLUTTER_CAPTURE_SCRIPT   as in the similarity test
                          (qtquick/flutter need their tools and an X display).
                          A capture that is one uniform colour (e.g. grabbed before the
                          scene rendered) is repeated serially with a longer delay after
                          the parallel captures; this needs ImageMagick. The retry
                          is skipped (and counted) when the Image Data is itself one
                          colour and the capture has that colour.
  REACTNATIVE_CAPTURE_HOME  Toolchain of scripts/reactnative2png.sh (node, react-native-web,
                          chrome-headless-shell). Default: <deps>/reactnative_capture,
                          installed by tools/reactnative_capture/prepare.sh when missing.
  QTPSD_REACTNATIVE_CAPTURE_SCRIPT   capture script (default scripts/reactnative2png.sh)
EOF
}

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd -- "${script_dir}/.." && pwd)"

build_dir="${repo_root}/build/check"
out_dir=""
exporters="slint,lvgl"
filter=""
files_list=""
files_commit=""
all_files=0
threshold="0.05"
mode="measure"
cmp_old=""
cmp_new=""
jobs="$(nproc)"
tmo=120

while [[ $# -gt 0 ]]; do
  case "$1" in
    --build-dir) build_dir="$2"; shift 2 ;;
    --out) out_dir="$2"; shift 2 ;;
    --exporters) exporters="$2"; shift 2 ;;
    --filter) filter="$2"; shift 2 ;;
    --files) files_list="$2"; shift 2 ;;
    --files-from-report) files_commit="$2"; shift 2 ;;
    --all) all_files=1; shift ;;
    --jobs) jobs="$2"; shift 2 ;;
    --timeout) tmo="$2"; shift 2 ;;
    --threshold) threshold="$2"; shift 2 ;;
    --compare) mode="compare"; cmp_old="$2"; cmp_new="$3"; shift 3 ;;
    -h|--help) usage; exit 0 ;;
    *) echo "Unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

# ---- comparison ------------------------------------------------------------
compare_tsv() {
  awk -F'\t' -v thr="$3" '
    function num(s) { return (s ~ /^-?[0-9]+(\.[0-9]+)?$/) }
    NR == FNR { old[$1] = $2; next }
    {
      seen[$1] = 1
      if (!($1 in old)) { printf "NEW      %-60s %s\n", $1, $2; next }
      o = old[$1]; n = $2
      if (num(o) && num(n)) {
        d = n - o
        if (d > thr || d < -thr) {
          tag = (d < -thr) ? "DROP" : "GAIN"
          printf "%-8s %-60s %7.2f -> %7.2f (%+.2f)\n", tag, $1, o, n, d
          if (d < -thr) bad++
        }
      } else if (o != n) {
        if (num(o)) { printf "DROP     %-60s %7.2f -> %s\n", $1, o, n; bad++ }
        else printf "CHANGE   %-60s %s -> %s\n", $1, o, n
      }
    }
    END {
      for (k in old) if (!(k in seen)) { printf "GONE     %-60s (was %s)\n", k, old[k]; if (num(old[k])) bad++ }
      if (bad) { printf "%d file(s) regressed by more than %s\n", bad, thr; exit 1 }
      print "No regression (threshold " thr ")"
    }' "$1" "$2"
}

if [[ "${mode}" == "compare" ]]; then
  compare_tsv "${cmp_old}" "${cmp_new}" "${threshold}"
  exit $?
fi

# ---- setup -----------------------------------------------------------------
build_dir="$(cd -- "${build_dir}" && pwd)"
out_dir="${out_dir:-${build_dir}/similarity/psd-zoo-exporters}"
mkdir -p "${out_dir}/logs"
out_dir="$(cd -- "${out_dir}" && pwd)"
source_root="${repo_root}/tests/auto/3rdparty/psd-zoo"
source_id="psd-zoo"
deps_dir="${CONNECTED_DEPS_DIR:-${build_dir}}"

[[ -d "${source_root}/adjustment" ]] || { echo "psd-zoo submodule missing: git submodule update --init tests/auto/3rdparty/psd-zoo" >&2; exit 1; }

psdexporter_bin=""
for c in "${build_dir}/lib/qt6/bin/psdexporter" "${build_dir}/lib64/qt6/bin/psdexporter" "${build_dir}/bin/psdexporter"; do
  [[ -x "$c" ]] && { psdexporter_bin="$c"; break; }
done
image_data_test="${build_dir}/tests/auto/psdgui/image_data_to_image/tst_image_data_to_image"
similarity_test="${build_dir}/tests/auto/psdexporter/similarity/tst_psdexporter_similarity"
for b in "${psdexporter_bin}" "${image_data_test}" "${similarity_test}"; do
  [[ -n "$b" && -x "$b" ]] || { echo "Missing executable: ${b:-psdexporter} (build with -DQT_BUILD_TESTS=ON)" >&2; exit 1; }
done

qt_plugin_env=()
for p in "${build_dir}/lib64/qt6/plugins" "${build_dir}/lib/qt6/plugins" "${build_dir}"/lib/*/qt6/plugins "${build_dir}/plugins"; do
  if [[ -d "$p" ]]; then
    qt_plugin_env=("QT_PLUGIN_PATH=${p}${QT_PLUGIN_PATH:+:${QT_PLUGIN_PATH}}")
    break
  fi
done

# exporter name -> export type, entry file, capture command, images sub-dir
IFS=',' read -r -a exp_list <<< "${exporters// /}"
for e in "${exp_list[@]}"; do
  case "$e" in slint|lvgl|qtquick|flutter|reactnative) ;; *) echo "Unknown exporter: $e" >&2; exit 2 ;; esac
done

export PATH="${CARGO_HOME:-${deps_dir}/cargo}/bin:${PATH}"
[[ -n "${CARGO_HOME:-}" || -d "${deps_dir}/cargo" ]] && export CARGO_HOME="${CARGO_HOME:-${deps_dir}/cargo}" RUSTUP_HOME="${RUSTUP_HOME:-${deps_dir}/rustup}"

# own_display_wrap <array name>: make every capture of an X-grabbing script run on its own Xvfb
# (xvfb-run -a per capture). Captures that share one display overlap their windows and
# `import -window` grabs black. An existing $DISPLAY is only reused with --jobs 1.
own_display_wrap() {
  local -n _cmd="$1"
  if command -v xvfb-run >/dev/null 2>&1 && { [[ -z "${DISPLAY:-}" ]] || (( jobs > 1 )); }; then
    _cmd=(xvfb-run -a -s "-screen 0 8192x8192x24" "${_cmd[@]}")
  fi
}

prepare_slint() {
  local mode="${SLINT_CAPTURE_MODE:-auto}"
  if [[ "${mode}" == "auto" ]]; then
    if command -v "${SLINT_VIEWER_BIN:-slint-viewer}" >/dev/null 2>&1 && command -v xdotool >/dev/null 2>&1 \
        && command -v import >/dev/null 2>&1 && { [[ -n "${DISPLAY:-}" ]] || command -v xvfb-run >/dev/null 2>&1; }; then
      mode=viewer
    else
      mode=headless
    fi
  fi
  if [[ "${mode}" == "viewer" ]]; then
    slint_cmd=("${repo_root}/scripts/slint2png.sh")
    own_display_wrap slint_cmd
    echo "== Slint capture: slint-viewer (${SLINT_VIEWER_BIN:-slint-viewer}) =="
    return
  fi
  local bin="${SLINT_CAPTURE_BIN:-}"
  if [[ -z "${bin}" ]]; then
    for c in "${deps_dir}/slint_capture_target/release/slint_capture" "${build_dir}/slint_capture_target/release/slint_capture"; do
      [[ -x "$c" ]] && { bin="$c"; break; }
    done
  fi
  if [[ -z "${bin}" ]]; then
    command -v cargo >/dev/null 2>&1 || { echo "No slint-viewer capture possible and no cargo to build tools/slint_capture (set SLINT_CAPTURE_BIN)" >&2; exit 1; }
    echo "== building tools/slint_capture into ${deps_dir}/slint_capture_target =="
    CARGO_TARGET_DIR="${deps_dir}/slint_capture_target" cargo build --release --manifest-path "${repo_root}/tools/slint_capture/Cargo.toml" \
      > "${out_dir}/logs/build_slint_capture.log" 2>&1 \
      || { echo "cargo build failed, see ${out_dir}/logs/build_slint_capture.log" >&2; exit 1; }
    bin="${deps_dir}/slint_capture_target/release/slint_capture"
  fi
  slint_cmd=("${bin}")
  echo "== Slint capture: headless software renderer (${bin}) =="
}

prepare_lvgl() {
  local env="${LVGL_CAPTURE_ENV:-}"
  [[ -z "${env}" ]] && env="${deps_dir}/lvgl_capture_build/capture_env.sh"
  if [[ ! -f "${env}" ]]; then
    echo "== building tools/lvgl_capture into ${deps_dir}/lvgl_capture_build (fetches LVGL) =="
    cmake -S "${repo_root}/tools/lvgl_capture" -B "${deps_dir}/lvgl_capture_build" -GNinja > "${out_dir}/logs/build_lvgl_capture.log" 2>&1 \
      && cmake --build "${deps_dir}/lvgl_capture_build" >> "${out_dir}/logs/build_lvgl_capture.log" 2>&1 \
      || { echo "lvgl_capture build failed, see ${out_dir}/logs/build_lvgl_capture.log" >&2; exit 1; }
    env="${deps_dir}/lvgl_capture_build/capture_env.sh"
  fi
  export LVGL_CAPTURE_ENV="${env}"
  lvgl_cmd=("${repo_root}/scripts/lvgl2png.sh")
  echo "== LVGL capture: ${env} =="
}

prepare_reactnative() {
  export REACTNATIVE_CAPTURE_HOME="${REACTNATIVE_CAPTURE_HOME:-${deps_dir}/reactnative_capture}"
  # once, before the parallel captures (idempotent; fetches node, npm packages, chrome-headless-shell)
  "${repo_root}/tools/reactnative_capture/prepare.sh" > "${out_dir}/logs/prepare_reactnative_capture.log" 2>&1 \
    || { echo "tools/reactnative_capture/prepare.sh failed, see ${out_dir}/logs/prepare_reactnative_capture.log" >&2; exit 1; }
  reactnative_cmd=("${QTPSD_REACTNATIVE_CAPTURE_SCRIPT:-${repo_root}/scripts/reactnative2png.sh}")
  echo "== React Native capture: react-native-web in chrome-headless-shell (${REACTNATIVE_CAPTURE_HOME}) =="
}

slint_cmd=(); lvgl_cmd=(); qtquick_cmd=(); flutter_cmd=(); reactnative_cmd=()
for e in "${exp_list[@]}"; do
  case "$e" in
    slint) prepare_slint ;;
    lvgl) prepare_lvgl ;;
    qtquick)
      qtquick_cmd=("${QTPSD_QML_CAPTURE_SCRIPT:-${repo_root}/scripts/qml2png.sh}")
      own_display_wrap qtquick_cmd
      command -v "${QML_VIEWER_BIN:-qml}" >/dev/null 2>&1 || { echo "qtquick needs the 'qml' tool (QML_VIEWER_BIN)" >&2; exit 1; } ;;
    flutter)
      flutter_cmd=("${QTPSD_FLUTTER_CAPTURE_SCRIPT:-${repo_root}/scripts/flutter2png.sh}")
      command -v flutter >/dev/null 2>&1 || { echo "flutter needs the 'flutter' tool" >&2; exit 1; } ;;
    reactnative) prepare_reactnative ;;
  esac
done

# ---- file selection --------------------------------------------------------
all_list="${out_dir}/all_files.txt"
all_found="${out_dir}/all_found_files.txt"
(cd "${source_root}" && find . \( -name '*.psd' -o -name '*.psb' \) -type f | sed 's|^\./||' | LC_ALL=C sort) > "${all_found}"
# Default scope: the files of the committed report (the original 337 psd-zoo files);
# the submodule also has newer files. --all measures every file found.
baseline_report="${repo_root}/docs/similarity_report_psd-zoo.md"
if [[ "${all_files}" == "0" && -f "${baseline_report}" ]]; then
  sed -n 's#^| \[[^]]*\](https://github.com/signal-slot/psd-zoo/blob/[^/]*/\([^)]*\)).*#\1#p' "${baseline_report}" | LC_ALL=C sort -u > "${all_list}.tmp"
  grep -Fxf "${all_list}.tmp" "${all_found}" > "${all_list}" || true
  rm -f "${all_list}.tmp"
else
  cp "${all_found}" "${all_list}"
fi
if [[ -n "${files_commit}" ]]; then
  [[ -z "${files_list}" ]] || { echo "--files and --files-from-report are exclusive" >&2; exit 2; }
  files_list="${out_dir}/files_from_report.txt"
  git -C "${repo_root}" show "${files_commit}:docs/similarity_report_psd-zoo.md" \
    | sed -n 's#^| \[[^]]*\](https://github.com/signal-slot/psd-zoo/blob/[^/]*/\([^)]*\)).*#\1#p' | LC_ALL=C sort -u > "${files_list}" \
    || { echo "cannot read the report at ${files_commit}" >&2; exit 1; }
elif [[ -n "${files_list}" ]]; then
  [[ -f "${files_list}" ]] || { echo "--files: no such file: ${files_list}" >&2; exit 2; }
fi
if [[ -n "${files_list}" ]]; then
  grep -v '^[[:space:]]*$' "${files_list}" | LC_ALL=C sort -u > "${all_list}.req" || true
  grep -Fxf "${all_list}.req" "${all_found}" > "${all_list}" || true
  [[ "$(wc -l < "${all_list}")" == "$(wc -l < "${all_list}.req")" ]] \
    || echo "   warning: some listed files are not in the psd-zoo submodule" >&2
  rm -f "${all_list}.req"
  [[ -s "${all_list}" ]] || { echo "--files: none of the listed files exist" >&2; exit 1; }
fi
selected="${out_dir}/selected_files.txt"
if [[ -z "${filter}" ]]; then
  cp "${all_list}" "${selected}"
elif [[ -f "${filter}" ]]; then
  grep -Fxf "${filter}" "${all_list}" > "${selected}" || true
else
  # shellcheck disable=SC2254
  while IFS= read -r f; do
    case "$f" in ${filter}) echo "$f" ;; esac
  done < "${all_list}" > "${selected}"
fi
[[ -s "${selected}" ]] || { echo "No file selected" >&2; exit 1; }
echo "== $(wc -l < "${selected}") file(s), exporters: ${exporters} =="

images="${out_dir}/images"
exports_dir="${out_dir}/exports/${source_id}"
if [[ -z "${filter}" ]]; then
  rm -rf "${images}" "${out_dir}/exports"
else
  while IFS= read -r f; do
    rm -rf "${exports_dir}/${f%.*}" "${images}/imagedata/${source_id}/${f%.*}.png"
    for e in "${exp_list[@]}"; do rm -f "${images}/${e}/${source_id}/${f%.*}.png" "${images}/${e}/${source_id}/${f%.*}_diff.png"; done
  done < "${selected}"
fi
mkdir -p "${images}" "${exports_dir}"

run_env() {  # run_env <timeout> <cmd...>
  local t="$1"; shift
  env -u QT_IM_MODULE "${qt_plugin_env[@]}" QT_QPA_PLATFORM=offscreen timeout -k 10 "${t}" "$@"
}

# ---- Step 1: Image Data (ground truth) ------------------------------------
echo "== Image Data =="
if [[ -z "${filter}" ]]; then
  run_env 3600 env "QTPSD_IMAGE_OUTPUT_PATH=${out_dir}" "QTPSD_IMAGE_SOURCES=${source_id}" "${image_data_test}" generateImages \
    > "${out_dir}/logs/imagedata.log" 2>&1 || echo "   (exit status $?, see logs/imagedata.log; continuing per file)"
fi
while IFS= read -r f; do
  [[ -f "${images}/imagedata/${source_id}/${f%.*}.png" ]] && continue
  run_env 300 env "QTPSD_IMAGE_OUTPUT_PATH=${out_dir}" "QTPSD_IMAGE_SOURCES=${source_id}" "${image_data_test}" "generateImages:${source_id}/${f}" \
    > "${out_dir}/logs/imagedata.$(echo "${f%.*}" | tr '/' '_').log" 2>&1 || true
done < "${selected}"

# ---- Step 2: export + capture, in parallel ---------------------------------
# capture_retry <log> <cmd...>: run a capture; if it fails with an X-server connection error
# (parallel xvfb, e.g. the display-number race of xvfb-run -a), retry once serially (flock)
# on a fresh display before giving up.
capture_retry() {
  local log="$1"; shift
  local mark; mark="$(wc -c < "${log}")"
  "$@" >> "${log}" 2>&1 && return 0
  if tail -c +"$((mark + 1))" "${log}" | grep -q 'Failed to open connection to X server\|cannot open display\|Cannot connect to X\|could not connect to display\|Could not connect to display\|platform plugin "xcb"\|xvfb-run: error\|Xvfb failed\|Server is already active for display'; then
    echo "   X server connection error, retrying serially: ${log##*/}"
    echo "== retry (serial) ==" >> "${log}"
    flock "${out_dir}/logs/.capture_retry.lock" "$@" >> "${log}" 2>&1
    return $?
  fi
  return 1
}
type_of() {  # type_of <exporter>: the psdexporter --type, also the export directory name
  case "$1" in
    slint) echo Slint ;;
    lvgl) echo LVGL ;;
    qtquick) echo QtQuick ;;
    flutter) echo Flutter ;;
    reactnative) echo ReactNative ;;
  esac
}
entry_of() {  # entry_of <exporter>: the exported file the capture script loads
  case "$1" in
    slint) echo MainWindow.slint ;;
    lvgl) echo main_screen.c ;;
    qtquick) echo MainWindow.ui.qml ;;
    flutter) echo main_window.dart ;;
    reactnative) echo components/MainScreen.tsx ;;
  esac
}
export_one() {  # export_one <exporter> <relative psd path>; CMD_STR/PLUGIN_STR carry the arrays
  local e="$1" f="$2" type entry
  local -a cap_cmd qt_plugin_env
  eval "cap_cmd=(${CMD_STR}); qt_plugin_env=(${PLUGIN_STR})"
  type="$(type_of "$e")"
  entry="$(entry_of "$e")"
  local rel="${f%.*}" odir="${exports_dir}/${f%.*}/${type}"
  local png="${images}/${e}/${source_id}/${rel}.png"
  local log="${out_dir}/logs/${e}.$(echo "${rel}" | tr '/' '_').log"
  rm -rf "${odir}"; mkdir -p "${odir}" "$(dirname "${png}")"; rm -f "${png}"
  if ! run_env "${tmo}" "${psdexporter_bin}" --input "${source_root}/${f}" --type "${type}" --outdir "${odir}" --resolution original > "${log}" 2>&1; then
    echo "   export failed: ${e} ${f}"; return 0
  fi
  [[ -f "${odir}/${entry}" ]] || { echo "   no ${entry}: ${e} ${f}"; return 0; }
  if ! capture_one "${e}" "${odir}/${entry}" "${png}" "${log}" 0; then
    echo "   capture failed: ${e} ${f}"
  elif is_uniform "${png}"; then
    echo "${f}" >> "${out_dir}/logs/uniform_${e}.txt"
  fi
  return 0
}
# capture_one <exporter> <entry file> <png> <log> <retry 0|1>: one capture with the exporter's
# command (cap_cmd of the caller). The retry waits longer before grabbing in the scripts that
# have a capture delay (qml2png.sh, slint2png.sh).
capture_one() {
  local e="$1" in="$2" png="$3" log="$4" retry="$5"
  local qml_delay=2 slint_delay="${SLINT_CAPTURE_DELAY:-}"
  if (( retry )); then qml_delay=10; slint_delay=5; fi
  case "$e" in
    slint) SLINT_CAPTURE_DELAY="${slint_delay}" capture_retry "${log}" timeout -k 5 "${tmo}" "${cap_cmd[@]}" "${in}" "${png}" ;;
    lvgl) capture_retry "${log}" timeout -k 5 "${tmo}" "${cap_cmd[@]}" "${in}" "${png}" ;;
    qtquick) QML_DISABLE_DISTANCE_FIELD=1 QML_CAPTURE_DELAY="${qml_delay}" capture_retry "${log}" timeout -k 5 "${tmo}" "${cap_cmd[@]}" "${in}" "${png}" ;;
    flutter) capture_retry "${log}" timeout -k 5 $((tmo * 3)) "${cap_cmd[@]}" "${in}" "${png}" ;;
    reactnative) QTPSD_RN_CAPTURE_TIMEOUT=$((tmo * 3)) capture_retry "${log}" timeout -k 10 $((tmo * 3 + 15)) "${cap_cmd[@]}" "${in}" "${png}" ;;
  esac
}
# is_uniform <png>: true when every pixel has the same colour. False when it cannot be told
# (no ImageMagick). Large canvases exceed the default ImageMagick size limits, hence the policy.
is_uniform() {
  local -a identify=(identify)
  command -v magick >/dev/null 2>&1 && identify=(magick identify)
  [[ "$(MAGICK_CONFIGURE_PATH="${out_dir}/magick" "${identify[@]}" -format '%k' "$1" 2>/dev/null)" == "1" ]]
}
# uniform_rgb <png>: prints "R G B" (0..255) when the image is one opaque colour; fails
# when it is not, is not opaque or cannot be read.
uniform_rgb() {
  local -a identify=(identify)
  command -v magick >/dev/null 2>&1 && identify=(magick identify)
  local info k opaque r g b
  info="$(MAGICK_CONFIGURE_PATH="${out_dir}/magick" "${identify[@]}" \
    -format '%k %[opaque] %[fx:round(255*p{0,0}.r)] %[fx:round(255*p{0,0}.g)] %[fx:round(255*p{0,0}.b)]' \
    "$1" 2>/dev/null)" || return 1
  read -r k opaque r g b <<< "${info}"
  [[ "${k}" == "1" && "${opaque,,}" == "true" && -n "${b}" ]] || return 1
  echo "${r} ${g} ${b}"
}
# matches_composite <capture png> <Image Data png>: true when both are one opaque colour and
# each channel differs by at most 2 of 255 (rounding in colour conversion and rendering;
# far below what the score counts as a visible difference). The Image Data PNG is qtpsd's
# decode of the merged composite that the scores are computed against; when it is missing
# (e.g. a 32-bit file with a blank composite) or not opaque (also what is written when the
# Image Data cannot be decoded), this is false and the capture is retried.
matches_composite() {
  local capture composite i
  capture="$(uniform_rgb "$1")" || return 1
  composite="$(uniform_rgb "$2")" || return 1
  local -a a b
  read -r -a a <<< "${capture}"
  read -r -a b <<< "${composite}"
  for i in 0 1 2; do
    (( a[i] - b[i] <= 2 && b[i] - a[i] <= 2 )) || return 1
  done
}
# retry_uniform <exporter>: a capture can be grabbed before a multi-pass effect chain has rendered.
# Repeat the uniform captures one at a time with a longer delay. The repeated capture replaces the
# first one when it is not uniform, or is the one colour of the document (matches_composite);
# otherwise the score stays (real defect). First captures that already match are not repeated.
retry_uniform() {
  local e="$1" f rel png log result
  local list="${out_dir}/logs/uniform_${e}.txt"
  [[ -s "${list}" ]] || return 0
  local -a cap_cmd files=()
  eval "cap_cmd=(${CMD_STR})"
  local skipped=0
  while IFS= read -r f; do
    rel="${f%.*}"
    if matches_composite "${images}/${e}/${source_id}/${rel}.png" "${images}/imagedata/${source_id}/${rel}.png"; then
      skipped=$((skipped + 1))
    else
      files+=("${f}")
    fi
  done < <(LC_ALL=C sort "${list}")
  echo "== uniform ${e} capture(s): ${skipped} retries skipped (same colour as the uniform Image Data) =="
  (( ${#files[@]} )) || return 0
  echo "== retrying ${#files[@]} uniform ${e} capture(s) serially =="
  for f in "${files[@]}"; do
    rel="${f%.*}"
    png="${images}/${e}/${source_id}/${rel}.png"
    log="${out_dir}/logs/${e}.$(echo "${rel}" | tr '/' '_').log"
    echo "== retry (uniform capture) ==" >> "${log}"
    if ! capture_one "${e}" "${exports_dir}/${rel}/$(type_of "${e}")/$(entry_of "${e}")" "${png%.png}.retry.png" "${log}" 1 < /dev/null; then
      result="retry failed, first capture kept"
    elif is_uniform "${png%.png}.retry.png" \
        && ! matches_composite "${png%.png}.retry.png" "${images}/imagedata/${source_id}/${rel}.png"; then
      result="still uniform, first capture kept"
    else
      mv "${png%.png}.retry.png" "${png}"
      result="rendered on retry"
    fi
    rm -f "${png%.png}.retry.png"
    echo "   retried: ${e} ${f}: ${result}"
  done
}
export -f export_one type_of entry_of capture_one is_uniform run_env capture_retry
export exports_dir images source_id out_dir psdexporter_bin source_root tmo

mkdir -p "${out_dir}/magick"
cat > "${out_dir}/magick/policy.xml" <<'XML'
<policymap>
  <policy domain="resource" name="width" value="1GP"/>
  <policy domain="resource" name="height" value="1GP"/>
  <policy domain="resource" name="area" value="4GP"/>
</policymap>
XML

for e in "${exp_list[@]}"; do
  echo "== export + capture: ${e} =="
  # arrays cannot be exported; pass the commands through the environment as strings
  case "$e" in
    slint) cmd_str="$(printf '%q ' "${slint_cmd[@]}")" ;;
    lvgl) cmd_str="$(printf '%q ' "${lvgl_cmd[@]}")" ;;
    qtquick) cmd_str="$(printf '%q ' "${qtquick_cmd[@]}")" ;;
    flutter) cmd_str="$(printf '%q ' "${flutter_cmd[@]}")" ;;
    reactnative) cmd_str="$(printf '%q ' "${reactnative_cmd[@]}")" ;;
  esac
  plugin_str="$(printf '%q ' "${qt_plugin_env[@]}")"
  export CMD_STR="${cmd_str}" PLUGIN_STR="${plugin_str}"
  rm -f "${out_dir}/logs/uniform_${e}.txt"
  xargs -a "${selected}" -d '\n' -P "${jobs}" -I{} bash -c 'export_one "$1" "$2"' _ "${e}" {}
  retry_uniform "${e}"
done

# ---- Step 3: scores from the similarity test, report-only ------------------
echo "== similarity scores =="
for e in "${exp_list[@]}"; do rm -f "${out_dir}/${e}_strict_report.tsv"; done
run_env 3600 env \
  QTPSD_SIMILARITY_OUTPUT_PATH="${out_dir}" \
  QTPSD_SIMILARITY_STRICT_DIR="${out_dir}" \
  QTPSD_SIMILARITY_SOURCE="${source_id}" \
  QTPSD_SIMILARITY_RUN_EXPORT=0 \
  QTPSD_SIMILARITY_EXPORTERS="${exporters}" \
  "${similarity_test}" generateReport > "${out_dir}/logs/report.log" 2>&1 \
  || { echo "generateReport failed, see ${out_dir}/logs/report.log" >&2; exit 1; }
report="${out_dir}/similarity_report_${source_id}.md"

# column of a similarity report (field index in the ' | ' split): QtQuick 3, Slint 4, Flutter 5, LVGL 6,
# React Native 7 (that column is only written when reactnative is measured)
report_to_tsv() {  # $1 report, $2 field
  awk -F' \\| ' -v col="$2" '
    /^## / { cat = substr($0, 4); next }
    /^\| \[[^<]/ {
      name = $1
      sub(/^\| \[/, "", name); sub(/\].*$/, "", name)
      s = $col; gsub(/^ +| +$/, "", s)
      if (match(s, /[0-9.]+%/)) s = substr(s, RSTART, RLENGTH - 1)
      else s = "FAIL"
      printf "%s/%s\t%s\n", cat, name, s
    }' "$1" | LC_ALL=C sort
}

bake_state() {  # bake_state <exporter> <rel path without extension>
  local d="${exports_dir}/$2"
  case "$1" in
    slint) d="${d}/Slint/images" ;;
    lvgl) d="${d}/LVGL/images" ;;
    qtquick) d="${d}/QtQuick/images" ;;
    flutter) d="${d}/Flutter/assets/images" ;;
    reactnative) d="${d}/ReactNative/assets/images" ;;
  esac
  if [[ -f "${d}/merged.png" ]]; then echo baked
  elif compgen -G "${d}/*_baked.*" > /dev/null; then echo partial
  else echo none; fi
}

# merge_scores <scores of this run> <tsv>: write <tsv> with one line per file of all_list
# (FAIL when this run has no score); with --filter the unselected lines are kept from <tsv>.
merge_scores() {
  local scores="$1" tsv="$2" merged="$2.new"
  awk -F'\t' -v OFS='\t' 'FILENAME == ARGV[1] { score[$1] = $2; next }
    { s = ($0 in score) ? score[$0] : "FAIL"
      print $0, s }' "${scores}" "${all_list}" > "${merged}"
  if [[ -n "${filter}" && -f "${tsv}" ]]; then
    awk -F'\t' -v OFS='\t' -v selfile="${selected}" '
      BEGIN { while ((getline l < selfile) > 0) sel[l] = 1 }
      NR == FNR { old[$1] = $2; next }
      { if ($1 in sel || !($1 in old)) print; else print $1, old[$1] }' "${tsv}" "${merged}" > "${tsv}.tmp"
    mv "${tsv}.tmp" "${tsv}"; rm -f "${merged}"
  elif [[ -n "${filter}" ]]; then
    # no previous run: only the selected files are listed
    awk -F'\t' -v OFS='\t' -v selfile="${selected}" 'BEGIN { while ((getline l < selfile) > 0) sel[l] = 1 } ($1 in sel)' "${merged}" > "${tsv}"
    rm -f "${merged}"
  else
    mv "${merged}" "${tsv}"
  fi
}

summary=()
for e in "${exp_list[@]}"; do
  case "$e" in qtquick) col=3 ;; slint) col=4 ;; flutter) col=5 ;; lvgl) col=6 ;; reactnative) col=7 ;; esac
  rtsv="${out_dir}/${e}_report.tsv"
  report_to_tsv "${report}" "${col}" > "${rtsv}"
  tsv="${out_dir}/${e}_scores.tsv"
  merge_scores "${rtsv}" "${tsv}"
  strict_rtsv="${out_dir}/${e}_strict_report.tsv"
  [[ -f "${strict_rtsv}" ]] \
    || { echo "no strict scores for ${e} (rebuild tst_psdexporter_similarity)" >&2; exit 1; }
  merge_scores "${strict_rtsv}" "${out_dir}/${e}_strict_scores.tsv"
  # bake classification of the measured files
  btsv="${out_dir}/${e}_bake.tsv"
  while IFS=$'\t' read -r f _; do printf '%s\t%s\n' "${f}" "$(bake_state "$e" "${f%.*}")"; done < "${tsv}" > "${btsv}"
  summary+=("${e}|${tsv}|${btsv}")
done

echo
echo "== Results (${out_dir}) =="
for item in "${summary[@]}"; do
  IFS='|' read -r e tsv btsv <<< "${item}"
  # the strict TSV can list fewer files: a --filter run over results without earlier strict rows
  awk -F'\t' -v e="${e}" '
    FILENAME == ARGV[1] { sn++; if ($2 ~ /^[0-9.]+$/) ssum += $2; next }
    { n++; if ($2 ~ /^[0-9.]+$/) { sum += $2; ok++ } else fail++; if ($2 ~ /^[0-9.]+$/ && $2 < 90) low++ }
    END { of = (sn != n) ? sprintf(" over %d file(s)", sn) : ""
      printf "%-8s files %d, scored %d, FAIL %d, average %.2f%%, strict %.2f%%%s (FAIL = 0), under 90%%: %d\n", e, n, ok, fail, n ? sum / n : 0, sn ? ssum / sn : 0, of, low }' "${out_dir}/${e}_strict_scores.tsv" "${tsv}"
  printf '         partially baked: %s, fully baked: %s\n' \
    "$(grep -c $'\tpartial$' "${btsv}" || true)" "$(grep -c $'\tbaked$' "${btsv}" || true)"
done

# Bake summary per exporter: partial_baked = export directories with images/*_baked.*,
# merged = export directories with images/merged.png (counted independently), over the
# files listed in <exporter>_scores.tsv (so --filter runs keep earlier files).
bake_summary="${out_dir}/bake_summary.tsv"
: > "${bake_summary}"
for item in "${summary[@]}"; do
  IFS='|' read -r e tsv _ <<< "${item}"
  pb=0; mg=0
  while IFS=$'\t' read -r f _; do
    d="${exports_dir}/${f%.*}"
    case "$e" in
      slint) d="${d}/Slint/images" ;;
      lvgl) d="${d}/LVGL/images" ;;
      qtquick) d="${d}/QtQuick/images" ;;
      flutter) d="${d}/Flutter/assets/images" ;;
      reactnative) d="${d}/ReactNative/assets/images" ;;
    esac
    compgen -G "${d}/*_baked.*" > /dev/null && pb=$((pb + 1))
    [[ -f "${d}/merged.png" ]] && mg=$((mg + 1))
  done < "${tsv}"
  printf '%s\tpartial_baked=%d\tmerged=%d\n' "${e}" "${pb}" "${mg}" >> "${bake_summary}"
  printf '%s: partial_baked=%d merged=%d\n' "${e}" "${pb}" "${mg}"
done
