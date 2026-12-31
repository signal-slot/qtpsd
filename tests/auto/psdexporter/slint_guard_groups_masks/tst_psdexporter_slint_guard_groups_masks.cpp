// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtCore/QDir>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <cstdio>

#include "slintcapture.h"

using namespace Qt::StringLiterals;

// Scored guard of the Slint export of the psd-zoo group/, mask/ and channel/ files.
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
class tst_SlintGuardGroupsMasks : public QObject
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
    { "channel/alpha.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "channel/multiple_alpha.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "channel/selection.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "channel/spot_color.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "group/blend_clipped.psd", 99.50 }, // measured 100.00, 3 image files, reported: nothing
    { "group/blend_mode.psd", 99.50 }, // measured 100.00, 3 image files, reported: nothing
    { "group/blend_multiply.psd", 99.50 }, // measured 100.00, 3 image files, reported: nothing
    { "group/blend_normal.psd", 99.50 }, // measured 100.00, 3 image files, reported: nothing
    { "group/deep_nesting_10.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "group/empty_group.psd", 99.50 }, // measured 100.00, 1 image file, reported: nothing
    { "group/group.psd", 99.50 }, // measured 100.00, 3 image files, reported: nothing
    { "group/group_closed.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "group/many_groups.psd", 99.50 }, // measured 100.00, 6 image files, reported: nothing
    { "group/nested_groups.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "group/nested_groups_blend.psd", 99.50 }, // measured 100.00, 3 image files, reported: nothing
    { "group/nesting_5_levels.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "group/opacity.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "group/pass_through_group.psd", 99.50 }, // measured 100.00, 3 image files, reported: nothing
    { "group/passthrough.psd", 99.50 }, // measured 100.00, 3 image files, reported: nothing
    { "group/siblings.psd", 99.50 }, // measured 100.00, 6 image files, reported: nothing
    { "group/with_vector_mask.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "mask/clipping_chain.psd", 36.71 }, // measured 37.21, 4 image files, reported: Clipped 1: clipping mask; Clipped 2: clipping mask
    { "mask/clipping_mask.psd", 25.51 }, // measured 26.01, 2 image files, reported: Layer 1: layer image; Clipped Layer: clipping mask
    { "mask/clipping_mask_chain.psd", 49.91 }, // measured 50.41, 3 image files, reported: Layer 1: layer image; Clip 1: clipping mask; Clip 2: clipping mask
    { "mask/density.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "mask/disabled.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "mask/feather.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "mask/mask.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "mask/mask_disabled.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "mask/mask_inverted.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "mask/multiple_layer_masks.psd", 99.50 }, // measured 100.00, 3 image files, reported: nothing
    { "mask/multiple_masks.psd", 42.62 }, // measured 43.12, 1 image file, reported: Dual Mask: layer mask
    { "mask/vector_mask_combined.psd", 99.50 }, // measured 100.00, 1 image file, reported: nothing
    { "mask/vector_mask_density.psd", 64.59 }, // measured 65.09, 1 image file, reported: Density Vector: vector mask density
    { "mask/vector_mask_disabled.psd", 99.50 }, // measured 100.00, 1 image file, reported: nothing
    { "mask/vector_mask_ellipse.psd", 99.50 }, // measured 100.00, 1 image file, reported: nothing
    { "mask/vector_mask_feather.psd", 91.82 }, // measured 92.32, 1 image file, reported: Feathered Vector: vector mask feather
    { "mask/vector_mask_rectangle.psd", 99.50 }, // measured 100.00, 1 image file, reported: nothing
    { "mask/vector_mask_triangle.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
};
}

void tst_SlintGuardGroupsMasks::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/group/group.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

// The table and the files of the three directories match, both ways
void tst_SlintGuardGroupsMasks::coverage()
{
    QStringList onDisk;
    for (const QString &dir : { u"channel"_s, u"group"_s, u"mask"_s }) {
        const auto files = QDir(m_zoo + u"/"_s + dir).entryList({ u"*.psd"_s, u"*.psb"_s }, QDir::Files);
        QVERIFY2(!files.isEmpty(), qPrintable(u"no files in "_s + dir));
        for (const QString &f : files)
            onDisk.append(dir + u"/"_s + f);
    }
    QStringList listed;
    for (const Row &r : rows)
        listed.append(QString::fromLatin1(r.file));
    onDisk.sort();
    listed.sort();
    QCOMPARE(listed, onDisk);
}

void tst_SlintGuardGroupsMasks::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_SlintGuardGroupsMasks::guard()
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

QTEST_MAIN(tst_SlintGuardGroupsMasks)
#include "tst_psdexporter_slint_guard_groups_masks.moc"
