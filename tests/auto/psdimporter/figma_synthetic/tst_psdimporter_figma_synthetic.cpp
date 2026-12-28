// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/qmath.h>
#include <QtTest/QtTest>

#include <cmath>

using namespace Qt::StringLiterals;

// Offline import of the synthetic Figma REST document (local .json source).
class tst_PsdImporterFigmaSynthetic : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void rotatedRectangleIsPath_data() { sizeRows(); }
    void rotatedRectangleIsPath();
    void rotatedTextTransform_data() { sizeRows(); }
    void rotatedTextTransform();
    void unrotatedNodesUnchanged_data() { sizeRows(); }
    void unrotatedNodesUnchanged();
    void rotatedEllipseAndPointText();
    void framePositions_data() { sizeRows(); }
    void framePositions();
    void roundedClipAndBackground_data() { sizeRows(); }
    void roundedClipAndBackground();
    void hiddenInstanceChildIsDropped_data() { sizeRows(); }
    void hiddenInstanceChildIsDropped();
    void instanceOverrideKeepsChildren_data() { sizeRows(); }
    void instanceOverrideKeepsChildren();
    void frameStroke_data() { sizeRows(); }
    void frameStroke();
    void arcData_data() { sizeRows(); }
    void arcData();
    void arcDataFallback_data() { sizeRows(); }
    void arcDataFallback();
    void missingImageIsReportedByName();

private:
    // The fixture imported at one frame size, with its JSON node table
    struct Variant {
        QString json;
        QJsonObject root;   // the "document" object
        QPsdExporterTreeItemModel model;
        QJsonObject node(const QString &name) const { return FigmaSynthetic::findNode(root, name); }
        // The node's relativeTransform as Qt's row-vector QTransform
        QTransform matrix(const QString &name) const;
        QPointF translation(const QString &name) const;
        QSizeF size(const QString &name) const;
        QSizeF bbox(const QString &name) const;
    };
    static void sizeRows();
    Variant &variant(int size);
    void checkArcs(Variant &v, const QPsdExporterTreeItemModel &model);

    QString m_json;
    QTemporaryDir m_images;
    QTemporaryDir m_variants;
    QMap<int, Variant *> m_cache;
};

void tst_PsdImporterFigmaSynthetic::sizeRows()
{
    QTest::addColumn<int>("size");
    for (int size : FigmaSynthetic::frameSizes())
        QTest::newRow(qPrintable(QString::number(size))) << size;
}

QTransform tst_PsdImporterFigmaSynthetic::Variant::matrix(const QString &name) const
{
    const auto m = node(name).value(u"relativeTransform"_s).toArray();
    const auto r0 = m.at(0).toArray(), r1 = m.at(1).toArray();
    return QTransform(r0.at(0).toDouble(), r1.at(0).toDouble(), r0.at(1).toDouble(),
                      r1.at(1).toDouble(), r0.at(2).toDouble(), r1.at(2).toDouble());
}

QPointF tst_PsdImporterFigmaSynthetic::Variant::translation(const QString &name) const
{
    const QTransform t = matrix(name);
    return { t.dx(), t.dy() };
}

QSizeF tst_PsdImporterFigmaSynthetic::Variant::size(const QString &name) const
{
    const auto o = node(name).value(u"size"_s).toObject();
    return { o.value(u"x"_s).toDouble(), o.value(u"y"_s).toDouble() };
}

QSizeF tst_PsdImporterFigmaSynthetic::Variant::bbox(const QString &name) const
{
    const auto o = node(name).value(u"absoluteBoundingBox"_s).toObject();
    return { o.value(u"width"_s).toDouble(), o.value(u"height"_s).toDouble() };
}

tst_PsdImporterFigmaSynthetic::Variant &tst_PsdImporterFigmaSynthetic::variant(int size)
{
    if (auto *v = m_cache.value(size))
        return *v;
    auto *v = new Variant;
    v->json = m_variants.filePath(u"document%1.json"_s.arg(size));
    if (qFuzzyIsNull(FigmaSynthetic::writeScaledDocument(m_json, size, v->json)))
        qFatal("cannot write the %d variant", size);
    QFile in(v->json);
    if (!in.open(QIODevice::ReadOnly))
        qFatal("cannot read the %d variant", size);
    v->root = QJsonDocument::fromJson(in.readAll()).object().value(u"document"_s).toObject();
    if (!FigmaSynthetic::importDocument(&v->model, v->json, m_images.path()))
        qFatal("cannot import the %d variant", size);
    m_cache.insert(size, v);
    return *v;
}

