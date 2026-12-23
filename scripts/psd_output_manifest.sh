#!/usr/bin/env bash
# psd_output_manifest.sh - hash the exporter output of a fixed psd-zoo set.
#
# Purpose: prove that the Slint / QtQuick (or other) output of PSD-made models
# is byte-identical before and after a change.
#
# Usage:
#   scripts/psd_output_manifest.sh <build-dir> <manifest-out> [exporters]
#   scripts/psd_output_manifest.sh --compare <old-manifest> <new-manifest>
#
#   build-dir     build tree containing the psdexporter CLI (looked up like in
#                 export_qtquick_slint_exports.sh: lib64/qt6/bin, lib/qt6/bin, bin)
#   manifest-out  file to write; lines are sorted:
#                   <exporter> <psd> <relative output file> <sha256>
#                 A run that fails to export gives a line with the output file
#                 "<export-failed>" and hash "-", so failures are compared too.
#   exporters     space/comma separated exporter types (default: "slint qtquick")
#                 passed to psdexporter --type (case-insensitive here).
#
# Environment:
#   PSD_MANIFEST_LIST   list file (default: scripts/psd_output_manifest.list;
#                       one path per line relative to tests/auto/3rdparty/psd-zoo,
#                       '#' comments and blank lines ignored)
#   PSD_MANIFEST_ROOT   psd-zoo directory (default: tests/auto/3rdparty/psd-zoo)
#   PSD_MANIFEST_KEEP=1 keep the scratch directory (printed on stderr) so that
#                       outputs can be inspected or altered by hand
#   TMPDIR              scratch location (default /tmp); nothing is written to
#                       the repository.
#
# Compare mode prints every entry that is only in one manifest or whose hash
# differs, and exits 1 if there is any difference (0 if identical, 2 on
# usage errors). Nothing is ignored.
#
# Example (base vs change):
#   git worktree add "$TMPDIR/base" origin/main   # or any base checkout
#   cmake -S "$TMPDIR/base" -B "$TMPDIR/build-base" -G Ninja && ninja -C "$TMPDIR/build-base"
#   cmake -S . -B build-change -G Ninja && ninja -C build-change
#   scripts/psd_output_manifest.sh "$TMPDIR/build-base" "$TMPDIR/base.manifest"
#   scripts/psd_output_manifest.sh build-change          "$TMPDIR/change.manifest"
#   scripts/psd_output_manifest.sh --compare "$TMPDIR/base.manifest" "$TMPDIR/change.manifest"
set -euo pipefail

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd -- "${script_dir}/.." && pwd)"

if [[ "${1:-}" == "--compare" ]]; then
  [[ $# -eq 3 && -f "$2" && -f "$3" ]] || { echo "usage: $0 --compare <old> <new>" >&2; exit 2; }
  # key = first three fields (exporter psd file), value = hash. Files may contain spaces
  # only in names, so key is everything but the last field.
  out="$(LC_ALL=C awk '
    function key(l) { sub(/ [^ ]+$/, "", l); return l }
    function val(l) { sub(/^.* /, "", l); return l }
    FNR == 1 { fileno++ }
    { if (fileno == 1) old[key($0)] = val($0); else new[key($0)] = val($0) }
    END {
      for (k in old) {
        if (!(k in new)) print "REMOVED " k " " old[k]
        else if (old[k] != new[k]) print "CHANGED " k " " old[k] " -> " new[k]
      }
      for (k in new) if (!(k in old)) print "ADDED   " k " " new[k]
    }' "$2" "$3" | LC_ALL=C sort)"
  if [[ -n "${out}" ]]; then
    printf '%s\n' "${out}"
    echo "$(printf '%s\n' "${out}" | wc -l) differing entries" >&2
    exit 1
  fi
  echo "manifests identical ($(wc -l < "$3") entries)"
  exit 0
fi

[[ $# -ge 2 ]] || { sed -n '2,38p' "${BASH_SOURCE[0]}" >&2; exit 2; }
build_dir="$1"
manifest_out="$2"
exporters="${3:-slint qtquick}"
exporters="${exporters//,/ }"

list_file="${PSD_MANIFEST_LIST:-${script_dir}/psd_output_manifest.list}"
source_root="${PSD_MANIFEST_ROOT:-${repo_root}/tests/auto/3rdparty/psd-zoo}"

psdexporter_bin=""
for candidate in \
  "${build_dir}/lib64/qt6/bin/psdexporter" \
  "${build_dir}/lib/qt6/bin/psdexporter" \
  "${build_dir}/bin/psdexporter"; do
  if [[ -x "${candidate}" ]]; then psdexporter_bin="${candidate}"; break; fi
done
[[ -n "${psdexporter_bin}" ]] || { echo "Missing psdexporter binary under ${build_dir}" >&2; exit 1; }
[[ -f "${list_file}" ]] || { echo "Missing list file ${list_file}" >&2; exit 1; }
[[ -d "${source_root}" ]] || { echo "Missing PSD source directory ${source_root}" >&2; exit 1; }

scratch="$(mktemp -d "${TMPDIR:-/tmp}/psd_output_manifest.XXXXXX")"
if [[ "${PSD_MANIFEST_KEEP:-0}" == 1 ]]; then
  echo "Scratch kept: ${scratch}" >&2
else
  trap 'rm -rf "${scratch}"' EXIT
fi

qt_plugin_path=""
for d in "${build_dir}/lib64/qt6/plugins" "${build_dir}/lib/qt6/plugins"; do
  [[ -d "${d}" ]] && { qt_plugin_path="${d}"; break; }
done

# psdexporter --type is case-sensitive; map the usual lower-case names.
canon_type() {
  case "${1,,}" in
    slint) echo Slint ;; qtquick) echo QtQuick ;; flutter) echo Flutter ;;
    lvgl) echo LVGL ;; reactnative) echo ReactNative ;; swiftui) echo SwiftUI ;;
    qtformcu) echo QtForMCU ;; *) echo "$1" ;;
  esac
}
max_jobs="${PSD_MANIFEST_JOBS:-$(nproc)}"

