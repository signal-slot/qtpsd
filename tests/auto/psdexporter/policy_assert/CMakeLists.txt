# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Self-test of the shared no-rasterization assertion helper
# (../shared/policyassert.h) on a PolicyFixtures file.
qt_internal_add_test(tst_psdexporter_policy_assert
    SOURCES
        tst_psdexporter_policy_assert.cpp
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
