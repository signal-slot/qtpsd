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
