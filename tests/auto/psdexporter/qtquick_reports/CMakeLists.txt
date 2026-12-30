# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# What the QtQuick export reports as unsupported: nothing for a drawn gradient
# overlay or an identity adjustment, the attribute when it is left out.
qt_internal_add_test(tst_psdexporter_qtquick_reports
    SOURCES
        tst_psdexporter_qtquick_reports.cpp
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
target_compile_definitions(tst_psdexporter_qtquick_reports PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
)
