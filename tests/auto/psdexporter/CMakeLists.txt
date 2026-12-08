# Copyright (C) 2024 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# Every immediate subdirectory with a CMakeLists.txt is added exactly once, in sorted order.
file(GLOB _psdexporter_test_entries LIST_DIRECTORIES true
    RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
    CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*)
list(REMOVE_DUPLICATES _psdexporter_test_entries)
list(SORT _psdexporter_test_entries)
foreach(_dir IN LISTS _psdexporter_test_entries)
    if(IS_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/${_dir}
       AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${_dir}/CMakeLists.txt)
        add_subdirectory(${_dir})
    endif()
endforeach()
