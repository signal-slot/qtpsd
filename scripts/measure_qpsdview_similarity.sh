#!/usr/bin/env bash
# Headless, QPsdView-only similarity measurement for psd-zoo.
#
# Compares QPsdView's rendering of every psd-zoo file with the Photoshop-merged
# composite ("Image Data") stored in the same file, i.e. the "QPsdView" column of
# docs/similarity_report_psd-zoo.md, but writes everything into the build tree
# and needs neither Docker nor any exporter.
#
# Both *.psd and *.psb (large document format) files are measured.
set -euo pipefail

usage() {
  cat <<'EOF'
Usage:
  scripts/measure_qpsdview_similarity.sh [--build-dir <dir>] [--out <dir>] [--filter <glob|listfile>] [--no-composite]
  scripts/measure_qpsdview_similarity.sh --compare <old.tsv> <new.tsv> [--threshold 0.05]
  scripts/measure_qpsdview_similarity.sh --compare-docs <tsv> [--threshold 0.05]

Measure options:
  --build-dir <dir>   Build directory (default: build/check)
  --out <dir>         Output directory (default: <build-dir>/similarity/psd-zoo)
  --filter <x>        Only (re)measure files whose psd-zoo relative path matches the
                      bash glob <x>, or is listed in the file <x> (one relative path
                      per line). Selected files are run one test row at a time and
                      only their TSV lines are updated; the other lines are kept
                      from the previous run. If --out has no TSV yet, it is seeded
                      from the default output directory's TSV; without either one
                      the run stops with an error. Without --filter everything is
                      run.
  --timeout <sec>     Per test-binary / per-file timeout (default: 3600 / 300)
  --no-composite      Turn off QPsdScene's composite fallbacks (QTPSD_VIEW_NO_COMPOSITE=1
                      for tst_qpsdview): QPsdView renders the layers only and never
                      shows the Photoshop-merged composite it is compared against
                      (CMYK documents, documents without layer records, the
                      document alpha mask, grain layers). Default --out:
                      <build-dir>/similarity/psd-zoo-no-composite

Output: <out>/qpsdview_scores.tsv, one line per file:
  relative path <TAB> score <TAB> strict <TAB> exact <TAB> label
  score   = similarity in percent | FAIL | MISSING | - (no reference)
            FAIL    = the file could not be rendered (test failure, crash,
                      timeout, no output PNG)
            MISSING = not measured (only in TSVs written by older versions of
                      this script, which skipped *.psb)
  strict  = the score without the 3x3 neighborhood search, in percent (- if not measured)
  exact   = percentage of the scored (content) pixels whose colors over white
            are identical (- if not measured)
  label   = empty, or why the score says nothing about QPsdView:
            "composite only"  the file has no layer records
            "n/a"             no content: every pixel of both images is 250 or more
                              over white (the score is a meaningless 100)
            "no reference"    no Photoshop composite (a 32-bit file with a blank
                              merged composite); not compared at all
  Labelled files and FAILs stay out of the mean printed at the end.
  TSVs of older versions of this script have the first two columns only.
A crash of a test binary does not abort the measurement: the remaining files are
re-run one at a time, so each crash is attributed to its file (log: <out>/logs/).

Compare options:
  --compare <old> <new>   Per-file deltas; exit 1 if any file dropped by more than --threshold
  --compare-docs <tsv>    Same, against the QPsdView column of docs/similarity_report_psd-zoo.md
  --threshold <pct>       Allowed drop in percentage points (default: 0.05)
EOF
}

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd -- "${script_dir}/.." && pwd)"

build_dir="${repo_root}/build/check"
out_dir=""
filter=""
threshold="0.05"
mode="measure"
cmp_old=""
cmp_new=""
bin_timeout=3600
file_timeout=300
no_composite=0

while [[ $# -gt 0 ]]; do
  case "$1" in
    --build-dir) build_dir="$2"; shift 2 ;;
    --out) out_dir="$2"; shift 2 ;;
    --filter) filter="$2"; shift 2 ;;
    --threshold) threshold="$2"; shift 2 ;;
    --timeout) bin_timeout="$2"; file_timeout="$2"; shift 2 ;;
    --no-composite) no_composite=1; shift ;;
    --compare) mode="compare"; cmp_old="$2"; cmp_new="$3"; shift 3 ;;
    --compare-docs) mode="compare-docs"; cmp_new="$2"; shift 2 ;;
    -h|--help) usage; exit 0 ;;
    *) echo "Unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

