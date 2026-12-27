# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Native export hints of the React Native exporter: what the hint does not
# consume is reported, a folder Native Container holds its children.
qt_internal_add_test(tst_psdexporter_reactnative_native_hint
    SOURCES
        tst_psdexporter_reactnative_native_hint.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)

target_compile_definitions(tst_psdexporter_reactnative_native_hint PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
)
