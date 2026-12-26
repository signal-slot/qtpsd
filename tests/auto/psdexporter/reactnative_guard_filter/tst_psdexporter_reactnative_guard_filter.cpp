// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"
#include "reactnativeguard.h"

#include <QtTest/QtTest>

// Scored guard of the React Native exporter on every psd-zoo/filter/*.psd.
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
class tst_ReactNativeGuardFilter : public QObject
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
    {"filter/add_noise.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"filter/emboss.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"filter/gaussian_blur.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"filter/median.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"filter/motion_blur.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"filter/radial_blur.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"filter/spherize.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"filter/twirl.psd", 98.5}, // 100.00; 2 image files; omits nothing
    {"filter/unsharp_mask.psd", 98.5}, // 100.00; 2 image files; omits nothing
};

void tst_ReactNativeGuardFilter::coverage()
{
    ReactNativeGuard::coverage("filter", rows);
}

void tst_ReactNativeGuardFilter::structure_data()
{
    QTest::addColumn<QString>("file");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file);
}

void tst_ReactNativeGuardFilter::structure()
{
    QFETCH(QString, file);
    ReactNativeGuard::structure(file);
}

void tst_ReactNativeGuardFilter::render_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floorScore");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_ReactNativeGuardFilter::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    ReactNativeGuard::render(file, floorScore);
}

QTEST_MAIN(tst_ReactNativeGuardFilter)
#include "tst_psdexporter_reactnative_guard_filter.moc"
