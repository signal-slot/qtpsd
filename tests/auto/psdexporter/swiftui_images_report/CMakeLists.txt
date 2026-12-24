# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# The SwiftUI and Images exporters under the no-rasterization policy: what they
# cannot express is left out of the native view and reported. Uses the
# shared policy fixtures (../shared/policyfixtures.h) and checks the
# generated Swift source text only (no macOS / Xcode here).
qt_internal_add_test(tst_psdexporter_swiftui_images_report
    SOURCES
        tst_psdexporter_swiftui_images_report.cpp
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
