# Copyright (C) 2025 Signal Slot Inc.
# SPDX-License-Identifier: BSD-3-Clause

qt_internal_add_test(tst_blur
    SOURCES
        tst_blur.cpp
    INCLUDE_DIRECTORIES
        ../../../../src/psdwidget
    LIBRARIES
        Qt::Test
        Qt::Gui
        Qt::PsdWidget
)
