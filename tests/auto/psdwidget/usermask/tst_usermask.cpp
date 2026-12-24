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

// User (raster) layer masks and vector mask density.
//
// Every assertion compares QPsdView's render with the Photoshop-merged
// composite (Image Data) of a Photoshop-authored psd-zoo file, or checks facts
// qtpsd decodes from such a file. The psd-tools sample PSDs (masks2.psd and
// layer_mask_data.psd: layers with a real user mask next to a vector mask) are
// crash-only smoke inputs: they must parse and render without crash, assert or
// hang, and no expected value derives from them.
class tst_UserMask : public QObject
{
    Q_OBJECT
private slots:
    void userMaskInsideRect();
    void userMaskDensityDecoded();
    void userMaskDensityRender();
    void userMaskDefaultColorOutsideRect();
    void vectorAndUserMask();
    void vectorMaskDensityDecoded();
    void vectorMaskDensityOutside();
    void psdToolsCrashOnly_data();
    void psdToolsCrashOnly();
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

// QPsdView's render of a Photoshop-authored zoo file against its Photoshop
// composite: the given points must agree, and so must the whole image.
void compareWithComposite(const QString &relative, const QList<QPoint> &points,
                          int tolerance, double minSimilarity)
{
    const QString path = psdZooFile(relative);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule is not available");
    const QImage reference = mergedImageData(path);
    const QImage rendered = renderPsdView(path);
    QVERIFY(!rendered.isNull());
    QCOMPARE(rendered.size(), reference.size());
    for (const QPoint &pt : points) {
        const QRgb r = rendered.pixel(pt);
        const QRgb e = reference.pixel(pt);
        QVERIFY2(maxChannelDiff(r, e) <= tolerance,
                 qPrintable(u"%1 at (%2,%3) rendered #%4 expected #%5"_s
                                .arg(relative).arg(pt.x()).arg(pt.y())
                                .arg(r, 8, 16, '0'_L1).arg(e, 8, 16, '0'_L1)));
    }
    const double s = similarity(rendered, reference);
    QVERIFY2(s >= minSimilarity, qPrintable(relative + u": "_s + QString::number(s * 100, 'f', 2) + u"%"_s));
}

} // namespace

// mask/mask.psd: "Masked Layer" has a user mask over (50,50) 100x100. The
// composite shows the layer inside and the background outside.
void tst_UserMask::userMaskInsideRect()
{
    const QString path = psdZooFile(u"mask/mask.psd"_s);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule is not available");
    const auto maskData = findLayer(path, "Masked Layer").layerMaskAdjustmentLayerData();
    QCOMPARE(maskData.rect(), QRect(50, 50, 100, 100));
    QVERIFY(!maskData.hasRealUserMask());

    // The mask matters: the composite differs inside and outside the rect
    const QImage reference = mergedImageData(path);
    QVERIFY(maxChannelDiff(reference.pixel(100, 100), reference.pixel(20, 20)) > 32);
    compareWithComposite(u"mask/mask.psd"_s,
                         {{100, 100}, {60, 60}, {140, 140}, {20, 20}, {180, 180}, {45, 100}, {155, 100}},
                         4, 0.995);
}

// mask/density.psd: "Density Mask" has a user mask (30,30) 140x140 with
// density 128 in the mask parameters.
void tst_UserMask::userMaskDensityDecoded()
{
    const QString path = psdZooFile(u"mask/density.psd"_s);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule is not available");
    const auto maskData = findLayer(path, "Density Mask").layerMaskAdjustmentLayerData();
    QCOMPARE(maskData.rect(), QRect(30, 30, 140, 140));
    QVERIFY(maskData.flags() & 0x10);           // mask parameters present
    QVERIFY(maskData.maskParameters() & 0x01);  // user mask density
    QCOMPARE(maskData.userMaskDensity(), quint8(128));
}

void tst_UserMask::userMaskDensityRender()
{
    compareWithComposite(u"mask/density.psd"_s,
                         {{100, 100}, {40, 40}, {160, 160}, {10, 10}, {190, 190}, {100, 20}, {20, 100}},
                         4, 0.995);
}

// adjustment/with_mask.psd: the adjustment layer's user mask covers only
// (0,0) 100x200 of the 200x200 canvas and its default colour is 255, so the
// adjustment is fully applied outside the mask rect.
void tst_UserMask::userMaskDefaultColorOutsideRect()
{
    const QString path = psdZooFile(u"adjustment/with_mask.psd"_s);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule is not available");
    const auto maskData = findLayer(path, "Brightness/Contrast 1").layerMaskAdjustmentLayerData();
    QCOMPARE(maskData.rect(), QRect(0, 0, 100, 200));
    QCOMPARE(maskData.defaultColor(), quint8(255));
    compareWithComposite(u"adjustment/with_mask.psd"_s,
                         {{50, 100}, {150, 100}, {190, 10}, {190, 190}, {10, 10}, {10, 190}, {101, 100}},
                         6, 0.99);
}

// mask/multiple_masks.psd: "Dual Mask" carries a vector mask and a user mask
// over (50,50) 100x100.
void tst_UserMask::vectorAndUserMask()
{
    const QString path = psdZooFile(u"mask/multiple_masks.psd"_s);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule is not available");
    const QPsdLayerRecord record = findLayer(path, "Dual Mask");
    QVERIFY(record.additionalLayerInformation().contains("vmsk"));
    QCOMPARE(record.layerMaskAdjustmentLayerData().rect(), QRect(50, 50, 100, 100));
    compareWithComposite(u"mask/multiple_masks.psd"_s,
                         {{100, 100}, {60, 60}, {140, 140}, {30, 30}, {170, 170}, {20, 20}, {100, 40}, {45, 100}},
                         4, 0.99);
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

// psd-tools sample PSDs are crash-only inputs: no pixel or mask value of them
// is asserted. Coverage lost compared to the former assertions: a real user
// mask beside a vector mask (rendered with its own rect, default colour and
// density) and a shape layer whose plain user mask only partly covers it with
// default colour 255. psd-zoo has no Photoshop-authored file with a real user
// mask.
void tst_UserMask::psdToolsCrashOnly_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("masks2") << u"masks2.psd"_s;
    QTest::newRow("layer_mask_data") << u"layer_mask_data.psd"_s;
}

void tst_UserMask::psdToolsCrashOnly()
{
    QFETCH(QString, file);
    const QString path = psdToolsFile(file);
    if (path.isEmpty())
        QSKIP("psd-tools submodule is not available");
    // Parsing, decoding the mask records and rendering must not crash or hang
    QPsdParser parser;
    parser.load(path);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &r : records) {
        const auto maskData = r.layerMaskAdjustmentLayerData();
        Q_UNUSED(maskData.hasRealUserMask());
        Q_UNUSED(maskData.realUserMaskRect());
    }
    Q_UNUSED(renderPsdView(path));
    Q_UNUSED(mergedImageData(path));
}

QTEST_MAIN(tst_UserMask)
#include "tst_usermask.moc"
