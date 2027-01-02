# Copyright (C) 2027 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# The SwiftUI exporter reports what it leaves out of Native Button sources and
# of Native and Component hint layers.
qt_internal_add_test(tst_psdexporter_policy_silent_swiftui
    SOURCES
        tst_psdexporter_policy_silent_swiftui.cpp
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
