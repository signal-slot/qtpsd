# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

find_package(Qt6 OPTIONAL_COMPONENTS Quick Qml)

if(NOT TARGET Qt6::Quick OR NOT TARGET Qt6::Qml)
    return()
endif()

qt_internal_add_test(tst_psdexporter_figma_qtquick_instance
    SOURCES
        tst_psdexporter_figma_qtquick_instance.cpp
        ../../shared/figma_synthetic/figmasynthetic.h
    INCLUDE_DIRECTORIES
        ../../shared/figma_synthetic
    LIBRARIES
        Qt::Gui
        Qt::Qml
        Qt::Quick
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdWidget
        Qt::PsdExporter
        Qt::PsdImporter
        Qt::Test
)

set_tests_properties(tst_psdexporter_figma_qtquick_instance PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The rounded clip of the Badge instance is a MultiEffect mask, which the
# software scene graph of the offscreen platform cannot run (the test strips
# it there before rendering). Where Xvfb is available, run the same binary
# once more on xcb with RHI/OpenGL so that the pixels are probed with the
# mask in place.
find_program(XVFB_RUN_EXECUTABLE xvfb-run)
if(XVFB_RUN_EXECUTABLE AND UNIX AND NOT APPLE)
    add_test(NAME tst_psdexporter_figma_qtquick_instance_rhi
        COMMAND ${XVFB_RUN_EXECUTABLE} -a -s "-screen 0 1920x1600x24"
                $<TARGET_FILE:tst_psdexporter_figma_qtquick_instance>
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(tst_psdexporter_figma_qtquick_instance_rhi PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=xcb;QT_QUICK_BACKEND=rhi;QSG_RHI_BACKEND=opengl;LIBGL_ALWAYS_SOFTWARE=1")
endif()
