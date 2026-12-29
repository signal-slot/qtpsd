// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include "slintcapture.h"

using namespace Qt::StringLiterals;

// Scored guard for the Slint export of the Photoshop-authored psd-zoo files of
// fill/ and shape/. Each file is exported, rendered with slint-viewer (FemtoVG,
// under xvfb-run) and scored against the Photoshop-merged Image Data of the
// file itself (shared/slintcapture.h).
// Per row: the export succeeds, images/ holds only allowed images, and the
// score is at or above the floor. Without the capture tools only the score
// part is skipped.
// Run with QTPSD_SLINT_REPORT=1 (and -maxwarnings 0, the PSD parser is noisy)
// to print every score and the reported unsupported attributes instead of
// asserting the floor.
class tst_SlintGuardFillsShapes : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void capture_data();
    void capture();

private:
    QString m_zoo;
    QTemporaryDir m_out;
    bool m_report = false;
};

struct Row { const char *file; double floor; };

// Floors are the measured score minus 0.5 (not below 0); the measured value is
// the lower of two runs with slint-viewer (FemtoVG). A floor of 0 only asserts
// that the file exports and renders.
static const Row rows[] = {
    {"fill/gradient_angle.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_diamond.psd", 0.00}, // measured 0.00; images 1; reported: Diamond Gradient: diamond gradient fill
    {"fill/gradient_dither.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_interp_all_stacked.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_interp_classic.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_interp_classic_midpoint.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_interp_linear.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_interp_linear_reverse_dither.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_interp_perceptual.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_interp_perceptual_angle.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_interp_perceptual_diamond.psd", 0.00}, // measured 0.28; images 1; reported: Gradient Fill 1: diamond gradient fill
    {"fill/gradient_interp_perceptual_radial.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_interp_perceptual_reflected.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_interp_perceptual_scale_offset.psd", 86.27}, // measured 86.77; images 1; reported: none
    {"fill/gradient_interp_smooth.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_interp_smooth_transparency.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_interp_stripes.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_interp_stripes_five.psd", 99.41}, // measured 99.91; images 1; reported: none
    {"fill/gradient_interp_stripes_radial.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_linear.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_opacity_stops.psd", 99.50}, // measured 100.00; images 0; reported: none
    {"fill/gradient_radial.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_reflected.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/gradient_three_stops.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"fill/multiple_solid_colors.psd", 99.50}, // measured 100.00; images 4; reported: none
    {"fill/opacity.psd", 99.50}, // measured 100.00; images 2; reported: none
    {"fill/opacity_1.psd", 99.50}, // measured 100.00; images 2; reported: none
    {"fill/pattern.psd", 0.00}, // measured 0.00; images 1; reported: Pattern Fill: pattern fill
    {"fill/pattern_angle_0.psd", 41.67}, // measured 42.17; images 1; reported: Pattern Fill 1: pattern fill
    {"fill/pattern_angle_30.psd", 57.99}, // measured 58.49; images 1; reported: Pattern Fill 1: pattern fill
    {"fill/pattern_angle_45_scale_50.psd", 87.34}, // measured 87.84; images 1; reported: Pattern Fill 1: pattern fill
    {"fill/pattern_angle_negative_scale_200.psd", 36.16}, // measured 36.66; images 1; reported: Pattern Fill 1: pattern fill
    {"fill/solid_color_fill.psd", 99.50}, // measured 100.00; images 2; reported: none
    {"fill/vs_opacity.psd", 99.50}, // measured 100.00; images 2; reported: none
    {"shape/circle.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"shape/ellipse.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"shape/ellipse_tall.psd", 99.46}, // measured 99.96; images 1; reported: none
    {"shape/ellipse_wide.psd", 99.49}, // measured 99.99; images 1; reported: none
    {"shape/gradient_fill.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"shape/gradient_fill_perceptual.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"shape/gradient_fill_stripes.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"shape/multiple_on_layer.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"shape/multiple_paths.psd", 99.50}, // measured 100.00; images 2; reported: none
    {"shape/no_fill.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"shape/path_bezier.psd", 99.50}, // measured 100.00; images 2; reported: none
    {"shape/pattern_fill_angle.psd", 59.37}, // measured 59.87; images 1; reported: Ellipse 1: pattern fill
    {"shape/rect_full.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"shape/rect_small.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"shape/saved_path.psd", 99.50}, // measured 100.00; images 2; reported: none
    {"shape/square.psd", 99.50}, // measured 100.00; images 1; reported: none
    {"shape/stroke_gradient.psd", 90.39}, // measured 90.89; images 1; reported: Gradient Stroke: gradient stroke
    {"shape/stroke_gradient_perceptual.psd", 72.29}, // measured 72.79; images 1; reported: Rectangle 1: gradient stroke
    {"shape/stroke_pattern_angle.psd", 14.71}, // measured 15.21; images 1; reported: none
    {"shape/vector_stroke.psd", 99.50}, // measured 100.00; images 1; reported: none
};

void tst_SlintGuardFillsShapes::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/fill/solid_color_fill.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
    QVERIFY(m_out.isValid());
    m_report = qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT");
}

// The table covers every file of the two directories
void tst_SlintGuardFillsShapes::coverage()
{
    QStringList onDisk;
    for (const QString &dir : { u"fill"_s, u"shape"_s }) {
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

void tst_SlintGuardFillsShapes::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_SlintGuardFillsShapes::capture()
{
    QFETCH(QString, file);
    QFETCH(double, floor);

    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");

    // Export and image policy need no capture tools
    const QString work = m_out.filePath(QString(file).replace(u'/', u'_'));
    SlintCapture::Score s = SlintCapture::exportScore(psd, work);
    QVERIFY2(s.exported, qPrintable(s.log));
    const QStringList unallowed = SlintCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer (image layer, linked image, pattern, LUT/weight, merged, export hint): "_s
                        + unallowed.join(u", "_s)));

    const QString skip = SlintCapture::skipReason(QStringLiteral(PROJECT_ROOT));
    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));
    SlintCapture::renderScore(&s, SlintCapture::decodeImageData(psd), work, QStringLiteral(PROJECT_ROOT));
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    // The floors are FemtoVG scores; the software renderer draws less
    QVERIFY2(!s.software, "document too large for the FemtoVG capture");

    if (m_report) {
        qInfo().noquote() << "SCORE" << file << QString::number(s.score, 'f', 2)
                          << "reports" << s.report.size() << "images" << s.imageCount;
        for (const QString &r : std::as_const(s.report))
            qInfo().noquote() << "UNSUPPORTED" << file << r;
        return;
    }
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(s.score).arg(floor)));
}

QTEST_MAIN(tst_SlintGuardFillsShapes)
#include "tst_psdexporter_slint_guard_fills_shapes.moc"
