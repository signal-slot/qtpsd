# Copyright (C) 2024 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_enginedataemoji
    SOURCES
        tst_enginedataemoji.cpp
    LIBRARIES
        Qt::PsdCore
        Qt::Test
)

target_compile_definitions(tst_enginedataemoji PRIVATE
    PSD_ZOO_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
)
