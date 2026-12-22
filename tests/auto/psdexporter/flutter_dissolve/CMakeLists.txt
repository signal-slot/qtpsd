# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_flutter_dissolve
    SOURCES
        tst_psdexporter_flutter_dissolve.cpp
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)

# The PSD is read from the psd-zoo submodule; the capture uses
# scripts/flutter2png.sh (compiles a temporary Flutter project).
target_compile_definitions(tst_psdexporter_flutter_dissolve PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    FLUTTER_PLUGIN_SOURCE="${PROJECT_SOURCE_DIR}/src/plugins/psdexporter/flutter/flutter.cpp"
    FLUTTER_CAPTURE_SCRIPT="${PROJECT_SOURCE_DIR}/scripts/flutter2png.sh"
)

if(TEST tst_psdexporter_flutter_dissolve)
    set_tests_properties(tst_psdexporter_flutter_dissolve PROPERTIES TIMEOUT 900)
endif()
