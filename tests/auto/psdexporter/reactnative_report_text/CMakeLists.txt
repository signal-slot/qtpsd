# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_reactnative_report_text
    SOURCES
        tst_psdexporter_reactnative_report_text.cpp
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)

# The PSDs are read from the psd-zoo submodule
target_compile_definitions(tst_psdexporter_reactnative_report_text PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
)
target_include_directories(tst_psdexporter_reactnative_report_text PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../reactnative_common)
