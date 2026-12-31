// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtCore/QDir>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include "slintcapture.h"

using namespace Qt::StringLiterals;

// Scored guard for the Slint export of the Photoshop-authored psd-zoo files of
// document/, canvas/ and misc/. Each file is exported, rendered with
// slint-viewer (FemtoVG) under xvfb-run and scored against the
// Photoshop-merged Image Data (shared/slintcapture.h).
// Per row: the export succeeds, images/ holds only allowed images and the score
// reaches the floor. Without the capture tools only the score part is skipped.
// Run with QTPSD_SLINT_REPORT=1 to print every score and the reported
// omissions instead of asserting the floor.
class tst_SlintGuardDocument : public QObject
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

struct Row { const char *file; double floor; };

// Floors are the measured score minus 0.5, the lower of two runs (Linux,
// slint-viewer 1.19.1 FemtoVG); 0 is a smoke-only row
static const Row rows[] = {
    {"document/artboard.psd", 99.50}, // measured 100.00, images 0, no reports
    {"document/artboard_bg_black.psd", 99.50}, // measured 100.00, images 0, no reports
    {"document/artboard_bg_custom_color.psd", 99.50}, // measured 100.00, images 0, no reports
    {"document/artboard_bg_transparent.psd", 99.50}, // measured 100.00, images 0, no reports
    {"document/artboard_bg_white.psd", 99.50}, // measured 100.00, images 0, no reports
    {"document/artboard_different_backgrounds.psd", 99.50}, // measured 100.00, images 0, no reports
    {"document/artboard_with_text_and_adjustment.psd", 99.50}, // measured 100.00, images 0, reported: Grain 1: adjustment layer grnA
    {"document/artboards_grid_four.psd", 99.50}, // measured 100.00, images 0, no reports
    {"document/artboards_three_sizes.psd", 99.50}, // measured 100.00, images 0, no reports
    {"document/artboards_two.psd", 99.50}, // measured 100.00, images 0, no reports
    {"document/blank_document.psd", 99.50}, // measured 100.00, images 1, no reports
    {"document/dpi_300.psd", 96.45}, // measured 96.95, 97.58 (floor 97.08) before the text baseline fix, ink overlap 79.67 to 94.24, images 1, no reports
    {"document/flattened.psd", 99.50}, // measured 100.00, images 1, no reports
    {"document/flattened_bg.psd", 99.50}, // measured 100.00, images 1, no reports
    {"document/foreground_background_color.psd", 99.50}, // measured 100.00, images 2, no reports
    {"document/frame_ellipse.psd", 99.50}, // measured 100.00, images 1, no reports
    {"document/frame_hidden.psd", 99.50}, // measured 100.00, images 1, no reports
    {"document/frame_inside_artboard.psd", 99.50}, // measured 100.00, images 0, no reports
    {"document/frame_overlapping_canvas_edge.psd", 99.50}, // measured 100.00, images 1, no reports
    {"document/frame_rect.psd", 99.50}, // measured 100.00, images 1, no reports
    {"document/frame_two.psd", 99.50}, // measured 100.00, images 1, no reports
    {"document/guides.psd", 99.50}, // measured 100.00, images 1, no reports
    {"document/guides_grid.psd", 99.50}, // measured 100.00, images 1, no reports
    {"document/guides_hv.psd", 99.50}, // measured 100.00, images 2, no reports
    {"document/guides_multiple.psd", 99.50}, // measured 100.00, images 1, no reports
    {"document/high_resolution.psd", 94.79}, // measured 95.29, images 1, no reports
    {"document/icc_adobe_rgb.psd", 99.50}, // measured 100.00, images 2, no reports
    {"document/icc_none.psd", 99.50}, // measured 100.00, images 2, no reports
    {"document/icc_prophoto_rgb.psd", 99.50}, // measured 100.00, images 2, no reports
    {"document/icc_srgb.psd", 99.50}, // measured 100.00, images 2, no reports
    {"document/pixel_aspect_nonsquare.psd", 99.50}, // measured 100.00, images 2, no reports
    {"document/resolution_150dpi.psd", 95.60}, // measured 96.10, 97.03 (floor 96.53) before the text baseline fix, ink overlap 80.74 to 93.71, images 1, no reports
    {"document/resolution_600dpi.psd", 89.13}, // measured 89.63, images 1, no reports
    {"document/resolution_96dpi.psd", 99.50}, // measured 100.00, images 2, no reports
    {"canvas/1024.psd", 99.50}, // measured 100.00, images 2, no reports
    {"canvas/1x1.psd", 99.50}, // measured 100.00, images 1, no reports
    {"canvas/1x1_rgb.psd", 99.50}, // measured 100.00, images 2, no reports
    {"canvas/4000.psd", 99.50}, // measured 100.00, images 2, no reports
    {"canvas/4000x3000.psd", 99.50}, // measured 100.00, images 2, no reports
    {"canvas/512.psd", 99.50}, // measured 100.00, images 2, no reports
    {"canvas/landscape.psd", 96.85}, // measured 97.35, 98.17 (floor 97.67) before the text baseline fix, ink overlap 87.06 to 91.40, images 1, no reports
    {"canvas/large.psd", 96.07}, // measured 96.57, images 1, no reports
    {"canvas/no_background.psd", 99.50}, // measured 100.00, images 1, no reports
    {"canvas/portrait.psd", 94.45}, // measured 94.95, 96.39 (floor 95.89) before the text baseline fix, ink overlap 88.03 to 92.37, images 1, no reports
    {"canvas/purple_bg.psd", 99.50}, // measured 100.00, images 1, no reports
    {"canvas/tall.psd", 99.50}, // measured 100.00, images 2, no reports
    {"canvas/transparent.psd", 99.50}, // measured 100.00, images 1, no reports
    {"canvas/transparent_background.psd", 99.50}, // measured 100.00, images 1, no reports
    {"canvas/wide.psd", 99.50}, // measured 100.00, images 2, no reports
    {"misc/complex_layout.psd", 99.46}, // measured 99.96, images 2, no reports
    {"misc/mixed_text_shape_raster.psd", 99.37}, // measured 99.87, images 2, no reports
    {"misc/normal_content.psd", 99.50}, // measured 100.00, images 2, no reports
};

void tst_SlintGuardDocument::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/document/guides.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
    m_report = qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT");
}

// The table covers every file of document/, canvas/ and misc/
void tst_SlintGuardDocument::coverage()
{
    QStringList onDisk;
    for (const QString &dir : { u"document"_s, u"canvas"_s, u"misc"_s }) {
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

void tst_SlintGuardDocument::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_SlintGuardDocument::guard()
{
    QFETCH(QString, file);
    QFETCH(double, floor);

    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    SlintCapture::Score s = SlintCapture::exportScore(psd, tmp.path());
    QVERIFY2(s.exported, qPrintable(s.log));

    // Nothing is baked: only the allowed kinds of images are written
    const QStringList unallowed = SlintCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer (image layer, linked image, pattern, LUT/weight, merged, export hint): "_s
                        + unallowed.join(u", "_s)));

    const QString skip = SlintCapture::skipReason(m_root);
    if (skip.isEmpty()) {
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
    if (m_report || floor <= 0)
        return;
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(s.score).arg(floor)));
}

QTEST_MAIN(tst_SlintGuardDocument)
#include "tst_psdexporter_slint_guard_document.moc"
