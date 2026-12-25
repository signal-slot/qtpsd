# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_lvgl_text_spans
    SOURCES
        tst_psdexporter_lvgl_text_spans.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)

target_compile_definitions(tst_psdexporter_lvgl_text_spans PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    REGRESSION_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../regression/data"
)
