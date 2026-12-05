# psdview_similarity

Local, headless measurement of how well `QPsdView` renders a PSD corpus. It
needs neither Photoshop nor Docker. It is built together with the tests
(`-DQT_BUILD_TESTS=ON`) but is **not** registered with ctest and is not part of
any gate.

For every `*.psd` of a source it computes three scores (the metric is a
verbatim copy of `tst_PsdExporterSimilarity::compareImages`, kept in
`compare.h`):

- `PS_vs_QPsdView`: committed Photoshop PNG vs `QPsdView` rendering
  (rendered exactly as `tst_qpsdview` `renderPsdView()` does);
- `PS_vs_ImageData`: Photoshop PNG vs the merged Image Data decoded with
  `QtPsdGui::imageDataToImage` (as `tst_image_data_to_image::generateImages`);
- `ImageData_vs_QPsdView`.

References are `docs/images/psd2png/<source>/<relative dir>/<basename>.png`.
Files without one are reported as `no reference` (`n/a` for the PS_ metrics)
and are excluded from those two averages. A size mismatch scores 0, as in the
report. "Passed" means > 50%. Each file runs in a child process
(`--single <file>`), so a crash shows up as `CRASH` (counted as 0) instead of
aborting the run.

## Usage

    scripts/measure_ag-psd.sh build/check [extra args]

or directly:

    QT_QPA_PLATFORM=offscreen psdview_similarity [--source ag-psd|psd-tools|psd-zoo]
        [--filter <substring>] [--out <dir>] [--root <repo>]

`--out` defaults to the current directory; the script uses
`<build-dir>/similarity-local`. There it writes `results.csv` and, per file,
`<rel>.psdview.png`, `<rel>.imagedata.png` and `<rel>.diff.png` (Photoshop vs
QPsdView; red = only in the reference, blue = only in the render, yellow =
colour differs). Nothing is ever written to `docs/`. Stdout is the table, worst
first (crashes first, then ascending by PS_vs_QPsdView, or by
ImageData_vs_QPsdView when there is no reference), followed by six summary
lines. Progress goes to stderr. A full ag-psd run takes about 3.5 minutes in a
Debug build; use `--filter` for a subset.

### Invalid Image Data references

Files whose merged Image Data cannot serve as a reference are tagged
`[blank-placeholder]` and left out of the `(non-blank)` Image Data summary
(`Blank-placeholder composites:` counts them all). Variants:

- `[blank-placeholder]`: composite is one exact colour;
- `[blank-placeholder:no-composite]`: image resource 1057 (version info) has
  `hasRealMergedData` = 0, i.e. saved without a composite, including
  Photoshop's "not saved with a composite image" text placeholder (e.g.
  psd-tools `note.psd`);
- `[blank-placeholder:near-uniform]`: every pixel is within 8 per channel of
  the first (alpha ignored for near-white colour, so an all-white composite
  with varying alpha counts; e.g. psd-tools `stroke-color-descriptors-hsb-with-rgb-mode.psd`).

`baseline_ag-psd.txt` is the reference run of the unmodified tree.

## Differences from docs/similarity_report_*.md

The committed report is produced by the owner's Docker pipeline; numbers here
will not match it exactly:

- fonts: the Docker image has the fonts the report was made with; this host
  uses its own, so text layers differ (text-heavy files move most);
- the report compares Image Data vs renderings in places where this tool
  scores the Photoshop PNG, and it is regenerated only occasionally, so it may
  predate newer renderer fixes (the baseline average is above the report's);
- here a missing Image Data/render is replaced by a transparent canvas as in
  the tests, and metrics are skipped when no reference exists.

Compare runs of this tool with each other (same host, same fonts), not with the
report.

## psd-zoo source

    scripts/measure_ag-psd.sh build/check --source psd-zoo [--filter <substring>]

Renders every `*.psd` and `*.psb` under `tests/auto/3rdparty/psd-zoo` with
`QPsdView` and scores it against Photoshop's composite
`docs/images/imagedata/psd-zoo/<rel path without extension>.png` (the mapping
used by `tst_psdexporter_similarity`). There are no psd2png references for
psd-zoo. Output is a table ranked worst first (crashes first, files without a
reference, shown as `n/a`, last and excluded from the average), followed by
only `ImageData_vs_QPsdView average:` and `ImageData_vs_QPsdView passed:`.
Per-file `.psdview.png` and `.diff.png` go under `<build-dir>/similarity-local/psd-zoo/`.
