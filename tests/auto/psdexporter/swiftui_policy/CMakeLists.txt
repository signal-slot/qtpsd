# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# No-rasterization policy for the SwiftUI exporter: a gradient overlay is
# not painted into the image asset; it is reported. Fixtures are written
# with PsdWriter (../shared/policyfixtures.h).
qt_internal_add_test(tst_psdexporter_swiftui_policy
    SOURCES
        tst_psdexporter_swiftui_policy.cpp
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
