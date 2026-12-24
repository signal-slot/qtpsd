# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Attributes the React Native exporter used to drop silently: the element is
# kept, the omission is reported and no generated image stands in for it.
qt_internal_add_test(tst_psdexporter_reactnative_silent
    SOURCES
        tst_psdexporter_reactnative_silent.cpp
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
