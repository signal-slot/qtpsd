# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

find_package(Qt6 OPTIONAL_COMPONENTS Quick)

if(NOT TARGET Qt6::Quick)
    return()
endif()

# The QtQuick export of the Bevel and Emboss layer effect: drawn by
# bevel.frag.qsb, checked against Photoshop's composites of psd-zoo bevel/.
qt_internal_add_test(tst_psdexporter_qtquick_bevel
    SOURCES
        tst_psdexporter_qtquick_bevel.cpp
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
target_compile_definitions(tst_psdexporter_qtquick_bevel PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
)