void tst_PsdImporterFigmaSynthetic::initTestCase()
{
    m_json = QFINDTESTDATA("../../shared/figma_synthetic/document.json");
    QVERIFY2(!m_json.isEmpty(), "document.json not found");
    QVERIFY(m_images.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_images.path()));
    QVERIFY(QPsdImporterPlugin::plugin("figma"));
    QVERIFY(m_variants.isValid());
    // The fixture's own frame size is the first variant's reference
    const auto &v = variant(FigmaSynthetic::frameSizes().first());
    QVERIFY(!v.root.isEmpty());
}

static bool near(const QPointF &p, const QPointF &q, qreal eps = 0.5)
{
    return std::hypot(p.x() - q.x(), p.y() - q.y()) < eps;
}

static QString pt(const QPointF &p)
{
    return u"(%1, %2)"_s.arg(p.x()).arg(p.y());
}

void tst_PsdImporterFigmaSynthetic::rotatedRectangleIsPath()
{
    // 'Bar' is a thin rectangle rotated by its relativeTransform; its bbox is
    // the rotated bounds (absoluteBoundingBox).
    QFETCH(int, size);
    Variant &v = variant(size);
    auto &model = v.model;
    const auto frame = FigmaSynthetic::findLayer(&model, u"Frame A"_s);
    const auto bar = FigmaSynthetic::findLayer(&model, u"Bar"_s, frame);
    QVERIFY(frame.isValid() && bar.isValid());
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(bar));
    QVERIFY(shape);
    const auto info = shape->pathInfo();
    QCOMPARE(info.type, QPsdAbstractLayerItem::PathInfo::Path);
    const QPainterPath &path = info.path;
    QCOMPARE(path.elementCount(), 5); // moveTo + 4 lineTo (closed rectangle)

    // The path's edges are the unrotated rectangle rotated by the matrix
    const QTransform m = v.matrix(u"Bar"_s);
    const QSizeF barSize = v.size(u"Bar"_s);
    const QPointF e0 = path.elementAt(0), e1 = path.elementAt(1), e3 = path.elementAt(3);
    QVERIFY2(near(e1 - e0, m.map(QPointF(barSize.width(), 0)) - m.map(QPointF(0, 0)), 0.01), qPrintable(pt(e1 - e0)));
    QVERIFY2(near(e3 - e0, m.map(QPointF(0, barSize.height())) - m.map(QPointF(0, 0)), 0.01), qPrintable(pt(e3 - e0)));
    const qreal angle = qRadiansToDegrees(std::atan2(e1.y() - e0.y(), e1.x() - e0.x()));
    const qreal expected = qRadiansToDegrees(std::atan2(m.m12(), m.m11()));
    QVERIFY2(qAbs(angle - expected) < 0.1, qPrintable(QString::number(angle)));
    const QSizeF bbox = v.bbox(u"Bar"_s);
    QVERIFY(qAbs(path.boundingRect().width() - bbox.width()) < 0.01);
    QVERIFY(qAbs(path.boundingRect().height() - bbox.height()) < 0.01);
    QVERIFY(near(path.boundingRect().topLeft(), QPointF(0, 0), 1e-6));

    // Placed at the node's rect: the path's (0,0) corner lands on the
    // matrix's translation in the parent frame
    const QPointF frameOrigin = model.layerItem(frame)->rect().topLeft();
    const QPointF corner = QPointF(shape->rect().topLeft()) + e0;
    QVERIFY2(near(corner - frameOrigin, v.translation(u"Bar"_s), 1.0), qPrintable(pt(corner - frameOrigin)));
    QVERIFY(qAbs(shape->rect().width() - bbox.width()) <= 1);
    QVERIFY(qAbs(shape->rect().height() - bbox.height()) <= 1);
}

