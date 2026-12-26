# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_figma_slint
    SOURCES
        tst_psdexporter_figma_slint.cpp
        ../../shared/figma_synthetic/figmasynthetic.h
    INCLUDE_DIRECTORIES
        ../../shared/figma_synthetic
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdWidget
        Qt::PsdExporter
        Qt::PsdImporter
        Qt::Test
)

set_tests_properties(tst_psdexporter_figma_slint PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The rendered probes (rotationArcsPixels, maskClipsPixels) need a display at
# least as large as the 800 px window (about 2400x2700). Where Xvfb and
# slint-viewer are available, run the same binary once more under xvfb-run so
# that they run instead of skipping.
find_program(XVFB_RUN_EXECUTABLE xvfb-run)
find_program(SLINT_VIEWER_EXECUTABLE slint-viewer)
if(XVFB_RUN_EXECUTABLE AND SLINT_VIEWER_EXECUTABLE AND UNIX AND NOT APPLE)
    add_test(NAME tst_psdexporter_figma_slint_xvfb
        COMMAND ${XVFB_RUN_EXECUTABLE} -a -s "-screen 0 2400x2700x24"
                $<TARGET_FILE:tst_psdexporter_figma_slint>
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(tst_psdexporter_figma_slint_xvfb PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 600)
endif()
