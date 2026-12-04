#!/usr/bin/env bash
# Local, headless similarity measurement of the ag-psd corpus.
# Usage: scripts/measure_ag-psd.sh <build-dir> [extra psdview_similarity args]
set -euo pipefail

if [[ $# -lt 1 ]]; then
  echo "Usage: $0 <build-dir> [extra args, e.g. --filter read/ or --source psd-tools]" >&2
  exit 2
fi

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd -- "${script_dir}/.." && pwd)"
build_dir="$(cd -- "$1" && pwd)"
shift

bin="$(find "${build_dir}" -type f -name psdview_similarity -perm -u+x 2>/dev/null | head -n1)"
if [[ -z "${bin}" ]]; then
  echo "psdview_similarity not found under ${build_dir}; build with -DQT_BUILD_TESTS=ON first" >&2
  exit 1
fi

export QT_QPA_PLATFORM=offscreen
exec "${bin}" --root "${repo_root}" --out "${build_dir}/similarity-local" "$@"
