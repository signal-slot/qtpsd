# reactnative_capture

Headless renderer for QtPsd React Native exports:

    scripts/reactnative2png.sh <export dir | <export dir>/components/MainScreen.tsx> <output.png> [width height]

The React Native exporter writes `components/MainScreen.tsx` (plus one file
per component), which imports `react-native` and `react-native-svg`, and its
images under `assets/images/`. The capture:

1. copies the export to a work directory under `$TMPDIR` (kept and named on
   failure);
2. bundles `entry.jsx` + the export with esbuild (`capture.mjs`):
   `react-native` is aliased to `react-native-web`, `react-native-svg`
   resolves to its web build (`*.web.js`), `require('../assets/images/x.png')`
   becomes a file URL next to the bundle;
3. loads `index.html` from a file URL in chrome-headless-shell (puppeteer-core),
   with the viewport at the document size;
4. waits until the fonts are ready, every `<img>` is complete and the page has
   stopped changing (no new resource and no DOM mutation for a few frames);
5. writes the document-size area at the top-left corner, where the root View
   sits, as a PNG with a transparent background (`omitBackground`).

The document size is the `width`/`height` of the exporter's `root` style, or
the `[width height]` arguments; without either, the root View's laid-out size.
The exported root View is opaque white, so a transparent and a white page give
the same pixels; the similarity metric composites both images over white
anyway (`compareImages` in tests/auto/psdexporter/similarity).

Text uses Chromium's font stack through fontconfig: the host's
`/etc/fonts/fonts.conf` plus `tests/auto/psdexporter/regression/fonts`, with a
cache of its own under the toolchain home. Rendering flags (`--font-render-hinting=none`,
`--disable-lcd-text`, `--force-color-profile=srgb`, device scale 1) keep the output
deterministic; two runs of the same export give identical PNGs.

## Toolchain

`prepare.sh` installs everything outside the source tree, in

- `$REACTNATIVE_CAPTURE_HOME` when set, else
- `$CONNECTED_DEPS_DIR/reactnative_capture` when set, else
- `<repo>/build/reactnative_capture`

and writes `<home>/env.sh` (`RN_CAPTURE_HOME`, `RN_CAPTURE_NODE`,
`RN_CAPTURE_CHROME`, `RN_CAPTURE_LD_LIBRARY_PATH`). Every step is skipped when
its result is already there, so it can run any time:

| Piece | Where | Pinned by |
|---|---|---|
| Node.js (only when the host has no node >= 22.12) | `<home>/node-v24.24.0-linux-<arch>/` | `node_version` in prepare.sh, SHA-256 from nodejs.org |
| esbuild, react, react-dom, react-native-web, react-native-svg, puppeteer-core, @puppeteer/browsers, yauzl | `<home>/app/node_modules/` | `package.json` + `package-lock.json` (`npm ci --ignore-scripts`; redone when either changes) |
| chrome-headless-shell | `<home>/browsers/` | the build puppeteer-core 26.3.0 expects (160.0.8195.19) |
| shared libraries chrome needs and the host lacks | `<home>/syslibs/` | the distribution's packages (`apt-get download`, unpacked with `dpkg-deb -x`; no root needed) |

`.npmrc` sets `legacy-peer-deps`, so react-native-svg's peer dependency on the
native `react-native` package is not installed: it is aliased to
react-native-web instead. `yauzl` lets @puppeteer/browsers unpack the browser
zip on hosts without `unzip`.

`scripts/reactnative2png.sh` runs `prepare.sh` by itself when `env.sh` is
missing; `scripts/measure_exporter_similarity.sh --exporters reactnative` runs
it once before the parallel captures.

To update a package: change `package.json`, regenerate the lockfile with the
toolchain's npm (`cd <scratch dir> && cp .../package.json .../.npmrc . && npm install --ignore-scripts`),
copy `package-lock.json` back, and run `prepare.sh`.

## Scores

    scripts/measure_exporter_similarity.sh --exporters reactnative [--filter 'fill/*']

exports each psd-zoo file with `--type ReactNative`, captures it with
`scripts/reactnative2png.sh` and scores it against the file's Image Data (the
Photoshop-merged composite) with tst_psdexporter_similarity in report-only
mode; the per-file scores go to `<out>/reactnative_scores.tsv`. The test adds
its React Native column only when `QTPSD_SIMILARITY_EXPORTERS` names
`reactnative`, so the default report layout does not change.

Ground truth is only Photoshop (psd-zoo Image Data, docs/images/psd2png).

## Files

- `package.json`, `package-lock.json`, `.npmrc`: the pinned npm packages
- `prepare.sh`: installs the toolchain (above)
- `capture.mjs`: bundles the export and takes the screenshot
- `entry.jsx`: bundle entry; mounts `MainScreen` with react-dom into `#root`
- `index.html`: page template; `#root` is a plain block box, so the root
  View's `flex: 1` does not stretch it beyond the document size