void tst_PsdImporterFigmaSynthetic::rotatedTextTransform()
{
    // Paragraph texts rotated by their relativeTransform (y-down sense:
    // positive turns clockwise on screen).
    QFETCH(int, size);
    Variant &v = variant(size);
    auto &model = v.model;
    const auto frame = FigmaSynthetic::findLayer(&model, u"Frame A"_s);
    QVERIFY(frame.isValid());
    const QPointF frameOrigin = model.layerItem(frame)->rect().topLeft();
    for (const QString &name : { u"Tilt Up"_s, u"Tilt Down"_s }) {
        const QTransform m = v.matrix(name);
        const qreal angle = qRadiansToDegrees(std::atan2(m.m12(), m.m11()));
        QVERIFY(qAbs(angle) > 1);
        const auto index = FigmaSynthetic::findLayer(&model, name, frame);
        QVERIFY2(index.isValid(), qPrintable(name));
        const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(index));
        QVERIFY2(text, qPrintable(name));
        QCOMPARE(text->textType(), QPsdTextLayerItem::TextType::ParagraphText);
        QVERIFY2(qAbs(text->rotationAngle() - angle) < 0.1,
                 qPrintable(name + u": "_s + QString::number(text->rotationAngle())));
        const QTransform t = text->transform();
        QVERIFY(qAbs(std::hypot(t.m11(), t.m12()) - 1.0) < 0.01);
        // Text space is the unrotated box; its origin (the box's top-left)
        // maps onto the matrix's translation in the parent frame.
        QCOMPARE(text->bounds(), QRectF(QPointF(0, 0), v.size(name)));
        QVERIFY2(near(t.map(QPointF(0, 0)) - frameOrigin, v.translation(name), 1.0),
                 qPrintable(name + u": "_s + pt(t.map(QPointF(0, 0)) - frameOrigin)));
        QCOMPARE(text->textOrigin(), QPointF(t.dx(), t.dy()));
        // The rotated box fills the layer rect (the rotated bounds)
        const QRectF mapped = t.mapRect(text->bounds());
        QVERIFY2(near(mapped.topLeft(), QPointF(text->rect().topLeft()), 1.0), qPrintable(pt(mapped.topLeft())));
        QVERIFY(qAbs(mapped.width() - v.bbox(name).width()) < 0.01);
        QVERIFY(qAbs(mapped.height() - v.bbox(name).height()) < 0.01);
    }
}

void tst_PsdImporterFigmaSynthetic::unrotatedNodesUnchanged()
{
    QFETCH(int, size);
    Variant &v = variant(size);
    auto &model = v.model;
    const auto frame = FigmaSynthetic::findLayer(&model, u"Frame A"_s);
    const QPointF frameOrigin = model.layerItem(frame)->rect().topLeft();
    // Rects are whole pixels: a fractional Figma box may be off by one, and
    // a rectangle's rect is the whole-pixel box enclosing its exact box
    auto closeRect = [&](const QString &name, const QRect &rect) {
        const QRectF expected(frameOrigin + v.translation(name), v.size(name));
        return near(rect.topLeft(), expected.topLeft(), 1.01)
            && qAbs(rect.width() - expected.width()) < 2 && qAbs(rect.height() - expected.height()) < 2;
    };

    const auto label = FigmaSynthetic::findLayer(&model, u"Label"_s, frame);
    QVERIFY(label.isValid());
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(label));
    QVERIFY(text);
    QVERIFY(text->transform().isIdentity());
    QVERIFY(text->bounds().isNull());
    QVERIFY(closeRect(u"Label"_s, text->rect()));
    QCOMPARE(text->textFrame().left(), qreal(text->rect().left()));
    QVERIFY(qAbs(text->textFrame().width() - v.size(u"Label"_s).width()) <= 1);
    QVERIFY(qAbs(text->textFrame().height() - v.size(u"Label"_s).height()) <= 1);

    for (const QString &name : { u"Overflow"_s, u"Half"_s }) {
        const auto index = FigmaSynthetic::findLayer(&model, name, frame);
        QVERIFY2(index.isValid(), qPrintable(name));
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(index));
        QVERIFY(shape);
        QVERIFY2(closeRect(name, shape->rect()), qPrintable(name));
        QCOMPARE(shape->pathInfo().type, QPsdAbstractLayerItem::PathInfo::Rectangle);
        // the path rect keeps the node's exact size inside the whole-pixel layer rect
        const QRectF pr = shape->pathInfo().rect;
        QVERIFY2(qAbs(pr.width() - v.size(name).width()) < 1e-6
                 && qAbs(pr.height() - v.size(name).height()) < 1e-6, qPrintable(name));
        QVERIFY2(pr.x() >= 0 && pr.y() >= 0 && pr.right() <= shape->rect().width() + 1e-6
                 && pr.bottom() <= shape->rect().height() + 1e-6, qPrintable(name));
    }
}

