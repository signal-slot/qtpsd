// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

// Regression tests for stroke rendering in QPsdView: the stroke layer
// effect (FrFX, including several strokes in lmfx/frameFXMulti) and the
// alignment of vector (vstk) strokes.

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

#include <QtPsdCore/QPsdChannelImageData>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdUnitFloat>

#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdImageLayerItem>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <cmath>
#include <tuple>

using namespace Qt::StringLiterals;

class tst_Strokes : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void matchesPhotoshop_data();
    void matchesPhotoshop();

    void multipleStrokesParsed();
    void insideStrokeOnFullLayer();
    void vectorStrokeOutsidePath();
    void hugeStrokeSizeIsClamped();

private:
    static QImage render(QPsdWidgetTreeItemModel *model);
    static QImage renderFile(const QString &path);
    static double similarity(const QImage &reference, const QImage &rendered);
    static QColor over(QRgb pixel);

    QString m_agPsd;
    QString m_psdZoo;
    QString m_references;
};

void tst_Strokes::initTestCase()
{
    m_agPsd = QFINDTESTDATA("../../3rdparty/ag-psd/test/");
    m_psdZoo = QFINDTESTDATA("../../3rdparty/psd-zoo/");
    m_references = QFINDTESTDATA("../../../../docs/images/psd2png/ag-psd/");
    if (m_agPsd.isEmpty() || m_psdZoo.isEmpty())
        QSKIP("ag-psd / psd-zoo submodules are not checked out");
    QVERIFY2(!m_references.isEmpty(), "Photoshop reference images not found");
}

QImage tst_Strokes::render(QPsdWidgetTreeItemModel *model)
{
    const QSize canvasSize = model->size();
    if (canvasSize.isEmpty())
        return QImage();

    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    view.render(&painter);
    painter.end();
    return rendered;
}

QImage tst_Strokes::renderFile(const QString &path)
{
    QPsdParser parser;
    parser.load(path);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    return render(&model);
}

QColor tst_Strokes::over(QRgb pixel)
{
    const int a = qAlpha(pixel);
    return QColor((qRed(pixel) * a + 255 * (255 - a)) / 255,
                  (qGreen(pixel) * a + 255 * (255 - a)) / 255,
                  (qBlue(pixel) * a + 255 * (255 - a)) / 255);
}

// The metric of tst_psdexporter_similarity::compareImages: perceptual
// distance of the images composited over white, ramped between invisible
// and entirely different, tolerating one pixel of misalignment, averaged
// over the pixels where either image has content.
double tst_Strokes::similarity(const QImage &reference, const QImage &rendered)
{
    if (reference.size() != rendered.size() || reference.isNull())
        return 0.0;
    const QImage a = reference.convertToFormat(QImage::Format_ARGB32);
    const QImage b = rendered.convertToFormat(QImage::Format_ARGB32);

    auto hsv = [](const QColor &c) {
        const double r = c.red() / 255.0, g = c.green() / 255.0, bl = c.blue() / 255.0;
        const double cmax = qMax(qMax(r, g), bl);
        const double diff = cmax - qMin(qMin(r, g), bl);
        double h = 0.0;
        if (diff > 0.0) {
            if (cmax == r)
                h = 60.0 * std::fmod((g - bl) / diff, 6.0);
            else if (cmax == g)
                h = 60.0 * ((bl - r) / diff + 2.0);
            else
                h = 60.0 * ((r - g) / diff + 4.0);
        }
        if (h < 0.0)
            h += 360.0;
        return std::make_tuple(h, cmax > 0.0 ? diff / cmax : 0.0, cmax);
    };
    auto distance = [&](QRgb p1, QRgb p2) {
        const auto [h1, s1, v1] = hsv(over(p1));
        const auto [h2, s2, v2] = hsv(over(p2));
        double dh = qAbs(h1 - h2);
        if (dh > 180.0)
            dh = 360.0 - dh;
        dh /= 180.0;
        const double dv = qAbs(v1 - v2);
        return qMax(dh * 0.3 + qAbs(s1 - s2) * 0.3 + dv * 0.4, dv);
    };
    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;

    const int w = a.width();
    const int h = a.height();
    double total = 0.0;
    qint64 counted = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const QRgb p1 = a.pixel(x, y);
            const QRgb p2 = b.pixel(x, y);
            const QColor c1 = over(p1);
            const QColor c2 = over(p2);
            if (c1.red() >= 250 && c1.green() >= 250 && c1.blue() >= 250
                && c2.red() >= 250 && c2.green() >= 250 && c2.blue() >= 250) {
                continue;
            }
            ++counted;
            double d = distance(p1, p2);
            for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                    const int nx = x + dx;
                    const int ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h || (dx == 0 && dy == 0))
                        continue;
                    d = qMin(d, distance(p1, b.pixel(nx, ny)));
                    d = qMin(d, distance(a.pixel(nx, ny), p2));
                }
            }
            total += qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0);
        }
    }
    return counted == 0 ? 100.0 : 100.0 * (1.0 - total / counted);
}

