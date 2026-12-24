// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/qmath.h>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Detailed Figma vectors (fillGeometry / strokeGeometry SVG paths) must keep
// element count, curve elements and coordinates (within 0.01 px) through the
// offline importer.
class tst_PsdImporterFigmaVector : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void waveformFill();
    void strokeGeometrySubpaths();

private:
    QJsonObject nodeJson(const QString &name) const;
    void compare(const QString &layerName, const QString &geometryKey, const QTransform &linear);

    QJsonObject m_root;
    QTemporaryDir m_images;
    QPsdExporterTreeItemModel m_model;
};

// Independent reference reader of the SVG path subset the fixture uses
// (M m L l H h V v C c Z z). Elements follow QPainterPath's convention:
// MoveTo, LineTo, CurveTo + two CurveToData; Z adds a closing LineTo only
// when the current point differs from the subpath start (compared below by
// ignoring a trailing line back to the start).
static QPainterPath referencePath(const QString &d)
{
    static const QRegularExpression token(
        u"([MmLlHhVvCcZz])|([-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][-+]?\\d+)?)"_s);
    QPainterPath path;
    QPointF cur, start;
    QChar cmd;
    QList<qreal> args;
    auto need = [](QChar c) {
        switch (c.toLower().unicode()) {
        case 'm': case 'l': return 2;
        case 'h': case 'v': return 1;
        case 'c': return 6;
        default: return 0;
        }
    };
    auto flush = [&]() {
        const bool rel = cmd.isLower();
        const QPointF o = rel ? cur : QPointF();
        switch (cmd.toLower().unicode()) {
        case 'm':
            cur = o + QPointF(args[0], args[1]);
            start = cur;
            path.moveTo(cur);
            cmd = rel ? u'l' : u'L'; // implicit lineto
            break;
        case 'l':
            cur = o + QPointF(args[0], args[1]);
            path.lineTo(cur);
            break;
        case 'h':
            cur = QPointF(rel ? cur.x() + args[0] : args[0], cur.y());
            path.lineTo(cur);
            break;
        case 'v':
            cur = QPointF(cur.x(), rel ? cur.y() + args[0] : args[0]);
            path.lineTo(cur);
            break;
        case 'c':
            path.cubicTo(o + QPointF(args[0], args[1]), o + QPointF(args[2], args[3]),
                         o + QPointF(args[4], args[5]));
            cur = o + QPointF(args[4], args[5]);
            break;
        }
        args.clear();
    };
    auto it = token.globalMatch(d);
    while (it.hasNext()) {
        const auto m = it.next();
        if (!m.captured(1).isEmpty()) {
            cmd = m.captured(1).at(0);
            if (cmd == u'Z' || cmd == u'z') {
                path.closeSubpath();
                cur = start;
                cmd = QChar();
            }
        } else {
            args << m.captured(2).toDouble();
            if (need(cmd) && args.size() == need(cmd))
                flush();
        }
    }
    return path;
}

void tst_PsdImporterFigmaVector::initTestCase()
{
    const QString json = QFINDTESTDATA("../../shared/figma_synthetic/vector.json");
    QVERIFY2(!json.isEmpty(), "vector.json not found");
    QFile f(json);
    QVERIFY(f.open(QIODevice::ReadOnly));
    m_root = QJsonDocument::fromJson(f.readAll()).object();
    QVERIFY(!m_root.isEmpty());
    QVERIFY(m_images.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_images.path()));
    QVERIFY(QPsdImporterPlugin::plugin("figma"));
    QVERIFY(FigmaSynthetic::importDocument(&m_model, json, m_images.path()));
}

QJsonObject tst_PsdImporterFigmaVector::nodeJson(const QString &name) const
{
    const auto section = m_root["document"_L1]["children"_L1][0]["children"_L1][0];
    for (const auto &c : section["children"_L1].toArray())
        if (c.toObject()["name"_L1].toString() == name)
            return c.toObject();
    return {};
}

