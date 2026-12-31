# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_slint_pattern_fill
    SOURCES
        tst_psdexporter_slint_pattern_fill.cpp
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

# The PSDs are read from the psd-zoo submodule; the capture uses
# scripts/slint2png.sh (slint-viewer under xvfb-run).
target_compile_definitions(tst_psdexporter_slint_pattern_fill PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../../../.."
)

# The fixtures use designated initializers, which MSVC only accepts as C++20.
target_compile_features(tst_psdexporter_slint_pattern_fill PRIVATE cxx_std_20)
