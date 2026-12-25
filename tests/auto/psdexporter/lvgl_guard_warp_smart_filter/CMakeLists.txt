# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_lvgl_guard_warp_smart_filter
    SOURCES
        tst_psdexporter_lvgl_guard_warp_smart_filter.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
    TIMEOUT 1800
)

# The PSDs are read from the psd-zoo submodule; the capture uses
# scripts/lvgl2png.sh (tools/lvgl_capture).
target_compile_definitions(tst_psdexporter_lvgl_guard_warp_smart_filter PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../../../.."
)
