# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# What the Figma exporter keeps under the no-rasterization policy (G1 of
# docs/export_unsupported_inventory.md section 7): image layers as base64 PNG
# images, text and shapes as native nodes, groups as FRAME/GROUP, and the Skip
# export hint producing no node.
qt_internal_add_test(tst_psdexporter_figma_export_kept
    SOURCES
        tst_psdexporter_figma_export_kept.cpp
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

# The Figma exporter plugin is loaded at run time
add_dependencies(tst_psdexporter_figma_export_kept QPsdExporterFigmaPlugin)
