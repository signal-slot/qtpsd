// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include <cmath>
#include <tuple>

// Guard for the QtQuick export of psd-zoo/fill: each Photoshop-authored file is
// exported, rendered offscreen and compared with the Photoshop-merged Image
// Data (decoded by qtpsd) using the perceptual metric of the similarity test.
// Thresholds are the measured score minus a small margin, so these only catch
// regressions; they are not a statement that the output is good.

// Same metric as tests/auto/psdexporter/similarity (percent).
static double compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull()) {
        return 0.0;
    }

    QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    QImage b = img2.convertToFormat(QImage::Format_ARGB32);
    if (a.isNull() || b.isNull()) {
        return 0.0;
    }

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        const int rr = (r * alpha + 255 * (255 - alpha)) / 255;
        const int gg = (g * alpha + 255 * (255 - alpha)) / 255;
        const int bb = (b * alpha + 255 * (255 - alpha)) / 255;
        return {rr, gg, bb};
    };

    auto rgbToHsv = [](int r, int g, int b) -> std::tuple<double, double, double> {
        const double rf = r / 255.0;
        const double gf = g / 255.0;
        const double bf = b / 255.0;

        const double cmax = qMax(qMax(rf, gf), bf);
        const double cmin = qMin(qMin(rf, gf), bf);
        const double diff = cmax - cmin;

        double h = 0.0;
        if (diff > 0.0) {
            if (cmax == rf) {
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            } else if (cmax == gf) {
                h = 60.0 * ((bf - rf) / diff + 2.0);
            } else {
                h = 60.0 * ((rf - gf) / diff + 4.0);
            }
        }
        if (h < 0.0) {
            h += 360.0;
        }

        const double s = cmax > 0.0 ? (diff / cmax) : 0.0;
        const double v = cmax;
        return {h, s, v};
    };

    // Perceptual distance between two composited pixels: HSV blend, but a
    // brightness-only gap counts on its own so a blank render over a flat
    // design cannot hide behind the weighting.
    auto pixelDist = [&](QRgb p1, QRgb p2) -> double {
        const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
        const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));

        const auto [h1, s1, v1] = rgbToHsv(cr1, cg1, cb1);
        const auto [h2, s2, v2] = rgbToHsv(cr2, cg2, cb2);

        double hDiff = qAbs(h1 - h2);
        if (hDiff > 180.0) {
            hDiff = 360.0 - hDiff;
        }
        hDiff /= 180.0;

        const double sDiff = qAbs(s1 - s2);
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

    // Distances below rampStart are invisible (anti-aliasing and hinting
    // noise); above rampFull the pixels read as entirely different colors.
    // In between, similarity degrades linearly instead of falling off a
    // hard threshold cliff, so slight tone shifts lose points gradually.
    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;
    auto ramp = [](double d) -> double {
        return qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0);
    };

    const int w = a.width();
    const int h = a.height();
    QList<const QRgb *> linesA(h), linesB(h);
    for (int y = 0; y < h; ++y) {
        linesA[y] = reinterpret_cast<const QRgb *>(a.scanLine(y));
        linesB[y] = reinterpret_cast<const QRgb *>(b.scanLine(y));
    }

    double totalDiff = 0.0;
    qint64 pixelsWithContent = 0;

    for (int y = 0; y < h; ++y) {
        const QRgb *lineA = linesA[y];
        const QRgb *lineB = linesB[y];

        for (int x = 0; x < w; ++x) {
            const QRgb p1 = lineA[x];
            const QRgb p2 = lineB[x];

            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));

            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 &&
                cr2 >= 250 && cg2 >= 250 && cb2 >= 250) {
                continue;
            }

            ++pixelsWithContent;

            double d = pixelDist(p1, p2);
            if (d > rampStart) {
                // Tolerate one-pixel misalignment (font hinting, rounding):
                // look for a better match in the 3x3 neighborhood, in both
                // directions so missing and extra content still count.
                for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                    const int ny = y + dy;
                    if (ny < 0 || ny >= h)
                        continue;
                    for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                        const int nx = x + dx;
                        if (nx < 0 || nx >= w || (dx == 0 && dy == 0))
                            continue;
                        d = qMin(d, pixelDist(p1, linesB[ny][nx]));
                        d = qMin(d, pixelDist(linesA[ny][nx], p2));
                    }
                }
            }

            totalDiff += ramp(d);
        }
    }

    if (pixelsWithContent == 0) {
        return 100.0;
    }

    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

class tst_QtQuickFills : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void fills_data();
    void fills();

private:
    QString m_zoo;
};

