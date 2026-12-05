# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_descriptorcolor
    SOURCES
        tst_descriptorcolor.cpp
    LIBRARIES
        Qt::PsdCore
        Qt::PsdGui
        Qt::Test
        Qt::PsdGuiPrivate
)
