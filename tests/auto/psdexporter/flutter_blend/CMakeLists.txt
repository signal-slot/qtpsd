# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_flutter_blend
    SOURCES
        tst_psdexporter_flutter_blend.cpp
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)

# The PSDs are read from the psd-zoo submodule; the shader mode ids are read
# from the Flutter exporter source; captures use scripts/flutter2png.sh.
target_compile_definitions(tst_psdexporter_flutter_blend PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    FLUTTER_PLUGIN_SOURCE="${PROJECT_SOURCE_DIR}/src/plugins/psdexporter/flutter/flutter.cpp"
    FLUTTER_CAPTURE_SCRIPT="${PROJECT_SOURCE_DIR}/scripts/flutter2png.sh"
)

# With Flutter installed, seven captures run one after the other (each one
# compiles a temporary Flutter project).
if(TEST tst_psdexporter_flutter_blend)
    set_tests_properties(tst_psdexporter_flutter_blend PROPERTIES TIMEOUT 1800)
endif()
