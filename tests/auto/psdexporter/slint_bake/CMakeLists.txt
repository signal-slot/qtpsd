# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# The Slint exporter keeps every layer native and reports what Slint cannot
# express; nothing is baked (psd-zoo files and ../shared/policyfixtures.h).
qt_internal_add_test(tst_psdexporter_slint_bake
    SOURCES
        tst_psdexporter_slint_bake.cpp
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
