# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# The Figma and JSON exporters under the no-rasterization policy: what they
# leave out is reported with the layer name, never baked into an image.
# The PSDs come from the shared policy fixtures (../shared/policyfixtures.h).
qt_internal_add_test(tst_psdexporter_figma_json_report
    SOURCES
        tst_psdexporter_figma_json_report.cpp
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