void tst_Strokes::matchesPhotoshop_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("minimum");

    // Four outside strokes in lmfx (frameFXMulti), stacked top-most first
    QTest::newRow("multiple-strokes-test") << u"multiple-strokes-test"_s << 98.0;
    // Two strokes, the upper one in Multiply mode over the backdrop
    QTest::newRow("read-write/strokes") << u"read-write/strokes/src"_s << 98.0;
    // A single outside stroke on anti-aliased content
    QTest::newRow("read-write/stroke") << u"read-write/stroke/src"_s << 98.0;
    // A stroke around a soft brush stroke at 53% layer opacity
    QTest::newRow("read/animation-timeline") << u"read/animation-timeline/src"_s << 98.0;
}

void tst_Strokes::matchesPhotoshop()
{
    QFETCH(QString, file);
    QFETCH(double, minimum);

    const QImage reference(m_references + file + u".png"_s);
    QVERIFY2(!reference.isNull(), qPrintable(u"missing reference "_s + file));
    const QImage rendered = renderFile(m_agPsd + file + u".psd"_s);
    QVERIFY(!rendered.isNull());

    const double score = similarity(reference, rendered);
    QVERIFY2(score >= minimum,
             qPrintable(u"%1: %2% similar to Photoshop, expected at least %3%"_s
                            .arg(file).arg(score, 0, 'f', 2).arg(minimum)));
}

void tst_Strokes::multipleStrokesParsed()
{
    QPsdParser parser;
    parser.load(m_agPsd + u"read-write/strokes/src.psd"_s);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    bool found = false;
    for (const auto &record : records) {
        if (record.name() != "Layer 1")
            continue;
        found = true;
        const QPsdImageLayerItem layer(record);
        const auto borders = layer.borders();
        QCOMPARE(borders.size(), 2);
        // top-most first, as listed in frameFXMulti
        QCOMPARE(borders.at(0)->size(), 7);
        QCOMPARE(borders.at(0)->position(), QPsdBorder::Outer);
        QCOMPARE(borders.at(0)->blendMode(), QPsdBlend::Multiply);
        QCOMPARE(borders.at(1)->size(), 18);
        QCOMPARE(borders.at(1)->blendMode(), QPsdBlend::Normal);
        QVERIFY(layer.border());
        QCOMPARE(layer.border()->size(), 7);
    }
    QVERIFY(found);
}

void tst_Strokes::insideStrokeOnFullLayer()
{
    // A 140x140 layer filled edge to edge with a 5px red inside stroke:
    // there is no transparent pixel inside the layer to measure from.
    const QImage rendered = renderFile(m_psdZoo + u"effect/stroke_inside.psd"_s);
    QVERIFY(!rendered.isNull());
    for (const QPoint &p : { QPoint(31, 100), QPoint(33, 100), QPoint(100, 168), QPoint(168, 31) }) {
        const QColor c = over(rendered.pixel(p));
        QVERIFY2(c.red() > 230 && c.green() < 40 && c.blue() < 40,
                 qPrintable(u"stroke pixel at %1,%2 is %3"_s.arg(p.x()).arg(p.y()).arg(c.name())));
    }
    const QColor inner = over(rendered.pixel(40, 100));
    QVERIFY2(inner.green() > inner.red(), qPrintable(inner.name()));
}

