# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Cross-exporter test of the no-rasterization export policy (owner,
# 2026-12-23): an attribute a target cannot express keeps its element, is
# reported and is not baked to an image. The PSDs are written with QPsdWriter
# (../shared/policyfixtures.h); they are no ground truth.
qt_internal_add_test(tst_psdexporter_policy
    SOURCES
        tst_psdexporter_policy.cpp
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
