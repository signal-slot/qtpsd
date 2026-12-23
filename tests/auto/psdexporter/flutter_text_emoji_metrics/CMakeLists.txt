# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_flutter_text_emoji_metrics
    SOURCES
        tst_psdexporter_flutter_text_emoji_metrics.cpp
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)
