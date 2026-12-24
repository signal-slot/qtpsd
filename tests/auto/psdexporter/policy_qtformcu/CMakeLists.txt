# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# No-rasterization policy for layer effects, Dissolve and text effects in the
# Qt for MCUs exporter: the element is kept, what MCUs cannot draw is
# reported, no image (and no merged.png) is written for it. Fixtures are
# PsdWriter-made (../shared/policyfixtures.h).
qt_internal_add_test(tst_psdexporter_policy_qtformcu
    SOURCES
        tst_psdexporter_policy_qtformcu.cpp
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
