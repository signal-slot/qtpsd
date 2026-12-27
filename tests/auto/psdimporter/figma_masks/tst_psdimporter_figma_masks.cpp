// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QtPsdGui/QPsdImageLayerItem>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
using PathInfo = QPsdAbstractLayerItem::PathInfo;

// Offline import of the synthetic mask document (masks.json): what the
// importer produces as vector mask (clip) for each kind of Figma clip. All
// expected values are read from the JSON.
class tst_PsdImporterFigmaMasks : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void imageInstanceUniformRadius();
    void perCornerRadiiClip();
    void outlineFrameStroke();
    void circularClip();
    void vectorMaskNode();
    void missingNodeImageIsReported();

private:
    QJsonObject json(const QString &name) const { return m_nodes.value(name); }
    static QSizeF sizeOf(const QJsonObject &o)
    {
        const auto s = o["size"_L1].toObject();
        return { s["x"_L1].toDouble(), s["y"_L1].toDouble() };
    }
    QModelIndex index(const QString &name) const
    {
        return FigmaSynthetic::findLayer(&m_model, name);
    }
    const QPsdAbstractLayerItem *item(const QString &name) const
    {
        const auto i = index(name);
        return i.isValid() ? m_model.layerItem(i) : nullptr;
    }
    const QPsdShapeLayerItem *shape(const QString &name) const
    {
        return dynamic_cast<const QPsdShapeLayerItem *>(item(name));
    }
    // Number of layers below parent that carry a vector mask
    int maskedDescendants(const QModelIndex &parent) const
    {
        int n = 0;
        for (int i = 0; i < m_model.rowCount(parent); ++i) {
            const auto ix = m_model.index(i, 0, parent);
            if (m_model.layerItem(ix)->vectorMask().type != PathInfo::None)
                ++n;
            n += maskedDescendants(ix);
        }
        return n;
    }
    void collect(const QJsonObject &o)
    {
        m_nodes.insert(o["name"_L1].toString(), o);
        for (const auto &c : o["children"_L1].toArray())
            collect(c.toObject());
    }

    QTemporaryDir m_images;
    QPsdExporterTreeItemModel m_model;
    QHash<QString, QJsonObject> m_nodes;
};

void tst_PsdImporterFigmaMasks::initTestCase()
{
    const QString jsonPath = QFINDTESTDATA("../../shared/figma_synthetic/masks.json");
    QVERIFY2(!jsonPath.isEmpty(), "masks.json not found");
    QFile f(jsonPath);
    QVERIFY(f.open(QIODevice::ReadOnly));
    collect(QJsonDocument::fromJson(f.readAll()).object()["document"_L1].toObject());
    QVERIFY(m_nodes.contains(u"Mask Frame"_s));
    QVERIFY(m_images.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_images.path()));
    QVERIFY(QPsdImporterPlugin::plugin("figma"));
    // The fixture has no <nodeId>.png files: each image node is reported
    for (const auto &name : { u"Circle Photo"_s, u"Masked Rect"_s })
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(
            u"Figma layer \"%1\" .*node image missing"_s.arg(name)));
    QVERIFY(FigmaSynthetic::importDocument(&m_model, jsonPath, m_images.path()));
}

// An image node whose picture is absent keeps its layer (with its rect) and
// is reported by layer name; no pixels are invented.
void tst_PsdImporterFigmaMasks::missingNodeImageIsReported()
{
    const QString jsonPath = QFINDTESTDATA("../../shared/figma_synthetic/masks.json");
    for (const auto &name : { u"Circle Photo"_s, u"Masked Rect"_s })
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(
            u"Figma layer \"%1\" .*node image missing"_s.arg(name)));
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, jsonPath, m_images.path()));
    for (const auto &name : { u"Circle Photo"_s, u"Masked Rect"_s }) {
        const auto ix = FigmaSynthetic::findLayer(&model, name);
        QVERIFY2(ix.isValid(), qPrintable(name));
        const auto *l = model.layerItem(ix);
        QVERIFY(l);
        QCOMPARE(l->type(), QPsdAbstractLayerItem::Image);
        QVERIFY(!l->rect().isEmpty());
        QVERIFY(static_cast<const QPsdImageLayerItem *>(l)->image().isNull());
    }
}

