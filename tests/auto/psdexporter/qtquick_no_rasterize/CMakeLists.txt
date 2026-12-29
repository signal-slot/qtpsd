# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# No-rasterization policy for the QtQuick exporter on Photoshop-authored
# psd-zoo files: every image written maps to an allowed kind, text stays Text,
# shapes stay native, and every omission is reported.
qt_internal_add_test(tst_psdexporter_qtquick_no_rasterize
    SOURCES
        tst_psdexporter_qtquick_no_rasterize.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)

# The PSDs are read from the psd-zoo submodule.
target_compile_definitions(tst_psdexporter_qtquick_no_rasterize PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
)
