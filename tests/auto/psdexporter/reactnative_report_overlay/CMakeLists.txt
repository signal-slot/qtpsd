# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Omission reports of the gradient overlay, satin and inner glow of an image
# layer: none for a drawn one, exactly one for one that is not drawn. Inputs
# are written in memory with the shared policy fixtures; no toolchain is needed.
qt_internal_add_test(tst_psdexporter_reactnative_report_overlay
    SOURCES
        tst_psdexporter_reactnative_report_overlay.cpp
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