run_one() {
  local exporter="$1" psd="$2" out="$3"
  local -a env_args=("QT_QPA_PLATFORM=offscreen")
  [[ -n "${qt_plugin_path}" ]] && env_args+=("QT_PLUGIN_PATH=${qt_plugin_path}${QT_PLUGIN_PATH:+:${QT_PLUGIN_PATH}}")
  mkdir -p "${out}"
  if ! env -u QT_IM_MODULE "${env_args[@]}" "${psdexporter_bin}" \
      --input "${source_root}/${psd}" --type "$(canon_type "${exporter}")" \
      --outdir "${out}" --resolution original >/dev/null 2>&1; then
    : > "${out}/.export-failed"
  fi
}

n=0
count=0
while IFS= read -r psd || [[ -n "${psd}" ]]; do
  psd="${psd%%#*}"; psd="${psd%"${psd##*[![:space:]]}"}"
  [[ -n "${psd}" ]] || continue
  [[ -f "${source_root}/${psd}" ]] || { echo "Missing list entry: ${psd}" >&2; exit 1; }
  count=$((count + 1))
  for ex in ${exporters}; do
    run_one "${ex}" "${psd}" "${scratch}/${ex}/${psd%.psd}" &
    n=$((n + 1))
    if [[ "${n}" -ge "${max_jobs}" ]]; then wait -n || true; n=$((n - 1)); fi
  done
done < "${list_file}"
wait

# Build manifest. Fixed LC_ALL so the sort is stable across machines.
tmp_manifest="${scratch}/manifest.txt"
: > "${tmp_manifest}"
while IFS= read -r psd || [[ -n "${psd}" ]]; do
  psd="${psd%%#*}"; psd="${psd%"${psd##*[![:space:]]}"}"
  [[ -n "${psd}" ]] || continue
  for ex in ${exporters}; do
    d="${scratch}/${ex}/${psd%.psd}"
    if [[ -e "${d}/.export-failed" ]]; then
      echo "${ex} ${psd} <export-failed> -" >> "${tmp_manifest}"
      continue
    fi
    found=0
    while IFS= read -r -d '' f; do
      found=1
      printf '%s %s %s %s\n' "${ex}" "${psd}" "${f#"${d}/"}" "$(sha256sum "${f}" | cut -d' ' -f1)" >> "${tmp_manifest}"
    done < <(find "${d}" -type f -print0)
    [[ "${found}" == 1 ]] || echo "${ex} ${psd} <no-output> -" >> "${tmp_manifest}"
  done
done < "${list_file}"
LC_ALL=C sort "${tmp_manifest}" > "${manifest_out}"
echo "Wrote ${manifest_out}: $(wc -l < "${manifest_out}") entries, ${count} PSDs, exporters: ${exporters}" >&2
