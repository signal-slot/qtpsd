# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# No-rasterization policy: the merged image is exported only for a PSD
# without layers, for every target.
qt_internal_add_test(tst_psdexporter_policy_no_layers
    SOURCES
        tst_psdexporter_policy_no_layers.cpp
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
