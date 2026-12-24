# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Headless test of the lines the psdexporter GUI lists after an export
# (src/apps/psdexporter/unsupportedlines.h). No dialog is created.
qt_internal_add_test(tst_psdexporter_gui_report
    SOURCES
        tst_psdexporter_gui_report.cpp
    INCLUDE_DIRECTORIES
        ../shared
        ../../../../src/apps/psdexporter
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::PsdWriter
        Qt::Test
)
