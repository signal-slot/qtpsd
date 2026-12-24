# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# The SwiftUI exporter emits a Native Button's textSource as Text and its
# imageSource as an Image asset (or a native shape) inside the Button. The PSD
# is written with QPsdWriter (../shared/policyfixtures.h).
qt_internal_add_test(tst_psdexporter_swiftui_export_hint
    SOURCES
        tst_psdexporter_swiftui_export_hint.cpp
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
