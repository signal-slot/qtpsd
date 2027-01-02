cmake_minimum_required(VERSION 3.16)
project(lvgl_capture C)

set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

include(FetchContent)
FetchContent_Declare(
    lvgl
    GIT_REPOSITORY https://github.com/lvgl/lvgl.git
    GIT_TAG        v9.4.0
    GIT_SHALLOW    TRUE
)

# Point LVGL to our lv_conf.h
set(LV_CONF_PATH "${CMAKE_CURRENT_SOURCE_DIR}/lv_conf.h" CACHE STRING "" FORCE)

# Optional: LVGL's FreeType driver (LV_USE_FREETYPE, 0 in lv_conf.h unless it
# is defined here), for color emoji. Without FreeType the generated code draws
# them as missing glyphs of a built-in font. -DCMAKE_DISABLE_FIND_PACKAGE_Freetype=ON
# builds without it.
find_package(Freetype)
set(LVGL_FREETYPE 0)
if(FREETYPE_FOUND)
    set(LVGL_FREETYPE 1)
    add_compile_definitions(LV_USE_FREETYPE=1)
    include_directories(${FREETYPE_INCLUDE_DIRS})
endif()

FetchContent_MakeAvailable(lvgl)

# The harness has main() but no UI: the exporter-generated main_screen.c is
# compiled per export and linked against this by scripts/lvgl2png.sh.
add_library(capture_harness STATIC main.c)
target_link_libraries(capture_harness PRIVATE lvgl)
target_include_directories(capture_harness PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# ThorVG (LV_USE_THORVG_INTERNAL in lv_conf.h, for vector drawing) is C++:
# the generated C is then linked with the C++ runtime as well
set(LVGL_EXTRA_LIBS "")
if(TARGET lvgl_thorvg)
    set(LVGL_EXTRA_LIBS "${CMAKE_CURRENT_BINARY_DIR}/_deps/lvgl-build/lib/liblvgl_thorvg.a -lstdc++")
endif()

# The generated C is compiled with the same LV_USE_FREETYPE as LVGL (these end up
# on the compiler's command line, where lvgl2png.sh has the extra libraries)
if(LVGL_FREETYPE)
    list(JOIN FREETYPE_LIBRARIES " " freetype_libs)
    list(JOIN FREETYPE_INCLUDE_DIRS " -I" freetype_includes)
    string(APPEND LVGL_EXTRA_LIBS " -DLV_USE_FREETYPE=1 -I${freetype_includes} ${freetype_libs}")
endif()

# Build metadata consumed by scripts/lvgl2png.sh
configure_file(capture_env.sh.in capture_env.sh @ONLY)
