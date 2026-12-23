# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# QPsdExporterPlugin::saveLayerImage() under the no-rasterization policy:
# effects no target can express are left out and reported, except for an
# image a person marked by export hint.
qt_internal_add_test(tst_psdexporter_shared_layerimage
    SOURCES
        tst_psdexporter_shared_layerimage.cpp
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
