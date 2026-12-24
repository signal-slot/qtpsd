# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# No-rasterization policy test for the Slint exporter, using
# the shared policy helpers.
qt_internal_add_test(tst_psdexporter_policy_slint
    SOURCES
        tst_psdexporter_policy_slint.cpp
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
