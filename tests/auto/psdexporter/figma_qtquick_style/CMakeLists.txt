# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_figma_qtquick_style
    SOURCES
        tst_psdexporter_figma_qtquick_style.cpp
        ../../shared/figma_synthetic/figmasynthetic.h
    INCLUDE_DIRECTORIES
        ../../shared/figma_synthetic
    LIBRARIES
        Qt::Gui
        Qt::Test
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdWidget
        Qt::PsdExporter
        Qt::PsdImporter
)

set_tests_properties(tst_psdexporter_figma_qtquick_style PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
