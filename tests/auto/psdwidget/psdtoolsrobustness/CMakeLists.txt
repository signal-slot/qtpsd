# Copyright (C) 2025 Signal Slot Inc.
# SPDX-License-Identifier: BSD-3-Clause

qt_internal_add_test(tst_psdtools_robustness
    SOURCES
        tst_psdtoolsrobustness.cpp
    LIBRARIES
        Qt::Test
        Qt::Gui
        Qt::Widgets
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdWidget
    TIMEOUT 900
)
