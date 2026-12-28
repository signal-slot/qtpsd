# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# What the React Native exporter used to drop silently: now reported with
# layer name + attribute (unsupported_attributes.txt). Inputs are written in
# memory with the shared policy fixtures; no toolchain is needed.
qt_internal_add_test(tst_psdexporter_reactnative_report_fallbacks
    SOURCES
        tst_psdexporter_reactnative_report_fallbacks.cpp
    INCLUDE_DIRECTORIES
        ../shared
        ../reactnative_common
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::PsdWriter
        Qt::Test
)
