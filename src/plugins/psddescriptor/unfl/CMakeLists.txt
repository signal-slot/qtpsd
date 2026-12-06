# Copyright (C) 2025 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_plugin(QPsdDescriptorUnitFloat32Plugin
    OUTPUT_NAME qunfl
    PLUGIN_TYPE psddescriptor
    SOURCES
        unfl.cpp
    LIBRARIES
        Qt::Core
        Qt::PsdCore
)
