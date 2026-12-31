# Copyright (C) 2024 Signal Slot Inc.
# SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

qt_internal_add_plugin(QPsdExporterFlutterPlugin
    OUTPUT_NAME qflutter
    PLUGIN_TYPE psdexporter
    SOURCES
        flutter.cpp
    LIBRARIES
        Qt::Core
        Qt::PsdExporter
        Qt::PsdGui
        Qt::PsdGuiPrivate
)

qt_internal_add_resource(QPsdExporterFlutterPlugin "flutter"
    PREFIX "/flutter"
    FILES
        flutter.png
        qtpsd_path.dart
        qtpsd_stroke.dart
        qtpsd_pattern.dart
        psd_adjustment.dart
        psd_adjustment.frag
        psd_blend.dart
        psd_blend.frag
        psd_camera_raw.dart
        psd_camera_raw.frag
        psd_diamond.dart
        psd_diamond.frag
        psd_bevel.dart
        psd_bevel.frag
)
