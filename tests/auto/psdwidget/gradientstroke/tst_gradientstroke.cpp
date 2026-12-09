// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <cmath>
#include <tuple>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

// psd-zoo shape/stroke_gradient*.psd: vector strokes filled with a gradient.
// The only truth is the Photoshop-merged composite (Image Data) in each file.
class tst_GradientStroke : public QObject
{
    Q_OBJECT
private slots:
    void classicStroke();
    void otherStrokes_data();
    void otherStrokes();
};

namespace {

struct Pair { QImage composite; QImage rendered; };

Pair load(const QString &name)
{
    Pair p;
    const QString psd = QFINDTESTDATA("../../3rdparty/psd-zoo/" + name);
    if (psd.isEmpty())
        return p;
    QPsdParser parser;
    parser.load(psd);
    p.composite = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                             parser.colorModeData(), parser.iccProfile())
                          .convertToFormat(QImage::Format_ARGB32);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const QSize size = model.size();
    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(size.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(size);
    view.setModel(&model);
    p.rendered = QImage(size, QImage::Format_ARGB32);
    p.rendered.fill(Qt::transparent);
    QPainter painter(&p.rendered);
    view.render(&painter);
    painter.end();
    return p;
}

// Same metric as tst_psdexporter_similarity (similarity).
static double similarity(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return 0.0;

    const QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    const QImage b = img2.convertToFormat(QImage::Format_ARGB32);

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        return {(r * alpha + 255 * (255 - alpha)) / 255,
                (g * alpha + 255 * (255 - alpha)) / 255,
                (b * alpha + 255 * (255 - alpha)) / 255};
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
            // Pick the dominant channel by index instead of comparing the values:
            // an exact float equality on converted colours is fragile.
            const int dominant = (rf >= gf && rf >= bf) ? 0 : ((gf >= bf) ? 1 : 2);
            if (dominant == 0)
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            else if (dominant == 1)
                h = 60.0 * ((bf - rf) / diff + 2.0);
            else
                h = 60.0 * ((rf - gf) / diff + 4.0);
        }
        if (h < 0.0)
            h += 360.0;
        return {h, cmax > 0.0 ? (diff / cmax) : 0.0, cmax};
    };

    auto pixelDist = [&](QRgb p1, QRgb p2) -> double {
        const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
        const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
        const auto [h1, s1, v1] = rgbToHsv(cr1, cg1, cb1);
        const auto [h2, s2, v2] = rgbToHsv(cr2, cg2, cb2);
        double hDiff = qAbs(h1 - h2);
        if (hDiff > 180.0)
            hDiff = 360.0 - hDiff;
        hDiff /= 180.0;
        const double sDiff = qAbs(s1 - s2);
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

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
        for (int x = 0; x < w; ++x) {
            const QRgb p1 = linesA[y][x];
            const QRgb p2 = linesB[y][x];
            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 && cr2 >= 250 && cg2 >= 250 && cb2 >= 250)
                continue;
            ++pixelsWithContent;
            double d = pixelDist(p1, p2);
            if (d > rampStart) {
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
    if (pixelsWithContent == 0)
        return 100.0;
    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

}

void tst_GradientStroke::classicStroke()
{
    const Pair p = load("shape/stroke_gradient.psd");
    if (p.composite.isNull())
        QSKIP("psd-zoo submodule not available");
    QCOMPARE(p.rendered.size(), p.composite.size());

    // Stroke pixels: strongly saturated pixels of the Photoshop composite
    // (the stroke is a red-to-green ramp).
    qint64 n = 0, black = 0;
    double redLeft = 0, greenLeft = 0, redRight = 0, greenRight = 0;
    qint64 nl = 0, nr = 0;
    const int midX = p.composite.width() / 2;
    for (int y = 0; y < p.composite.height(); ++y) {
        for (int x = 0; x < p.composite.width(); ++x) {
            const QRgb c = p.composite.pixel(x, y);
            if (qAlpha(c) < 255 || qMax(qRed(c), qGreen(c)) < 100 || qBlue(c) > 60)
                continue;
            ++n;
            const QRgb r = p.rendered.pixel(x, y);
            if (qMax(qRed(r), qMax(qGreen(r), qBlue(r))) < 64)
                ++black;
            if (x < midX) { redLeft += qRed(r); greenLeft += qGreen(r); ++nl; }
            else { redRight += qRed(r); greenRight += qGreen(r); ++nr; }
        }
    }
    const double sim = similarity(p.composite, p.rendered);
    const QString info = QStringLiteral("stroke=%1 black=%2 sim=%3").arg(n).arg(black).arg(sim);
    QVERIFY2(n > 500 && nl > 0 && nr > 0, qPrintable(info));
    QVERIFY2(black * 20 < n, qPrintable(info));
    // Direction as in the composite: compare which side is redder
    qint64 cl = 0, cr = 0;
    double cRedL = 0, cGreenL = 0, cRedR = 0, cGreenR = 0;
    for (int y = 0; y < p.composite.height(); ++y) {
        for (int x = 0; x < p.composite.width(); ++x) {
            const QRgb c = p.composite.pixel(x, y);
            if (qAlpha(c) < 255 || qMax(qRed(c), qGreen(c)) < 100 || qBlue(c) > 60)
                continue;
            if (x < midX) { cRedL += qRed(c); cGreenL += qGreen(c); ++cl; }
            else { cRedR += qRed(c); cGreenR += qGreen(c); ++cr; }
        }
    }
    const double compositeBias = (cRedL / cl - cGreenL / cl) - (cRedR / cr - cGreenR / cr);
    const double renderedBias = (redLeft / nl - greenLeft / nl) - (redRight / nr - greenRight / nr);
    QVERIFY2(compositeBias * renderedBias > 0 && qAbs(renderedBias) > qAbs(compositeBias) / 2,
             qPrintable(info + QStringLiteral(" bias c=%1 r=%2").arg(compositeBias).arg(renderedBias)));
    QVERIFY2(sim >= 99.0, qPrintable(info));
}

void tst_GradientStroke::otherStrokes_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("minSimilarity");
    QTest::newRow("perceptual") << "shape/stroke_gradient_perceptual.psd" << 99.0;
    QTest::newRow("stripes") << "effect/stroke_gradient_stripes.psd" << 99.0;
    QTest::newRow("smooth") << "effect/stroke_gradient_smooth.psd" << 99.0;
}

void tst_GradientStroke::otherStrokes()
{
    QFETCH(QString, file);
    QFETCH(double, minSimilarity);
    const Pair p = load(file);
    if (p.composite.isNull())
        QSKIP("psd-zoo submodule not available");
    QCOMPARE(p.rendered.size(), p.composite.size());
    const double sim = similarity(p.composite, p.rendered);
    QVERIFY2(sim >= minSimilarity, qPrintable(QString::number(sim)));
}

QTEST_MAIN(tst_GradientStroke)
#include "tst_gradientstroke.moc"
