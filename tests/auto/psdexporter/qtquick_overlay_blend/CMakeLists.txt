# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# A Color Overlay with a non-Normal blend mode is drawn natively by
# coloroverlay.frag; the QML and the report are checked on the
# Photoshop-authored psd-zoo file effect/color_overlay_blendmode.psd.
qt_internal_add_test(tst_psdexporter_qtquick_overlay_blend
    SOURCES
        tst_psdexporter_qtquick_overlay_blend.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::Test
)

# The PSDs are read from the psd-zoo submodule.
target_compile_definitions(tst_psdexporter_qtquick_overlay_blend PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
)
