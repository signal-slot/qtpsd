// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/qpsdchannelimagedata.h>
#include <QtPsdCore/qpsdlayerrecord.h>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

using namespace Qt::Literals::StringLiterals;

// User (raster) layer masks. When a layer has both a vector mask and a
// raster mask, the primary mask record is the rasterized vector mask (flag
// "from rendering other data") and the user mask is the "real" one: channel
// -3 with its own rect, flags and default colour. That real mask must be
// applied, with its density.
class tst_UserMask : public QObject
{
    Q_OBJECT
private slots:
    void masks2RealMaskGradient();
    void layerMaskDataRealMaskHoles();
    void layerMaskDataUserMaskOutside();
    void vectorMaskDensityDecoded();
    void vectorMaskDensityOutside();
};

namespace {

QString psdZooFile(const QString &name)
{
    return QFINDTESTDATA(u"../../3rdparty/psd-zoo/"_s + name);
}

QString psdToolsFile(const QString &name)
{
    return QFINDTESTDATA(u"../../3rdparty/psd-tools/tests/psd_files/"_s + name);
}

QImage renderPsdView(const QString &filePath)
{
    QPsdParser parser;
    parser.load(filePath);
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
    rendered.fill(Qt::white);
    QPainter painter(&rendered);
    view.render(&painter);
    painter.end();
    return rendered;
}

QImage mergedImageData(const QString &path)
{
    QPsdParser parser;
    parser.load(path);
    return QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                      parser.colorModeData(), parser.iccProfile())
        .convertToFormat(QImage::Format_ARGB32);
}

QPsdLayerRecord findLayer(const QString &path, const QByteArray &name)
{
    QPsdParser parser;
    parser.load(path);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &r : records) {
        if (r.name() == name)
            return r;
    }
    return QPsdLayerRecord();
}

double similarity(const QImage &a, const QImage &b)
{
    if (a.size() != b.size() || a.isNull())
        return 0.0;
    qint64 diff = 0;
    for (int y = 0; y < a.height(); ++y) {
        for (int x = 0; x < a.width(); ++x) {
            const QRgb p = a.pixel(x, y);
            const QRgb q = b.pixel(x, y);
            diff += qAbs(qRed(p) - qRed(q)) + qAbs(qGreen(p) - qGreen(q)) + qAbs(qBlue(p) - qBlue(q));
        }
    }
    return 1.0 - double(diff) / (3.0 * 255.0 * a.width() * a.height());
}

int maxChannelDiff(QRgb a, QRgb b)
{
    return qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))),
                qAbs(qBlue(a) - qBlue(b)));
}

} // namespace

// masks2.psd: "Shape 1" is a red arrow with a vector mask and a real user
// mask that is a vertical gradient, so the arrow fades from light pink at
// the top to stronger red at the bottom. Without the real mask the arrow is
// solid red.
void tst_UserMask::masks2RealMaskGradient()
{
    const QString path = psdToolsFile(u"masks2.psd"_s);
    if (path.isEmpty())
        QSKIP("psd-tools submodule is not available");

    const QPsdLayerRecord shape = findLayer(path, "Shape 1");
    const auto maskData = shape.layerMaskAdjustmentLayerData();
    QVERIFY(maskData.hasRealUserMask());
    QVERIFY(maskData.flags() & 0x08); // primary mask is the rendered vector mask
    QCOMPARE(maskData.realUserMaskRect(), QRect(0, 0, 640, 1136));

    const QImage rendered = renderPsdView(path);
    const QImage reference = mergedImageData(path);
    QVERIFY(!rendered.isNull());
    QCOMPARE(rendered.size(), reference.size());

    // Points on the arrow: the head near its top and bottom tips, and the shaft
    const QList<QPoint> points = {
        {315, 200}, {315, 480}, {150, 330}, {380, 330},
    };
    for (const QPoint &pt : points) {
        const QRgb r = rendered.pixel(pt);
        const QRgb e = reference.pixel(pt);
        QVERIFY2(maxChannelDiff(r, e) <= 16,
                 qPrintable(u"at (%1,%2) rendered #%3 expected #%4"_s
                                .arg(pt.x()).arg(pt.y())
                                .arg(r, 8, 16, '0'_L1).arg(e, 8, 16, '0'_L1)));
    }
    // The top of the arrow is visibly lighter than the bottom
    QVERIFY(qGreen(rendered.pixel(315, 200)) > qGreen(rendered.pixel(315, 480)) + 30);
}

