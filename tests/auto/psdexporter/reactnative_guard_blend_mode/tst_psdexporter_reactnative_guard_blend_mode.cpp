// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"
#include "reactnativeguard.h"

#include <QtTest/QtTest>

// Scored guard of the React Native exporter on every psd-zoo/blend_mode/*.psd.
//
// Per file: the export succeeds and only allowed rasters (image layers,
// linked images, pattern fills, the merged image of a PSD without layers) are
// under assets/images (structure, no toolchain needed); the capture of
// scripts/reactnative2png.sh scores at least the floor against the
// Photoshop-merged Image Data (the only ground truth) with the metric of
// tst_psdexporter_similarity (render, QSKIPs without the toolchain of
// tools/reactnative_capture). Floor = measured score minus 1.5; a measured 0
// or a file without Image Data has the smoke-only floor 0. What React Native
// cannot draw is omitted and reported, never rasterized; the row comments
// record the measured score, the image file count and the omissions.
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting them.
class tst_ReactNativeGuardBlendMode : public QObject
{
    Q_OBJECT
private slots:
    void coverage();
    void structure_data();
    void structure();
    void render_data();
    void render();
};

using ReactNativeGuard::Row;

static const Row rows[] = {
    {"blend_mode/blend_interior_effects.psd", 98.5}, // 99.98; 2 image files; omits layer 'Interior FX': inner glow effect
    {"blend_mode/color.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"blend_mode/colorburn.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"blend_mode/colordodge.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"blend_mode/darken.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"blend_mode/darkercolor.psd", 98.5}, // 100.00; 3 image files; omits layer 'Darker Color': blend mode DarkerColor
    {"blend_mode/difference.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"blend_mode/dissolve.psd", 67.4}, // 68.86; 2 image files; omits layer 'Dissolve Layer': blend mode Dissolve
    {"blend_mode/divide.psd", 36.8}, // 38.32; 2 image files; omits layer 'Divide Layer': blend mode Divide
    {"blend_mode/exclusion.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"blend_mode/hardlight.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"blend_mode/hardmix.psd", 0}, // 0.00; 2 image files; omits layer 'Hard Mix Layer': blend mode HardMix
    {"blend_mode/hue.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"blend_mode/lighten.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"blend_mode/lightercolor.psd", 13.7}, // 15.15; 3 image files; omits layer 'Lighter Color': blend mode LighterColor
    {"blend_mode/linearburn.psd", 98.5}, // 100.00; 2 image files; omits layer 'Linear Burn Layer': blend mode LinearBurn
    {"blend_mode/lineardodge.psd", 0}, // 0.00; 2 image files; omits layer 'Linear Dodge Layer': blend mode LinearDodge
    {"blend_mode/linearlight.psd", 36.8}, // 38.32; 2 image files; omits layer 'Linear Light Layer': blend mode LinearLight
    {"blend_mode/luminosity.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"blend_mode/multiply.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"blend_mode/opacity_fill_blend_combined.psd", 98.5}, // 100.00; 3 image files; omits nothing
    {"blend_mode/overlay.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"blend_mode/pinlight.psd", 36.8}, // 38.32; 2 image files; omits layer 'Pin Light Layer': blend mode PinLight
    {"blend_mode/saturation.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"blend_mode/screen.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"blend_mode/softlight.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"blend_mode/subtract.psd", 0}, // 0.00; 2 image files; omits layer 'Subtract Layer': blend mode Subtract
    {"blend_mode/vividlight.psd", 27.5}, // 28.97; 2 image files; omits layer 'Vivid Light Layer': blend mode VividLight
};

void tst_ReactNativeGuardBlendMode::coverage()
{
    ReactNativeGuard::coverage("blend_mode", rows);
}

void tst_ReactNativeGuardBlendMode::structure_data()
{
    QTest::addColumn<QString>("file");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file);
}

void tst_ReactNativeGuardBlendMode::structure()
{
    QFETCH(QString, file);
    ReactNativeGuard::structure(file);
}

void tst_ReactNativeGuardBlendMode::render_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floorScore");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_ReactNativeGuardBlendMode::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    ReactNativeGuard::render(file, floorScore);
}

QTEST_MAIN(tst_ReactNativeGuardBlendMode)
#include "tst_psdexporter_reactnative_guard_blend_mode.moc"
