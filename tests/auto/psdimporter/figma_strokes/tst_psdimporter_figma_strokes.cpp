// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Offline import of the synthetic stroke document (strokes.json). A Figma
// node without a fill has the outline of its stroke (width, caps, joins
// included) as strokeGeometry: the model fills that outline with the stroke
// paint and has no pen, so that no exporter strokes the outline once more.
// The layer rect holds the whole outline. A node with a fill and a stroke is
// left as before: fillGeometry as the path, the fill as brush, the stroke as
// pen. Expected values are read from the JSON.
class tst_PsdImporterFigmaStrokes : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void outline_data();
    void outline();
    void outlineCoversCentreLine();
    void ringHasHole();
    void rotatedFramePlacement();
    void gradientStroke();
    void fillAndStrokeUnchanged();

private:
    const QPsdShapeLayerItem *shape(const QString &name) const
    {
        const auto i = FigmaSynthetic::findLayer(&m_model, name);
        return i.isValid() ? dynamic_cast<const QPsdShapeLayerItem *>(m_model.layerItem(i)) : nullptr;
    }
    void collect(const QJsonObject &o)
    {
        m_nodes.insert(o["name"_L1].toString(), o);
        for (const auto &c : o["children"_L1].toArray())
            collect(c.toObject());
    }
    QJsonObject json(const QString &name) const { return m_nodes.value(name); }
    // The node's absoluteBoundingBox origin relative to the frame
    QPointF boxInFrame(const QString &name) const
    {
        const auto box = json(name)["absoluteBoundingBox"_L1].toObject();
        const auto frame = json(u"Strokes"_s)["absoluteBoundingBox"_L1].toObject();
        return { box["x"_L1].toDouble() - frame["x"_L1].toDouble(),
                 box["y"_L1].toDouble() - frame["y"_L1].toDouble() };
    }
    // Model rect of name in the frame's coordinates. The filled badge keeps
    // its node box (unchanged case), so it gives the frame's origin.
    QRect rectInFrame(const QString &name) const
    {
        const auto *badge = shape(u"Stroke Filled Badge"_s);
        const QPoint origin = badge->rect().topLeft() - boxInFrame(u"Stroke Filled Badge"_s).toPoint();
        return shape(name)->rect().translated(-origin);
    }
    static QColor solidStroke(const QJsonObject &node)
    {
        const auto stroke = node["strokes"_L1].toArray().first().toObject();
        const auto c = stroke["color"_L1].toObject();
        return QColor::fromRgbF(c["r"_L1].toDouble(), c["g"_L1].toDouble(), c["b"_L1].toDouble(),
                                c["a"_L1].toDouble(1) * stroke["opacity"_L1].toDouble(1));
    }

    QTemporaryDir m_images;
    QPsdExporterTreeItemModel m_model;
    QHash<QString, QJsonObject> m_nodes;
};

void tst_PsdImporterFigmaStrokes::initTestCase()
{
    const QString jsonPath = QFINDTESTDATA("../../shared/figma_synthetic/strokes.json");
    QVERIFY2(!jsonPath.isEmpty(), "strokes.json not found");
    QFile f(jsonPath);
    QVERIFY(f.open(QIODevice::ReadOnly));
    collect(QJsonDocument::fromJson(f.readAll()).object()["document"_L1].toObject());
    QVERIFY(m_nodes.contains(u"Strokes"_s));
    QVERIFY(m_images.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_images.path()));
    QVERIFY(QPsdImporterPlugin::plugin("figma"));
    QVERIFY(FigmaSynthetic::importDocument(&m_model, jsonPath, m_images.path()));
    QVERIFY(shape(u"Stroke Filled Badge"_s));
}

void tst_PsdImporterFigmaStrokes::outline_data()
{
    QTest::addColumn<QString>("name");
    QTest::newRow("open check mark, width 2, round cap and join") << u"Stroke Check"_s;
    QTest::newRow("closed circle, width 1.8") << u"Stroke Ring"_s;
    QTest::newRow("closed rectangle rotated by 90 degrees") << u"Stroke Frame Rotated"_s;
}

