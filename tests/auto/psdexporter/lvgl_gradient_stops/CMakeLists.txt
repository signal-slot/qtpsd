# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_lvgl_gradient_stops
    SOURCES
        tst_psdexporter_lvgl_gradient_stops.cpp
    INCLUDE_DIRECTORIES
        ../../../../src/plugins/psdexporter/lvgl
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)
