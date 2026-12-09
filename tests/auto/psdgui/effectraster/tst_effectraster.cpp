// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtCore/QCborMap>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdGui/private/qpsdeffectraster_p.h>

#include <tuple>

using namespace Qt::StringLiterals;

class tst_EffectRaster : public QObject
{
    Q_OBJECT
private slots:
    void emptyRecordsLeaveImage();
    void innerGlowEdgeAndCenter();
    void satinFollowsCoverage();
    void zooComposite_data();
    void zooComposite();
};

// An opaque red square of `size` with a transparent border of `border`
static QImage squareImage(int size, int border)
{
    QImage image(size, size, QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.fillRect(border, border, size - 2 * border, size - 2 * border, QColor(255, 0, 0));
    return image;
}

void tst_EffectRaster::emptyRecordsLeaveImage()
{
    const QImage image = squareImage(16, 3);
    const QImage out = QtPsdGui::applyInnerEffects(image, {}, {});
    QCOMPARE(out.format(), QImage::Format_ARGB32);
    QCOMPARE(out, image);
    QVERIFY(QtPsdGui::satinImage(image, {}).isNull());
    QVERIFY(QtPsdGui::innerGlowImage(image, {}).isNull());
}

void tst_EffectRaster::innerGlowEdgeAndCenter()
{
    const QImage image = squareImage(41, 0);
    QCborMap glow;
    glow.insert(u"color"_s, u"#ffffff"_s);
    glow.insert(u"opacity"_s, 1.0);
    glow.insert(u"mode"_s, u"norm"_s);
    glow.insert(u"size"_s, 10.0);

    // Edge glow: white at the border, none in the middle
    glow.insert(u"center"_s, false);
    QImage out = QtPsdGui::applyInnerEffects(image, {}, glow);
    QCOMPARE(out.size(), image.size());
    QVERIFY(qGreen(out.pixel(0, 20)) > 150);
    QCOMPARE(out.pixel(20, 20), qRgb(255, 0, 0));
    QCOMPARE(qAlpha(out.pixel(20, 20)), 255);

    // Center glow: the reverse; Photoshop's centre source still has about
    // half strength on the edge (see tst_innerglow)
    glow.insert(u"center"_s, true);
    out = QtPsdGui::applyInnerEffects(image, {}, glow);
    QVERIFY(qGreen(out.pixel(0, 20)) < 160);
    QVERIFY(qGreen(out.pixel(0, 20)) < qGreen(out.pixel(5, 20)));
    QCOMPARE(out.pixel(20, 20), qRgb(255, 255, 255));

    // The glow never leaves the coverage
    const QImage inset = squareImage(41, 5);
    out = QtPsdGui::applyInnerEffects(inset, {}, glow);
    QCOMPARE(qAlpha(out.pixel(2, 20)), 0);
}

void tst_EffectRaster::satinFollowsCoverage()
{
    const QImage image = squareImage(40, 4);
    QCborMap satin;
    satin.insert(u"color"_s, u"#000000"_s);
    satin.insert(u"opacity"_s, 1.0);
    satin.insert(u"mode"_s, u"norm"_s);
    satin.insert(u"angle"_s, 0.0);
    satin.insert(u"distance"_s, 4.0);
    satin.insert(u"size"_s, 2.0);
    satin.insert(u"invert"_s, false);

    // A horizontal offset darkens the left and right edges, not the middle
    const QVector<float> field = QtPsdGui::satinField(image, satin);
    QCOMPARE(field.size(), 40 * 40);
    QVERIFY(field[20 * 40 + 5] > 0.3f);
    QVERIFY(field[20 * 40 + 34] > 0.3f);
    QCOMPARE(field[20 * 40 + 20], 0.0f);

    const QImage fx = QtPsdGui::satinImage(image, satin);
    QCOMPARE(fx.size(), image.size());
    QCOMPARE(qAlpha(fx.pixel(1, 20)), 0); // outside the coverage

    satin.insert(u"invert"_s, true);
    const QImage out = QtPsdGui::applyInnerEffects(image, satin, {});
    QCOMPARE(out.pixel(20, 20), qRgb(0, 0, 0));
    QCOMPARE(qAlpha(out.pixel(1, 20)), 0);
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

// Same metric as tst_psdexporter_similarity and tst_newzoofloor (compareImages).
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
    double totalDiff = 0.0;
    qint64 pixelsWithContent = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const QRgb p1 = a.pixel(x, y);
            const QRgb p2 = b.pixel(x, y);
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
                        d = qMin(d, pixelDist(p1, b.pixel(nx, ny)));
                        d = qMin(d, pixelDist(a.pixel(nx, ny), p2));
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

// Layers of the model, bottom-most first (the model lists the top-most layer
// first, as Photoshop's Layers panel does)
static void collectLayers(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent,
                          QList<const QPsdAbstractLayerItem *> *out)
{
    for (int row = model.rowCount(parent) - 1; row >= 0; --row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item || !item->isVisible())
            continue;
        if (item->type() == QPsdAbstractLayerItem::Folder)
            collectLayers(model, index, out);
        else
            out->append(item);
    }
}

void tst_EffectRaster::zooComposite_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");

    // Floors are the scores measured on Linux (offscreen) rounded down, minus
    // about 1.0 point. Without the inner effects the same composites score
    // 12.861 (satin) and 15.303 (inner_glow_center).
    QTest::newRow("satin") << u"effect/satin.psd"_s << 99.0; // 99.948
    QTest::newRow("inner_glow_center") << u"effect/inner_glow_center.psd"_s << 93.0; // 94.268
}

