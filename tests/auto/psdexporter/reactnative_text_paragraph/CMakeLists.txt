# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Paragraph settings of React Native box text: justification, indents,
# paragraph spacing and alignment per paragraph (outputParagraphs()).
qt_internal_add_test(tst_psdexporter_reactnative_text_paragraph
    SOURCES
        tst_psdexporter_reactnative_text_paragraph.cpp
    INCLUDE_DIRECTORIES
        ../shared
        ../reactnative_common
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::PsdWriter
        Qt::Test
)

# The PSDs are read from the psd-zoo submodule; captures use
# scripts/reactnative2png.sh and the toolchain of tools/reactnative_capture.
target_compile_definitions(tst_psdexporter_reactnative_text_paragraph PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    REACTNATIVE_CAPTURE_SCRIPT="${PROJECT_SOURCE_DIR}/scripts/reactnative2png.sh"
    REACTNATIVE_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)

set_tests_properties(tst_psdexporter_reactnative_text_paragraph PROPERTIES TIMEOUT 1800)
