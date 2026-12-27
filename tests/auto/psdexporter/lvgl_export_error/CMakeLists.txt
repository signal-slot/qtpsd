# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_lvgl_export_error
    SOURCES
        tst_psdexporter_lvgl_export_error.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
    TIMEOUT 300
)

# The test loads the LVGL exporter plugin through QPsdExporterPlugin::plugin()
add_dependencies(tst_psdexporter_lvgl_export_error QPsdExporterLvglPlugin)
