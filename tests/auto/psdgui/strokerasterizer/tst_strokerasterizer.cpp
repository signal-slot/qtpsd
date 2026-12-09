// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdGui/private/qpsdpatternoverlay_p.h>
#include <QtPsdGui/private/qpsdstrokerasterizer_p.h>

using namespace Qt::StringLiterals;

namespace {

QPsdDescriptor descriptor(const QHash<QByteArray, QVariant> &data)
{
    QPsdDescriptor d;
    d.setData(data);
    return d;
}

QVariant psdEnum(const QByteArray &type, const QByteArray &value)
{
    QPsdEnum e;
    e.setType(type);
    e.setValue(value);
    return QVariant::fromValue(e);
}

QVariant unitFloat(const QByteArray &unit, double value)
{
    return QVariant::fromValue(QPsdUnitFloat(unit, value));
}

// The FrFX descriptor of an enabled, normal, fully opaque stroke
QHash<QByteArray, QVariant> strokeData(const QByteArray &position, int size)
{
    QHash<QByteArray, QVariant> h;
    h.insert("enab", true);
    h.insert("Sz  ", unitFloat("#Pxl", size));
    h.insert("Styl", psdEnum("FStl", position));
    h.insert("Md  ", psdEnum("BlnM", "Nrml"));
    h.insert("Opct", unitFloat("#Prc", 100));
    return h;
}

QPsdDescriptor solidStroke(const QByteArray &position, int size, const QColor &color)
{
    auto h = strokeData(position, size);
    h.insert("PntT", psdEnum("FrFl", "SClr"));
    h.insert("Clr ", QVariant::fromValue(color));
    return descriptor(h);
}

// Linear gradient from `from` (left) to `to` (right), Classic method
QPsdDescriptor gradientStroke(const QByteArray &position, int size,
                              const QColor &from, const QColor &to)
{
    auto stop = [](const QColor &c, int location) {
        QVariantMap m;
        m.insert(u"Clr "_s, QVariant::fromValue(c));
        m.insert(u"Lctn"_s, location);
        m.insert(u"Mdpn"_s, 50);
        return QVariant(m);
    };
    QHash<QByteArray, QVariant> grad;
    grad.insert("Clrs", QVariantList { stop(from, 0), stop(to, 4096) });

    auto h = strokeData(position, size);
    h.insert("PntT", psdEnum("FrFl", "GrFl"));
    h.insert("Angl", unitFloat("#Ang", 0));
    h.insert("Type", psdEnum("GrdT", "Lnr "));
    h.insert("Scl ", unitFloat("#Prc", 100));
    h.insert("Grad", QVariant::fromValue(descriptor(grad)));
    return descriptor(h);
}

QPsdDescriptor patternFill(qreal opacityPercent, qreal angle)
{
    QHash<QByteArray, QVariant> ptrn;
    ptrn.insert("Idnt", u"two-colors"_s);
    QHash<QByteArray, QVariant> h;
    h.insert("Md  ", psdEnum("BlnM", "Nrml"));
    h.insert("Opct", unitFloat("#Prc", opacityPercent));
    h.insert("Ptrn", QVariant::fromValue(descriptor(ptrn)));
    h.insert("Angl", unitFloat("#Ang", angle));
    h.insert("Scl ", unitFloat("#Prc", 100));
    return descriptor(h);
}

// The layer composited the way QPsdView paints it: the strokes outside the
// content, the content, the strokes inside it
QImage composite(const QPsdStrokeRasterizer::Strokes &strokes, const QImage &content,
                 const QRect &contentRect, const QSize &canvasSize)
{
    QImage canvas(canvasSize, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);
    QPainter p(&canvas);
    strokes.paintBehind(&p, 1.0);
    p.drawImage(contentRect.topLeft(), content);
    strokes.paintAbove(&p, 1.0);
    p.end();
    return canvas.convertToFormat(QImage::Format_ARGB32);
}

int channelDistance(QRgb a, QRgb b)
{
    return qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))),
                qAbs(qBlue(a) - qBlue(b)));
}

} // namespace

class tst_StrokeRasterizer : public QObject
{
    Q_OBJECT

private slots:
    void solidInsideStroke();
    void gradientOuterStroke();
    void patternLookup();
    void patternOverlayTiling();
    void patternOverlayOpacity();
    void patternOverlayAngle();
    void zooStrokeBands_data();
    void zooStrokeBands();
};