void tst_PsdImporterFigmaSynthetic::rotatedEllipseAndPointText()
{
    // A plain ELLIPSE (full arcData as Figma writes it) of size 100x50
    // rotated 30 degrees, and an auto-width (point) TEXT rotated 90 degrees.
    auto box = [](qreal x, qreal y, qreal w, qreal h) {
        return QJsonObject{ { u"x"_s, x }, { u"y"_s, y }, { u"width"_s, w }, { u"height"_s, h } };
    };
    auto matrix = [](qreal a, qreal b, qreal tx, qreal c, qreal d, qreal ty) {
        return QJsonArray{ QJsonArray{ a, b, tx }, QJsonArray{ c, d, ty } };
    };
    const QJsonArray white{ QJsonObject{ { u"type"_s, u"SOLID"_s },
                                         { u"color"_s, QJsonObject{ { u"r"_s, 1 }, { u"g"_s, 1 }, { u"b"_s, 1 }, { u"a"_s, 1 } } } } };
    const qreal c30 = std::cos(qDegreesToRadians(30.0)), s30 = std::sin(qDegreesToRadians(30.0));
    // Ellipse: local centre (50,25) maps to (100,250) + (50c - 25s, 50s + 25c)
    const QPointF ellipseCentre(100 + 50 * c30 - 25 * s30, 250 + 50 * s30 + 25 * c30);
    const qreal ehw = std::hypot(50 * c30, 25 * s30), ehh = std::hypot(50 * s30, 25 * c30);
    const QJsonObject ellipse{
        { u"id"_s, u"9:2"_s }, { u"name"_s, u"Oval"_s }, { u"type"_s, u"ELLIPSE"_s },
        { u"absoluteBoundingBox"_s, box(ellipseCentre.x() - ehw, ellipseCentre.y() - ehh, 2 * ehw, 2 * ehh) },
        { u"size"_s, QJsonObject{ { u"x"_s, 100 }, { u"y"_s, 50 } } },
        { u"relativeTransform"_s, matrix(c30, -s30, 100, s30, c30, 250) },
        { u"arcData"_s, QJsonObject{ { u"startingAngle"_s, 0 }, { u"endingAngle"_s, 6.2831854820251465 }, { u"innerRadius"_s, 0 } } },
        { u"fills"_s, white },
    };
    // Point text 80x29 rotated 90 degrees: (x,y) -> (200 - y, 100 + x)
    const QJsonObject text{
        { u"id"_s, u"9:3"_s }, { u"name"_s, u"Spin"_s }, { u"type"_s, u"TEXT"_s },
        { u"absoluteBoundingBox"_s, box(171, 100, 29, 80) },
        { u"size"_s, QJsonObject{ { u"x"_s, 80 }, { u"y"_s, 29 } } },
        { u"relativeTransform"_s, matrix(0, -1, 200, 1, 0, 100) },
        { u"characters"_s, u"Spin"_s },
        { u"style"_s, QJsonObject{ { u"fontFamily"_s, u"Inter"_s }, { u"fontSize"_s, 24 },
                                   { u"textAlignHorizontal"_s, u"LEFT"_s },
                                   { u"textAutoResize"_s, u"WIDTH_AND_HEIGHT"_s } } },
        { u"fills"_s, white },
    };
    const QJsonObject frameNode{
        { u"id"_s, u"9:1"_s }, { u"name"_s, u"Holder"_s }, { u"type"_s, u"FRAME"_s },
        { u"absoluteBoundingBox"_s, box(0, 0, 400, 400) },
        { u"size"_s, QJsonObject{ { u"x"_s, 400 }, { u"y"_s, 400 } } },
        { u"relativeTransform"_s, matrix(1, 0, 0, 0, 1, 0) },
        { u"fills"_s, QJsonArray{} },
        { u"children"_s, QJsonArray{ ellipse, text } },
    };
    const QJsonObject doc{
        { u"name"_s, u"Rotation"_s },
        { u"document"_s, QJsonObject{
            { u"id"_s, u"0:0"_s }, { u"name"_s, u"Document"_s }, { u"type"_s, u"DOCUMENT"_s },
            { u"children"_s, QJsonArray{ QJsonObject{
                { u"id"_s, u"0:1"_s }, { u"name"_s, u"Page 1"_s }, { u"type"_s, u"CANVAS"_s },
                { u"children"_s, QJsonArray{ frameNode } } } } } } },
    };
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(u"rotation.json"_s);
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QJsonDocument(doc).toJson());
    file.close();

    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, path, dir.path()));
    const auto holder = FigmaSynthetic::findLayer(&model, u"Holder"_s);
    QVERIFY(holder.isValid());
    const QPointF holderOrigin = model.layerItem(holder)->rect().topLeft();

    const auto oval = FigmaSynthetic::findLayer(&model, u"Oval"_s, holder);
    QVERIFY(oval.isValid());
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(oval));
    QVERIFY(shape);
    QCOMPARE(shape->pathInfo().type, QPsdAbstractLayerItem::PathInfo::Path);
    const QPainterPath &ep = shape->pathInfo().path;
    QVERIFY2(qAbs(ep.boundingRect().width() - 2 * ehw) < 0.5, qPrintable(QString::number(ep.boundingRect().width())));
    QVERIFY(qAbs(ep.boundingRect().height() - 2 * ehh) < 0.5);
    // Along the rotated major axis the ellipse reaches 50 from its centre,
    // across it only 25
    const QPointF centre(ehw, ehh);
    QVERIFY(ep.contains(centre + 0.95 * QPointF(50 * c30, 50 * s30)));
    QVERIFY(!ep.contains(centre + 1.5 * QPointF(-25 * s30, 25 * c30)));
    QVERIFY(near(QPointF(shape->rect().topLeft()) + centre - holderOrigin, ellipseCentre, 1.0));

    const auto spin = FigmaSynthetic::findLayer(&model, u"Spin"_s, holder);
    QVERIFY(spin.isValid());
    const auto *t = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(spin));
    QVERIFY(t);
    QCOMPARE(t->textType(), QPsdTextLayerItem::TextType::PointText);
    QVERIFY2(qAbs(t->rotationAngle() - 90.0) < 0.01, qPrintable(QString::number(t->rotationAngle())));
    // Point text: text space origin is the first baseline anchor (left
    // aligned: the box's left edge), bounds() the box around it.
    const QRectF b = t->bounds();
    QCOMPARE(b.size(), QSizeF(80, 29));
    QCOMPARE(b.left(), 0.0);
    QVERIFY(b.top() < 0);
    QVERIFY(near(t->transform().map(b.topLeft()) - holderOrigin, QPointF(200, 100), 0.01));
    QCOMPARE(t->textOrigin(), t->transform().map(QPointF(0, 0)));
}