// layer_mask_data.psd layer "4": a yellow ellipse with a vector mask and a
// real user mask (rect 36,146 134x40, default 255) that has dark spots,
// applied at density 191. Where the real mask is darkest the ellipse is
// only about a quarter opaque instead of solid yellow.
void tst_UserMask::layerMaskDataRealMaskHoles()
{
    const QString path = psdToolsFile(u"layer_mask_data.psd"_s);
    if (path.isEmpty())
        QSKIP("psd-tools submodule is not available");

    const QPsdLayerRecord layer = findLayer(path, "4");
    const auto maskData = layer.layerMaskAdjustmentLayerData();
    QVERIFY(maskData.hasRealUserMask());
    const QRect realRect = maskData.realUserMaskRect();
    QCOMPARE(realRect, QRect(36, 146, 134, 40));
    QCOMPARE(maskData.realDefaultColor(), quint8(255));
    QCOMPARE(maskData.userMaskDensity(), quint8(191));
    const QByteArray real = layer.imageData().channelData(QPsdChannelInfo::RealUserSuppliedLayerMask);
    QCOMPARE(real.size(), qsizetype(realRect.width()) * realRect.height());

    // Darkest point of the real mask
    int minValue = 256;
    QPoint darkest;
    for (int y = 0; y < realRect.height(); ++y) {
        for (int x = 0; x < realRect.width(); ++x) {
            const int v = quint8(real.at(y * realRect.width() + x));
            if (v < minValue) {
                minValue = v;
                darkest = realRect.topLeft() + QPoint(x, y);
            }
        }
    }
    QVERIFY(minValue < 64);

    const QImage rendered = renderPsdView(path);
    QVERIFY(!rendered.isNull());

    // Yellow over white: the blue channel is 255 * (1 - coverage).
    // Coverage there is 1 - 191/255 * (1 - minValue/255), at most ~0.45;
    // feathering may raise it slightly.
    const QRgb hole = rendered.pixel(darkest);
    QVERIFY2(qBlue(hole) > 120,
             qPrintable(u"hole at (%1,%2) is #%3"_s.arg(darkest.x()).arg(darkest.y()).arg(hole, 8, 16, '0'_L1)));
    QVERIFY2(qBlue(hole) < 240,
             qPrintable(u"hole at (%1,%2) is #%3"_s.arg(darkest.x()).arg(darkest.y()).arg(hole, 8, 16, '0'_L1)));
    QVERIFY(qRed(hole) > 200 && qGreen(hole) > 200);

    // Outside the real mask rect the default colour (255) keeps the ellipse
    // solid yellow: (25,166) is inside the ellipse, left of the mask rect.
    const QRgb outside = rendered.pixel(25, 166);
    QVERIFY2(qBlue(outside) < 40 && qRed(outside) > 200 && qGreen(outside) > 200,
             qPrintable(u"outside is #%1"_s.arg(outside, 8, 16, '0'_L1)));
}

// layer_mask_data.psd layer "3": a red ellipse with a plain (non-real) user
// mask whose rect 107,22 66x170 only partly covers the layer and default
// colour 255, so the layer stays visible outside the mask rect.
void tst_UserMask::layerMaskDataUserMaskOutside()
{
    const QString path = psdToolsFile(u"layer_mask_data.psd"_s);
    if (path.isEmpty())
        QSKIP("psd-tools submodule is not available");

    const QPsdLayerRecord layer = findLayer(path, "3");
    const auto maskData = layer.layerMaskAdjustmentLayerData();
    QVERIFY(!maskData.hasRealUserMask());
    QCOMPARE(maskData.rect(), QRect(107, 22, 66, 170));
    QCOMPARE(maskData.defaultColor(), quint8(255));

    const QImage rendered = renderPsdView(path);
    QVERIFY(!rendered.isNull());
    // (182,100) is inside the red ellipse and right of the mask rect
    const QRgb p = rendered.pixel(182, 100);
    QVERIFY2(qRed(p) > 200 && qGreen(p) < 60 && qBlue(p) < 120,
             qPrintable(u"#%1"_s.arg(p, 8, 16, '0'_L1)));
}