void tst_QtQuickFills::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/fill");
    if (!QFileInfo::exists(m_zoo + "/solid_color_fill.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickFills::fills_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<double>("minimum");

    // name, minimum score in percent (measured - ~2 points).
    QTest::newRow("gradient_angle") << u"gradient_angle"_s << 98.0;
    // Qt Quick has no diamond gradient: the fill is left out and reported
    // (no-rasterization policy, see qtquick_fills_policy), so no floor
    QTest::newRow("gradient_diamond") << u"gradient_diamond"_s << 0.0;
    QTest::newRow("gradient_dither") << u"gradient_dither"_s << 98.0;
    QTest::newRow("gradient_interp_all_stacked") << u"gradient_interp_all_stacked"_s << 98.0;
    QTest::newRow("gradient_interp_classic") << u"gradient_interp_classic"_s << 98.0;
    QTest::newRow("gradient_interp_classic_midpoint") << u"gradient_interp_classic_midpoint"_s << 98.0;
    QTest::newRow("gradient_interp_linear") << u"gradient_interp_linear"_s << 98.0;
    QTest::newRow("gradient_interp_linear_reverse_dither") << u"gradient_interp_linear_reverse_dither"_s << 98.0;
    QTest::newRow("gradient_interp_perceptual") << u"gradient_interp_perceptual"_s << 98.0;
    QTest::newRow("gradient_interp_perceptual_angle") << u"gradient_interp_perceptual_angle"_s << 98.0;
    // Qt Quick has no diamond gradient: the fill is left out and reported
    // (no-rasterization policy, see qtquick_fills_policy), so no floor
    QTest::newRow("gradient_interp_perceptual_diamond") << u"gradient_interp_perceptual_diamond"_s << 0.0;
    QTest::newRow("gradient_interp_perceptual_radial") << u"gradient_interp_perceptual_radial"_s << 98.0;
    QTest::newRow("gradient_interp_perceptual_reflected") << u"gradient_interp_perceptual_reflected"_s << 98.0;
    QTest::newRow("gradient_interp_perceptual_scale_offset") << u"gradient_interp_perceptual_scale_offset"_s << 98.0;
    QTest::newRow("gradient_interp_smooth") << u"gradient_interp_smooth"_s << 98.0;
    QTest::newRow("gradient_interp_smooth_transparency") << u"gradient_interp_smooth_transparency"_s << 98.0;
    QTest::newRow("gradient_interp_stripes") << u"gradient_interp_stripes"_s << 98.0;
    QTest::newRow("gradient_interp_stripes_five") << u"gradient_interp_stripes_five"_s << 98.0;
    QTest::newRow("gradient_interp_stripes_radial") << u"gradient_interp_stripes_radial"_s << 98.0;
    QTest::newRow("gradient_linear") << u"gradient_linear"_s << 98.0;
    QTest::newRow("gradient_opacity_stops") << u"gradient_opacity_stops"_s << 98.0;
    QTest::newRow("gradient_radial") << u"gradient_radial"_s << 98.0;
    QTest::newRow("gradient_reflected") << u"gradient_reflected"_s << 98.0;
    QTest::newRow("gradient_three_stops") << u"gradient_three_stops"_s << 98.0;
    QTest::newRow("multiple_solid_colors") << u"multiple_solid_colors"_s << 98.0;
    QTest::newRow("opacity") << u"opacity"_s << 98.0;
    QTest::newRow("opacity_1") << u"opacity_1"_s << 98.0;
    QTest::newRow("pattern") << u"pattern"_s << 98.0;
    QTest::newRow("pattern_angle_0") << u"pattern_angle_0"_s << 98.0;
    QTest::newRow("pattern_angle_30") << u"pattern_angle_30"_s << 98.0;
    QTest::newRow("pattern_angle_45_scale_50") << u"pattern_angle_45_scale_50"_s << 98.0;
    QTest::newRow("pattern_angle_negative_scale_200") << u"pattern_angle_negative_scale_200"_s << 98.0;
    QTest::newRow("solid_color_fill") << u"solid_color_fill"_s << 98.0;
    QTest::newRow("vs_opacity") << u"vs_opacity"_s << 98.0;
}

void tst_QtQuickFills::fills()
{
    QFETCH(QString, name);
    QFETCH(double, minimum);

    const QString psdPath = m_zoo + "/" + name + ".psd";
    QVERIFY2(QFileInfo::exists(psdPath), qPrintable(psdPath));

    QImage truth;
    {
        QPsdParser parser;
        parser.load(psdPath);
        truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                           parser.colorModeData(), parser.iccProfile());
    }
    QVERIFY2(!truth.isNull(), "Image Data could not be decoded");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psdPath);
    QCOMPARE(model.size(), truth.size());

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    QVERIFY(exporter);
    const QString dir = out.filePath(name);
    QDir().mkpath(dir);
    QVERIFY(exporter->exportTo(&model, dir, config));

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    view.setColor(Qt::white);
    view.resize(truth.size());
    view.show();
    QTRY_VERIFY(view.isExposed());
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        QSKIP("Cannot grab the QML window in this environment");

    QImage rendered(truth.size(), QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    {
        QPainter p(&rendered);
        p.drawImage(0, 0, grabbed);
    }
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP"))
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/" + name + ".png");

    const double score = compareImages(truth, rendered);
    qInfo() << name << "score" << score;
    QVERIFY2(score >= minimum, qPrintable(QStringLiteral("%1 < %2").arg(score).arg(minimum)));
}

QTEST_MAIN(tst_QtQuickFills)
#include "tst_psdexporter_qtquick_fills.moc"
