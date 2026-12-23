# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# No-rasterization policy for layer effects and Dissolve in the QML
# exporters (QtQuick in every effect mode, Qt for MCUs): the element is
# kept, the effect is reported, no image is generated for it. Fixtures are
# the PsdWriter-made PSDs of ../shared/policyfixtures.h.
qt_internal_add_test(tst_psdexporter_qtquick_effects_policy
    SOURCES
        tst_psdexporter_qtquick_effects_policy.cpp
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
