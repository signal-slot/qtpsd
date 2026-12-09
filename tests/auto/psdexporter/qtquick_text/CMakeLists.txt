# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

find_package(Qt6 OPTIONAL_COMPONENTS Quick)

if(NOT TARGET Qt6::Quick)
    return()
endif()

qt_internal_add_test(tst_psdexporter_qtquick_text
    SOURCES
        tst_psdexporter_qtquick_text.cpp
    LIBRARIES
        Qt::Gui
        Qt::Quick
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)

# The PSDs are read from the psd-zoo submodule; the capture uses the same
# script as scripts/measure_exporter_similarity.sh.
target_compile_definitions(tst_psdexporter_qtquick_text PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    QML_CAPTURE_SCRIPT="${CMAKE_CURRENT_SOURCE_DIR}/../../../../scripts/qml2png.sh"
)
