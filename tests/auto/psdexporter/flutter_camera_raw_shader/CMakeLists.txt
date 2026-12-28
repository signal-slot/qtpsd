# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_flutter_camera_raw_shader
    SOURCES
        tst_psdexporter_flutter_camera_raw_shader.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
    # The optional Flutter capture renders all files in one batched
    # `flutter test` run (shared/fluttercapture.h)
    TIMEOUT 900
)

# The PSDs are read from the psd-zoo submodule; the shipped widget and shader
# are compared with their sources, and the optional capture uses
# scripts/flutter2png.sh.
target_compile_definitions(tst_psdexporter_flutter_camera_raw_shader PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../../../.."
)
