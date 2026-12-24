# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# No-rasterization policy for the QML exporters (QtQuick, QtQuick NoGPU and
# Qt for MCUs): warped text, color emoji text and clipped layers keep their
# native element, are reported and write no image of the layer.
qt_internal_add_test(tst_psdexporter_policy_qtquick_orphans
    SOURCES
        tst_psdexporter_policy_qtquick_orphans.cpp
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
