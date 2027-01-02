# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Flutter reports what the layers with a Component export hint omit.
qt_internal_add_test(tst_psdexporter_policy_silent_flutter
    SOURCES
        tst_psdexporter_policy_silent_flutter.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdWriter
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)
