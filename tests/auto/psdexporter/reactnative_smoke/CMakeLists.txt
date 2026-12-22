# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_reactnative_smoke
    SOURCES
        tst_psdexporter_reactnative_smoke.cpp
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)

set_tests_properties(tst_psdexporter_reactnative_smoke PROPERTIES TIMEOUT 1800)