// mask/vector_mask_density.psd: "Density Vector" is a solid colour fill
// layer whose vector mask (a square inset 19 px from the 200x200 canvas)
// has density 128 in the mask parameters, so the fill stays visible at
// (255 - 128) / 255 outside the square.
void tst_UserMask::vectorMaskDensityDecoded()
{
    const QString path = psdZooFile(u"mask/vector_mask_density.psd"_s);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule is not available");

    const QPsdLayerRecord record = findLayer(path, "Density Vector");
    QVERIFY(record.additionalLayerInformation().contains("vmsk"));
    const auto maskData = record.layerMaskAdjustmentLayerData();
    QVERIFY(maskData.flags() & 0x10);           // mask parameters present
    QVERIFY(maskData.maskParameters() & 0x04);  // vector mask density
    QCOMPARE(maskData.vectorMaskDensity(), quint8(128));

    QPsdParser parser;
    parser.load(path);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const QPsdAbstractLayerItem *layer = nullptr;
    std::function<void(const QModelIndex &)> find = [&](const QModelIndex &parent) {
        for (int r = 0; r < model.rowCount(parent) && !layer; ++r) {
            const QModelIndex index = model.index(r, 0, parent);
            const auto *item = model.layerItem(index);
            if (item && item->name() == "Density Vector"_L1)
                layer = item;
            else
                find(index);
        }
    };
    find(QModelIndex());
    QVERIFY(layer);
    QVERIFY(layer->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None);
    QCOMPARE(layer->vectorMaskDensity(), quint8(128));

    // A layer without vector mask parameters keeps full density
    const QString plain = psdZooFile(u"mask/vector_mask_rectangle.psd"_s);
    QVERIFY(!plain.isEmpty());
    QPsdParser plainParser;
    plainParser.load(plain);
    QPsdWidgetTreeItemModel plainModel;
    plainModel.fromParser(plainParser);
    for (int r = 0; r < plainModel.rowCount(); ++r) {
        const auto *item = plainModel.layerItem(plainModel.index(r, 0));
        if (item)
            QCOMPARE(item->vectorMaskDensity(), quint8(255));
    }
}

void tst_UserMask::vectorMaskDensityOutside()
{
    const QString path = psdZooFile(u"mask/vector_mask_density.psd"_s);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule is not available");

    const QImage reference = mergedImageData(path);
    const QImage rendered = renderPsdView(path);
    QVERIFY(!rendered.isNull());
    QCOMPARE(rendered.size(), reference.size());

    // Photoshop's composite: the fill colour inside the mask, and outside
    // it the fill over the white background at about (255 - 128) / 255
    const QRgb fill = reference.pixel(100, 100);
    QVERIFY(qRed(fill) < 128);
    const QRgb outsideRef = reference.pixel(5, 5);
    const double coverage = double(255 - qRed(outsideRef)) / (255 - qRed(fill));
    QVERIFY2(qAbs(coverage - 127.0 / 255.0) < 0.02, qPrintable(QString::number(coverage)));

    // Inside the mask, around its edge just outside, and in the corners
    const QList<QPoint> points = {
        {100, 100}, {25, 25}, {175, 175},
        {5, 5}, {195, 5}, {5, 195}, {195, 195}, {100, 10}, {10, 100}, {190, 100}, {100, 190},
    };
    for (const QPoint &pt : points) {
        const QRgb r = rendered.pixel(pt);
        const QRgb e = reference.pixel(pt);
        QVERIFY2(maxChannelDiff(r, e) <= 4,
                 qPrintable(u"at (%1,%2) rendered #%3 expected #%4"_s
                                .arg(pt.x()).arg(pt.y())
                                .arg(r, 8, 16, '0'_L1).arg(e, 8, 16, '0'_L1)));
    }

    const double s = similarity(rendered, reference);
    QVERIFY2(s >= 0.995, qPrintable(QString::number(s * 100, 'f', 2) + u"%"_s));
}

QTEST_MAIN(tst_UserMask)
#include "tst_usermask.moc"
