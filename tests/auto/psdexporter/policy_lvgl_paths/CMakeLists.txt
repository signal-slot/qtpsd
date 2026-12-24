# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# No-rasterization policy for the LVGL exporter's paths, gradient strokes and
# soft (feathered) vector masks: the element is kept, the attribute is
# reported and no image stands in for it.
qt_internal_add_test(tst_psdexporter_policy_lvgl_paths
    SOURCES
        tst_psdexporter_policy_lvgl_paths.cpp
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
