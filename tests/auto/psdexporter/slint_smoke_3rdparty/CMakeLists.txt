# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_slint_smoke_3rdparty
    SOURCES
        tst_psdexporter_slint_smoke_3rdparty.cpp
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
    # export and compile check only, no rendering, no scoring
    TIMEOUT 1800
)

# The ag-psd and psd-tools PSDs are crash-only smoke inputs.
target_compile_definitions(tst_psdexporter_slint_smoke_3rdparty PRIVATE
    AG_PSD_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/ag-psd"
    PSD_TOOLS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-tools"
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
)
