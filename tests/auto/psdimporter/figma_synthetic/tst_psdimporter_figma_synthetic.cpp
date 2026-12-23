// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Offline import of the synthetic Figma REST document (local .json source).
class tst_PsdImporterFigmaSynthetic : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void framePositions();
    void roundedClipAndBackground();
    void hiddenInstanceChildIsDropped();
    void frameStroke();

private:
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

QTEST_MAIN(tst_PsdImporterFigmaSynthetic)
#include "tst_psdimporter_figma_synthetic.moc"