// Composite every visible layer's raster, with satin and inner glow applied
// by the PsdGui helpers in layer coordinates, at the layer position with
// the layer opacity and normal blending, over a transparent canvas, the way
// QPsdView stacks raster layers, and compare with Photoshop's Image Data.
void tst_EffectRaster::zooComposite()
{
    QFETCH(QString, file);
    QFETCH(double, floor);

    const QString path = QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule is not available");

    QPsdParser parser;
    parser.load(path);
    QPsdGuiLayerTreeItemModel model;
    model.fromParser(parser);

    const QImage expected = compositeImage(parser);
    QVERIFY(!expected.isNull());

    QList<const QPsdAbstractLayerItem *> layers;
    collectLayers(model, {}, &layers);
    QVERIFY(!layers.isEmpty());

    auto render = [&](bool withEffects) {
        QImage canvas(expected.size(), QImage::Format_ARGB32_Premultiplied);
        canvas.fill(Qt::transparent);
        QPainter p(&canvas);
        int effectLayers = 0;
        for (const auto *layer : std::as_const(layers)) {
            QImage image = layer->image();
            if (image.isNull())
                continue;
            if (withEffects && (!layer->satin().isEmpty() || !layer->innerGlow().isEmpty())) {
                image = QtPsdGui::applyInnerEffects(image, layer->satin(), layer->innerGlow());
                ++effectLayers;
            }
            p.setOpacity(layer->opacity());
            p.drawImage(layer->rect().topLeft(), image);
        }
        p.end();
        return std::make_pair(canvas.convertToFormat(QImage::Format_ARGB32), effectLayers);
    };

    const auto [withFx, effectLayers] = render(true);
    QVERIFY2(effectLayers > 0, "the file has no satin or inner glow layer");
    const double score = compareImages(withFx, expected);
    const double scoreWithout = compareImages(render(false).first, expected);
    qInfo("%s: %.3f with inner effects, %.3f without", qPrintable(file), score, scoreWithout);
    QVERIFY2(score >= floor,
             qPrintable(u"%1 scored %2, floor %3"_s.arg(file).arg(score, 0, 'f', 3).arg(floor)));
    QVERIFY2(score > scoreWithout,
             qPrintable(u"%1: the effects do not improve the score (%2 vs %3)"_s
                            .arg(file).arg(score, 0, 'f', 3).arg(scoreWithout, 0, 'f', 3)));
}

QTEST_MAIN(tst_EffectRaster)
#include "tst_effectraster.moc"
