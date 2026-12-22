#!/usr/bin/env bash
# Renders a QtPsd React Native export headlessly and writes a PNG of the
# document size.
#
#   scripts/reactnative2png.sh <export dir | export dir/components/MainScreen.tsx> <output.png> [width height]
#
# The export is copied to a work directory under $TMPDIR, bundled with esbuild
# (react-native -> react-native-web, react-native-svg's web build) and loaded
# from a file URL in chrome-headless-shell (puppeteer-core); the root View's
# area (the document size from the root style, or width/height when given) is
# captured with a transparent background. See tools/reactnative_capture/README.md.
#
# Toolchain: tools/reactnative_capture/prepare.sh installs it into
# $REACTNATIVE_CAPTURE_HOME, else $CONNECTED_DEPS_DIR/reactnative_capture, else
# <repo>/build/reactnative_capture; this script runs it when env.sh is missing.
# QTPSD_RN_CAPTURE_TIMEOUT (seconds, default 120) limits the capture.
set -euo pipefail

if [[ $# -ne 2 && $# -ne 4 ]]; then
  echo "Usage: $0 <export dir | components/MainScreen.tsx> <output.png> [width height]" >&2
  exit 2
fi

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd -- "${script_dir}/.." && pwd)"
tool_dir="${repo_root}/tools/reactnative_capture"

input="$(realpath -m "$1")"
output_png="$(realpath -m "$2")"
size_args=()
if [[ $# -eq 4 ]]; then
  [[ "$3" =~ ^[0-9]+$ && "$4" =~ ^[0-9]+$ && "$3" -gt 0 && "$4" -gt 0 ]] \
    || { echo "width and height must be positive integers" >&2; exit 2; }
  size_args=(--width "$3" --height "$4")
fi

if [[ -d "${input}" ]]; then
  export_dir="${input}"
elif [[ -f "${input}" && "$(basename -- "$(dirname -- "${input}")")" == components ]]; then
  export_dir="$(dirname -- "$(dirname -- "${input}")")"
else
  echo "React Native export is missing: ${input}" >&2
  exit 1
fi
[[ -f "${export_dir}/components/MainScreen.tsx" ]] \
  || { echo "No components/MainScreen.tsx in ${export_dir}" >&2; exit 1; }

if [[ -n "${REACTNATIVE_CAPTURE_HOME:-}" ]]; then
  home="${REACTNATIVE_CAPTURE_HOME}"
elif [[ -n "${CONNECTED_DEPS_DIR:-}" ]]; then
  home="${CONNECTED_DEPS_DIR}/reactnative_capture"
else
  home="${repo_root}/build/reactnative_capture"
fi
if [[ ! -f "${home}/env.sh" ]]; then
  echo "== preparing the React Native capture toolchain in ${home}" >&2
  # serialize concurrent first runs (the measure script runs captures in parallel)
  mkdir -p "${home}"
  flock "${home}/.prepare.lock" bash -c '[[ -f "$1/env.sh" ]] || REACTNATIVE_CAPTURE_HOME="$1" "$2"' _ "${home}" "${tool_dir}/prepare.sh" >&2 \
    || { echo "tools/reactnative_capture/prepare.sh failed" >&2; exit 1; }
fi
# shellcheck disable=SC1091
source "${home}/env.sh"

tmp_base="${TMPDIR:-${home}/tmp}"
mkdir -p "${tmp_base}"
work_dir="$(mktemp -d "${tmp_base}/qtpsd-reactnative-XXXXXX")"
keep_work_dir=0
cleanup() {
  if [[ "${keep_work_dir}" -eq 0 ]]; then
    rm -rf "${work_dir}"
  fi
}
trap cleanup EXIT

mkdir -p "${work_dir}/export"
cp -a "${export_dir}/." "${work_dir}/export/"

# Deterministic fonts: the host's fontconfig plus the fonts the regression test
# ships, with a cache of their own under the toolchain home.
fonts_dir="${repo_root}/tests/auto/psdexporter/regression/fonts"
mkdir -p "${home}/fontconfig-cache"
cat >"${work_dir}/fonts.conf" <<XML
<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "urn:fontconfig:fonts.dtd">
<fontconfig>
  <include ignore_missing="yes">/etc/fonts/fonts.conf</include>
  <dir>${fonts_dir}</dir>
  <cachedir>${home}/fontconfig-cache</cachedir>
</fontconfig>
XML

mkdir -p "$(dirname -- "${output_png}")"
rm -f "${output_png}"
log_file="${work_dir}/capture.log"
timeout_seconds="${QTPSD_RN_CAPTURE_TIMEOUT:-120}"
status=0
FONTCONFIG_FILE="${work_dir}/fonts.conf" \
  LD_LIBRARY_PATH="${RN_CAPTURE_LD_LIBRARY_PATH:-}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
  timeout -k 5 "${timeout_seconds}" "${RN_CAPTURE_NODE}" "${tool_dir}/capture.mjs" \
    --work "${work_dir}" --out "${output_png}" --timeout $(( timeout_seconds * 1000 / 2 )) "${size_args[@]}" \
    >"${log_file}" 2>&1 || status=$?
if [[ "${status}" -ne 0 || ! -s "${output_png}" ]]; then
  echo "React Native capture failed: ${export_dir}" >&2
  keep_work_dir=1
  echo "Temporary capture project is kept at: ${work_dir}" >&2
  tail -n 100 "${log_file}" >&2 || true
  exit 1
fi
# page warnings (console errors) do not fail the capture, but show them
[[ -s "${log_file}" ]] && cat "${log_file}" >&2
exit 0