// The outline is the path, filled with the stroke colour and its opacity,
// with Figma's NONZERO winding rule; no pen; the rect holds the outline,
// which keeps its place: it starts at the rect's origin plus the fraction
// the rect was rounded out by, and its size is the render bounds
void tst_PsdImporterFigmaStrokes::outline()
{
    QFETCH(QString, name);
    const auto node = json(name);
    QVERIFY(node["fillGeometry"_L1].toArray().isEmpty());
    QCOMPARE(node["fills"_L1].toArray().size(), 0);
    QCOMPARE(node["strokeGeometry"_L1].toArray().size(), 1);
    QCOMPARE(node["strokeGeometry"_L1].toArray().first()["windingRule"_L1].toString(), u"NONZERO"_s);

    const auto *s = shape(name);
    QVERIFY(s);
    QCOMPARE(s->pen().style(), Qt::NoPen);
    QCOMPARE(s->brush().style(), Qt::SolidPattern);
    const QColor expected = solidStroke(node);
    QCOMPARE(s->brush().color().rgba(), expected.rgba());
    QCOMPARE(s->strokeAlignment(), QPsdShapeLayerItem::StrokeCenter);

    const auto pi = s->pathInfo();
    QCOMPARE(pi.type, QPsdAbstractLayerItem::PathInfo::Path);
    QCOMPARE(pi.path.fillRule(), Qt::WindingFill);

    // Outline bounds (render bounds) in the frame's coordinates
    const auto render = node["absoluteRenderBounds"_L1].toObject();
    const auto frame = json(u"Strokes"_s)["absoluteBoundingBox"_L1].toObject();
    const QRectF outline(render["x"_L1].toDouble() - frame["x"_L1].toDouble(),
                         render["y"_L1].toDouble() - frame["y"_L1].toDouble(),
                         render["width"_L1].toDouble(), render["height"_L1].toDouble());
    const QRect r = rectInFrame(name);
    QCOMPARE(r, outline.toAlignedRect());
    const QRectF bounds = pi.path.boundingRect().translated(r.topLeft());
    QVERIFY2(qAbs(bounds.left() - outline.left()) < 1e-3 && qAbs(bounds.top() - outline.top()) < 1e-3
             && qAbs(bounds.width() - outline.width()) < 1e-3 && qAbs(bounds.height() - outline.height()) < 1e-3,
             qPrintable(u"path %1,%2 %3x%4, outline %5,%6 %7x%8"_s
                        .arg(bounds.x()).arg(bounds.y()).arg(bounds.width()).arg(bounds.height())
                        .arg(outline.x()).arg(outline.y()).arg(outline.width()).arg(outline.height())));
    // The outline reaches past the node's box by half the stroke width
    const qreal half = node["strokeWeight"_L1].toDouble() / 2;
    const auto box = node["absoluteBoundingBox"_L1].toObject();
    QCOMPARE(outline.width(), box["width"_L1].toDouble() + 2 * half);
}

// The filled check mark covers its centre line and nothing far from it
void tst_PsdImporterFigmaStrokes::outlineCoversCentreLine()
{
    const auto *s = shape(u"Stroke Check"_s);
    QVERIFY(s);
    const QRect r = rectInFrame(u"Stroke Check"_s);
    const QPointF toPath = boxInFrame(u"Stroke Check"_s) - QPointF(r.topLeft());
    const QPainterPath path = s->pathInfo().path;
    // centre line (0,8) (8,16) (24,0) of the 24x16 node
    for (const QPointF p : { QPointF(0, 8), QPointF(4, 12), QPointF(8, 16), QPointF(16, 8), QPointF(24, 0) })
        QVERIFY2(path.contains(p + toPath), qPrintable(u"%1,%2"_s.arg(p.x()).arg(p.y())));
    for (const QPointF p : { QPointF(12, 4), QPointF(4, 4), QPointF(8, 13), QPointF(20, 12) })
        QVERIFY2(!path.contains(p + toPath), qPrintable(u"%1,%2"_s.arg(p.x()).arg(p.y())));
    // the stroke is 2 wide across: (8,16) +-1 vertically on the join, round
    QVERIFY(path.contains(QPointF(8, 16.9) + toPath));
    QVERIFY(!path.contains(QPointF(8, 17.1) + toPath));
}

