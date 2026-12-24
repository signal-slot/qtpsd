# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Every attribute the Slint exporter leaves out is reported with the layer
# name; the element stays and no image stands in for it
# (../shared/policyfixtures.h and psd-zoo files).
qt_internal_add_test(tst_psdexporter_slint_silent
    SOURCES
        tst_psdexporter_slint_silent.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::PsdWriter
        Qt::Test
)
