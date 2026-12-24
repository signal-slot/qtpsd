# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Flutter exporter: an attribute it cannot express keeps its element, is
# reported and produces no image.
qt_internal_add_test(tst_psdexporter_flutter_silent
    SOURCES
        tst_psdexporter_flutter_silent.cpp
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
