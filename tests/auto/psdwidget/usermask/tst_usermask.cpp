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
};

namespace {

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

QTEST_MAIN(tst_UserMask)
#include "tst_usermask.moc"