void tst_StrokeRasterizer::solidInsideStroke()
{
    QImage content(20, 20, QImage::Format_ARGB32);
    content.fill(QColor(255, 0, 0));
    const QRect contentRect(10, 10, 20, 20);
    QPsdBorder border(solidStroke("InsF", 3, QColor(0, 0, 255)));
    QCOMPARE(QPsdStrokeRasterizer::margin(border), 1);

    const QPsdStrokeRasterizer::Strokes strokes(content, contentRect, { &border }, 1.0);
    QCOMPARE(strokes.count(), 1);
    QCOMPARE(strokes.origin(), QPoint(9, 9));
    QCOMPARE(strokes.behind(0).size(), QSize(22, 22));

    const QImage canvas = composite(strokes, content, contentRect, QSize(40, 40));
    // nothing outside the content
    QCOMPARE(qAlpha(canvas.pixel(9, 20)), 0);
    QCOMPARE(qAlpha(canvas.pixel(20, 30)), 0);
    // a 3 px blue band inside every edge
    for (int d = 0; d < 3; ++d) {
        QCOMPARE(canvas.pixel(10 + d, 20), qRgb(0, 0, 255));
        QCOMPARE(canvas.pixel(29 - d, 20), qRgb(0, 0, 255));
        QCOMPARE(canvas.pixel(20, 10 + d), qRgb(0, 0, 255));
        QCOMPARE(canvas.pixel(20, 29 - d), qRgb(0, 0, 255));
    }
    // the content past the band
    QCOMPARE(canvas.pixel(13, 20), qRgb(255, 0, 0));
    QCOMPARE(canvas.pixel(26, 20), qRgb(255, 0, 0));
    QCOMPARE(canvas.pixel(20, 20), qRgb(255, 0, 0));
}

void tst_StrokeRasterizer::gradientOuterStroke()
{
    QImage content(20, 10, QImage::Format_ARGB32);
    content.fill(QColor(0, 255, 0));
    const QRect contentRect(10, 10, 20, 10);
    QPsdBorder border(gradientStroke("OutF", 4, Qt::black, Qt::white));
    QCOMPARE(border.fillType(), QPsdBorder::Gradient);
    QCOMPARE(QPsdStrokeRasterizer::margin(border), 5);

    const QPsdStrokeRasterizer::Strokes strokes(content, contentRect, { &border }, 1.0);
    QCOMPARE(strokes.count(), 1);
    QCOMPARE(strokes.origin(), QPoint(5, 5));
    // an outer stroke lies entirely behind the content
    const QImage &above = strokes.above(0);
    for (int y = 0; y < above.height(); ++y)
        for (int x = 0; x < above.width(); ++x)
            QCOMPARE(qAlpha(above.pixel(x, y)), 0);

    const QImage canvas = composite(strokes, content, contentRect, QSize(40, 30));
    // the content is untouched
    QCOMPARE(canvas.pixel(10, 15), qRgb(0, 255, 0));
    QCOMPARE(canvas.pixel(29, 15), qRgb(0, 255, 0));
    // the band is 4 px wide and opaque, beyond it nothing
    for (int d = 1; d <= 4; ++d) {
        QCOMPARE(qAlpha(canvas.pixel(10 - d, 15)), 255);
        QCOMPARE(qAlpha(canvas.pixel(29 + d, 15)), 255);
        QCOMPARE(qAlpha(canvas.pixel(20, 10 - d)), 255);
        QCOMPARE(qAlpha(canvas.pixel(20, 19 + d)), 255);
    }
    QCOMPARE(qAlpha(canvas.pixel(5, 15)), 0);
    QCOMPARE(qAlpha(canvas.pixel(34, 15)), 0);
    QCOMPARE(qAlpha(canvas.pixel(20, 5)), 0);

    // laid out over the content grown by the band (x 6..33): black at the
    // left, white at the right, mid gray in the middle
    QVERIFY2(qRed(canvas.pixel(6, 15)) < 20, qPrintable(QColor(canvas.pixel(6, 15)).name()));
    QVERIFY2(qRed(canvas.pixel(33, 15)) > 235, qPrintable(QColor(canvas.pixel(33, 15)).name()));
    const QRgb top = canvas.pixel(19, 8);
    QVERIFY2(qAbs(qRed(top) - 128) < 20, qPrintable(QColor(top).name()));
    QCOMPARE(qRed(top), qGreen(top));
    QCOMPARE(qGreen(top), qBlue(top));
}

