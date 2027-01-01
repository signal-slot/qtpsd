# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# List markers and indents of React Native text against Photoshop:
# outputListItems() and listGeometries().
qt_internal_add_test(tst_psdexporter_reactnative_text_list
    SOURCES
        tst_psdexporter_reactnative_text_list.cpp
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
target_compile_definitions(tst_psdexporter_reactnative_text_list PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    REACTNATIVE_CAPTURE_SCRIPT="${PROJECT_SOURCE_DIR}/scripts/reactnative2png.sh"
    REACTNATIVE_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)

set_tests_properties(tst_psdexporter_reactnative_text_list PROPERTIES TIMEOUT 1800)
