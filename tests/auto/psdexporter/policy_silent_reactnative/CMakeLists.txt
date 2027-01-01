# Copyright (C) 2027 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Omissions the React Native exporter reports for layers it emits no element for.
qt_internal_add_test(tst_psdexporter_policy_silent_reactnative
    SOURCES
        tst_psdexporter_policy_silent_reactnative.cpp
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