// INSTANCE with an IMAGE fill, clipsContent and a uniform cornerRadius: the
// folder holds a RoundedRectangle mask; the image is a child layer, and the
// child that sticks out is not itself masked.
void tst_PsdImporterFigmaMasks::imageInstanceUniformRadius()
{
    const auto j = json(u"Photo Card"_s);
    QCOMPARE(j["type"_L1].toString(), u"INSTANCE"_s);
    const auto *folder = item(u"Photo Card"_s);
    QVERIFY(folder);
    QCOMPARE(folder->type(), QPsdAbstractLayerItem::Folder);
    const auto vm = folder->vectorMask();
    QCOMPARE(vm.type, PathInfo::RoundedRectangle);
    QCOMPARE(vm.rect, QRectF(QPointF(0, 0), sizeOf(j)));
    QCOMPARE(vm.radius, j["cornerRadius"_L1].toDouble());

    const auto folderIndex = index(u"Photo Card"_s);
    const auto image = FigmaSynthetic::findLayer(&m_model, u"Photo Card image"_s, folderIndex);
    QVERIFY(image.isValid());
    QCOMPARE(m_model.layerItem(image)->type(), QPsdAbstractLayerItem::Image);
    QCOMPARE(maskedDescendants(folderIndex), 0); // only the folder clips
    const auto tag = shape(u"Photo Tag"_s);
    QVERIFY(tag);
    QVERIFY(tag->rect().right() > folder->rect().right()); // sticks out of the clip
}

// FRAME with rectangleCornerRadii: different radii cannot be a
// RoundedRectangle, so the mask is a Path (rounded rectangle outline) held by
// the folder; the rectangle that sticks out is not masked itself.
void tst_PsdImporterFigmaMasks::perCornerRadiiClip()
{
    const auto j = json(u"Corner Frame"_s);
    const auto radii = j["rectangleCornerRadii"_L1].toArray();
    QCOMPARE(radii.size(), 4);
    const auto *folder = item(u"Corner Frame"_s);
    QVERIFY(folder);
    QCOMPARE(folder->type(), QPsdAbstractLayerItem::Folder);
    const auto vm = folder->vectorMask();
    QCOMPARE(vm.type, PathInfo::Path);
    const QSizeF size = sizeOf(j);
    QCOMPARE(vm.rect, QRectF(QPointF(0, 0), size));
    QCOMPARE(vm.path.boundingRect(), QRectF(QPointF(0, 0), size));

    // A corner with radius r > 0 cuts the corner point out of the path, a
    // corner with radius 0 keeps it. Figma order: tl, tr, br, bl.
    const QPointF corners[4] = { { 0, 0 }, { size.width(), 0 },
                                 { size.width(), size.height() }, { 0, size.height() } };
    const QPointF toward[4] = { { 0.5, 0.5 }, { -0.5, 0.5 }, { -0.5, -0.5 }, { 0.5, -0.5 } };
    for (int i = 0; i < 4; ++i) {
        QVERIFY(radii[i].toDouble() >= 0);
        QCOMPARE(vm.path.contains(corners[i] + toward[i]), radii[i].toDouble() == 0);
    }
    // the corner arc of the top-left radius: its centre is inside
    const qreal r0 = radii[0].toDouble();
    QVERIFY(vm.path.contains(QPointF(r0, r0)));

    QCOMPARE(maskedDescendants(index(u"Corner Frame"_s)), 0);
    const auto sticking = shape(u"Sticking Rect"_s);
    QVERIFY(sticking);
    QVERIFY(sticking->rect().right() > folder->rect().right());
    QVERIFY(sticking->rect().bottom() > folder->rect().bottom());
}

// Rounded outline frame with a stroke (strokeAlign INSIDE) around a text: no
// clipsContent, so no mask; the stroke is a separate synthetic shape above
// the content, a RoundedRectangle of the frame size.
void tst_PsdImporterFigmaMasks::outlineFrameStroke()
{
    const auto j = json(u"Outline Frame"_s);
    QCOMPARE(j["strokeAlign"_L1].toString(), u"INSIDE"_s);
    QVERIFY(!j["clipsContent"_L1].toBool());
    const auto *folder = item(u"Outline Frame"_s);
    QVERIFY(folder);
    QCOMPARE(folder->type(), QPsdAbstractLayerItem::Folder);
    QCOMPARE(folder->vectorMask().type, PathInfo::None);

    const auto frameIndex = index(u"Outline Frame"_s);
    const auto label = FigmaSynthetic::findLayer(&m_model, u"Outline Label"_s, frameIndex);
    QVERIFY(label.isValid());
    QCOMPARE(m_model.layerItem(label)->type(), QPsdAbstractLayerItem::Text);
    QCOMPARE(maskedDescendants(frameIndex), 0);

    const auto stroke = FigmaSynthetic::findLayer(&m_model, u"Outline Frame stroke"_s, frameIndex);
    QVERIFY(stroke.isValid());
    const auto *st = dynamic_cast<const QPsdShapeLayerItem *>(m_model.layerItem(stroke));
    QVERIFY(st);
    const auto pi = st->pathInfo();
    QCOMPARE(pi.type, PathInfo::RoundedRectangle);
    QCOMPARE(pi.rect, QRectF(QPointF(0, 0), sizeOf(j)));
    QCOMPARE(pi.radius, j["cornerRadius"_L1].toDouble());
    QCOMPARE(st->pen().widthF(), j["strokeWeight"_L1].toDouble());
    QCOMPARE(st->strokeAlignment(), QPsdShapeLayerItem::StrokeInside);
}

