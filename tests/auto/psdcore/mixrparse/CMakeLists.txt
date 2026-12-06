# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-3.0-only

qt_internal_add_test(tst_mixrparse
    SOURCES
        tst_mixrparse.cpp
    DEFINES
        PSD_TOOLS_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-tools/tests/psd_files"
    LIBRARIES
        Qt::PsdCore
        Qt::Test
)