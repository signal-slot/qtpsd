# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# No-rasterization policy for fills and vector strokes in the QML exporters
# (QtQuick in every effect mode, Qt for MCUs): the shape element is kept, a
# fill or stroke Qt Quick cannot draw is reported, no image is generated for
# it. Fixtures are the PsdWriter-made PSDs of ../shared/policyfixtures.h and
# Photoshop-authored psd-zoo files.
qt_internal_add_test(tst_psdexporter_qtquick_fills_policy
    SOURCES
        tst_psdexporter_qtquick_fills_policy.cpp
    INCLUDE_DIRECTORIES
        ../shared
    LIBRARIES
        Qt::Gui
        Qt::PsdCore
        Qt::PsdGui
        Qt::PsdExporter
        Qt::PsdWriter
        Qt::Test
)

# The Photoshop-authored PSDs are read from the psd-zoo submodule.
target_compile_definitions(tst_psdexporter_qtquick_fills_policy PRIVATE
    PSD_ZOO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/psd-zoo"
)
