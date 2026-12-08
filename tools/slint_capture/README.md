# slint_capture

Headless Slint renderer: `slint_capture <input.slint> <output.png>`.

It loads the `.slint` file with `slint-interpreter` and renders it with the
software renderer at the root component's `width`/`height`, so no display
server, `slint-viewer`, `xdotool` or ImageMagick is needed. It is used by
`scripts/measure_exporter_similarity.sh` when `slint-viewer` capture
(`scripts/slint2png.sh` under Xvfb) is not possible.

Build (keep the target directory out of the source tree):

    CARGO_TARGET_DIR="$CONNECTED_DEPS_DIR/slint_capture_target" \
        cargo build --release --manifest-path tools/slint_capture/Cargo.toml

Then `SLINT_CAPTURE_BIN=$CONNECTED_DEPS_DIR/slint_capture_target/release/slint_capture`
(the measure script finds and builds it by itself).

Differences from the viewer: text uses the software renderer's font handling,
and the size is read from the root component's own `width:`/`height:` lines
(the software window does not adopt the preferred size by itself).
