// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

// Guard for the blending option "Transparency Shapes Layer" (additional layer
// info 'tsly'). psd-zoo layer/transparency_shapes_layer.psd stores tsly = 0 on
// a layer with a 75% multiply drop shadow and "Layer Knocks Out Drop Shadow":
// Photoshop then uses the full canvas as the effect shape, the knockout hides
// the shadow everywhere, and the Photoshop-merged composite ("Image Data")
// shows the orange square on pure white. QPsdView used to build the shadow
// and the knockout from the layer alpha and drew a grey shadow there
// (96.37% similarity). A layer without tsly (effect/drop_shadow.psd) must keep
// its shadow.
//
// Ground truth is only the Image Data stored in each Photoshop-authored file.

#include <QtTest/QtTest>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <tuple>

using namespace Qt::Literals::StringLiterals;

class tst_TransparencyShapes : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void decodedFlag();
    void knockedOutShadowHidden();
    void shadowWithoutTslyKept();

private:
    QString zooFile(const char *file) const { return m_zoo.filePath(QString::fromLatin1(file)); }
    QDir m_zoo;
};

static QList<const QPsdAbstractLayerItem *> layerItems(const QPsdWidgetTreeItemModel &model,
                                                        const QModelIndex &parent = {})
{
    QList<const QPsdAbstractLayerItem *> ret;
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *item = model.layerItem(index))
            ret.append(item);
        ret.append(layerItems(model, index));
    }
    return ret;
}

static bool isWhite(QRgb p)
{
    return qAlpha(p) == 255 && qRed(p) == 255 && qGreen(p) == 255 && qBlue(p) == 255;
}

static QRgb overWhite(QRgb p)
{
    const int a = qAlpha(p);
    return qRgb((qRed(p) * a + 255 * (255 - a)) / 255,
                (qGreen(p) * a + 255 * (255 - a)) / 255,
                (qBlue(p) * a + 255 * (255 - a)) / 255);
}

static QImage renderPsdView(const QPsdParser &parser)
{
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const QSize canvasSize = model.size();
    if (canvasSize.isEmpty())
        return QImage();

    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    view.render(&painter);
    painter.end();
    return rendered;
}

// The Photoshop-merged composite, prepared like tst_image_data_to_image does.
static QImage compositeImage(const QPsdParser &parser)
{
    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());
        if (!parser.layerAndMaskInformation().hasMergedAlpha())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    if (!image.isNull() && image.format() != QImage::Format_ARGB32)
        image = image.convertToFormat(QImage::Format_ARGB32);
    return image;
}

// Same metric as tst_psdexporter_similarity (compareImages).
static double compareImages(const QImage &img1, const QImage &img2)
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

void tst_TransparencyShapes::initTestCase()
{
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/layer/transparency_shapes_layer.psd");
    if (probe.isEmpty() || !QFile::exists(probe))
        QSKIP("psd-zoo submodule is not available");
    QDir root(QFileInfo(probe).absolutePath());
    QVERIFY(root.cdUp());
    m_zoo = root;
    QVERIFY(QFile::exists(zooFile("effect/drop_shadow.psd")));
}

void tst_TransparencyShapes::decodedFlag()
{
    {
        QPsdParser parser;
        parser.load(zooFile("layer/transparency_shapes_layer.psd"));
        QPsdWidgetTreeItemModel model;
        model.fromParser(parser);
        int off = 0;
        for (const auto *item : layerItems(model)) {
            const auto ali = item->record().additionalLayerInformation();
            if (ali.contains("tsly") && !item->transparencyShapesLayer())
                ++off;
        }
        QCOMPARE(off, 1);
    }
    {
        QPsdParser parser;
        parser.load(zooFile("effect/drop_shadow.psd"));
        QPsdWidgetTreeItemModel model;
        model.fromParser(parser);
        const auto items = layerItems(model);
        QVERIFY(!items.isEmpty());
        for (const auto *item : items)
            QVERIFY2(item->transparencyShapesLayer(), qPrintable(item->name()));
    }
}

void tst_TransparencyShapes::knockedOutShadowHidden()
{
    QPsdParser parser;
    parser.load(zooFile("layer/transparency_shapes_layer.psd"));
    const QImage composite = compositeImage(parser);
    QVERIFY(!composite.isNull());
    const QImage rendered = renderPsdView(parser);
    QCOMPARE(rendered.size(), composite.size());

    // Where the shadow used to be drawn, the composite is white
    for (const QPoint pt : {QPoint(100, 172), QPoint(29, 100), QPoint(171, 100), QPoint(28, 172)}) {
        QVERIFY2(isWhite(composite.pixel(pt)), qPrintable(u"composite not white at %1,%2"_s.arg(pt.x()).arg(pt.y())));
        const QRgb p = overWhite(rendered.pixel(pt));
        QVERIFY2(qRed(p) == 255 && qGreen(p) == 255 && qBlue(p) == 255,
                 qPrintable(u"rendered #%1 at %2,%3"_s.arg(p & 0xffffff, 6, 16, QChar(u'0')).arg(pt.x()).arg(pt.y())));
    }

    const double score = compareImages(rendered, composite);
    qInfo("layer/transparency_shapes_layer.psd: %.3f%%", score);
    QVERIFY2(score >= 99.9, qPrintable(u"similarity %1 < 99.9"_s.arg(score, 0, 'f', 3)));
}

void tst_TransparencyShapes::shadowWithoutTslyKept()
{
    QPsdParser parser;
    parser.load(zooFile("effect/drop_shadow.psd"));
    const QImage composite = compositeImage(parser);
    QVERIFY(!composite.isNull());
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);

    // The shadow: composite pixels outside every layer with effects that are
    // clearly darker than white
    QRect layerRects;
    for (const auto *item : layerItems(model)) {
        if (!item->dropShadow().isEmpty())
            layerRects |= item->rect();
    }
    QVERIFY(!layerRects.isEmpty());

    const QImage rendered = renderPsdView(parser);
    QCOMPARE(rendered.size(), composite.size());
    int shadowPixels = 0;
    int matched = 0;
    for (int y = 0; y < composite.height(); ++y) {
        for (int x = 0; x < composite.width(); ++x) {
            if (layerRects.contains(x, y))
                continue;
            const QRgb c = overWhite(composite.pixel(x, y));
            if (qGray(c) > 200)
                continue;
            ++shadowPixels;
            const QRgb r = overWhite(rendered.pixel(x, y));
            if (qAbs(qGray(r) - qGray(c)) <= 16)
                ++matched;
        }
    }
    QVERIFY2(shadowPixels > 100, qPrintable(u"only %1 shadow pixels in the composite"_s.arg(shadowPixels)));
    QVERIFY2(matched * 100 >= shadowPixels * 95,
             qPrintable(u"%1 of %2 shadow pixels drawn"_s.arg(matched).arg(shadowPixels)));
    const double score = compareImages(rendered, composite);
    qInfo("effect/drop_shadow.psd: %.3f%%", score);
    QVERIFY2(score >= 99.9, qPrintable(u"similarity %1 < 99.9"_s.arg(score, 0, 'f', 3)));
}

QTEST_MAIN(tst_TransparencyShapes)
#include "tst_transparencyshapes.moc"
