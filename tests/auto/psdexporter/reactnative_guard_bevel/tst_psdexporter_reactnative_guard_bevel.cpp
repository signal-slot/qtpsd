// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"
#include "reactnativeguard.h"

#include <QtTest/QtTest>

// Scored guard of the React Native exporter on every psd-zoo/bevel/*.psd.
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
class tst_ReactNativeGuardBevel : public QObject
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
    {"bevel/chisel_hard.psd", 98.3}, // 99.80; 2 image files; omits: 'ChiselHard': bevel and emboss effect approximation, 'ChiselHard': bevel and emboss effect depth, 'ChiselHard': bevel and emboss effect altitude
    {"bevel/chisel_soft.psd", 98.3}, // 99.80; 2 image files; omits: 'ChiselSoft': bevel and emboss effect approximation, 'ChiselSoft': bevel and emboss effect depth, 'ChiselSoft': bevel and emboss effect altitude
    {"bevel/emboss.psd", 97.8}, // 99.82; 2 image files; omits: 'Bevel Layer': bevel and emboss effect approximation, 'Bevel Layer': bevel and emboss effect depth, 'Bevel Layer': bevel and emboss effect altitude
    {"bevel/emboss_style.psd", 98.5}, // 100.00; 2 image files; omits: 'Emboss': bevel and emboss effect emboss outer half, 'Emboss': bevel and emboss effect approximation, 'Emboss': bevel and emboss effect depth, 'Emboss': bevel and emboss effect altitude
    {"bevel/outer.psd", 98.5}, // 100.00; 2 image files; omits: 'OuterBevel': bevel and emboss effect
    {"bevel/pillow.psd", 98.5}, // 100.00; 2 image files; omits: 'Pillow': bevel and emboss effect pillow emboss outer half, 'Pillow': bevel and emboss effect approximation, 'Pillow': bevel and emboss effect depth, 'Pillow': bevel and emboss effect altitude
    {"bevel/stroke_emboss.psd", 98.5}, // 100.00; 2 image files; omits: 'StrokeEmboss': bevel and emboss effect
    {"bevel/texture.psd", 98.3}, // 99.80; 2 image files; omits: 'BevelTexture': bevel and emboss effect approximation, 'BevelTexture': bevel and emboss effect depth, 'BevelTexture': bevel and emboss effect altitude
};

void tst_ReactNativeGuardBevel::coverage()
{
    ReactNativeGuard::coverage("bevel", rows);
}

void tst_ReactNativeGuardBevel::structure_data()
{
    QTest::addColumn<QString>("file");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file);
}

void tst_ReactNativeGuardBevel::structure()
{
    QFETCH(QString, file);
    ReactNativeGuard::structure(file);
}

void tst_ReactNativeGuardBevel::render_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floorScore");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_ReactNativeGuardBevel::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    ReactNativeGuard::render(file, floorScore);
}

QTEST_MAIN(tst_ReactNativeGuardBevel)
#include "tst_psdexporter_reactnative_guard_bevel.moc"
