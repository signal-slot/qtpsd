# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

find_package(Qt6 OPTIONAL_COMPONENTS Quick)

if(NOT TARGET Qt6::Quick)
    return()
endif()

qt_internal_add_test(tst_psdexporter_figma_qtquick
    SOURCES
        tst_psdexporter_figma_qtquick.cpp
        ../../shared/figma_synthetic/figmasynthetic.h
    INCLUDE_DIRECTORIES
        ../../shared/figma_synthetic
    LIBRARIES
        Qt::Gui
        Qt::Quick
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdWidget
        Qt::PsdExporter
        Qt::PsdImporter
        Qt::Test
)

set_tests_properties(tst_psdexporter_figma_qtquick PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The rounded clips are MultiEffect masks, which the software scene graph of
# the offscreen platform cannot run. Where Xvfb is available, run the same
# binary once more on xcb with RHI/OpenGL (Mesa's software rasteriser is
# enough), so that the clip probes run too.
find_program(XVFB_RUN_EXECUTABLE xvfb-run)
if(XVFB_RUN_EXECUTABLE AND UNIX AND NOT APPLE)
    add_test(NAME tst_psdexporter_figma_qtquick_rhi
        COMMAND ${XVFB_RUN_EXECUTABLE} -a -s "-screen 0 1920x1600x24"
                $<TARGET_FILE:tst_psdexporter_figma_qtquick>
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(tst_psdexporter_figma_qtquick_rhi PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=xcb;QT_QUICK_BACKEND=rhi;QSG_RHI_BACKEND=opengl;LIBGL_ALWAYS_SOFTWARE=1")
endif()
