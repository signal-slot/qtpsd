# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# No-rasterization policy: no whole-screen merged image for NoGPU and Qt for MCUs
qt_internal_add_test(tst_psdexporter_policy_merged_fallback
    SOURCES
        tst_psdexporter_policy_merged_fallback.cpp
    DEFINES
        QTPSD_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::PsdWriter
        Qt::Test
)
