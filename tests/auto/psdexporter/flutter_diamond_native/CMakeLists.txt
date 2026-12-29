# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Diamond gradient fills drawn natively by the Flutter exporter
# (psd_diamond.frag). Checked against the Photoshop composite of the psd-zoo
# files; the shape-outline cases use PsdWriter fixtures
# (../shared/policyfixtures.h) for structure only.
qt_internal_add_test(tst_psdexporter_flutter_diamond_native
    SOURCES
        tst_psdexporter_flutter_diamond_native.cpp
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

# The PSDs are read from the psd-zoo submodule.
target_compile_definitions(tst_psdexporter_flutter_diamond_native PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../../../.."
)
