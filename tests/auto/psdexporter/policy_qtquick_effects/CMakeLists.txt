# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# No-rasterization policy for QtQuick and QtQuick NoGPU: layer effects and
# dissolve keep their element, are reported and write no extra image.
qt_internal_add_test(tst_psdexporter_policy_qtquick_effects
    SOURCES
        tst_psdexporter_policy_qtquick_effects.cpp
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