void tst_Strokes::vectorStrokeOutsidePath()
{
    // A free-form (non-rectangle) shape with an outside-aligned 6px stroke:
    // the stroke has to stay entirely outside the filled path.
    const QSize canvasSize(100, 100);
    const QRect layerRect(10, 10, 80, 80);
    constexpr quint32 layerId = 1;

    QPsdLayerRecord record;
    record.setRect(layerRect);
    record.setName("Triangle");
    record.setBlendMode(QPsdBlend::Normal);
    record.setOpacity(255);
    record.setFlags(0x00);
    QHash<QByteArray, QVariant> ali;
    ali["lyid"] = layerId;
    ali["luni"] = u"Triangle"_s;
    ali["vscg"] = QVariant();
    record.setAdditionalLayerInformation(ali);

    QPsdFileHeader header;
    header.setWidth(canvasSize.width());
    header.setHeight(canvasSize.height());
    header.setChannels(4);
    header.setDepth(8);
    header.setColorMode(QPsdFileHeader::RGB);

    QPsdLayerInfo layerInfo;
    layerInfo.setRecords({ record });
    layerInfo.setChannelImageData({ QPsdChannelImageData() });
    QPsdLayerAndMaskInformation lami;
    lami.setLayerInfo(layerInfo);
    lami.setFileHeader(header);
    QPsdParser parser;
    parser.setFileHeader(header);
    parser.setLayerAndMaskInformation(lami);

    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    QCOMPARE(model.rowCount(), 1);
    const QModelIndex index = model.index(0, 0);
    const QPsdLayerRecord *modelRecord = model.layerRecord(index);
    QVERIFY(modelRecord);

    // Right triangle with its legs along the layer's left and bottom edges
    QPainterPath path;
    path.moveTo(10, 10);
    path.lineTo(70, 70);
    path.lineTo(10, 70);
    path.closeSubpath();
    QPsdAbstractLayerItem::PathInfo pathInfo;
    pathInfo.type = QPsdAbstractLayerItem::PathInfo::Path;
    pathInfo.path = path;

    QPen pen(QColor(255, 0, 0), 6);
    pen.setJoinStyle(Qt::MiterJoin);
    auto *shape = new QPsdShapeLayerItem(*modelRecord);
    shape->setPathInfo(pathInfo);
    shape->setBrush(QColor(0, 0, 255));
    shape->setPen(pen);
    shape->setStrokeAlignment(QPsdShapeLayerItem::StrokeOutside);
    model.setLayerItem(index, shape);

    const QImage rendered = render(&model);
    QVERIFY(!rendered.isNull());

    // Layer-local (x, y) + layer offset (10, 10) = document coordinates
    auto doc = [&](int x, int y) { return over(rendered.pixel(x + 10, y + 10)); };
    auto isBlue = [](const QColor &c) { return c.blue() > 200 && c.red() < 60; };
    auto isRed = [](const QColor &c) { return c.red() > 200 && c.blue() < 60; };

    // Just inside the bottom leg (y = 70) and the left leg (x = 10): fill
    QVERIFY2(isBlue(doc(30, 68)), qPrintable(doc(30, 68).name()));
    QVERIFY2(isBlue(doc(12, 50)), qPrintable(doc(12, 50).name()));
    // Just outside, within the 6px stroke: stroke
    QVERIFY2(isRed(doc(30, 72)), qPrintable(doc(30, 72).name()));
    QVERIFY2(isRed(doc(30, 74)), qPrintable(doc(30, 74).name()));
    QVERIFY2(isRed(doc(7, 50)), qPrintable(doc(7, 50).name()));
    // Beyond the stroke: nothing
    const QColor beyond = doc(30, 78);
    QVERIFY2(beyond.red() > 240 && beyond.green() > 240 && beyond.blue() > 240,
             qPrintable(beyond.name()));
}

void tst_Strokes::hugeStrokeSizeIsClamped()
{
    // The stroke size comes straight from the file. A crafted size used to
    // overflow the buffers the renderer grows by it (and crash); it has to
    // be clamped to Photoshop's 250px maximum and render without trouble.
    QPsdParser parser;
    parser.load(m_agPsd + u"read-write/strokes/src.psd"_s);
    auto lami = parser.layerAndMaskInformation();
    auto layerInfo = lami.layerInfo();
    auto records = layerInfo.records();
    bool found = false;
    for (auto &record : records) {
        auto ali = record.additionalLayerInformation();
        if (!ali.contains("lmfx"))
            continue;
        QPsdDescriptor lmfx = ali.value("lmfx").value<QPsdDescriptor>();
        auto lmfxData = lmfx.data();
        QVariantList frames = lmfxData.value("frameFXMulti").toList();
        if (frames.isEmpty())
            continue;
        for (auto &frame : frames) {
            QPsdDescriptor descriptor = frame.value<QPsdDescriptor>();
            auto data = descriptor.data();
            data.insert("Sz  ", QVariant::fromValue(QPsdUnitFloat("#Pxl"_ba, 2.0e9)));
            descriptor.setData(data);
            frame = QVariant::fromValue(descriptor);
        }
        lmfxData.insert("frameFXMulti", frames);
        lmfx.setData(lmfxData);
        ali.insert("lmfx", QVariant::fromValue(lmfx));
        record.setAdditionalLayerInformation(ali);
        found = true;

        const QPsdImageLayerItem layer(record);
        const auto borders = layer.borders();
        QVERIFY(!borders.isEmpty());
        for (const QPsdBorder *border : borders)
            QCOMPARE(border->size(), QPsdBorder::MaximumSize);
    }
    QVERIFY(found);
    layerInfo.setRecords(records);
    lami.setLayerInfo(layerInfo);
    parser.setLayerAndMaskInformation(lami);

    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const QImage rendered = render(&model);
    QVERIFY(!rendered.isNull());
}

QTEST_MAIN(tst_Strokes)

#include "tst_strokes.moc"