void tst_PsdImporterFigmaVector::compare(const QString &layerName, const QString &geometryKey,
                                         const QTransform &linear)
{
    const auto node = nodeJson(layerName);
    QVERIFY(!node.isEmpty());
    QPainterPath expected;
    for (const auto &g : node[geometryKey].toArray())
        expected.addPath(referencePath(g.toObject()["path"_L1].toString()));
    QVERIFY(expected.elementCount() > 20);
    if (!linear.isIdentity()) {
        expected = linear.map(expected);
        expected.translate(-expected.boundingRect().topLeft());
    }

    const auto index = FigmaSynthetic::findLayer(&m_model, layerName);
    QVERIFY(index.isValid());
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(m_model.layerItem(index));
    QVERIFY(shape);
    const auto info = shape->pathInfo();
    QCOMPARE(info.type, QPsdAbstractLayerItem::PathInfo::Path);
    const QPainterPath &actual = info.path;

    QCOMPARE(actual.elementCount(), expected.elementCount());
    int curves = 0;
    for (int i = 0; i < expected.elementCount(); ++i) {
        const auto e = expected.elementAt(i);
        const auto a = actual.elementAt(i);
        QVERIFY2(a.type == e.type, qPrintable(u"element %1: type %2, expected %3"_s
                                                    .arg(i).arg(a.type).arg(e.type)));
        QVERIFY2(qAbs(a.x - e.x) < 0.01 && qAbs(a.y - e.y) < 0.01,
                 qPrintable(u"element %1: (%2, %3), expected (%4, %5)"_s
                                .arg(i).arg(a.x).arg(a.y).arg(e.x).arg(e.y)));
        if (e.type == QPainterPath::CurveToElement)
            ++curves;
    }
    QVERIFY2(curves >= 4, "fixture should contain curves");
    QVERIFY(curves * 2 < expected.elementCount()); // CurveToData follow each curve
}

void tst_PsdImporterFigmaVector::waveformFill()
{
    // ~800 px wide, fractional coordinates, cubic and relative commands,
    // a compact-number subpath; identity transform keeps local coordinates.
    const auto node = nodeJson(u"Waveform"_s);
    QVERIFY(node["size"_L1]["x"_L1].toDouble() > 800);
    compare(u"Waveform"_s, u"fillGeometry"_s, QTransform());
    const auto index = FigmaSynthetic::findLayer(&m_model, u"Waveform"_s);
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(m_model.layerItem(index));
    int curves = 0;
    for (int i = 0; i < shape->pathInfo().path.elementCount(); ++i)
        if (shape->pathInfo().path.elementAt(i).type == QPainterPath::CurveToElement)
            ++curves;
    QVERIFY2(curves > 80, qPrintable(u"curves: %1"_s.arg(curves)));
}

void tst_PsdImporterFigmaVector::strokeGeometrySubpaths()
{
    // Three subpaths from strokeGeometry, node rotated by 30 degrees.
    const auto node = nodeJson(u"Outline strokes"_s);
    const auto rt = node["relativeTransform"_L1].toArray();
    const QTransform linear(rt[0].toArray()[0].toDouble(), rt[0].toArray()[1].toDouble(),
                            rt[1].toArray()[0].toDouble(), rt[1].toArray()[1].toDouble(), 0, 0);
    // Figma [[a,b,tx],[c,d,ty]] column-vector -> Qt row-vector QTransform
    const QTransform qt(linear.m11(), linear.m21(), linear.m12(), linear.m22(), 0, 0);
    compare(u"Outline strokes"_s, u"strokeGeometry"_s, qt);

    int moves = 0;
    const auto index = FigmaSynthetic::findLayer(&m_model, u"Outline strokes"_s);
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(m_model.layerItem(index));
    for (int i = 0; i < shape->pathInfo().path.elementCount(); ++i)
        if (shape->pathInfo().path.elementAt(i).type == QPainterPath::MoveToElement)
            ++moves;
    QCOMPARE(moves, 3);
}

QTEST_MAIN(tst_PsdImporterFigmaVector)
#include "tst_psdimporter_figma_vector.moc"
