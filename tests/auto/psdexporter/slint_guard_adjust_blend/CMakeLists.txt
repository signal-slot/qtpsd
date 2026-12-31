# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_slint_guard_adjust_blend
    SOURCES
        tst_psdexporter_slint_guard_adjust_blend.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
    # one export, render and score per file (a few seconds each)
    TIMEOUT 1800
)

# The PSDs are read from the psd-zoo submodule; the capture uses
# scripts/slint2png.sh (slint-viewer under xvfb-run).
target_compile_definitions(tst_psdexporter_slint_guard_adjust_blend PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../../../.."
)
