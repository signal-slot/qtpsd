# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Export-hint exception of the no-rasterization policy for Slint and React Native (QML and Flutter: policy_hint_others).
qt_internal_add_test(tst_psdexporter_policy_hint_slint_rn
    SOURCES
        tst_psdexporter_policy_hint_slint_rn.cpp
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
