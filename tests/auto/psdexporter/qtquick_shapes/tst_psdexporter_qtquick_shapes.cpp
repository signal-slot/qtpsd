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

using namespace Qt::StringLiterals;

// Same metric as tst_psdexporter_similarity.cpp (and so as
// scripts/measure_exporter_similarity.sh); copied so the scores match.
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

// Guard suite: the QtQuick export of every psd-zoo shape file, rendered
// offscreen in-process, must not score worse than today against the
// Photoshop-merged Image Data stored in the same file (decoded by qtpsd).
// Floors are percentages, set about 2 points under the measured score; the
// floors are regression guards, not quality targets.
class tst_QtQuickShapes : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void score_data();
    void score();

private:
    QString m_zoo;
};

void tst_QtQuickShapes::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/shape");
    if (!QFileInfo::exists(m_zoo + "/rect_full.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickShapes::score_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<double>("floor");
    // name, floor (percent). Every row is floored at 96.5-98.5, just under its
    // measured score, so a regression shows up (the ellipse rows included).
    // stroke_pattern_angle (about 15.4, floor 13.4) is the one weak row left:
    // the pattern stroke on shape layers is not exported correctly yet, and
    // qtquick-stroke-pattern-shape is fixing it. Its floor only guards against
    // getting worse and should be raised once that fix lands.
    QTest::newRow("circle") << u"circle"_s << 98.0;
    QTest::newRow("ellipse") << u"ellipse"_s << 98.0;
    QTest::newRow("ellipse_tall") << u"ellipse_tall"_s << 98.5;
    QTest::newRow("ellipse_wide") << u"ellipse_wide"_s << 98.5;
    QTest::newRow("gradient_fill") << u"gradient_fill"_s << 98.0;
    QTest::newRow("gradient_fill_perceptual") << u"gradient_fill_perceptual"_s << 96.5;
    QTest::newRow("gradient_fill_stripes") << u"gradient_fill_stripes"_s << 98.0;
    QTest::newRow("multiple_on_layer") << u"multiple_on_layer"_s << 98.0;
    QTest::newRow("multiple_paths") << u"multiple_paths"_s << 98.0;
    QTest::newRow("no_fill") << u"no_fill"_s << 98.0;
    QTest::newRow("path_bezier") << u"path_bezier"_s << 98.0;
    QTest::newRow("pattern_fill_angle") << u"pattern_fill_angle"_s << 98.5;
    QTest::newRow("rect_full") << u"rect_full"_s << 98.0;
    QTest::newRow("rect_small") << u"rect_small"_s << 98.0;
    QTest::newRow("saved_path") << u"saved_path"_s << 98.0;
    QTest::newRow("square") << u"square"_s << 98.0;
    QTest::newRow("stroke_gradient") << u"stroke_gradient"_s << 98.5;
    QTest::newRow("stroke_gradient_perceptual") << u"stroke_gradient_perceptual"_s << 98.5;
    QTest::newRow("stroke_pattern_angle") << u"stroke_pattern_angle"_s << 13.4;
}

void tst_QtQuickShapes::score()
{
    QFETCH(QString, psd);
    QFETCH(double, floor);

    const QString psdPath = m_zoo + "/" + psd + ".psd";
    QVERIFY2(QFileInfo::exists(psdPath), qPrintable(psdPath));

    QImage expected;
    {
        QPsdParser parser;
        parser.load(psdPath);
        expected = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                              parser.colorModeData(), parser.iccProfile());
    }
    QVERIFY2(!expected.isNull(), "Image Data could not be decoded");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psdPath);
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = model.size();
        auto exporter = QPsdExporterPlugin::plugin("QtQuick");
        QVERIFY(exporter);
        QVERIFY(exporter->exportTo(&model, out.path(), config));
    }

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(out.filePath("MainWindow.ui.qml")));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    view.setColor(Qt::white);
    view.resize(expected.size());
    view.show();
    QTRY_VERIFY(view.isExposed());
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        QSKIP("Cannot grab the QML window in this environment");
    QImage rendered(expected.size(), QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    {
        QPainter p(&rendered);
        p.drawImage(0, 0, grabbed);
    }

    const double score = compareImages(expected, rendered);
    qInfo().noquote() << psd << "score" << QString::number(score, 'f', 2) << "floor" << floor;
    QVERIFY2(score >= floor, qPrintable(u"%1: score %2 < floor %3"_s
                                            .arg(psd).arg(score, 0, 'f', 2).arg(floor, 0, 'f', 1)));
}

QTEST_MAIN(tst_QtQuickShapes)
#include "tst_psdexporter_qtquick_shapes.moc"
