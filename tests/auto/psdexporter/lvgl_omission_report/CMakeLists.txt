# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_lvgl_omission_report
    SOURCES
        tst_psdexporter_lvgl_omission_report.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)

# The PSDs are read from the psd-zoo submodule. Nothing is rendered.
target_compile_definitions(tst_psdexporter_lvgl_omission_report PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
)

# The test loads the LVGL exporter plugin through QPsdExporterPlugin::plugin()
add_dependencies(tst_psdexporter_lvgl_omission_report QPsdExporterLvglPlugin)
