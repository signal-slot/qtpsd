# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

find_package(Qt6 OPTIONAL_COMPONENTS Quick)

if(NOT TARGET Qt6::Quick)
    return()
endif()

# Diamond gradient fills drawn natively by the QtQuick exporter
# (diamond.frag.qsb). Scored against the Photoshop composite of the psd-zoo
# files; the vector-shape case uses the PsdWriter fixture of
# ../shared/policyfixtures.h for structure only.
qt_internal_add_test(tst_psdexporter_qtquick_gradient_diamond
    SOURCES
        tst_psdexporter_qtquick_gradient_diamond.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::Quick
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::PsdWriter
        Qt::Test
)

# The PSDs are read from the psd-zoo submodule.
target_compile_definitions(tst_psdexporter_qtquick_gradient_diamond PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
)
