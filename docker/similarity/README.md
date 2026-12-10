# Similarity Docker Environment

This image is used only for screenshot capture:
- Input: host-exported QtQuick/Slint/Flutter/LVGL files under `docs/exports/<source-id>/`
- Output: PNG captures under `docs/images/{qtquick,slint,flutter,lvgl}/<source-id>/`
- QtQuick capture uses `qml` (not `qmlscene`)

`run_similarity.sh` does not run comparison and does not run `psdexporter`.

## Build

```bash
docker build -t qtpsd-sim -f docker/similarity/Dockerfile .
```

The capture toolchain is pinned to the same versions as the farm's VM image:
- Flutter 3.50.2 (sha256-verified archive, installed in `/opt/flutter`)
- Rust 1.100.1 (`RUSTUP_HOME=/usr/local/rustup`, `CARGO_HOME=/usr/local/cargo`)
- slint-viewer 1.19.1 (`--locked`)
- `PUB_CACHE=/pub-cache`

Changing a version means updating the Dockerfile (including the Flutter sha256).

## Run capture

```bash
docker run --rm -v "$PWD":/workspace qtpsd-sim \
  /workspace/docker/similarity/run_similarity.sh psd-zoo
```

The script expects these files to exist first:
- `docs/exports/psd-zoo/**/QtQuick/MainWindow.ui.qml`
- `docs/exports/psd-zoo/**/Slint/MainWindow.slint`
- `docs/exports/psd-zoo/**/Flutter/main_window.dart`
- `docs/exports/psd-zoo/**/LVGL/main_screen.c`

## Run without Docker

On a machine that already has the Dockerfile's packages (Qt 6 `qml`, Xvfb,
xcompmgr, xdotool, ImageMagick, fonts), Flutter and `slint-viewer` on `PATH`, use
`--no-docker` to skip the image build:

```bash
./scripts/update_similarity_report.sh --no-docker
```

This runs `docker/similarity/run_similarity.sh` directly with the repository root
as the workspace root. It first checks that `xvfb-run` or `Xvfb`, `qml` or
`qmlscene` (also looked up in `/usr/lib/qt6/bin`), `flutter`, `slint-viewer`
and `cmake` exist and fails listing the missing ones; nothing is installed.
`slint-viewer` is also looked up in `${CARGO_HOME:-$HOME/.cargo}/bin`.

The Dockerfile builds the LVGL capture harness into `/opt/lvgl_capture_build`;
with `--no-docker` it is built from `tools/lvgl_capture` into
`<build-dir>/lvgl_capture_build` and `LVGL_CAPTURE_ENV` points at its
`capture_env.sh`. `PUB_CACHE` is not forced to `/pub-cache`; set it yourself if
Flutter's pub cache lives elsewhere than its default. Docker remains the default.
