# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_flutter_artboards
    SOURCES
        tst_psdexporter_flutter_artboards.cpp
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
    # The optional Flutter capture compiles one temporary project per file
    TIMEOUT 3600
)

# The PSDs are read from the psd-zoo submodule; the optional capture uses
# scripts/flutter2png.sh.
target_compile_definitions(tst_psdexporter_flutter_artboards PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../../../.."
)
