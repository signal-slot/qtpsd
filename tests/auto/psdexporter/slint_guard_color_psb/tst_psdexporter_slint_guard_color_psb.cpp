// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtCore/QDir>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include "slintcapture.h"

using namespace Qt::StringLiterals;

// Scored guard for the Slint export of the Photoshop-authored psd-zoo files of
// color_mode/ and psb/. Each file is exported, rendered with
// slint-viewer (FemtoVG) under xvfb-run and scored against the
// Photoshop-merged Image Data (shared/slintcapture.h).
// Per row: the export succeeds, images/ holds only allowed images and the score
// reaches the floor. Without the capture tools only the score part is skipped.
// Run with QTPSD_SLINT_REPORT=1 to print every score and the reported
// omissions instead of asserting the floor.
class tst_SlintGuardColorPsb : public QObject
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
    bool m_report = false;
};

struct Row {
    const char *file;
    double floor;
    const char *exportOnly = nullptr;  // why the file is not rendered
};

// Beyond the X window limit, so SlintCapture::render() takes the software
// renderer's --screenshot, which panics at this size (slint-viewer 1.19.1:
// Option::unwrap() on None in euclid's size.rs)
static const char TooLarge[] = "40000px: slint-viewer cannot render it";

// Floors are the measured score minus 0.5, the lower of two runs (Linux,
// slint-viewer 1.19.1 FemtoVG); 0 is a smoke-only row. A row with a reason
// checks the export and its images only.
static const Row rows[] = {
    {"color_mode/bitmap_1bit.psd", 99.50}, // measured 100.00, images 1, no reports
    {"color_mode/bitmap_mode.psd", 99.50}, // measured 100.00, images 1, no reports
    {"color_mode/cmyk_16bit.psd", 99.50}, // measured 100.00, images 1, no reports
    {"color_mode/cmyk_mode.psd", 99.50}, // measured 100.00, images 2, no reports
    {"color_mode/cmyk_with_color.psd", 99.50}, // measured 100.00, images 2, no reports
    {"color_mode/depth_16bit.psd", 99.50}, // measured 100.00, images 1, reported: 16bit Layer: layer image
    {"color_mode/depth_16bit_layers.psd", 99.50}, // measured 100.00, images 3, no reports
    {"color_mode/depth_32bit.psd", 99.50}, // measured 100.00, images 1, no reports
    {"color_mode/depth_32bit_layers.psd", 99.50}, // measured 100.00, images 1, no reports
    {"color_mode/grayscale_16bit.psd", 99.50}, // measured 100.00, images 2, no reports
    {"color_mode/grayscale_alpha.psd", 99.50}, // measured 100.00, images 2, no reports
    {"color_mode/grayscale_mode.psd", 99.50}, // measured 100.00, images 2, no reports
    {"color_mode/indexed_color.psd", 99.50}, // measured 100.00, images 1, no reports
    {"color_mode/lab_mode.psd", 99.50}, // measured 100.00, images 2, no reports
    {"color_mode/lab_with_layers.psd", 99.50}, // measured 100.00, images 2, no reports
    {"color_mode/multichannel_mode.psd", 99.50}, // measured 100.00, images 1, no reports
    {"psb/artboards.psb", 99.50}, // measured 100.00, images 0, no reports
    {"psb/blank.psb", 99.50}, // measured 100.00, images 1, no reports
    {"psb/clarity_and_grain.psb", 99.41}, // measured 99.91, images 1, reported: Clarity and dehaze 1: adjustment layer clrd; Grain 1: adjustment layer grnA
    {"psb/cmyk.psb", 99.50}, // measured 100.00, images 1, no reports
    {"psb/depth_16bit.psb", 99.50}, // measured 100.00, images 1, reported: Gradient Fill 1: layer mask
    {"psb/depth_32bit.psb", 99.50}, // measured 100.00, images 1, no reports
    {"psb/gradient_and_adjustment.psb", 0.00}, // measured 0.01, images 1, reported: Invert 1: adjustment layer Invert
    {"psb/grayscale.psb", 99.50}, // measured 100.00, images 1, no reports
    {"psb/group_nested.psb", 99.50}, // measured 100.00, images 1, no reports
    {"psb/lab.psb", 99.50}, // measured 100.00, images 1, no reports
    {"psb/layer_mask.psb", 10.16}, // measured 10.66, images 1, reported: Gradient Fill 1: layer mask
    {"psb/layers.psb", 99.50}, // measured 100.00, images 1, no reports
    {"psb/many_layers.psb", 99.50}, // measured 100.00, images 1, no reports
    {"psb/pattern_fill.psb", 57.99}, // measured 58.49, images 1, reported: Pattern Fill 1: pattern fill
    {"psb/smart_object.psb", 99.50}, // measured 100.00, images 2, no reports
    {"psb/tall_40000.psb", 0, TooLarge}, // not scored, images 1, no reports
    {"psb/text_and_effects.psb", 95.62}, // measured 96.12, images 1, reported: Large Document: drop shadow blur
    {"psb/text_list.psb", 90.25}, // measured 90.75, images 1, reported: Apples Pears Plums: list marker
    {"psb/wide_40000.psb", 0, TooLarge}, // not scored, images 1, no reports
};

