// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/qpsdlayerrecord.h>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdCore/qpsdlayermaskadjustmentlayerdata.h>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

using namespace Qt::Literals::StringLiterals;

// mask/vector_mask_feather.psd: "Feathered Vector" is a solid colour fill
// whose square vector mask (inset 30 px in the 200x200 canvas) has a feather
// radius of 15 in the mask parameters. Photoshop's composite shows the edge
// fading over about 70 px instead of cutting off.
class tst_VectorMaskFeather : public QObject
{
    Q_OBJECT
private slots:
    void featherDecoded();
    void featherDefaultsToZero();
    void edgeProfile();
};

namespace {

QString psdZooFile(const QString &name)
{
    return QFINDTESTDATA(u"../../3rdparty/psd-zoo/"_s + name);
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

const QPsdAbstractLayerItem *findLayer(const QPsdWidgetTreeItemModel &model, const QString &name,
                                       const QModelIndex &parent = QModelIndex())
{
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex index = model.index(r, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->name() == name)
            return item;
        if (const auto *child = findLayer(model, name, index))
            return child;
    }
    return nullptr;
}

} // namespace

void tst_VectorMaskFeather::featherDecoded()
{
    const QString path = psdZooFile(u"mask/vector_mask_feather.psd"_s);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule is not available");

    QPsdParser parser;
    parser.load(path);
    QPsdLayerRecord record;
    for (const auto &r : parser.layerAndMaskInformation().layerInfo().records()) {
        if (r.name() == "Feathered Vector")
            record = r;
    }
    const auto maskData = record.layerMaskAdjustmentLayerData();
    QVERIFY(maskData.maskParameters() & 0x08);  // vector mask feather
    QVERIFY(maskData.vectorMaskFeather() > 0);

    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const auto *layer = findLayer(model, u"Feathered Vector"_s);
    QVERIFY(layer);
    QVERIFY(layer->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None);
    QVERIFY(layer->vectorMaskFeather() > 0);
    QCOMPARE(layer->vectorMaskFeather(), maskData.vectorMaskFeather());
}

void tst_VectorMaskFeather::featherDefaultsToZero()
{
    const QString path = psdZooFile(u"mask/vector_mask_rectangle.psd"_s);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QPsdParser parser;
    parser.load(path);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    for (int r = 0; r < model.rowCount(); ++r) {
        const auto *item = model.layerItem(model.index(r, 0));
        QVERIFY(item);
        QCOMPARE(item->vectorMaskFeather(), 0.0);
    }
}

// The profile across the mask edge (left side and top side, through the
// canvas centre) follows Photoshop's merged Image Data. The rendering, a
// Gaussian blur of the mask with the feather as sigma, deviates by at most 3
// levels of 255 from the composite; 8 leaves room for rounding. A hard edge
// is off by more than 130 at the mask edge.
void tst_VectorMaskFeather::edgeProfile()
{
    const QString path = psdZooFile(u"mask/vector_mask_feather.psd"_s);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule is not available");

    const QImage reference = mergedImageData(path);
    const QImage rendered = renderPsdView(path);
    QVERIFY(!rendered.isNull());
    QCOMPARE(rendered.size(), reference.size());

    // The fill is solid inside and the white background shows outside; the
    // green channel carries the coverage
    const int inside = qGreen(reference.pixel(100, 100));
    const int outside = qGreen(reference.pixel(0, 100));
    QVERIFY(outside - inside > 200);

    // A hard edge would jump over its whole range at x = 30; Photoshop's
    // composite is still mid-way there and settles about 40 px further in
    const int midway = qGreen(reference.pixel(30, 100));
    QVERIFY(midway > inside + 60 && midway < outside - 60);

    int maxDiff = 0;
    for (int x = 0; x < 100; ++x) {
        maxDiff = qMax(maxDiff, qAbs(qGreen(rendered.pixel(x, 100)) - qGreen(reference.pixel(x, 100))));
        maxDiff = qMax(maxDiff, qAbs(qGreen(rendered.pixel(100, x)) - qGreen(reference.pixel(100, x))));
        maxDiff = qMax(maxDiff, qAbs(qGreen(rendered.pixel(199 - x, 100)) - qGreen(reference.pixel(199 - x, 100))));
        maxDiff = qMax(maxDiff, qAbs(qGreen(rendered.pixel(100, 199 - x)) - qGreen(reference.pixel(100, 199 - x))));
    }
    QVERIFY2(maxDiff <= 8, qPrintable(u"largest profile deviation %1"_s.arg(maxDiff)));
}

QTEST_MAIN(tst_VectorMaskFeather)
#include "tst_vectormaskfeather.moc"