// Circular clip: cornerRadius is half the size, a RoundedRectangle with that
// radius held by the folder; the photo sticking out is an unmasked child.
void tst_PsdImporterFigmaMasks::circularClip()
{
    const auto j = json(u"Circle Clip"_s);
    const QSizeF size = sizeOf(j);
    QCOMPARE(size.width(), size.height());
    QCOMPARE(j["cornerRadius"_L1].toDouble(), size.width() / 2);
    const auto *folder = item(u"Circle Clip"_s);
    QVERIFY(folder);
    QCOMPARE(folder->type(), QPsdAbstractLayerItem::Folder);
    const auto vm = folder->vectorMask();
    QCOMPARE(vm.type, PathInfo::RoundedRectangle);
    QCOMPARE(vm.rect, QRectF(QPointF(0, 0), size));
    QCOMPARE(vm.radius, size.width() / 2);

    QCOMPARE(maskedDescendants(index(u"Circle Clip"_s)), 0);
    const auto photo = item(u"Circle Photo"_s);
    QVERIFY(photo);
    QVERIFY(photo->rect().left() < folder->rect().left()); // sticks out
    // the frame fill is a synthetic background shape with the same circle
    const auto *bg = shape(u"Circle Clip background"_s);
    QVERIFY(bg);
    QCOMPARE(bg->pathInfo().type, PathInfo::RoundedRectangle);
    QCOMPARE(bg->pathInfo().radius, size.width() / 2);
}

// A frame clipped by a non-rectangular path. The Figma REST format has no
// path clip on frames; the only non-rectangular clip is a VECTOR child with
// isMask that masks the siblings above it. The importer keeps it as a hidden
// Path shape layer (the PSD clipping base) and puts NO vector mask on the
// frame or on the masked sibling, so exporters cannot clip natively.
void tst_PsdImporterFigmaMasks::vectorMaskNode()
{
    const auto j = json(u"Mask Frame"_s);
    QVERIFY(!j["clipsContent"_L1].toBool());
    const auto mj = json(u"Triangle Mask"_s);
    QVERIFY(mj["isMask"_L1].toBool());

    const auto frameIndex = index(u"Mask Frame"_s);
    const auto *folder = m_model.layerItem(frameIndex);
    QCOMPARE(folder->vectorMask().type, PathInfo::None);

    // the mask node itself: a Path shape (the triangle from fillGeometry)
    const auto *mask = shape(u"Triangle Mask"_s);
    QVERIFY(mask);
    QCOMPARE(mask->pathInfo().type, PathInfo::Path);
    QCOMPARE(mask->pathInfo().path.boundingRect().size(), sizeOf(mj));
    QCOMPARE(mask->vectorMask().type, PathInfo::None);

    const auto masked = FigmaSynthetic::findLayer(&m_model, u"Masked Rect"_s, frameIndex);
    QVERIFY(masked.isValid());
    QEXPECT_FAIL("", "isMask VECTOR is not turned into a vector mask of the masked sibling: "
                     "it stays a hidden shape layer used as PSD clipping base", Continue);
    QCOMPARE(m_model.layerItem(masked)->vectorMask().type, PathInfo::Path);
    QEXPECT_FAIL("", "isMask VECTOR is not turned into a vector mask of the enclosing frame",
                 Continue);
    QCOMPARE(folder->vectorMask().type, PathInfo::Path);

    // The clipping relation exists in the model: the masked rectangle is
    // clipped to the layer below it, the mask layer.
    const auto maskIndex = index(u"Triangle Mask"_s);
    const auto clipBase = m_model.data(masked, QPsdExporterTreeItemModel::ClippingMaskIndexRole)
                              .value<QModelIndex>();
    QVERIFY(clipBase.isValid());
    QCOMPARE(clipBase.row(), maskIndex.row());
    QCOMPARE(clipBase.parent().row(), maskIndex.parent().row());
    QCOMPARE(clipBase.data().toString(), maskIndex.data().toString());
}

QTEST_MAIN(tst_PsdImporterFigmaMasks)
#include "tst_psdimporter_figma_masks.moc"