void tst_PsdImporterFigmaSynthetic::framePositions()
{
    QFETCH(int, size);
    Variant &v = variant(size);
    auto &model = v.model;
    const auto section = FigmaSynthetic::findLayer(&model, u"Section 1"_s);
    const auto a = FigmaSynthetic::findLayer(&model, u"Frame A"_s);
    const auto b = FigmaSynthetic::findLayer(&model, u"Frame B"_s);
    QVERIFY(section.isValid() && a.isValid() && b.isValid());
    const QRect ra = model.layerItem(a)->rect();
    const QRect rb = model.layerItem(b)->rect();
    const QRect rs = model.layerItem(section)->rect();
    QCOMPARE(ra.size(), v.size(u"Frame A"_s).toSize());
    QCOMPARE(rb.size(), v.size(u"Frame B"_s).toSize());
    QCOMPARE(ra.width(), size);
    QVERIFY(qAbs((rb.left() - ra.left()) - (v.translation(u"Frame B"_s).x() - v.translation(u"Frame A"_s).x())) <= 1);
    QCOMPARE(rb.top(), ra.top());
    QVERIFY(near(ra.topLeft() - rs.topLeft(), v.translation(u"Frame A"_s), 1.01));
}

void tst_PsdImporterFigmaSynthetic::roundedClipAndBackground()
{
    QFETCH(int, size);
    Variant &v = variant(size);
    auto &model = v.model;
    for (const auto &name : { u"Frame A"_s, u"Frame B"_s }) {
        const auto folder = FigmaSynthetic::findLayer(&model, name);
        QVERIFY2(folder.isValid(), qPrintable(name));
        const auto *item = model.layerItem(folder);
        QCOMPARE(item->type(), QPsdAbstractLayerItem::Folder);
        const auto mask = item->vectorMask();
        QVERIFY2(mask.type != QPsdAbstractLayerItem::PathInfo::None, qPrintable(name));
        QCOMPARE(mask.type, QPsdAbstractLayerItem::PathInfo::RoundedRectangle);
        QCOMPARE(mask.radius, v.node(name).value(u"cornerRadius"_s).toDouble());
        QCOMPARE(mask.rect.size(), v.size(name));

        const auto bg = FigmaSynthetic::findLayer(&model, name + u" background"_s, folder);
        QVERIFY2(bg.isValid(), qPrintable(name));
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(bg));
        QVERIFY(shape);
        QCOMPARE(shape->brush().color().rgb(), QColor(Qt::black).rgb());
    }
}