// NONZERO with an inner circle of opposite direction: a ring, not a disc
void tst_PsdImporterFigmaStrokes::ringHasHole()
{
    const auto *s = shape(u"Stroke Ring"_s);
    QVERIFY(s);
    const QRect r = rectInFrame(u"Stroke Ring"_s);
    const QPointF centre = boxInFrame(u"Stroke Ring"_s) + QPointF(13, 13) - QPointF(r.topLeft());
    const QPainterPath path = s->pathInfo().path;
    QVERIFY(!path.contains(centre));
    QVERIFY(!path.contains(centre + QPointF(12, 0)));
    QVERIFY(path.contains(centre + QPointF(12.3, 0)));
    QVERIFY(path.contains(centre + QPointF(13.7, 0)));
    QVERIFY(!path.contains(centre + QPointF(14, 0)));
    QVERIFY(path.contains(centre + QPointF(0, -13)));
}

// Rotated by 90 degrees: the 20x10 box becomes 10x20 and the outline is
// placed by the rotated box, 1 (half the width) outside it on every side
void tst_PsdImporterFigmaStrokes::rotatedFramePlacement()
{
    const auto *s = shape(u"Stroke Frame Rotated"_s);
    QVERIFY(s);
    const QRect r = rectInFrame(u"Stroke Frame Rotated"_s);
    const QPointF box = boxInFrame(u"Stroke Frame Rotated"_s);
    QCOMPARE(QPointF(r.topLeft()), box - QPointF(1, 1));
    QCOMPARE(r.size(), QSize(12, 22));
    const QPainterPath path = s->pathInfo().path;
    QCOMPARE(path.boundingRect(), QRectF(0, 0, 12, 22));
    QVERIFY(!path.contains(QPointF(6, 11)));  // the hole
    QVERIFY(path.contains(QPointF(1, 11)));   // the left side, over x = 0..2
    QVERIFY(path.contains(QPointF(6, 1)));
}

// A gradient stroke paint becomes the fill brush of the outline
void tst_PsdImporterFigmaStrokes::gradientStroke()
{
    const auto *s = shape(u"Stroke Gradient"_s);
    QVERIFY(s);
    QCOMPARE(s->pen().style(), Qt::NoPen);
    const QGradient *g = s->brush().gradient();
    QVERIFY(g);
    QCOMPARE(g->type(), QGradient::LinearGradient);
    QCOMPARE(g->stops().size(), 2);
    QCOMPARE(g->stops().first().second, QColor(Qt::red));
    QCOMPARE(g->stops().last().second, QColor(Qt::blue));
    // The rect grew by 1 to the left: the gradient still starts at the node's
    // left edge, which is at x = 1 in the grown rect
    const auto *linear = static_cast<const QLinearGradient *>(g);
    QCOMPARE(s->brush().transform().map(linear->start()).x(), 1.0);
    QCOMPARE(s->pathInfo().path.fillRule(), Qt::WindingFill);
}

// fillGeometry present: path, brush, pen, alignment and rect as before
void tst_PsdImporterFigmaStrokes::fillAndStrokeUnchanged()
{
    const auto node = json(u"Stroke Filled Badge"_s);
    QVERIFY(!node["fillGeometry"_L1].toArray().isEmpty());
    const auto *s = shape(u"Stroke Filled Badge"_s);
    QVERIFY(s);
    QCOMPARE(s->pen().style(), Qt::SolidLine);
    QCOMPARE(s->pen().widthF(), 2.0);
    QCOMPARE(s->pen().color().rgba(), solidStroke(node).rgba());
    QCOMPARE(s->brush().color().rgba(), QColor::fromRgbF(1, 0.8, 0.2).rgba());
    QCOMPARE(s->strokeAlignment(), QPsdShapeLayerItem::StrokeInside);
    QCOMPARE(s->rect().size(), QSize(20, 20));
    const auto pi = s->pathInfo();
    QCOMPARE(pi.type, QPsdAbstractLayerItem::PathInfo::Path);
    QCOMPARE(pi.path.boundingRect(), QRectF(0, 0, 20, 20));
    QCOMPARE(pi.path.elementCount(), 5); // the fillGeometry square, not the outline
    QCOMPARE(pi.path.fillRule(), Qt::OddEvenFill);
}

QTEST_MAIN(tst_PsdImporterFigmaStrokes)
#include "tst_psdimporter_figma_strokes.moc"