void tst_StrokeRasterizer::patternLookup()
{
    // a pattern stroke takes its pattern from the lookup, tiled from the
    // document origin
    QImage pattern(2, 1, QImage::Format_ARGB32);
    pattern.setPixel(0, 0, qRgb(255, 0, 0));
    pattern.setPixel(1, 0, qRgb(0, 0, 255));

    auto h = strokeData("InsF", 2);
    h.insert("PntT", psdEnum("FrFl", "Ptrn"));
    QHash<QByteArray, QVariant> ptrn;
    ptrn.insert("Idnt", u"two-colors"_s);
    h.insert("Ptrn", QVariant::fromValue(descriptor(ptrn)));
    h.insert("Scl ", unitFloat("#Prc", 100));
    QPsdBorder border(descriptor(h));
    QCOMPARE(border.fillType(), QPsdBorder::Pattern);

    QStringList asked;
    const QPsdStrokeRasterizer::PatternLookup lookup = [&](const QString &id) {
        asked.append(id);
        return id == "two-colors"_L1 ? pattern : QImage();
    };

    QImage content(8, 8, QImage::Format_ARGB32);
    content.fill(Qt::white);
    const QRect contentRect(0, 0, 8, 8);
    const QPsdStrokeRasterizer::Strokes strokes(content, contentRect, { &border }, 1.0,
                                                lookup, QPoint(3, 0));
    QCOMPARE(asked, QStringList { u"two-colors"_s });
    const QImage canvas = composite(strokes, content, contentRect, QSize(8, 8));
    // item x + 3 is the document x: odd document columns are blue
    for (int x = 0; x < 8; ++x)
        QCOMPARE(canvas.pixel(x, 0), (x + 3) % 2 ? qRgb(0, 0, 255) : qRgb(255, 0, 0));
    QCOMPARE(canvas.pixel(4, 4), qRgb(255, 255, 255));

    // without a lookup the pattern stroke has no fill image and falls back
    // to the stroke color
    const QImage none = QPsdStrokeRasterizer::patternBuffer(border, {}, QPoint(), 4, 4);
    QVERIFY(none.isNull());
}

static QImage twoColorPattern()
{
    QImage pattern(2, 1, QImage::Format_ARGB32);
    pattern.setPixel(0, 0, qRgb(255, 0, 0));
    pattern.setPixel(1, 0, qRgb(0, 0, 255));
    return pattern;
}

void tst_StrokeRasterizer::patternOverlayTiling()
{
    QImage layer(6, 3, QImage::Format_ARGB32);
    layer.fill(Qt::white);
    layer.setPixel(5, 0, qRgba(0, 0, 0, 0));
    layer.setPixel(4, 1, qRgba(255, 255, 255, 128));

    const QPsdPatternFill fill(patternFill(100, 0));
    // pixel (0, 0) of the layer lies at document (1, 0): document column 1
    // (blue) first
    const QImage out = QtPsdGui::applyPatternOverlay(layer, fill, twoColorPattern(), QPoint(1, 0));
    QCOMPARE(out.format(), QImage::Format_ARGB32);
    QCOMPARE(out.size(), layer.size());
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 6; ++x) {
            if (x == 5 && y == 0)
                continue;
            const QRgb p = out.pixel(x, y);
            const QRgb expected = (x + 1) % 2 ? qRgb(0, 0, 255) : qRgb(255, 0, 0);
            QCOMPARE(qRed(p), qRed(expected));
            QCOMPARE(qBlue(p), qBlue(expected));
            QCOMPARE(qAlpha(p), x == 4 && y == 1 ? 128 : 255);
        }
    }
    // masked by the layer alpha
    QCOMPARE(qAlpha(out.pixel(5, 0)), 0);

    // a null pattern leaves the layer as is
    QCOMPARE(QtPsdGui::applyPatternOverlay(layer, fill, QImage()), layer);
}

void tst_StrokeRasterizer::patternOverlayOpacity()
{
    QImage layer(4, 2, QImage::Format_ARGB32);
    layer.fill(Qt::white);
    layer.setPixel(3, 1, qRgba(0, 0, 0, 0));
    const QPsdPatternFill fill(patternFill(50, 0));
    QCOMPARE(fill.opacity(), 0.5);
    const QImage out = QtPsdGui::applyPatternOverlay(layer, fill, twoColorPattern());
    // half pattern, half white
    QCOMPARE(out.pixel(0, 0), qRgb(255, 128, 128));
    QCOMPARE(out.pixel(1, 0), qRgb(128, 128, 255));
    QCOMPARE(out.pixel(2, 1), qRgb(255, 128, 128));
    QCOMPARE(qAlpha(out.pixel(3, 1)), 0);
}