void tst_PsdImporterFigmaSynthetic::hiddenInstanceChildIsDropped()
{
    // 'Dot' is visible, 'Hidden' has visible=false in the instance.
    QFETCH(int, size);
    auto &model = variant(size).model;
    QVERIFY(FigmaSynthetic::findLayer(&model, u"Dot"_s).isValid());
    QVERIFY(!FigmaSynthetic::findLayer(&model, u"Hidden"_s).isValid());
}

// An instance that draws exactly its master (Badge) is a reference to the
// master with no children. An instance that hides a node its master shows
// (Chip: the boolean component property "Show Flag" is false, so the
// instance's copy of Flag has visible=false) keeps its own children, without
// the hidden one; the master keeps the Flag.
void tst_PsdImporterFigmaSynthetic::instanceOverrideKeepsChildren()
{
    QFETCH(int, size);
    auto &model = variant(size).model;
    // every folder named name, depth first
    std::function<void(const QModelIndex &, const QString &, QList<QModelIndex> *)> collect =
            [&](const QModelIndex &parent, const QString &name, QList<QModelIndex> *found) {
        for (int i = 0; i < model.rowCount(parent); ++i) {
            const QModelIndex index = model.index(i, 0, parent);
            const auto *item = model.layerItem(index);
            if (item && item->type() == QPsdAbstractLayerItem::Folder && item->name() == name)
                found->append(index);
            collect(index, name, found);
        }
    };
    auto instanceAndMaster = [&](const QString &name, QModelIndex *instance, QModelIndex *master) {
        QList<QModelIndex> found;
        collect({}, name, &found);
        for (const auto &index : found) {
            if (!model.layerItem(index)->componentName().isEmpty())
                *master = index;
            else
                *instance = index;
        }
    };

    QModelIndex badge, badgeMaster;
    instanceAndMaster(u"Badge"_s, &badge, &badgeMaster);
    QVERIFY(badge.isValid());
    QVERIFY(badgeMaster.isValid());
    QCOMPARE(model.layerItem(badgeMaster)->componentName(), u"Badge"_s);
    QCOMPARE(model.layerItem(badge)->referencedComponent(), u"Badge"_s);
    QCOMPARE(model.rowCount(badge), 0);
    QVERIFY(FigmaSynthetic::findLayer(&model, u"Dot"_s, badgeMaster).isValid());

    QModelIndex chip, chipMaster;
    instanceAndMaster(u"Chip"_s, &chip, &chipMaster);
    QVERIFY(chip.isValid());
    QVERIFY(chipMaster.isValid());
    QCOMPARE(model.layerItem(chipMaster)->componentName(), u"Chip"_s);
    QVERIFY(model.layerItem(chip)->referencedComponent().isEmpty());
    QVERIFY(FigmaSynthetic::findLayer(&model, u"Chip Body"_s, chip).isValid());
    QVERIFY(!FigmaSynthetic::findLayer(&model, u"Flag"_s, chip).isValid());
    QVERIFY(FigmaSynthetic::findLayer(&model, u"Chip Body"_s, chipMaster).isValid());
    QVERIFY(FigmaSynthetic::findLayer(&model, u"Flag"_s, chipMaster).isValid());
    // the instance keeps its own fill as a background shape
    QVERIFY(FigmaSynthetic::findLayer(&model, u"Chip background"_s, chip).isValid());
}

