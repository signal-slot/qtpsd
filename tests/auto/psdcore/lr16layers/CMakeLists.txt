# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_lr16layers
    SOURCES
        tst_lr16layers.cpp
    DEFINES
        PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    LIBRARIES
        Qt::PsdCore
        Qt::PsdGui
        Qt::Gui
        Qt::Test
)
