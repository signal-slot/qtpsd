// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"
#include "reactnativeguard.h"

#include <QtTest/QtTest>

// Scored guard of the React Native exporter on every psd-zoo/color_mode/*.psd.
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
class tst_ReactNativeGuardColorMode : public QObject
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
    {"color_mode/bitmap_1bit.psd", 98.5}, // 100.00; 1 image file; omits nothing
    {"color_mode/bitmap_mode.psd", 98.5}, // 100.00; 1 image file; omits nothing
    {"color_mode/cmyk_16bit.psd", 98.5}, // 100.00; 1 image file; omits nothing
    {"color_mode/cmyk_mode.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"color_mode/cmyk_with_color.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"color_mode/depth_16bit.psd", 98.5}, // 100.00; 1 image file; omits nothing
    {"color_mode/depth_16bit_layers.psd", 98.5}, // 100.00; 3 image files; omits nothing
    {"color_mode/depth_32bit.psd", 98.5}, // 100.00; 1 image file; omits nothing
    {"color_mode/depth_32bit_layers.psd", 98.5}, // 100.00; 1 image file; omits nothing
    {"color_mode/grayscale_16bit.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"color_mode/grayscale_alpha.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"color_mode/grayscale_mode.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"color_mode/indexed_color.psd", 98.5}, // 100.00; 1 image file; omits nothing
    {"color_mode/lab_mode.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"color_mode/lab_with_layers.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"color_mode/multichannel_mode.psd", 98.5}, // 100.00; 1 image file; omits nothing
};

void tst_ReactNativeGuardColorMode::coverage()
{
    ReactNativeGuard::coverage("color_mode", rows);
}

void tst_ReactNativeGuardColorMode::structure_data()
{
    QTest::addColumn<QString>("file");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file);
}

void tst_ReactNativeGuardColorMode::structure()
{
    QFETCH(QString, file);
    ReactNativeGuard::structure(file);
}

void tst_ReactNativeGuardColorMode::render_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floorScore");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_ReactNativeGuardColorMode::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    ReactNativeGuard::render(file, floorScore);
}

QTEST_MAIN(tst_ReactNativeGuardColorMode)
#include "tst_psdexporter_reactnative_guard_color_mode.moc"
