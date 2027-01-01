# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# LVGL: what a Native Button with an image source omits of its own layer is reported.
qt_internal_add_test(tst_psdexporter_policy_silent_lvgl
    SOURCES
        tst_psdexporter_policy_silent_lvgl.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdWriter
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)
