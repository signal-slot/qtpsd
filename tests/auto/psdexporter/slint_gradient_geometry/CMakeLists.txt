# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_slint_gradient_geometry
    SOURCES
        tst_psdexporter_slint_gradient_geometry.cpp
    INCLUDE_DIRECTORIES
        ../shared
        ../../shared/figma_synthetic
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::PsdImporter
        Qt::Test
    TIMEOUT 600
)

set_tests_properties(tst_psdexporter_slint_gradient_geometry PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The PSDs are read from the psd-zoo submodule; the capture uses
# scripts/slint2png.sh (slint-viewer under xvfb-run).
target_compile_definitions(tst_psdexporter_slint_gradient_geometry PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../../../.."
)
