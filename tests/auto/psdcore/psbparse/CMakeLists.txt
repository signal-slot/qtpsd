# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psbparse
    SOURCES
        tst_psbparse.cpp
    DEFINES
        PSD_ZOO_PSB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo/psb"
    LIBRARIES
        Qt::PsdCore
        Qt::Test
        Qt::TestPrivate
)