void tst_PsdImporterFigmaSynthetic::frameStroke()
{
    QFETCH(int, size);
    Variant &v = variant(size);
    auto &model = v.model;
    const auto card = FigmaSynthetic::findLayer(&model, u"Card"_s);
    QVERIFY(card.isValid());
    const auto st = FigmaSynthetic::findLayer(&model, u"Card stroke"_s, card);
    QVERIFY(st.isValid());
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(st));
    QVERIFY(shape);
    QCOMPARE(shape->brush().style(), Qt::NoBrush);
    QCOMPARE(shape->pen().widthF(), v.node(u"Card"_s).value(u"strokeWeight"_s).toDouble());
    QCOMPARE(shape->pen().color().rgb(), QColor(Qt::white).rgb());
    QCOMPARE(shape->strokeAlignment(), QPsdShapeLayerItem::StrokeInside);
    const auto path = shape->pathInfo();
    QCOMPARE(path.type, QPsdAbstractLayerItem::PathInfo::RoundedRectangle);
    QCOMPARE(path.radius, v.node(u"Card"_s).value(u"cornerRadius"_s).toDouble());
    QCOMPARE(path.rect.size().toSize(), v.size(u"Card"_s).toSize());
    // Stroke is the top-most child, above 'Inner'.
    QCOMPARE(model.parent(st), card);
    QCOMPARE(st.row(), 0);
    const auto inner = FigmaSynthetic::findLayer(&model, u"Inner"_s, card);
    QVERIFY(inner.isValid());
    QVERIFY(inner.row() > st.row());

    // Frames without a stroke keep their model: no stroke node.
    for (const auto &name : { u"Frame A"_s, u"Frame B"_s }) {
        const auto f = FigmaSynthetic::findLayer(&model, name);
        QVERIFY(f.isValid());
        QVERIFY(!FigmaSynthetic::findLayer(&model, name + u" stroke"_s, f).isValid());
        QVERIFY(FigmaSynthetic::findLayer(&model, name + u" background"_s, f).isValid());
    }
}

static QPointF onArc(const QPointF &c, qreal r, qreal angle)
{
    return c + QPointF(r * std::cos(angle), r * std::sin(angle));
}

static void collectShapes(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                          QList<const QPsdShapeLayerItem *> *out)
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        if (const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(index)))
            out->append(shape);
        collectShapes(model, index, out);
    }
}

void tst_PsdImporterFigmaSynthetic::checkArcs(Variant &v, const QPsdExporterTreeItemModel &model)
{
    // Arc: a ring; angles and innerRadius come from the node's arcData.
    const auto arcIndex = FigmaSynthetic::findLayer(&model, u"Arc"_s);
    QVERIFY(arcIndex.isValid());
    const auto *arc = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(arcIndex));
    QVERIFY(arc);
    const auto arcInfo = arc->pathInfo();
    QCOMPARE(arcInfo.type, QPsdAbstractLayerItem::PathInfo::Path);
    const auto arcData = v.node(u"Arc"_s).value(u"arcData"_s).toObject();
    const QSizeF arcSize = v.size(u"Arc"_s);
    const QPointF c(arcSize.width() / 2, arcSize.height() / 2);
    const qreal r = arcSize.width() / 2;
    const qreal mid = (arcData.value(u"startingAngle"_s).toDouble() + arcData.value(u"endingAngle"_s).toDouble()) / 2;
    const qreal inner = arcData.value(u"innerRadius"_s).toDouble();
    QVERIFY(inner > 0);
    QVERIFY(arcInfo.path.contains(onArc(c, (1 + inner) / 2 * r, mid)));
    QVERIFY(!arcInfo.path.contains(c));
    QVERIFY(!arcInfo.path.contains(onArc(c, 0.5 * inner * r, mid)));   // in the hole
    QVERIFY(!arcInfo.path.contains(onArc(c, (1 + inner) / 2 * r, mid + M_PI)));   // outside the range

    // Sector: a pie; angles come from the node's arcData.
    const auto sectorIndex = FigmaSynthetic::findLayer(&model, u"Sector"_s);
    QVERIFY(sectorIndex.isValid());
    const auto *sector = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(sectorIndex));
    QVERIFY(sector);
    const auto sectorInfo = sector->pathInfo();
    QCOMPARE(sectorInfo.type, QPsdAbstractLayerItem::PathInfo::Path);
    const auto sd = v.node(u"Sector"_s).value(u"arcData"_s).toObject();
    const qreal smid = (sd.value(u"startingAngle"_s).toDouble() + sd.value(u"endingAngle"_s).toDouble()) / 2;
    const QSizeF sectorSize = v.size(u"Sector"_s);
    const QPointF sc(sectorSize.width() / 2, sectorSize.height() / 2);
    const qreal sr = sectorSize.width() / 2;
    QVERIFY(sectorInfo.path.contains(onArc(sc, sr / 2, smid)));
    QVERIFY(sectorInfo.path.contains(sc + QPointF(0.2 * sr, 0)));
    QVERIFY(!sectorInfo.path.contains(onArc(sc, sr / 2, smid + M_PI)));
    QVERIFY(!sectorInfo.path.contains(onArc(sc, sr / 2, smid + M_PI / 2)));
    QVERIFY(!sectorInfo.path.contains(onArc(sc, sr / 2, smid - M_PI / 2)));

    // No shape in Frame A is a full disc of the Arc's size.
    const auto frameA = FigmaSynthetic::findLayer(&model, u"Frame A"_s);
    QVERIFY(frameA.isValid());
    QList<const QPsdShapeLayerItem *> shapes;
    collectShapes(model, frameA, &shapes);
    QVERIFY(!shapes.isEmpty());
    for (const auto *shape : shapes) {
        const auto info = shape->pathInfo();
        const bool bigEnough = info.type == QPsdAbstractLayerItem::PathInfo::Path
            ? info.path.boundingRect().width() > arcSize.width() - 1 && info.path.boundingRect().height() > arcSize.height() - 1
            : false;
        if (bigEnough)
            QVERIFY2(!info.path.contains(c), qPrintable(shape->name()));
    }
}

