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
    void rotatedRectangleIsPath();
    void rotatedTextTransform();
    void unrotatedNodesUnchanged();
    void rotatedEllipseAndPointText();
    void framePositions();
    void roundedClipAndBackground();
    void hiddenInstanceChildIsDropped();
    void frameStroke();
    void arcData();
    void arcDataFallback();

private:
    void checkArcs(const QPsdExporterTreeItemModel &model);

    QString m_json;
    QTemporaryDir m_images;
    QPsdExporterTreeItemModel m_model;
};

void tst_PsdImporterFigmaSynthetic::initTestCase()
{
    m_json = QFINDTESTDATA("../../shared/figma_synthetic/document.json");
    QVERIFY2(!m_json.isEmpty(), "document.json not found");
    QVERIFY(m_images.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_images.path()));
    QVERIFY(QPsdImporterPlugin::plugin("figma"));
    QVERIFY(FigmaSynthetic::importDocument(&m_model, m_json, m_images.path()));
}

// Figma relativeTransform [[a,b,tx],[c,d,ty]] as Qt's row-vector QTransform
static QTransform figmaMatrix(qreal a, qreal b, qreal tx, qreal c, qreal d, qreal ty)
{
    return QTransform(a, c, b, d, tx, ty);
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
    // 'Bar' is a 200x4 rectangle rotated about 96 degrees; its bbox is the
    // rotated bounds (24.88 x 199.32).
    const auto frame = FigmaSynthetic::findLayer(&m_model, u"Frame A"_s);
    const auto bar = FigmaSynthetic::findLayer(&m_model, u"Bar"_s, frame);
    QVERIFY(frame.isValid() && bar.isValid());
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(m_model.layerItem(bar));
    QVERIFY(shape);
    const auto info = shape->pathInfo();
    QCOMPARE(info.type, QPsdAbstractLayerItem::PathInfo::Path);
    const QPainterPath &path = info.path;
    QCOMPARE(path.elementCount(), 5); // moveTo + 4 lineTo (closed rectangle)

    // The path's edges are the unrotated 200x4 rectangle rotated by the matrix
    const QTransform m = figmaMatrix(-0.1045, -0.9945, 324.8838, 0.9945, -0.1045, 120.4181);
    const QPointF e0 = path.elementAt(0), e1 = path.elementAt(1), e3 = path.elementAt(3);
    QVERIFY2(near(e1 - e0, m.map(QPointF(200, 0)) - m.map(QPointF(0, 0)), 0.01), qPrintable(pt(e1 - e0)));
    QVERIFY2(near(e3 - e0, m.map(QPointF(0, 4)) - m.map(QPointF(0, 0)), 0.01), qPrintable(pt(e3 - e0)));
    const qreal angle = qRadiansToDegrees(std::atan2(e1.y() - e0.y(), e1.x() - e0.x()));
    QVERIFY2(qAbs(angle - 96.0) < 0.1, qPrintable(QString::number(angle)));
    QVERIFY(qAbs(path.boundingRect().width() - 24.8838) < 0.01);
    QVERIFY(qAbs(path.boundingRect().height() - 199.3225) < 0.01);
    QVERIFY(near(path.boundingRect().topLeft(), QPointF(0, 0), 1e-6));

    // Placed at the node's rect: the path's (0,0) corner lands on the
    // matrix's translation in the parent frame
    const QPointF frameOrigin = m_model.layerItem(frame)->rect().topLeft();
    const QPointF corner = QPointF(shape->rect().topLeft()) + e0;
    QVERIFY2(near(corner - frameOrigin, QPointF(324.8838, 120.4181)), qPrintable(pt(corner - frameOrigin)));
    QCOMPARE(shape->rect().size(), QSize(25, 199));
}

void tst_PsdImporterFigmaSynthetic::rotatedTextTransform()
{
    // Paragraph texts (textAutoResize NONE) of size 100x30, rotated 38 and
    // -38 degrees (y-down sense: positive turns clockwise on screen).
    const auto frame = FigmaSynthetic::findLayer(&m_model, u"Frame A"_s);
    QVERIFY(frame.isValid());
    const QPointF frameOrigin = m_model.layerItem(frame)->rect().topLeft();
    struct Case { QString name; qreal angle; QPointF translation; };
    const QList<Case> cases = {
        { u"Tilt Up"_s, 38.0, QPointF(168.4698, 330) },
        { u"Tilt Down"_s, -38.0, QPointF(280, 391.5661) },
    };
    for (const auto &c : cases) {
        const auto index = FigmaSynthetic::findLayer(&m_model, c.name, frame);
        QVERIFY2(index.isValid(), qPrintable(c.name));
        const auto *text = dynamic_cast<const QPsdTextLayerItem *>(m_model.layerItem(index));
        QVERIFY2(text, qPrintable(c.name));
        QCOMPARE(text->textType(), QPsdTextLayerItem::TextType::ParagraphText);
        QVERIFY2(qAbs(text->rotationAngle() - c.angle) < 0.1,
                 qPrintable(c.name + u": "_s + QString::number(text->rotationAngle())));
        const QTransform t = text->transform();
        QVERIFY(qAbs(std::hypot(t.m11(), t.m12()) - 1.0) < 0.01);
        // Text space is the unrotated box; its origin (the box's top-left)
        // maps onto the matrix's translation in the parent frame.
        QCOMPARE(text->bounds(), QRectF(0, 0, 100, 30));
        QVERIFY2(near(t.map(QPointF(0, 0)) - frameOrigin, c.translation),
                 qPrintable(c.name + u": "_s + pt(t.map(QPointF(0, 0)) - frameOrigin)));
        QCOMPARE(text->textOrigin(), QPointF(t.dx(), t.dy()));
        // The rotated box fills the layer rect (the rotated bounds)
        const QRectF mapped = t.mapRect(text->bounds());
        QVERIFY2(near(mapped.topLeft(), QPointF(text->rect().topLeft())), qPrintable(pt(mapped.topLeft())));
        QVERIFY(qAbs(mapped.width() - 97.2709) < 0.01);
        QVERIFY(qAbs(mapped.height() - 85.2065) < 0.01);
    }
}

