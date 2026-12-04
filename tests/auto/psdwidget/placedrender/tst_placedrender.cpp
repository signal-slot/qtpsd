// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <cmath>
#include <tuple>

using namespace Qt::Literals::StringLiterals;

// Placed / linked / smart-object / warped ag-psd files must not render blank:
// QPsdView has to show the layer pixels Photoshop stored, matching Image Data.
class tst_PlacedRender : public QObject
{
    Q_OBJECT
private slots:
    void render_data();
    void render();

private:
    static double compareImages(const QImage &img1, const QImage &img2);
    static QImage renderPsdView(const QString &filePath);
    static QImage imageData(const QString &filePath);
    static QImage layerComposite(const QString &filePath);
};

double tst_PlacedRender::compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return 0.0;
    QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    QImage b = img2.convertToFormat(QImage::Format_ARGB32);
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

QImage tst_PlacedRender::renderPsdView(const QString &filePath)
{
    QPsdParser parser;
    parser.load(filePath);

    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);

    QPsdView view;
    const QSize canvasSize = model.size();
    if (canvasSize.isEmpty())
        return QImage();

    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    view.render(&painter);
    return rendered;
}

QImage tst_PlacedRender::imageData(const QString &filePath)
{
    QPsdParser parser;
    parser.load(filePath);
    const auto data = parser.imageData();
    if (data.width() <= 0 || data.height() <= 0)
        return QImage();
    return QtPsdGui::imageDataToImage(data, parser.fileHeader(), parser.colorModeData(), parser.iccProfile());
}

// Reference built from the layer pixels Photoshop stored (visible, normal
// blend, opacity only): used where the merged Image Data is unusable.
QImage tst_PlacedRender::layerComposite(const QString &filePath)
{
    QPsdParser parser;
    parser.load(filePath);
    const auto header = parser.fileHeader();
    QImage out(header.width(), header.height(), QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    QPainter p(&out);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &r : records) {
        if (r.isVisible() || r.imageData().width() <= 0) // isVisible() is the "hidden" flag
            continue;
        p.setOpacity(r.opacity() / 255.0);
        p.drawImage(r.rect().topLeft(),
                    QtPsdGui::imageDataToImage(r.imageData(), header, parser.colorModeData()));
    }
    return out;
}

void tst_PlacedRender::render_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<bool>("compositeUsable");
    const QString root = QFINDTESTDATA("../../3rdparty/ag-psd/test/");
    if (root.isEmpty())
        QSKIP("ag-psd submodule not checked out");
    // The merged Image Data of these files is a flat black/white placeholder
    // (extracted smart-object documents, smart-filter files saved without a
    // refreshed composite), so the render is judged against the layer pixels.
    const char *layerRef[] = {
        "read/mesh-transform/Layer 1.psd",
        "read/placed-transform/Layer 1.psd",
        "read/linked-layers/src.psd",
        "read/smart-filter/src.psd",
        "read-write/smart-filters/src.psd",
        "read-write/smart-filters/expected.psd",
    };
    for (const char *f : layerRef)
        QTest::newRow(f) << root + QLatin1StringView(f) << false;
    // Usable composite: judged against Image Data.
    QTest::newRow("read/gradient-overlay/src.psd")
        << root + "read/gradient-overlay/src.psd"_L1 << true;
}

void tst_PlacedRender::render()
{
    QFETCH(QString, psd);
    QFETCH(bool, compositeUsable);
    QVERIFY(QFileInfo::exists(psd));

    const QImage view = renderPsdView(psd);
    QVERIFY(!view.isNull());

    int opaque = 0;
    for (int y = 0; y < view.height(); ++y)
        for (int x = 0; x < view.width(); ++x)
            if (qAlpha(view.pixel(x, y)) > 16)
                ++opaque;
    QVERIFY2(opaque > 0, "QPsdView rendered nothing");

    const QImage reference = compositeUsable ? imageData(psd) : layerComposite(psd);
    QVERIFY(!reference.isNull());
    QCOMPARE(view.size(), reference.size());

    const double score = compareImages(view, reference);
    qInfo() << QFileInfo(psd).fileName() << "score" << score;
    if (compositeUsable) {
        // The overlay gradient is rendered upside down; owned by the
        // gradient-layer item, not by placed/linked rendering.
        QEXPECT_FAIL("", "gradient overlay direction is handled by the gradient-layer item", Continue);
    }
    QVERIFY2(score >= 95.0, qPrintable(u"similarity %1 < 95"_s.arg(score)));
}

QTEST_MAIN(tst_PlacedRender)
#include "tst_placedrender.moc"
