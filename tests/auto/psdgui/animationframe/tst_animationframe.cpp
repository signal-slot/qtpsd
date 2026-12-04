// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtGui/QImage>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;

// Animation documents must render in the state Photoshop shows for the
// current frame / current time.
//
// ag-psd read/animation-timeline: "Layer 2" is a smart object with two frames
// (a video-timeline layer). Its stored pixels carry the frame's own 25%
// transparency, but Photoshop draws the video frame opaque, flattened onto
// black across the placed bounds (reference: docs/images/psd2png/ag-psd/
// read/animation-timeline/src.png, e.g. (64, 60, 57) at (50, 150)).
class tst_AnimationFrame : public QObject
{
    Q_OBJECT
private slots:
    void videoLayerFrameIsOpaque_data();
    void videoLayerFrameIsOpaque();
    void stillSmartObjectKeepsAlpha();
    void frameAnimationUsesActiveFrameState();

private:
    struct Loaded {
        QPsdParser parser;
        QPsdGuiLayerTreeItemModel model;
    };
    static const QPsdAbstractLayerItem *findLayer(const QPsdGuiLayerTreeItemModel &model, const QString &name,
                                                  const QModelIndex &parent = {});
    static QList<const QPsdAbstractLayerItem *> allLayers(const QPsdGuiLayerTreeItemModel &model,
                                                          const QModelIndex &parent = {});
    static bool load(Loaded &loaded, const QString &relativePath);
};

bool tst_AnimationFrame::load(Loaded &loaded, const QString &relativePath)
{
    const QString path = QFINDTESTDATA("../../3rdparty/ag-psd/test/"_L1 + relativePath);
    if (path.isEmpty())
        return false;
    loaded.parser.load(path);
    loaded.model.fromParser(loaded.parser);
    return true;
}

const QPsdAbstractLayerItem *tst_AnimationFrame::findLayer(const QPsdGuiLayerTreeItemModel &model,
                                                           const QString &name, const QModelIndex &parent)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->name() == name)
            return item;
        if (const auto *child = findLayer(model, name, index))
            return child;
    }
    return nullptr;
}

QList<const QPsdAbstractLayerItem *> tst_AnimationFrame::allLayers(const QPsdGuiLayerTreeItemModel &model,
                                                                   const QModelIndex &parent)
{
    QList<const QPsdAbstractLayerItem *> ret;
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *item = model.layerItem(index))
            ret.append(item);
        ret.append(allLayers(model, index));
    }
    return ret;
}

void tst_AnimationFrame::videoLayerFrameIsOpaque_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("read") << u"read/animation-timeline/src.psd"_s;
    QTest::newRow("read-write src") << u"read-write/animation-timeline/src.psd"_s;
    QTest::newRow("read-write expected") << u"read-write/animation-timeline/expected.psd"_s;
}

void tst_AnimationFrame::videoLayerFrameIsOpaque()
{
    QFETCH(QString, file);
    Loaded loaded;
    if (!load(loaded, file))
        QSKIP("ag-psd submodule not checked out");

    const auto *layer = findLayer(loaded.model, u"Layer 2"_s);
    QVERIFY(layer);
    const QImage image = layer->image().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!image.isNull());
    const QPoint origin = layer->rect().topLeft();

    // Inside the placed bounds: opaque, stored colour scaled by the frame's
    // 25% alpha (Photoshop reference: (64, 60, 57)).
    const QRgb inside = image.pixel(QPoint(50, 150) - origin);
    QCOMPARE(qAlpha(inside), 255);
    QVERIFY2(qAbs(qRed(inside) - 64) <= 4 && qAbs(qGreen(inside) - 60) <= 4 && qAbs(qBlue(inside) - 57) <= 4,
             qPrintable(QColor(inside).name()));

    // Outside the rotated placed bounds (top-right corner of the layer
    // rectangle) the layer stays transparent.
    const QRgb outside = image.pixel(QPoint(519, -17) - origin);
    QCOMPARE(qAlpha(outside), 0);

    // The opaque video frame hides "Layer 1" below it in the composite,
    // as in Photoshop.
    const auto *below = findLayer(loaded.model, u"Layer 1"_s);
    QVERIFY(below);
    QCOMPARE(qAlpha(below->image().pixel(QPoint(50, 150) - below->rect().topLeft())), 255);
}

void tst_AnimationFrame::stillSmartObjectKeepsAlpha()
{
    // Single-frame smart objects are not video layers: their pixels keep the
    // stored transparency.
    Loaded loaded;
    if (!load(loaded, u"read/smart-object/src.psd"_s))
        QSKIP("ag-psd submodule not checked out");

    int placed = 0;
    for (const auto *item : allLayers(loaded.model)) {
        const auto &record = item->record();
        if (!record.additionalLayerInformation().contains("SoLd"))
            continue;
        ++placed;
        const QImage stored = QtPsdGui::imageDataToImage(record.imageData(), record.imageData().header())
                                  .convertToFormat(QImage::Format_ARGB32);
        const QImage shown = item->image().convertToFormat(QImage::Format_ARGB32);
        QCOMPARE(shown.size(), stored.size());
        for (int y = 0; y < stored.height(); ++y) {
            for (int x = 0; x < stored.width(); ++x) {
                if (qAlpha(shown.pixel(x, y)) != qAlpha(stored.pixel(x, y)))
                    QFAIL(qPrintable(u"alpha changed at %1,%2 in %3"_s.arg(x).arg(y).arg(item->name())));
            }
        }
    }
    QVERIFY(placed > 0);
}

void tst_AnimationFrame::frameAnimationUsesActiveFrameState()
{
    // Frame animation (ag-psd read/animation-frame): Photoshop shows the
    // active frame (0), in which "Layer 1" is visible and "Layer 2" hidden.
    // The layer records already store that state.
    Loaded loaded;
    if (!load(loaded, u"read/animation-frame/src.psd"_s))
        QSKIP("ag-psd submodule not checked out");

    const auto *layer1 = findLayer(loaded.model, u"Layer 1"_s);
    const auto *layer2 = findLayer(loaded.model, u"Layer 2"_s);
    QVERIFY(layer1);
    QVERIFY(layer2);
    QVERIFY(layer1->isVisible());
    QVERIFY(!layer2->isVisible());
}

QTEST_MAIN(tst_AnimationFrame)
#include "tst_animationframe.moc"