void tst_PsdImporterFigmaSynthetic::unrotatedNodesUnchanged()
{
    const auto frame = FigmaSynthetic::findLayer(&m_model, u"Frame A"_s);
    const QPoint frameOrigin = m_model.layerItem(frame)->rect().topLeft();

    const auto label = FigmaSynthetic::findLayer(&m_model, u"Label"_s, frame);
    QVERIFY(label.isValid());
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(m_model.layerItem(label));
    QVERIFY(text);
    QVERIFY(text->transform().isIdentity());
    QVERIFY(text->bounds().isNull());
    QCOMPARE(text->rect(), QRect(frameOrigin + QPoint(120, 200), QSize(240, 40)));
    QCOMPARE(text->textFrame().left(), qreal(text->rect().left()));
    QCOMPARE(text->textFrame().size(), QSizeF(240, 40));

    struct Case { QString name; QRect rect; };
    const QList<Case> cases = {
        { u"Overflow"_s, QRect(frameOrigin + QPoint(-60, -60), QSize(200, 200)) },
        { u"Half"_s, QRect(frameOrigin + QPoint(220, 420), QSize(40, 40)) },
    };
    for (const auto &c : cases) {
        const auto index = FigmaSynthetic::findLayer(&m_model, c.name, frame);
        QVERIFY2(index.isValid(), qPrintable(c.name));
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(m_model.layerItem(index));
        QVERIFY(shape);
        QCOMPARE(shape->rect(), c.rect);
        QCOMPARE(shape->pathInfo().type, QPsdAbstractLayerItem::PathInfo::Rectangle);
        QCOMPARE(shape->pathInfo().rect, QRectF(QPointF(0, 0), c.rect.size()));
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
    const auto section = FigmaSynthetic::findLayer(&m_model, u"Section 1"_s);
    const auto a = FigmaSynthetic::findLayer(&m_model, u"Frame A"_s);
    const auto b = FigmaSynthetic::findLayer(&m_model, u"Frame B"_s);
    QVERIFY(section.isValid() && a.isValid() && b.isValid());
    const QRect ra = m_model.layerItem(a)->rect();
    const QRect rb = m_model.layerItem(b)->rect();
    const QRect rs = m_model.layerItem(section)->rect();
    QCOMPARE(ra.size(), QSize(480, 480));
    QCOMPARE(rb.size(), QSize(480, 480));
    QCOMPARE(rb.left() - ra.left(), 560);
    QCOMPARE(rb.top(), ra.top());
    QCOMPARE(ra.topLeft() - rs.topLeft(), QPoint(80, 140));
}

void tst_PsdImporterFigmaSynthetic::roundedClipAndBackground()
{
    for (const auto &name : { u"Frame A"_s, u"Frame B"_s }) {
        const auto folder = FigmaSynthetic::findLayer(&m_model, name);
        QVERIFY2(folder.isValid(), qPrintable(name));
        const auto *item = m_model.layerItem(folder);
        QCOMPARE(item->type(), QPsdAbstractLayerItem::Folder);
        const auto mask = item->vectorMask();
        QVERIFY2(mask.type != QPsdAbstractLayerItem::PathInfo::None, qPrintable(name));
        QCOMPARE(mask.type, QPsdAbstractLayerItem::PathInfo::RoundedRectangle);
        QCOMPARE(mask.radius, 240.0);
        QCOMPARE(mask.rect.size(), QSizeF(480, 480));

        const auto bg = FigmaSynthetic::findLayer(&m_model, name + u" background"_s, folder);
        QVERIFY2(bg.isValid(), qPrintable(name));
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(m_model.layerItem(bg));
        QVERIFY(shape);
        QCOMPARE(shape->brush().color().rgb(), QColor(Qt::black).rgb());
    }
}

void tst_PsdImporterFigmaSynthetic::hiddenInstanceChildIsDropped()
{
    // 'Dot' is visible, 'Hidden' has visible=false in the instance.
    QVERIFY(FigmaSynthetic::findLayer(&m_model, u"Dot"_s).isValid());
    QVERIFY(!FigmaSynthetic::findLayer(&m_model, u"Hidden"_s).isValid());
}

void tst_PsdImporterFigmaSynthetic::frameStroke()
{
    const auto card = FigmaSynthetic::findLayer(&m_model, u"Card"_s);
    QVERIFY(card.isValid());
    const auto st = FigmaSynthetic::findLayer(&m_model, u"Card stroke"_s, card);
    QVERIFY(st.isValid());
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(m_model.layerItem(st));
    QVERIFY(shape);
    QCOMPARE(shape->brush().style(), Qt::NoBrush);
    QCOMPARE(shape->pen().widthF(), 1.5);
    QCOMPARE(shape->pen().color().rgb(), QColor(Qt::white).rgb());
    QCOMPARE(shape->strokeAlignment(), QPsdShapeLayerItem::StrokeInside);
    const auto path = shape->pathInfo();
    QCOMPARE(path.type, QPsdAbstractLayerItem::PathInfo::RoundedRectangle);
    QCOMPARE(path.radius, 206.0);
    QCOMPARE(path.rect.size(), QSizeF(412, 412));
    // Stroke is the top-most child, above 'Inner'.
    QCOMPARE(m_model.parent(st), card);
    QCOMPARE(st.row(), 0);
    const auto inner = FigmaSynthetic::findLayer(&m_model, u"Inner"_s, card);
    QVERIFY(inner.isValid());
    QVERIFY(inner.row() > st.row());

    // Frames without a stroke keep their model: no stroke node.
    for (const auto &name : { u"Frame A"_s, u"Frame B"_s }) {
        const auto f = FigmaSynthetic::findLayer(&m_model, name);
        QVERIFY(f.isValid());
        QVERIFY(!FigmaSynthetic::findLayer(&m_model, name + u" stroke"_s, f).isValid());
        QVERIFY(FigmaSynthetic::findLayer(&m_model, name + u" background"_s, f).isValid());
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

void tst_PsdImporterFigmaSynthetic::checkArcs(const QPsdExporterTreeItemModel &model)
{
    // Arc: 468x468 ring, angles 2.618..3.665, innerRadius 0.975.
    const auto arcIndex = FigmaSynthetic::findLayer(&model, u"Arc"_s);
    QVERIFY(arcIndex.isValid());
    const auto *arc = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(arcIndex));
    QVERIFY(arc);
    const auto arcInfo = arc->pathInfo();
    QCOMPARE(arcInfo.type, QPsdAbstractLayerItem::PathInfo::Path);
    const QPointF c(234, 234);
    const qreal r = 234;
    const qreal mid = (2.618 + 3.665) / 2;
    QVERIFY(arcInfo.path.contains(onArc(c, 0.99 * r, mid)));
    QVERIFY(!arcInfo.path.contains(c));
    QVERIFY(!arcInfo.path.contains(onArc(c, 0.5 * r, mid)));
    QVERIFY(!arcInfo.path.contains(onArc(c, 0.99 * r, mid + M_PI)));   // outside the range

    // Sector: 200x200 pie, angles -0.5236..0.5236.
    const auto sectorIndex = FigmaSynthetic::findLayer(&model, u"Sector"_s);
    QVERIFY(sectorIndex.isValid());
    const auto *sector = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(sectorIndex));
    QVERIFY(sector);
    const auto sectorInfo = sector->pathInfo();
    QCOMPARE(sectorInfo.type, QPsdAbstractLayerItem::PathInfo::Path);
    const QPointF sc(100, 100);
    QVERIFY(sectorInfo.path.contains(onArc(sc, 50, 0)));
    QVERIFY(sectorInfo.path.contains(sc + QPointF(10, 0)));
    QVERIFY(!sectorInfo.path.contains(onArc(sc, 50, M_PI)));
    QVERIFY(!sectorInfo.path.contains(onArc(sc, 50, M_PI / 2)));
    QVERIFY(!sectorInfo.path.contains(onArc(sc, 50, -M_PI / 2)));

    // No shape in Frame A is a full 468x468 disc.
    const auto frameA = FigmaSynthetic::findLayer(&model, u"Frame A"_s);
    QVERIFY(frameA.isValid());
    QList<const QPsdShapeLayerItem *> shapes;
    collectShapes(model, frameA, &shapes);
    QVERIFY(!shapes.isEmpty());
    for (const auto *shape : shapes) {
        const auto info = shape->pathInfo();
        const bool bigEnough = info.type == QPsdAbstractLayerItem::PathInfo::Path
            ? info.path.boundingRect().size().width() > 467 && info.path.boundingRect().height() > 467
            : false;
        if (bigEnough)
            QVERIFY2(!info.path.contains(c), qPrintable(shape->name()));
    }
}

void tst_PsdImporterFigmaSynthetic::arcData()
{
    checkArcs(m_model);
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
    QFile in(m_json);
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
    checkArcs(model);
}

QTEST_MAIN(tst_PsdImporterFigmaSynthetic)
#include "tst_psdimporter_figma_synthetic.moc"