void tst_StrokeRasterizer::patternOverlayAngle()
{
    // rotated by 90 degrees the horizontal stripes become vertical: the
    // color changes from row to row and stays the same along a row
    QImage layer(4, 4, QImage::Format_ARGB32);
    layer.fill(Qt::white);
    const QPsdPatternFill fill(patternFill(100, 90));
    const QImage out = QtPsdGui::applyPatternOverlay(layer, fill, twoColorPattern());
    for (int y = 0; y < 4; ++y) {
        for (int x = 1; x < 4; ++x)
            QCOMPARE(out.pixel(x, y), out.pixel(0, y));
        if (y > 0)
            QVERIFY(out.pixel(0, y) != out.pixel(0, y - 1));
        QVERIFY(out.pixel(0, y) == qRgb(255, 0, 0) || out.pixel(0, y) == qRgb(0, 0, 255));
    }
}

void tst_StrokeRasterizer::zooStrokeBands_data()
{
    QTest::addColumn<QString>("file");
    // Photoshop-authored files whose band pixels QPsdView already renders
    // exactly. Not listed: stroke_gradient (no fully covered band pixel),
    // stroke_gradient_smooth and stroke_pattern_angle (QPsdView still
    // differs from Photoshop there).
    for (const char *name : { "stroke_gradient_stripes", "stroke_inside", "stroke_outside",
                              "stroke_center", "stroke_effect" })
        QTest::newRow(name) << u"effect/%1.psd"_s.arg(QLatin1StringView(name));
}

// Where a stroke covers a pixel completely (opaque, normal, at full layer
// and stroke opacity) the Photoshop composite shows the stroke color alone,
// whatever lies below. Rasterize the strokes of the top-most stroked layer
// from its own pixels, the way the exporters will, and compare those band
// pixels with the merged Image Data Photoshop stored in the file.
void tst_StrokeRasterizer::zooStrokeBands()
{
    QFETCH(QString, file);
    const QString path = QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule is not available");

    QPsdParser parser;
    parser.load(path);
    const QImage expected = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                       parser.colorModeData(), parser.iccProfile())
                                    .convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!expected.isNull());

    QPsdGuiLayerTreeItemModel model;
    model.fromParser(parser);
    // the top-most visible layer with a stroke: nothing covers its bands
    const QPsdAbstractLayerItem *layer = nullptr;
    for (int row = 0; row < model.rowCount({}) && !layer; ++row) {
        const auto *item = model.layerItem(model.index(row, 0, {}));
        if (item && item->isVisible() && !item->borders().isEmpty())
            layer = item;
    }
    QVERIFY2(layer, "the file has no top-level layer with a stroke");
    QCOMPARE(layer->opacity(), 1.0);

    const QPsdStrokeRasterizer::Strokes strokes(layer->image(), layer->rect(), layer->borders(),
                                                layer->opacity() * layer->fillOpacity(),
                                                [&model](const QString &id) { return model.patternImage(id); });
    QVERIFY(!strokes.isEmpty());
    QCOMPARE(strokes.border(0)->opacity(), 1.0);

    int compared = 0;
    int worst = 0;
    qint64 total = 0;
    for (const QImage *band : { &strokes.behind(0), &strokes.above(0) }) {
        for (int y = 0; y < band->height(); ++y) {
            for (int x = 0; x < band->width(); ++x) {
                const QRgb stroke = band->pixel(x, y);
                const QPoint canvasPos = strokes.origin() + QPoint(x, y);
                if (qAlpha(stroke) < 255 || !expected.rect().contains(canvasPos))
                    continue;
                // behind the content only where the content leaves the
                // pixel transparent
                if (band == &strokes.behind(0)) {
                    const QPoint inLayer = canvasPos - layer->rect().topLeft();
                    if (layer->image().rect().contains(inLayer)
                        && qAlpha(layer->image().pixel(inLayer)) > 0)
                        continue;
                }
                const int d = channelDistance(stroke, expected.pixel(canvasPos));
                worst = qMax(worst, d);
                total += d;
                ++compared;
            }
        }
    }
    const double mean = compared ? double(total) / compared : 0.0;
    qInfo("%s: %d band pixels, mean channel difference %.2f, worst %d",
          qPrintable(file), compared, mean, worst);
    QVERIFY2(compared > 100, "too few fully covered band pixels");
    QVERIFY2(mean < 0.5, qPrintable(u"mean channel difference %1"_s.arg(mean)));
    QVERIFY2(worst <= 4, qPrintable(u"worst channel difference %1"_s.arg(worst)));
}

QTEST_MAIN(tst_StrokeRasterizer)
#include "tst_strokerasterizer.moc"
