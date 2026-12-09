# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: BSD-3-Clause

qt_internal_add_test(tst_vectormaskfeather
    SOURCES
        tst_vectormaskfeather.cpp
    LIBRARIES
        Qt::Test
        Qt::Gui
        Qt::Widgets
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdWidget
)
