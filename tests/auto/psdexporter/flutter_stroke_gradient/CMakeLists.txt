# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_test(tst_psdexporter_flutter_stroke_gradient
    SOURCES
        tst_psdexporter_flutter_stroke_gradient.cpp
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)

# The PSDs are read from the psd-zoo submodule; captures use
# scripts/flutter2png.sh (compiles a temporary Flutter project each).
target_compile_definitions(tst_psdexporter_flutter_stroke_gradient PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
    FLUTTER_CAPTURE_SCRIPT="${PROJECT_SOURCE_DIR}/scripts/flutter2png.sh"
)

if(TEST tst_psdexporter_flutter_stroke_gradient)
    set_tests_properties(tst_psdexporter_flutter_stroke_gradient PROPERTIES TIMEOUT 900)
endif()
