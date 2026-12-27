# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Photoshop's advanced blending options (knockout, blend-if, blend clipped /
# interior effects as group, transparency shapes layer, mask hides effects)
# are reported by the React Native exporter as layer name + attribute.
qt_internal_add_test(tst_psdexporter_reactnative_report_blending
    SOURCES
        tst_psdexporter_reactnative_report_blending.cpp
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

target_compile_definitions(tst_psdexporter_reactnative_report_blending PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
)
