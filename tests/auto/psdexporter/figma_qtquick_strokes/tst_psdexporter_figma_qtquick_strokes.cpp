// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtGui/QImage>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Exports the synthetic stroke document (strokes.json) with the QtQuick
// exporter and no export hints. A stroke-only Figma node has the outline of
// its stroke as strokeGeometry: its ShapePath fills that outline with the
// stroke colour and strokes nothing. A render (offscreen platform) measures
// the drawn line width across the 1.8px circle and the 2px rotated frame: it
// is the stroke weight, not twice it. The node with a fill and a stroke keeps
// both. Nothing is rasterized: no image file is written.
class tst_PsdExporterFigmaQtQuickStrokes : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void outlineFilled_data();
    void outlineFilled();
    void gradientOutline();
    void fillAndStrokeUnchanged();
    void noImages();
    void noOpacityReport();
    void lineWidthProbe_data();
    void lineWidthProbe();

private:
    // Every "Type {" block (balanced braces) of the given type
    static QList<QString> blocks(const QString &qml, const QString &type)
    {
        QList<QString> result;
        const QRegularExpression re(u"(?:^|\\n)\\s*"_s + type + u" \\{\n"_s);
        for (auto it = re.globalMatch(qml); it.hasNext();) {
            const auto m = it.next();
            const int begin = qml.indexOf(u'{', m.capturedStart());
            int depth = 1, i = begin + 1;
            for (; i < qml.size() && depth > 0; ++i)
                depth += qml[i] == u'{' ? 1 : qml[i] == u'}' ? -1 : 0;
            result << qml.mid(begin, i - begin);
        }
        return result;
    }
    // The value of a property written at the top level of a block
    static QString prop(const QString &block, const QString &name)
    {
        int depth = 0;
        for (const QString &line : block.split(u'\n')) {
            const QString t = line.trimmed();
            if (depth == 1 && t.startsWith(name + u": "_s))
                return t.mid(name.size() + 2);
            for (const QChar c : line)
                depth += c == u'{' ? 1 : c == u'}' ? -1 : 0;
        }
        return {};
    }
    QRectF frameRect(const QString &name, const char *key) const
    {
        const auto b = m_nodes.value(name)[QLatin1String(key)].toObject();
        const auto frame = m_nodes.value(u"Strokes"_s)["absoluteBoundingBox"_L1].toObject();
        return { b["x"_L1].toDouble() - frame["x"_L1].toDouble(),
                 b["y"_L1].toDouble() - frame["y"_L1].toDouble(),
                 b["width"_L1].toDouble(), b["height"_L1].toDouble() };
    }
    // The Shape drawn at the node's outline (render bounds, rounded out)
    QString shapeAt(const QString &name) const
    {
        const QRect r = frameRect(name, "absoluteRenderBounds").toAlignedRect();
        for (const auto &s : blocks(m_qml, u"Shape"_s)) {
            if (prop(s, u"anchors.leftMargin"_s) == QString::number(r.x())
                && prop(s, u"anchors.topMargin"_s) == QString::number(r.y()))
                return s;
        }
        return {};
    }
    static QColor stroke(const QJsonObject &node)
    {
        const auto s = node["strokes"_L1].toArray().first().toObject();
        const auto c = s["color"_L1].toObject();
        return QColor::fromRgbF(c["r"_L1].toDouble(), c["g"_L1].toDouble(), c["b"_L1].toDouble(),
                                c["a"_L1].toDouble(1) * s["opacity"_L1].toDouble(1));
    }
    void collect(const QJsonObject &o)
    {
        m_nodes.insert(o["name"_L1].toString(), o);
        for (const auto &c : o["children"_L1].toArray())
            collect(c.toObject());
    }

    QTemporaryDir m_images;
    QTemporaryDir m_out;
    QHash<QString, QJsonObject> m_nodes;
    QString m_qml;
    QImage m_render;
};