# ---- comparison ------------------------------------------------------------
# $1 old tsv, $2 new tsv, $3 threshold. Prints deltas; exit 1 on regression.
# Each line shows the score, then the strict score and the exact-match
# percentage (columns 3 and 4, "-" when a TSV has none). Only a score drop
# counts as a regression, and only for a file without a label: a file that
# gains a label (composite only, n/a, no reference) is listed as LABEL, and a
# labelled file's drop is shown but not counted, since its score says nothing
# about QPsdView.
compare_tsv() {
  awk -F'\t' -v thr="$3" '
    function num(s) { return (s ~ /^-?[0-9]+(\.[0-9]+)?$/) }
    function col(s) { return (s == "") ? "-" : s }
    function extra(k,   s) {
      s = sprintf("  strict %s -> %s  exact %s -> %s", col(ostrict[k]), col($3), col(oexact[k]), col($4))
      if (olabel[k] != "" || $5 != "") s = s sprintf("  [%s -> %s]", col(olabel[k]), col($5))
      return s
    }
    function changed(a, b) { return (num(a) && num(b)) ? (a - b > thr || b - a > thr) : (col(a) != col(b)) }
    NR == FNR { old[$1] = $2; ostrict[$1] = $3; oexact[$1] = $4; olabel[$1] = $5; next }
    {
      seen[$1] = 1
      if (!($1 in old)) { printf "NEW      %-60s %s  strict %s  exact %s%s\n", $1, $2, col($3), col($4), ($5 != "" ? "  [" $5 "]" : ""); next }
      o = old[$1]; n = $2
      if (olabel[$1] == "" && $5 == "" && num(o) && num(n)) { cn++; co += o; cw += n }
      if (olabel[$1] != $5) {
        printf "LABEL    %-60s %s -> %s%s\n", $1, o, n, extra($1)
        if ($5 == "" && num(o) && !num(n)) bad++
        next
      }
      if (num(o) && num(n)) {
        d = n - o
        if (d > thr || d < -thr) {
          tag = (d < -thr) ? "DROP" : "GAIN"
          printf "%-8s %-60s %7.2f -> %7.2f (%+.2f)%s%s\n", tag, $1, o, n, d, extra($1), ($5 != "" ? "  (labelled, not counted)" : "")
          if (d < -thr && $5 == "") bad++
        } else if ((ostrict[$1] != "" && changed(ostrict[$1], $3)) || (oexact[$1] != "" && changed(oexact[$1], $4))) {
          printf "STRICT   %-60s %7.2f -> %7.2f%s\n", $1, o, n, extra($1)
        }
      } else if (o != n) {
        # a measurable file turning into FAIL/MISSING is a regression
        if (num(o) && $5 == "") { printf "DROP     %-60s %7.2f -> %s%s\n", $1, o, n, extra($1); bad++ }
        else printf "CHANGE   %-60s %s -> %s%s\n", $1, o, n, extra($1)
      }
    }
    END {
      for (k in old) if (!(k in seen)) { printf "GONE     %-60s (was %s)\n", k, old[k]; if (num(old[k]) && olabel[k] == "") bad++ }
      if (cn) printf "Mean of %d unlabelled files measured in both: %.2f -> %.2f\n", cn, co / cn, cw / cn
      if (bad) { printf "%d file(s) regressed by more than %s\n", bad, thr; exit 1 }
      print "No regression (threshold " thr ")"
    }' "$1" "$2"
}

