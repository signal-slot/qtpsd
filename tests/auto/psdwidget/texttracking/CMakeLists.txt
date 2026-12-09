# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-3.0-only

# The target name differs from the PsdGui suite tst_texttracking
# (tests/auto/psdgui/texttracking), which checks the decoded letter spacing.
qt_internal_add_test(tst_psdwidget_texttracking
    SOURCES
        tst_texttracking.cpp
    LIBRARIES
        Qt::Test
        Qt::Gui
        Qt::Widgets
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdWidget
)
