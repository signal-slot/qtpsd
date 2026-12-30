// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"
#include "reactnativeguard.h"

#include <QtTest/QtTest>

// Scored guard of the React Native exporter on every psd-zoo/adjustment/*.psd.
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
class tst_ReactNativeGuardAdjustment : public QObject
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
    {"adjustment/black_white.psd", 98.5}, // 100.00; 2 image files; omits layer 'Black & White 1': adjustment layer Black & White on iOS
    {"adjustment/brightness.psd", 98.5}, // 100.00; 2 image files; omits layer 'Brightness/Contrast 1': adjustment layer Brightness/Contrast on iOS
    {"adjustment/brightness_legacy.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"adjustment/clarity_clipped.psd", 98.5}, // 100.00; 1 image file; omits layer 'Clarity and dehaze 1': adjustment layer Clarity and Dehaze
    {"adjustment/clarity_dehaze.psd", 98.5}, // 100.00; 1 image file; omits layer 'Clarity and dehaze 1': adjustment layer Clarity and Dehaze
    {"adjustment/clarity_dehaze_both.psd", 96.1}, // 97.56; 1 image file; omits layer 'Clarity and dehaze 1': adjustment layer Clarity and Dehaze
    {"adjustment/clarity_dehaze_max.psd", 38.9}, // 40.35; 1 image file; omits layer 'Clarity and dehaze 1': adjustment layer Clarity and Dehaze
    {"adjustment/clarity_grain_stacked.psd", 97.5}, // 99.04; 1 image file; omits layer 'Clarity and dehaze 1': adjustment layer Clarity and Dehaze, layer 'Grain 1': adjustment layer Grain
    {"adjustment/clarity_negative.psd", 98.5}, // 100.00; 1 image file; omits layer 'Clarity and dehaze 1': adjustment layer Clarity and Dehaze
    {"adjustment/clarity_positive.psd", 98.5}, // 100.00; 1 image file; omits layer 'Clarity and dehaze 1': adjustment layer Clarity and Dehaze
    {"adjustment/clipped.psd", 98.5}, // 100.00; 3 image files; omits nothing
    {"adjustment/color_balance.psd", 98.5}, // 100.00; 2 image files; omits layer 'Color Balance 1': adjustment layer Color Balance
    {"adjustment/color_lookup.psd", 98.5}, // 100.00; 1 image file; omits layer 'Color Lookup 1': adjustment layer Color Lookup
    {"adjustment/curves.psd", 98.5}, // 100.00; 2 image files; omits layer 'Curves 1': adjustment layer Curves
    {"adjustment/curves_perchannel.psd", 98.5}, // 100.00; 2 image files; omits layer 'Curves 1': adjustment layer Curves on iOS
    {"adjustment/dehaze_negative.psd", 98}, // 99.55; 1 image file; omits layer 'Clarity and dehaze 1': adjustment layer Clarity and Dehaze
    {"adjustment/dehaze_positive.psd", 89.1}, // 90.58; 1 image file; omits layer 'Clarity and dehaze 1': adjustment layer Clarity and Dehaze
    {"adjustment/disabled.psd", 98.5}, // 100.00; 2 image files; omits layer 'Brightness/Contrast 1': adjustment layer Brightness/Contrast
    {"adjustment/exposure.psd", 98.5}, // 100.00; 2 image files; omits layer 'Exposure 1': adjustment layer Exposure on iOS
    {"adjustment/gradient_map.psd", 98.5}, // 100.00; 2 image files; omits layer 'Gradient Map 1': adjustment layer Gradient Map on iOS
    {"adjustment/gradient_map_custom.psd", 98.5}, // 100.00; 2 image files; omits layer 'Gradient Map 1': adjustment layer Gradient Map on iOS
    {"adjustment/gradient_map_perceptual.psd", 98.5}, // 100.00; 1 image file; omits layer 'Gradient Map 1': adjustment layer Gradient Map on iOS
    {"adjustment/grain.psd", 98.5}, // 100.00; 1 image file; omits layer 'Grain 1': adjustment layer Grain
    {"adjustment/grain_blend_overlay.psd", 98.5}, // 100.00; 1 image file; omits layer 'Grain 1': adjustment layer Grain
    {"adjustment/grain_clipped.psd", 98.5}, // 99.98; 1 image file; omits layer 'Grain 1': adjustment layer Grain
    {"adjustment/grain_coarse.psd", 98.4}, // 99.94; 1 image file; omits layer 'Grain 1': adjustment layer Grain
    {"adjustment/grain_fine.psd", 98.5}, // 99.99; 1 image file; omits layer 'Grain 1': adjustment layer Grain
    {"adjustment/grain_hidden.psd", 98.5}, // 100.00; 1 image file; omits layer 'Grain 1': adjustment layer Grain
    {"adjustment/grain_max.psd", 98.1}, // 99.61; 1 image file; omits layer 'Grain 1': adjustment layer Grain
    {"adjustment/grain_smooth_large.psd", 98.2}, // 99.67; 1 image file; omits layer 'Grain 1': adjustment layer Grain
    {"adjustment/hue_saturation.psd", 98.5}, // 100.00; 2 image files; omits layer 'Hue/Saturation 1': adjustment layer Hue/Saturation
    {"adjustment/invert.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"adjustment/levels.psd", 98.5}, // 100.00; 2 image files; omits layer 'Levels 1': adjustment layer Levels
    {"adjustment/levels_perchannel.psd", 98.5}, // 100.00; 2 image files; omits layer 'Levels 1': adjustment layer Levels on iOS
    {"adjustment/photo_filter.psd", 98.5}, // 100.00; 2 image files; omits layer 'Photo Filter 1': adjustment layer Photo Filter
    {"adjustment/posterize.psd", 98.5}, // 100.00; 2 image files; omits layer 'Posterize 1': adjustment layer Posterize on iOS
    {"adjustment/selective_color.psd", 98.5}, // 100.00; 2 image files; omits layer 'Selective Color 1': adjustment layer Selective Color
    {"adjustment/selective_perchannel.psd", 98.5}, // 100.00; 2 image files; omits layer 'Selective Color 1': adjustment layer Selective Color
    {"adjustment/threshold.psd", 98.5}, // 100.00; 2 image files; omits layer 'Threshold 1': adjustment layer Threshold on iOS
    {"adjustment/vibrance.psd", 98.5}, // 100.00; 2 image files; omits layer 'Color and vibrance 1': adjustment layer Vibrance
    {"adjustment/with_mask.psd", 98.5}, // 100.00; 3 image files; omits layer 'Brightness/Contrast 1': adjustment layer Brightness/Contrast on iOS
};

void tst_ReactNativeGuardAdjustment::coverage()
{
    ReactNativeGuard::coverage("adjustment", rows);
}

void tst_ReactNativeGuardAdjustment::structure_data()
{
    QTest::addColumn<QString>("file");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file);
}

void tst_ReactNativeGuardAdjustment::structure()
{
    QFETCH(QString, file);
    ReactNativeGuard::structure(file);
}

void tst_ReactNativeGuardAdjustment::render_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floorScore");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_ReactNativeGuardAdjustment::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    ReactNativeGuard::render(file, floorScore);
}

QTEST_MAIN(tst_ReactNativeGuardAdjustment)
#include "tst_psdexporter_reactnative_guard_adjustment.moc"
