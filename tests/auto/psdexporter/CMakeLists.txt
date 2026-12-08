# Copyright (C) 2024 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

add_subdirectory(image_file_name)
add_subdirectory(regression)
add_subdirectory(similarity)

foreach(dir IN ITEMS bake slint_bake lvgl_bake lvgl_native render)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${dir}/CMakeLists.txt)
        add_subdirectory(${dir})
    endif()
endforeach()
