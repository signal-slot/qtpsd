# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# QtQuick NoGPU and Qt for MCUs: a blend mode the target cannot draw keeps its
# layer, is reported and is not replaced by the merged image. The PSDs are
# written with QPsdWriter (../shared/policyfixtures.h) or read from the
# psd-zoo submodule (Photoshop-authored).
qt_internal_add_test(tst_psdexporter_qtquick_unsupported
    SOURCES
        tst_psdexporter_qtquick_unsupported.cpp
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

target_compile_definitions(tst_psdexporter_qtquick_unsupported PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
)