void tst_PsdExporterFigmaQtQuickStrokes::initTestCase()
{
    const QString jsonPath = QFINDTESTDATA("../../shared/figma_synthetic/strokes.json");
    QVERIFY2(!jsonPath.isEmpty(), "strokes.json not found");
    QFile f(jsonPath);
    QVERIFY(f.open(QIODevice::ReadOnly));
    collect(QJsonDocument::fromJson(f.readAll()).object()["document"_L1].toObject());
    QVERIFY(m_images.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_images.path()));
    QVERIFY(QPsdImporterPlugin::plugin("figma"));
    QVERIFY(QPsdExporterPlugin::plugin("QtQuick"));

    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, jsonPath, m_images.path()));
    QVERIFY(m_out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("QtQuick", &model, m_out.path()));
    QFile qml(m_out.filePath(u"MainWindow.ui.qml"_s));
    QVERIFY(qml.open(QIODevice::ReadOnly));
    m_qml = QString::fromUtf8(qml.readAll()).replace(u"\r\n"_s, u"\n"_s);
    QCOMPARE(blocks(m_qml, u"Shape"_s).size(), 5);

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(m_out.filePath(u"MainWindow.ui.qml"_s)));
    QVERIFY2(view.status() == QQuickView::Ready, qPrintable(QDebug::toString(view.errors())));
    const auto frame = m_nodes.value(u"Strokes"_s)["absoluteBoundingBox"_L1].toObject();
    view.resize(frame["width"_L1].toInt(), frame["height"_L1].toInt());
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    m_render = view.grabWindow().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!m_render.isNull());
    // FIGMA_QTQUICK_STROKES_KEEP=<dir> keeps the export and the render
    if (qEnvironmentVariableIsSet("FIGMA_QTQUICK_STROKES_KEEP")) {
        const QString keep = qEnvironmentVariable("FIGMA_QTQUICK_STROKES_KEEP");
        QDir().mkpath(keep);
        QFile::copy(m_out.filePath(u"MainWindow.ui.qml"_s), keep + u"/MainWindow.ui.qml"_s);
        m_render.save(keep + u"/render.png"_s);
    }
}

void tst_PsdExporterFigmaQtQuickStrokes::outlineFilled_data()
{
    QTest::addColumn<QString>("name");
    QTest::newRow("open check mark, width 2, opacity 0.8") << u"Stroke Check"_s;
    QTest::newRow("closed circle, width 1.8") << u"Stroke Ring"_s;
    QTest::newRow("closed rectangle rotated by 90 degrees") << u"Stroke Frame Rotated"_s;
}

// fillColor is the stroke colour with its opacity; no stroke is drawn
// (strokeWidth -1 or a transparent strokeColor); the Shape has the size of
// the outline
void tst_PsdExporterFigmaQtQuickStrokes::outlineFilled()
{
    QFETCH(QString, name);
    const QString shape = shapeAt(name);
    QVERIFY2(!shape.isEmpty(), qPrintable(name));
    const auto paths = blocks(shape, u"ShapePath"_s);
    QCOMPARE(paths.size(), 1);
    const QString path = paths.first();
    QCOMPARE(prop(path, u"fillColor"_s), u"\"%1\""_s.arg(stroke(m_nodes.value(name)).name(QColor::HexArgb)));
    QVERIFY2(prop(path, u"strokeWidth"_s) == u"-1"_s || prop(path, u"strokeColor"_s) == u"\"transparent\""_s,
             qPrintable(path.left(300)));
    QVERIFY(prop(path, u"capStyle"_s).isEmpty());
    QVERIFY(prop(path, u"joinStyle"_s).isEmpty());
    QCOMPARE(prop(path, u"fillRule"_s), u"ShapePath.WindingFill"_s);
    const QRect r = frameRect(name, "absoluteRenderBounds").toAlignedRect();
    QCOMPARE(prop(shape, u"width"_s), QString::number(r.width()));
    QCOMPARE(prop(shape, u"height"_s), QString::number(r.height()));
}

// A gradient stroke paint is the gradient fill of the outline, still
// starting at the node's left edge (1 inside the grown Shape)
void tst_PsdExporterFigmaQtQuickStrokes::gradientOutline()
{
    const QString shape = shapeAt(u"Stroke Gradient"_s);
    QVERIFY(!shape.isEmpty());
    const QString path = blocks(shape, u"ShapePath"_s).value(0);
    QCOMPARE(prop(path, u"strokeColor"_s), u"\"transparent\""_s);
    const QString gradient = blocks(path, u"fillGradient: LinearGradient"_s).value(0);
    QVERIFY(!gradient.isEmpty());
    const QRectF box = frameRect(u"Stroke Gradient"_s, "absoluteBoundingBox");
    const QRect r = frameRect(u"Stroke Gradient"_s, "absoluteRenderBounds").toAlignedRect();
    QCOMPARE(prop(gradient, u"x1"_s), QString::number(box.left() - r.left()));
    QCOMPARE(prop(gradient, u"x2"_s), QString::number(box.right() - r.left()));
}

// The node with a fill and a stroke keeps its fill and 2px stroke
void tst_PsdExporterFigmaQtQuickStrokes::fillAndStrokeUnchanged()
{
    const QString shape = shapeAt(u"Stroke Filled Badge"_s);
    QVERIFY(!shape.isEmpty());
    QCOMPARE(prop(shape, u"width"_s), u"20"_s);
    QCOMPARE(prop(shape, u"height"_s), u"20"_s);
    const QString path = blocks(shape, u"ShapePath"_s).value(0);
    QCOMPARE(prop(path, u"fillColor"_s), u"\"#ffffcc33\""_s);
    QCOMPARE(prop(path, u"strokeColor"_s),
             u"\"%1\""_s.arg(stroke(m_nodes.value(u"Stroke Filled Badge"_s)).name(QColor::HexArgb)));
    QVERIFY(prop(path, u"strokeWidth"_s) != u"0"_s);
    QVERIFY(prop(path, u"strokeWidth"_s) != u"-1"_s);
}

