# Copyright (C) 2024 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

cmake_minimum_required(VERSION 3.16)

include(.cmake.conf)
project(QtPsd
    VERSION "${QT_REPO_MODULE_VERSION}"
    DESCRIPTION "Qt Psd Libraries"
    HOMEPAGE_URL "https://signal-slot.io/"
    LANGUAGES CXX C
)

set(QT_NO_INTERNAL_COMPATIBILITY_FUNCTIONS TRUE)

option(QT_PSD_RAW_ROUND_TRIP "Preserve raw compressed bytes for binary-identical round-trip" ON)

find_package(Qt6 ${PROJECT_VERSION} CONFIG REQUIRED COMPONENTS BuildInternals Core CorePrivate Gui)
find_package(Qt6 ${PROJECT_VERSION} CONFIG OPTIONAL_COMPONENTS Widgets Network)
qt_internal_project_setup()

# GCC and Clang accept designated initializers in C++17 as an extension, MSVC
# rejects them (C7555). Make them an error here too. GCC only reports them with
# -Wpedantic.
if(NOT MSVC)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 10)
        add_compile_options(
            "$<$<COMPILE_LANGUAGE:CXX>:-Wpedantic;-Werror=c++20-extensions>")
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-Werror=c++20-designator>")
    endif()
endif()

qt_build_repo()

# Local measurement tools (not registered with ctest).
if(QT_BUILD_TESTS AND TARGET Qt::PsdWidget)
    add_subdirectory(tools/psdview_similarity)
endif()
