# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_globallight
    SOURCES
        tst_globallight.cpp
    LIBRARIES
        Qt::Gui
        Qt::Widgets
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdGuiPrivate
        Qt::PsdWidget
        Qt::Test
)