void tst_SlintGuardColorPsb::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/color_mode/grayscale_mode.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
    m_report = qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT");
}

// The table covers every file of color_mode/ and psb/
void tst_SlintGuardColorPsb::coverage()
{
    QStringList onDisk;
    for (const QString &dir : { u"color_mode"_s, u"psb"_s }) {
        const QStringList files = QDir(m_zoo + "/" + dir).entryList({ "*.psd", "*.psb" }, QDir::Files, QDir::Name);
        for (const QString &f : files)
            onDisk.append(dir + "/" + f);
    }
    QStringList listed;
    for (const Row &r : rows)
        listed.append(QString::fromLatin1(r.file));
    listed.sort();
    onDisk.sort();
    QCOMPARE(listed, onDisk);
}

void tst_SlintGuardColorPsb::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    QTest::addColumn<QString>("exportOnly");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor
                              << QString::fromLatin1(r.exportOnly);
}

void tst_SlintGuardColorPsb::guard()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    QFETCH(QString, exportOnly);

    const QString psd = m_zoo + "/" + file;
    QVERIFY2(QFileInfo::exists(psd), qPrintable(psd));

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    SlintCapture::Score s = SlintCapture::exportScore(psd, tmp.path());
    QVERIFY2(s.exported, qPrintable(s.log));

    // Nothing is baked: only the allowed kinds of images are written
    const QStringList unallowed = SlintCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer (image layer, linked image, pattern, LUT/weight, merged, export hint): "_s
                        + unallowed.join(u", "_s)));

    const QString skip = exportOnly.isEmpty() ? SlintCapture::skipReason(m_root) : QString();
    if (exportOnly.isEmpty() && skip.isEmpty()) {
        SlintCapture::renderScore(&s, SlintCapture::decodeImageData(psd), tmp.path(), m_root);
        QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    }

    if (m_report) {
        // stderr, not qInfo(): Qt Test drops messages after 2000, which the PSD
        // parser's warnings alone exceed
        fprintf(stderr, "SCORE %s %s omissions %d images %d | %s\n", qPrintable(file),
                s.rendered ? qPrintable(QString::number(s.score, 'f', 2)) : "-",
                int(s.report.size()), s.imageCount, qPrintable(s.report.join(u"; "_s)));
    }
    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));
    if (m_report || !exportOnly.isEmpty() || floor <= 0)
        return;
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(s.score).arg(floor)));
}

QTEST_MAIN(tst_SlintGuardColorPsb)
#include "tst_psdexporter_slint_guard_color_psb.moc"