# Extract the QPsdView column of a similarity report into TSV on stdout.
docs_to_tsv() {
  awk -F' \\| ' '
    /^## / { cat = substr($0, 4); next }
    /^\| \[[^<]/ {
      name = $1
      sub(/^\| \[/, "", name); sub(/\].*$/, "", name)
      s = $2; gsub(/^ +| +$/, "", s)
      if (s ~ /^[0-9.]+%$/) { sub(/%$/, "", s) }
      else if (s == "FAILED") s = "FAIL"
      printf "%s/%s\t%s\n", cat, name, s
    }' "$1" | LC_ALL=C sort
}

if [[ "${mode}" == "compare" ]]; then
  compare_tsv "${cmp_old}" "${cmp_new}" "${threshold}"
  exit $?
fi
if [[ "${mode}" == "compare-docs" ]]; then
  docs_tsv="$(mktemp "${TMPDIR:-${repo_root}/build}/docs_qpsdview.XXXXXX")"
  trap 'rm -f "${docs_tsv}"' EXIT
  docs_to_tsv "${repo_root}/docs/similarity_report_psd-zoo.md" > "${docs_tsv}"
  # only files present in the docs are compared; new files are listed as NEW
  new_filtered="$(mktemp "${TMPDIR:-${repo_root}/build}/new_qpsdview.XXXXXX")"
  trap 'rm -f "${docs_tsv}" "${new_filtered}"' EXIT
  awk -F'\t' 'NR==FNR { d[$1]=1; next } ($1 in d)' "${docs_tsv}" "${cmp_new}" > "${new_filtered}"
  echo "Compared $(wc -l < "${new_filtered}") of $(wc -l < "${docs_tsv}") files in the docs report"
  compare_tsv "${docs_tsv}" "${new_filtered}" "${threshold}"
  exit $?
fi

# ---- measurement -----------------------------------------------------------
build_dir="$(cd -- "${build_dir}" && pwd)"
out_suffix=""
[[ "${no_composite}" == 1 ]] && out_suffix="-no-composite"
out_dir="${out_dir:-${build_dir}/similarity/psd-zoo${out_suffix}}"
mkdir -p "${out_dir}/logs"
out_dir="$(cd -- "${out_dir}" && pwd)"
source_root="${repo_root}/tests/auto/3rdparty/psd-zoo"
source_id="psd-zoo"

# A filtered run keeps the score lines of the files it does not re-measure from
# the TSV already in --out. When --out has no TSV yet, seed it from the default
# output directory's TSV (the result of a previous full run), so a filtered run
# into a fresh directory still yields a TSV covering every file. If neither
# exists, the lines kept from the previous run have no source: stop.
default_out_dir="${build_dir}/similarity/${source_id}${out_suffix}"
if [[ -n "${filter}" && ! -f "${out_dir}/qpsdview_scores.tsv" ]]; then
  seed_tsv="${default_out_dir}/qpsdview_scores.tsv"
  if [[ "${out_dir}" != "${default_out_dir}" && -f "${seed_tsv}" ]]; then
    echo "== no TSV in --out, seeding ${out_dir}/qpsdview_scores.tsv from ${seed_tsv} =="
    cp "${seed_tsv}" "${out_dir}/qpsdview_scores.tsv"
  else
    echo "Error: --filter re-measures only the selected files and keeps the other" >&2
    echo "score lines from a previous full run, but neither" >&2
    echo "  ${out_dir}/qpsdview_scores.tsv" >&2
    echo "nor" >&2
    echo "  ${seed_tsv}" >&2
    echo "exists. Run the script without --filter first (into --out, or into the" >&2
    echo "default output directory ${default_out_dir})." >&2
    exit 1
  fi
fi

image_data_test="${build_dir}/tests/auto/psdgui/image_data_to_image/tst_image_data_to_image"
psdview_test="${build_dir}/tests/auto/psdwidget/qpsdview/tst_qpsdview"
[[ -x "${psdview_test}" ]] || psdview_test="${build_dir}/tests/auto/psdwidget/tst_qpsdview"
similarity_test="${build_dir}/tests/auto/psdexporter/similarity/tst_psdexporter_similarity"
for b in "${image_data_test}" "${psdview_test}" "${similarity_test}"; do
  [[ -x "$b" ]] || { echo "Missing executable: $b (build with -DQT_BUILD_TESTS=ON)" >&2; exit 1; }
done
[[ -d "${source_root}/adjustment" ]] || { echo "psd-zoo submodule missing: git submodule update --init tests/auto/3rdparty/psd-zoo" >&2; exit 1; }

qt_plugin_env=()
for p in "${build_dir}/lib64/qt6/plugins" "${build_dir}/lib/qt6/plugins" "${build_dir}"/lib/*/qt6/plugins "${build_dir}/plugins"; do
  if [[ -d "$p" ]]; then
    qt_plugin_env=("QT_PLUGIN_PATH=${p}${QT_PLUGIN_PATH:+:${QT_PLUGIN_PATH}}")
    break
  fi
done

# All psd-zoo files (relative path, sorted).
all_list="${out_dir}/all_files.txt"
(cd "${source_root}" && find . \( -name '*.psd' -o -name '*.psb' \) -type f | sed 's|^\./||' | LC_ALL=C sort) > "${all_list}"

# Files to (re)measure.
selected="${out_dir}/selected_files.txt"
if [[ -z "${filter}" ]]; then
  grep '\.ps[db]$' "${all_list}" > "${selected}"
elif [[ -f "${filter}" ]]; then
  grep -Fxf "${filter}" "${all_list}" | grep '\.ps[db]$' > "${selected}" || true
else
  # shellcheck disable=SC2254
  while IFS= read -r f; do
    case "$f" in ${filter}) echo "$f" ;; esac
  done < <(grep '\.ps[db]$' "${all_list}") > "${selected}"
fi
[[ -s "${selected}" ]] || { echo "No file selected" >&2; exit 1; }

images="${out_dir}/images"
if [[ -z "${filter}" ]]; then
  # start clean: reference, rendering and diff images of every renderer
  for d in "${images}"/*/; do rm -rf "${d}${source_id}"; done
else
  # Also drop the reference (imagedata) PNGs so they are decoded afresh, and any diffs.
  while IFS= read -r f; do
    for d in "${images}"/*/; do
      rm -f "${d}${source_id}/${f%.*}.png" "${d}${source_id}/${f%.*}_diff.png" "${d}${source_id}/${f%.*}.noref"
    done
  done < "${selected}"
fi

run_env() {  # run_env <timeout> <cmd...>; returns the command status
  local t="$1"; shift
  env -u QT_IM_MODULE "${qt_plugin_env[@]}" QT_QPA_PLATFORM=offscreen timeout -k 10 "${t}" "$@"
}

# True when a stage wrote its output for a file: the PNG, or the marker of the
# Image Data stage for a file without a Photoshop reference.
has_output() {  # has_output <subdir> <relative path>
  local base="${images}/$1/${source_id}/${2%.*}"
  [[ -f "${base}.png" || -f "${base}.noref" ]]
}

# Run a test binary for the whole corpus (or the selected rows), then re-run any
# row that produced no output one at a time so crashes are attributed to a file.
# $1 label, $2 binary, $3 output-check subdir under images/ (relative, no ext)
# $4.. env assignments
run_stage() {
  local label="$1" bin="$2" sub="$3"; shift 3
  local log="${out_dir}/logs/${label}.log"
  if [[ -z "${filter}" ]]; then
    echo "== ${label}: all files =="
    run_env "${bin_timeout}" env "$@" "${bin}" > "${log}" 2>&1 || echo "   (exit status $?, see ${log}; continuing per file)"
  else
    : > "${log}"
  fi
  local redo=0 f
  while IFS= read -r f; do
    has_output "${sub}" "${f}" && continue
    redo=$((redo + 1))
    local flog="${out_dir}/logs/${label}.$(echo "${f%.*}" | tr '/' '_').log"
    local rc=0
    run_env "${file_timeout}" env "$@" "${bin}" "generateImages:${source_id}/${f}" > "${flog}" 2>&1 || rc=$?
    echo "   ${label} ${f}: exit ${rc}" >> "${log}"
    if ! has_output "${sub}" "${f}"; then
      echo "   ${label}: no output for ${f} (exit ${rc}): $(grep -E 'ASSERT|FAIL!|Segmentation|Aborted|Received signal|Failed' "${flog}" | head -1)"
    fi
  done < "${selected}"
  echo "   ${label}: ${redo} file(s) needed a per-file run"
}

# Step 1: Image Data
run_stage imagedata "${image_data_test}" imagedata \
  "QTPSD_IMAGE_OUTPUT_PATH=${images%/images}" "QTPSD_IMAGE_SOURCES=${source_id}"

# Step 2: QPsdView. tst_qpsdview's single test function is generateImages as well.
view_env=("QTPSD_VIEW_OUTPUT_PATH=${out_dir}" "QTPSD_VIEW_SOURCES=${source_id}")
[[ "${no_composite}" == 1 ]] && view_env+=("QTPSD_VIEW_NO_COMPOSITE=1")
run_stage psdview "${psdview_test}" psdview "${view_env[@]}"

# Step 3: similarity report, with no exporter enabled ("none" matches none of the names).
# The detail TSV adds the strict score, the exact-match percentage and the label.
echo "== similarity report =="
details="${out_dir}/qpsdview_details.tsv"
rm -f "${details}"
run_env "${bin_timeout}" env \
  QTPSD_SIMILARITY_OUTPUT_PATH="${out_dir}" \
  QTPSD_SIMILARITY_DETAIL_TSV="${details}" \
  QTPSD_SIMILARITY_SOURCE="${source_id}" \
  QTPSD_SIMILARITY_RUN_EXPORT=0 \
  QTPSD_SIMILARITY_EXPORTERS="none" \
  "${similarity_test}" generateReport > "${out_dir}/logs/report.log" 2>&1 \
  || { echo "generateReport failed, see ${out_dir}/logs/report.log" >&2; exit 1; }

[[ -f "${details}" ]] || : > "${details}"
report="${out_dir}/similarity_report_${source_id}.md"
report_tsv="${out_dir}/report_scores.tsv"
docs_to_tsv "${report}" > "${report_tsv}"

# Merge: every psd-zoo file gets a line. Files not in the report or with an
# empty rendering are FAIL; a file without a Photoshop reference gets "-".
merged="${out_dir}/qpsdview_scores.tsv.new"
awk -F'\t' -v OFS='\t' '
  FILENAME == ARGV[1] { score[$1] = $2; next }
  FILENAME == ARGV[2] { strict[$1] = $2; exact[$1] = $3; label[$1] = $4; next }
  { f = $0
    if (!(f in score)) s = "FAIL"
    else s = score[f]
    if (s == "MISSING" || s == "-" || s == "") s = "FAIL"
    st = (f in strict) ? strict[f] : "-"
    ex = (f in exact) ? exact[f] : "-"
    lb = label[f]
    if (lb == "no reference") { s = "-"; st = "-"; ex = "-" }
    else if (s == "FAIL") { st = "-"; ex = "-" }
    print f, s, st, ex, lb }' "${report_tsv}" "${details}" "${all_list}" > "${merged}"

tsv="${out_dir}/qpsdview_scores.tsv"
if [[ -n "${filter}" && -f "${tsv}" ]]; then
  # keep the previous lines of files that were not re-measured
  awk -F'\t' -v OFS='\t' -v selfile="${selected}" '
    BEGIN { while ((getline l < selfile) > 0) sel[l] = 1 }
    NR == FNR { old[$1] = $0; next }
    { if ($1 in sel || !($1 in old)) print; else print old[$1] }' "${tsv}" "${merged}" > "${tsv}.tmp"
  mv "${tsv}.tmp" "${tsv}"
  rm -f "${merged}"
else
  mv "${merged}" "${tsv}"
fi

echo "== QPsdView scores (${tsv}) =="
cat "${tsv}"
echo "Files: $(wc -l < "${tsv}"), FAIL: $(cut -f2 "${tsv}" | grep -cx FAIL || true), MISSING: $(cut -f2 "${tsv}" | grep -cx MISSING || true)"
awk -F'\t' '
  function num(s) { return (s ~ /^-?[0-9]+(\.[0-9]+)?$/) }
  $5 != "" { lab[$5]++; next }
  num($2) { n++; s += $2; if (num($3)) { ns++; st += $3 } ; if (num($4)) { ne++; ex += $4 } }
  END {
    for (l in lab) printf "Labelled \"%s\": %d (not in the mean)\n", l, lab[l]
    if (n) printf "Mean of %d scored files: score %.2f", n, s / n
    if (ns) printf ", strict %.2f", st / ns
    if (ne) printf ", exact %.2f", ex / ne
    if (n) printf "\n"
  }' "${tsv}"
