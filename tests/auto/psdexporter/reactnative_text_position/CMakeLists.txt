# Copyright (C) 2027 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Horizontal position of centred React Native point text against Photoshop:
# the box outputText() centres on the text origin.
qt_internal_add_test(tst_psdexporter_reactnative_text_position
    SOURCES
        tst_psdexporter_reactnative_text_position.cpp
    INCLUDE_DIRECTORIES
        ../shared
        ../reactnative_common
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)

# The PSDs are read from the psd-zoo submodule; captures use
# scripts/reactnative2png.sh and the toolchain of tools/reactnative_capture.
target_compile_definitions(tst_psdexporter_reactnative_text_position PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    REACTNATIVE_CAPTURE_SCRIPT="${PROJECT_SOURCE_DIR}/scripts/reactnative2png.sh"
    REACTNATIVE_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)

set_tests_properties(tst_psdexporter_reactnative_text_position PROPERTIES TIMEOUT 1800)
