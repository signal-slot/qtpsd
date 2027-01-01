# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_slint_image_stroke_opacity
    SOURCES
        tst_psdexporter_slint_image_stroke_opacity.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::PsdWriter
        Qt::Test
    TIMEOUT 900
)

# The capture uses scripts/slint2png.sh (slint-viewer under xvfb-run).
target_compile_definitions(tst_psdexporter_slint_image_stroke_opacity PRIVATE
    PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../../../.."
)
