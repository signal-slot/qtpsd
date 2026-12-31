# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_flutter_inner_shadow
    SOURCES
        tst_psdexporter_flutter_inner_shadow.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::PsdWriter
        Qt::Test
    # One batched `flutter test` run (shared/fluttercapture.h)
    TIMEOUT 900
)

# The PSDs are read from the psd-zoo submodule; the optional capture uses
# scripts/flutter2png.sh.
target_compile_definitions(tst_psdexporter_flutter_inner_shadow PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    PROJECT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../../../.."
)

# The fixtures use designated initializers, which MSVC only accepts as C++20.
target_compile_features(tst_psdexporter_flutter_inner_shadow PRIVATE cxx_std_20)
