# Copyright (C) 2025 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_pluginrobustness
    SOURCES
        tst_pluginrobustness.cpp
    LIBRARIES
        Qt::PsdCore
        Qt::Test
)
