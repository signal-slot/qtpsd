# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_reactnative_text_spacing
    SOURCES
        tst_psdexporter_reactnative_text_spacing.cpp
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::PsdWriter
        Qt::Test
)

# The PSDs are read from the psd-zoo submodule (and written with QPsdWriter
# for what psd-zoo has no sample of); captures use scripts/reactnative2png.sh
# and the toolchain of tools/reactnative_capture.
target_compile_definitions(tst_psdexporter_reactnative_text_spacing PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    REACTNATIVE_CAPTURE_SCRIPT="${PROJECT_SOURCE_DIR}/scripts/reactnative2png.sh"
    REACTNATIVE_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)
target_include_directories(tst_psdexporter_reactnative_text_spacing PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../reactnative_common
    ${CMAKE_CURRENT_SOURCE_DIR}/../shared)

set_tests_properties(tst_psdexporter_reactnative_text_spacing PROPERTIES TIMEOUT 1800)
