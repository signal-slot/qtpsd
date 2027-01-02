# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_slint_clipping
    SOURCES
        tst_psdexporter_slint_clipping.cpp
        ../../shared/figma_synthetic/figmasynthetic.h
    INCLUDE_DIRECTORIES
        ../../shared/figma_synthetic
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdWidget
        Qt::PsdExporter
        Qt::PsdImporter
        Qt::PsdWriter
        Qt::Test
    TIMEOUT 900
)

# The PSDs are read from the psd-zoo submodule; the capture uses
# scripts/slint2png.sh (slint-viewer under xvfb-run).
target_compile_definitions(tst_psdexporter_slint_clipping PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../../../.."
)