// The stroke opacity of "Stroke Check" (0.8) is emitted in the colour alpha, so
// no unsupported-attribute report may claim it is omitted
void tst_PsdExporterFigmaQtQuickStrokes::noOpacityReport()
{
    QFile report(m_out.filePath(u"unsupported_attributes.txt"_s));
    const QString text = report.open(QIODevice::ReadOnly) ? QString::fromUtf8(report.readAll()) : QString();
    for (const QString &line : text.split(u'\n'))
        QVERIFY2(!(line.contains(u"Stroke Check"_s) && line.contains(u"opacity"_s, Qt::CaseInsensitive)),
                 qPrintable(line));
    QVERIFY2(!text.contains(u"stroke opacity"_s, Qt::CaseInsensitive), qPrintable(text));
    QVERIFY2(!text.contains(u"border opacity"_s, Qt::CaseInsensitive), qPrintable(text));
}

void tst_PsdExporterFigmaQtQuickStrokes::noImages()
{
    QStringList images;
    QDirIterator it(m_out.path(), {u"*.png"_s, u"*.jpg"_s, u"*.svg"_s}, QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
        images << it.next();
    QVERIFY2(images.isEmpty(), qPrintable(images.join(u", "_s)));
    QVERIFY(!m_qml.contains(u"Image {"_s));
}

void tst_PsdExporterFigmaQtQuickStrokes::lineWidthProbe_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<QPointF>("centre");    // in the node's box
    QTest::addColumn<QPointF>("direction"); // from the centre across the line
    QTest::addColumn<qreal>("reach");       // distance to scan
    // across the circle, left, right, up and down from its centre (13,13)
    QTest::newRow("circle 1.8 left") << u"Stroke Ring"_s << QPointF(13, 13) << QPointF(-1, 0) << 16.0;
    QTest::newRow("circle 1.8 right") << u"Stroke Ring"_s << QPointF(13, 13) << QPointF(1, 0) << 16.0;
    QTest::newRow("circle 1.8 up") << u"Stroke Ring"_s << QPointF(13, 13) << QPointF(0, -1) << 16.0;
    QTest::newRow("circle 1.8 down") << u"Stroke Ring"_s << QPointF(13, 13) << QPointF(0, 1) << 16.0;
    // the rotated 10x20 frame from its centre to its left and right sides
    QTest::newRow("rotated frame 2 left") << u"Stroke Frame Rotated"_s << QPointF(5, 10) << QPointF(-1, 0) << 8.0;
    QTest::newRow("rotated frame 2 right") << u"Stroke Frame Rotated"_s << QPointF(5, 10) << QPointF(1, 0) << 8.0;
}

// Sum of the coverage of the stroke colour over white along a pixel row or
// column from inside the shape outwards: the drawn line width in pixels
void tst_PsdExporterFigmaQtQuickStrokes::lineWidthProbe()
{
    QFETCH(QString, name);
    QFETCH(QPointF, centre);
    QFETCH(QPointF, direction);
    QFETCH(qreal, reach);
    const auto node = m_nodes.value(name);
    const QColor ink = stroke(node);
    const QPointF origin = frameRect(name, "absoluteBoundingBox").topLeft() + centre;
    // the hole is not filled
    const QColor inside = m_render.pixelColor(origin.toPoint());
    QVERIFY2(inside.red() > 250 && inside.green() > 250 && inside.blue() > 250,
             qPrintable(inside.name()));
    // the pixels along the scan, from the one holding the centre
    const QPoint start(qFloor(origin.x()), qFloor(origin.y()));
    qreal width = 0;
    for (int i = 0; i <= qCeil(reach); ++i) {
        const QPoint p = start + QPoint(qRound(direction.x() * i), qRound(direction.y() * i));
        if (!m_render.rect().contains(p))
            break;
        const QColor c = m_render.pixelColor(p);
        // coverage from the channel with the largest contrast to white
        qreal coverage = 0;
        for (const auto &[v, k] : { std::pair{c.redF(), ink.redF()}, std::pair{c.greenF(), ink.greenF()},
                                    std::pair{c.blueF(), ink.blueF()} }) {
            if (1.0 - k > 0.2)
                coverage = qMax(coverage, (1.0 - v) / (1.0 - k));
        }
        width += qBound<qreal>(0, coverage, 1);
    }
    const qreal weight = node["strokeWeight"_L1].toDouble();
    qInfo("%s: drawn line width %.2f px, stroke weight %.2f px", qPrintable(name), width, weight);
    QVERIFY2(qAbs(width - weight) <= 0.5,
             qPrintable(u"drawn %1 px for a stroke weight of %2 px"_s.arg(width).arg(weight)));
}

QTEST_MAIN(tst_PsdExporterFigmaQtQuickStrokes)
#include "tst_psdexporter_figma_qtquick_strokes.moc"
