# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_lvgl_guard_text
    SOURCES
        tst_psdexporter_lvgl_guard_text.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
    # One export + lvgl2png.sh render per file (shared/lvglcapture.h), about 0.5 s each
    TIMEOUT 900
)

# The PSDs are read from the psd-zoo submodule; the capture uses
# scripts/lvgl2png.sh (tools/lvgl_capture).
target_compile_definitions(tst_psdexporter_lvgl_guard_text PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../../../.."
)
