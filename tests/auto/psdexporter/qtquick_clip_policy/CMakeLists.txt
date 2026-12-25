# Copyright (C) 2026 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

# No-rasterization policy for clipping groups in the QML exporters (QtQuick,
# QtQuick NoGPU, Qt for MCUs): every layer of the group stays its own
# element, QtQuick masks the clipped layers natively with the base layer,
# NoGPU and Qt for MCUs leave the clip out and report it, and no composite
# image is written. Fixtures are PsdWriter-made (../shared/policyfixtures.h).
qt_internal_add_test(tst_psdexporter_qtquick_clip_policy
    SOURCES
        tst_psdexporter_qtquick_clip_policy.cpp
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