void tst_PsdImporterFigmaSynthetic::arcData()
{
    QFETCH(int, size);
    Variant &v = variant(size);
    checkArcs(v, v.model);
}

static void stripFillGeometry(QJsonValue &v, const QSet<QString> &names)
{
    if (v.isArray()) {
        QJsonArray a = v.toArray();
        for (int i = 0; i < a.size(); ++i) {
            QJsonValue e = a[i];
            stripFillGeometry(e, names);
            a[i] = e;
        }
        v = a;
    } else if (v.isObject()) {
        QJsonObject o = v.toObject();
        if (names.contains(o[u"name"_s].toString()))
            o.remove(u"fillGeometry"_s);
        for (auto it = o.begin(); it != o.end(); ++it) {
            QJsonValue e = it.value();
            stripFillGeometry(e, names);
            it.value() = e;
        }
        v = o;
    }
}

void tst_PsdImporterFigmaSynthetic::arcDataFallback()
{
    // Without fillGeometry the importer builds the arc itself.
    QFETCH(int, size);
    Variant &v = variant(size);
    QFile in(v.json);
    QVERIFY(in.open(QIODevice::ReadOnly));
    QJsonValue root = QJsonDocument::fromJson(in.readAll()).object();
    stripFillGeometry(root, { u"Arc"_s, u"Sector"_s });
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(u"nogeom.json"_s);
    QFile out(path);
    QVERIFY(out.open(QIODevice::WriteOnly));
    out.write(QJsonDocument(root.toObject()).toJson());
    out.close();
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, path, m_images.path()));
    checkArcs(v, model);
}

static QStringList *g_warnings = nullptr;
static void collectWarnings(QtMsgType type, const QMessageLogContext &, const QString &msg)
{
    if (type == QtWarningMsg && g_warnings)
        g_warnings->append(msg);
}

// A missing picture is reported with the layer name through the importer's
// shared warnMissingImage() helper. The .fig and REST paths call the same
// helper but cannot run offline (a .fig archive needs a kiwi encoder; REST
// needs Figma credentials), so the offline path exercises the shared code.
void tst_PsdImporterFigmaSynthetic::missingImageIsReportedByName()
{
    QTemporaryDir empty;
    QVERIFY(empty.isValid());
    QStringList warnings;
    g_warnings = &warnings;
    const auto old = qInstallMessageHandler(collectWarnings);
    QPsdExporterTreeItemModel model;
    const bool ok = FigmaSynthetic::importDocument(&model, m_json, empty.path());
    qInstallMessageHandler(old);
    g_warnings = nullptr;
    QVERIFY(ok);
    const QRegularExpression re(uR"(^Figma layer ".+" \( \S+ \): image fill missing: img1\.png$)"_s);
    int n = 0;
    for (const auto &w : std::as_const(warnings))
        if (re.match(w).hasMatch())
            ++n;
    QVERIFY2(n > 0, qPrintable(warnings.join(u'\n')));
}

QTEST_MAIN(tst_PsdImporterFigmaSynthetic)
#include "tst_psdimporter_figma_synthetic.moc"
