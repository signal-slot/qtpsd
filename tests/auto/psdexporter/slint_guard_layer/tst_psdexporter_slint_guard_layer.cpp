// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtCore/QDir>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <cstdio>

#include "slintcapture.h"

using namespace Qt::StringLiterals;

// Scored guard of the Slint export of the psd-zoo layer/ and layer_comp/ files.
// Per file:
//  - the export succeeds;
//  - the files under images/ are only allowed ones (image layers, linked
//    images, pattern fills, LUT/weight images, the merged image of a PSD
//    without layers, export hints): no image of a shape, text or effect;
//  - the slint-viewer FemtoVG render (scripts/slint2png.sh under xvfb-run)
//    scores at least the row's floor against the Photoshop-merged Image Data.
// Only the score part skips when a capture tool is missing.
// Floors are the measured score minus 0.5.
// QTPSD_SLINT_REPORT=1 prints every score instead of asserting the floor.
class tst_SlintGuardLayer : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void guard_data();
    void guard();

private:
    QString m_zoo;
    QString m_root;
};

namespace {
struct Row {
    const char *file;
    double floor;
};

// Each row comment is the baseline record: the measured score (Linux,
// slint-viewer 1.19.1 FemtoVG, the lower of two runs), the image files written
// and the attributes reported.
const Row rows[] = {
    { "layer/100.psd", 99.50 }, // measured 100.00, 101 image files, reported: nothing
    { "layer/50.psd", 99.50 }, // measured 100.00, 1 image file, reported: Layer 1: layer image; Layer 2: layer image; Layer 3: layer image; Layer 4: layer image; Layer 5: layer image; Layer 6: layer image; Layer 7: layer image; Layer 8: layer image; Layer 9: layer image; Layer 10: layer image; Layer 11: layer image; Layer 12: layer image; Layer 13: layer image; Layer 14: layer image; Layer 15: layer image; Layer 16: layer image; Layer 17: layer image; Layer 18: layer image; Layer 19: layer image; Layer 20: layer image; Layer 21: layer image; Layer 22: layer image; Layer 23: layer image; Layer 24: layer image; Layer 25: layer image; Layer 26: layer image; Layer 27: layer image; Layer 28: layer image; Layer 29: layer image; Layer 30: layer image; Layer 31: layer image; Layer 32: layer image; Layer 33: layer image; Layer 34: layer image; Layer 35: layer image; Layer 36: layer image; Layer 37: layer image; Layer 38: layer image; Layer 39: layer image; Layer 40: layer image; Layer 41: layer image; Layer 42: layer image; Layer 43: layer image; Layer 44: layer image; Layer 45: layer image; Layer 46: layer image; Layer 47: layer image; Layer 48: layer image; Layer 49: layer image; Layer 50: layer image
    { "layer/background_layer.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/background_locked.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/color_blue.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/color_gray.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/color_green.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/color_orange.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/color_red.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/color_tag.psd", 99.50 }, // measured 100.00, 3 image files, reported: nothing
    { "layer/color_violet.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/color_yellow.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/empty.psd", 99.50 }, // measured 100.00, 1 image file, reported: Empty Layer: layer image
    { "layer/empty_layer.psd", 99.50 }, // measured 100.00, 1 image file, reported: Empty Layer: layer image
    { "layer/flipped_horizontal.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/flipped_vertical.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/hidden.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/linked_layers.psd", 99.50 }, // measured 100.00, 3 image files, reported: nothing
    { "layer/locked_all.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/locked_layer.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/locked_pixels.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/locked_position.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/locked_transparent.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/long_name.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/many_layers.psd", 99.14 }, // measured 99.64, 1 image file, reported: nothing
    { "layer/mixed_layers.psd", 99.49 }, // measured 99.99, 0 image files, reported: nothing
    { "layer/moved.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/name_empty.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/name_special.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/name_special_chars.psd", 99.50 }, // measured 100.00, 5 image files, reported: nothing
    { "layer/name_unicode.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/negative_bounds.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/opacity.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/opacity_1.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/opacity_99.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/opacity_gradient.psd", 99.50 }, // measured 100.00, 6 image files, reported: nothing
    { "layer/order.psd", 99.50 }, // measured 100.00, 4 image files, reported: nothing
    { "layer/order_rgb.psd", 99.50 }, // measured 100.00, 4 image files, reported: nothing
    { "layer/outside_canvas.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/raster_transparency.psd", 99.50 }, // measured 100.00, 1 image file, reported: Layer 1: layer image
    { "layer/rotated.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/scaled.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/transformed.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer/transparency_shapes_layer.psd", 99.50 }, // measured 100.00, 2 image files, reported: TransShapes: drop shadow effect
    { "layer_comp/appearance.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer_comp/comp.psd", 99.50 }, // measured 100.00, 3 image files, reported: nothing
    { "layer_comp/comps.psd", 99.50 }, // measured 100.00, 3 image files, reported: nothing
    { "layer_comp/position.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "layer_comp/visibility.psd", 99.50 }, // measured 100.00, 4 image files, reported: nothing
};
}

void tst_SlintGuardLayer::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/layer/hidden.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_SlintGuardLayer::coverage()
{
    QSet<QString> have;
    for (const Row &r : rows)
        have.insert(QString::fromLatin1(r.file));
    QStringList missing;
    for (const QString &dir : { u"layer"_s, u"layer_comp"_s }) {
        const auto files = QDir(m_zoo + u"/"_s + dir).entryList({ u"*.psd"_s, u"*.psb"_s }, QDir::Files, QDir::Name);
        QVERIFY2(!files.isEmpty(), qPrintable(u"no files in "_s + dir));
        for (const QString &f : files) {
            if (!have.contains(dir + u"/"_s + f))
                missing << dir + u"/"_s + f;
        }
    }
    QVERIFY2(missing.isEmpty(), qPrintable(u"files without a row: "_s + missing.join(u", "_s)));
}

void tst_SlintGuardLayer::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_SlintGuardLayer::guard()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    const QString psd = m_zoo + u"/"_s + file;
    QVERIFY(QFileInfo::exists(psd));

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    SlintCapture::Score s = SlintCapture::exportScore(psd, tmp.path());
    QVERIFY2(s.exported, qPrintable(s.log));

    const QStringList unallowed = SlintCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer (image layer, linked image, pattern, LUT/weight, merged, export hint): "_s
                        + unallowed.join(u", "_s)));

    const QString reason = SlintCapture::skipReason(m_root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(u"score: "_s + reason));
    SlintCapture::renderScore(&s, SlintCapture::decodeImageData(psd), tmp.path(), m_root);
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    // The floors are FemtoVG scores; the software fallback draws less
    QVERIFY2(!s.software, "rendered with the software renderer");
    // stderr, not qInfo: QtTest stops printing messages after its warning limit
    if (qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT")) {
        fprintf(stderr, "SCORE\t%s\t%.2f\t%d\t%s\t%s\n", qPrintable(file), s.score, s.imageCount,
                qPrintable(s.exportInfo.images.join(u","_s)), qPrintable(s.report.join(u"; "_s)));
        return;
    }
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < floor %3"_s.arg(file).arg(s.score).arg(floor)));
}

QTEST_MAIN(tst_SlintGuardLayer)
#include "tst_psdexporter_slint_guard_layer.moc"
