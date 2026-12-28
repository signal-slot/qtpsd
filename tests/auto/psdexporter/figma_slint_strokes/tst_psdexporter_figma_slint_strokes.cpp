// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Exports the synthetic stroke document (strokes.json) with the Slint
// exporter and no export hints. A stroke-only Figma node has the outline of
// its stroke as strokeGeometry: it comes out as a Path filled with the stroke
// colour that strokes nothing (it is not stroked once more, twice as thick),
// sized to the outline. The node with a fill and a stroke keeps its fill and
// stroke. Nothing is rasterized: no image file is written.
class tst_PsdExporterFigmaSlintStrokes : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void outlineFilled_data();
    void outlineFilled();
    void gradientOutline();
    void strokeOpacityKept();
    void fillAndStrokeUnchanged();
    void noImagesNoReports();
    void borderOpacityNotReported();

private:
    struct Element { QString text; QHash<QString, QString> props; int childPaths = 0; };
    // Every "Path {" block with its own (top level) properties
    static QList<Element> paths(const QString &src)
    {
        QList<Element> result;
        static const QRegularExpression re(u"(?:^|\\n)\\s*Path \\{\\n"_s);
        for (auto it = re.globalMatch(src); it.hasNext();) {
            const auto m = it.next();
            const int begin = src.indexOf(u'{', m.capturedStart());
            int depth = 1, i = begin + 1;
            for (; i < src.size() && depth > 0; ++i)
                depth += src[i] == u'{' ? 1 : src[i] == u'}' ? -1 : 0;
            Element e;
            e.text = src.mid(begin, i - begin);
            int d = 0;
            for (const QString &line : e.text.split(u'\n')) {
                const QString t = line.trimmed();
                if (d == 1) {
                    const int colon = t.indexOf(u": "_s);
                    if (colon > 0 && t.endsWith(u';'))
                        e.props.insert(t.left(colon), t.mid(colon + 2).chopped(1));
                    if (t.endsWith(u" {"_s))
                        ++e.childPaths;
                }
                for (const QChar c : line)
                    d += c == u'{' ? 1 : c == u'}' ? -1 : 0;
            }
            result << e;
        }
        return result;
    }
    static QColor strokeColor(const QJsonObject &node)
    {
        const auto c = node["strokes"_L1].toArray().first().toObject()["color"_L1].toObject();
        return QColor::fromRgbF(c["r"_L1].toDouble(), c["g"_L1].toDouble(), c["b"_L1].toDouble());
    }
    // The Path drawn at the node: x and y of the outline's render bounds,
    // rounded out, in the frame's coordinates
    const Element *pathAt(const QString &name) const
    {
        const auto render = m_nodes.value(name)["absoluteRenderBounds"_L1].toObject();
        const auto frame = m_nodes.value(u"Strokes"_s)["absoluteBoundingBox"_L1].toObject();
        const QRect r = QRectF(render["x"_L1].toDouble() - frame["x"_L1].toDouble(),
                               render["y"_L1].toDouble() - frame["y"_L1].toDouble(),
                               render["width"_L1].toDouble(), render["height"_L1].toDouble())
                                .toAlignedRect();
        for (const auto &e : m_paths) {
            if (e.props.value(u"x"_s) == u"%1px"_s.arg(r.x())
                && e.props.value(u"y"_s) == u"%1px"_s.arg(r.y()))
                return &e;
        }
        return nullptr;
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
    QList<Element> m_paths;
    QString m_reported;
};

void tst_PsdExporterFigmaSlintStrokes::initTestCase()
{
    const QString jsonPath = QFINDTESTDATA("../../shared/figma_synthetic/strokes.json");
    QVERIFY2(!jsonPath.isEmpty(), "strokes.json not found");
    QFile f(jsonPath);
    QVERIFY(f.open(QIODevice::ReadOnly));
    collect(QJsonDocument::fromJson(f.readAll()).object()["document"_L1].toObject());
    QVERIFY(m_images.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_images.path()));
    QVERIFY(QPsdImporterPlugin::plugin("figma"));
    QVERIFY(QPsdExporterPlugin::plugin("Slint"));

    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, jsonPath, m_images.path()));
    QVERIFY(m_out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, m_out.path()));
    QFile slint(m_out.filePath(u"MainWindow.slint"_s));
    QVERIFY(slint.open(QIODevice::ReadOnly));
    // The exporter writes in text mode: CRLF on Windows
    m_paths = paths(QString::fromUtf8(slint.readAll()).replace(u"\r\n"_s, u"\n"_s));
    QCOMPARE(m_paths.size(), 5);
    QFile report(m_out.filePath(u"unsupported_attributes.txt"_s));
    if (report.open(QIODevice::ReadOnly))
        m_reported = QString::fromUtf8(report.readAll());
}

void tst_PsdExporterFigmaSlintStrokes::outlineFilled_data()
{
    QTest::addColumn<QString>("name");
    QTest::newRow("open check mark, width 2") << u"Stroke Check"_s;
    QTest::newRow("closed circle, width 1.8") << u"Stroke Ring"_s;
    QTest::newRow("closed rectangle rotated by 90 degrees") << u"Stroke Frame Rotated"_s;
}

// fill is the stroke colour, nothing is stroked (no stroke colour, so no
// stroke width, caps or joins drawn), the winding rule is nonzero and the
// element is the size of the outline
void tst_PsdExporterFigmaSlintStrokes::outlineFilled()
{
    QFETCH(QString, name);
    const auto *e = pathAt(name);
    QVERIFY2(e, qPrintable(name));
    // The stroke colour; an opaque paint is #rrggbb, one with a stroke
    // opacity is #rrggbbaa (see strokeOpacityKept)
    const QString fill = e->props.value(u"fill"_s);
    QVERIFY2(fill.size() == 7 || fill.size() == 9, qPrintable(fill));
    QCOMPARE(fill.left(7), strokeColor(m_nodes.value(name)).name());
    const QString stroke = e->props.value(u"stroke"_s);
    QVERIFY2(stroke.isEmpty() || stroke == u"transparent"_s, qPrintable(stroke));
    QVERIFY(!e->props.contains(u"stroke-line-cap"_s));
    QVERIFY(!e->props.contains(u"stroke-line-join"_s));
    QCOMPARE(e->props.value(u"fill-rule"_s), u"nonzero"_s);

    const auto render = m_nodes.value(name)["absoluteRenderBounds"_L1].toObject();
    const QRectF outline(render["x"_L1].toDouble(), render["y"_L1].toDouble(),
                         render["width"_L1].toDouble(), render["height"_L1].toDouble());
    QCOMPARE(e->props.value(u"width"_s), u"%1px"_s.arg(outline.toAlignedRect().width()));
    QCOMPARE(e->props.value(u"height"_s), u"%1px"_s.arg(outline.toAlignedRect().height()));
    QVERIFY(e->childPaths > 4);
}

// The check mark's stroke opacity (0.8) is the alpha of the Path fill:
// #3366cc with alpha 0.8 * 255 = 204 = 0xcc
void tst_PsdExporterFigmaSlintStrokes::strokeOpacityKept()
{
    const auto *e = pathAt(u"Stroke Check"_s);
    QVERIFY(e);
    QCOMPARE(e->props.value(u"fill"_s), u"#3366cccc"_s);
    // an opaque paint stays #rrggbb
    const auto *ring = pathAt(u"Stroke Ring"_s);
    QVERIFY(ring);
    QCOMPARE(ring->props.value(u"fill"_s).size(), 7);
}

// A gradient stroke paint is the gradient fill of the outline
void tst_PsdExporterFigmaSlintStrokes::gradientOutline()
{
    const auto *e = pathAt(u"Stroke Gradient"_s);
    QVERIFY(e);
    QVERIFY2(e->props.value(u"fill"_s).startsWith(u"@linear-gradient("_s), qPrintable(e->props.value(u"fill"_s)));
    QVERIFY(e->props.value(u"fill"_s).contains(u"#ff0000"_s));
    QVERIFY(e->props.value(u"fill"_s).contains(u"#0000ff"_s));
    QCOMPARE(e->props.value(u"stroke"_s), u"transparent"_s);
}

// The node with a fill and a stroke: filled square with its 2px stroke
void tst_PsdExporterFigmaSlintStrokes::fillAndStrokeUnchanged()
{
    const auto *e = pathAt(u"Stroke Filled Badge"_s);
    QVERIFY(e);
    QCOMPARE(e->props.value(u"fill"_s), u"#ffcc33"_s);
    QCOMPARE(e->props.value(u"stroke"_s), strokeColor(m_nodes.value(u"Stroke Filled Badge"_s)).name());
    QCOMPARE(e->props.value(u"stroke-width"_s), u"2px"_s);
    QCOMPARE(e->props.value(u"width"_s), u"20px"_s);
    QCOMPARE(e->props.value(u"height"_s), u"20px"_s);
    QVERIFY(m_reported.contains(u"Stroke Filled Badge\tstroke alignment Inside"_s));
}

// No layer is rasterized; the outlines report no stroke attribute
void tst_PsdExporterFigmaSlintStrokes::noImagesNoReports()
{
    QStringList images;
    QDirIterator it(m_out.path(), {u"*.png"_s, u"*.jpg"_s, u"*.svg"_s}, QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
        images << it.next();
    QVERIFY2(images.isEmpty(), qPrintable(images.join(u", "_s)));
    for (const char *name : { "Stroke Check", "Stroke Ring", "Stroke Frame Rotated", "Stroke Gradient" })
        QVERIFY2(!m_reported.contains(QString::fromLatin1(name) + u"\tstroke"_s), qPrintable(m_reported));
}

// A Rectangle border with a stroke opacity (alpha.json, "Alpha Border", 0.5)
// writes it in border-color, so no "stroke opacity" omission is reported
void tst_PsdExporterFigmaSlintStrokes::borderOpacityNotReported()
{
    const QString json = QFINDTESTDATA("../../shared/figma_synthetic/alpha.json");
    QVERIFY2(!json.isEmpty(), "alpha.json not found");
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, json, m_images.path()));
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    QFile slint(out.filePath(u"MainWindow.slint"_s));
    QVERIFY(slint.open(QIODevice::ReadOnly));
    const QString src = QString::fromUtf8(slint.readAll()).replace(u"\r\n"_s, u"\n"_s);

    // #3366cc at half opacity: #rrggbbaa with alpha 0x7f or 0x80
    static const QRegularExpression border(u"border-color: #3366cc(7f|80);"_s);
    QVERIFY2(border.match(src).hasMatch(), "border-color keeps the alpha");
    QVERIFY2(!src.contains(u"border-color: #3366cc;"_s), "no opaque border-color");

    QString reported;
    QFile report(out.filePath(u"unsupported_attributes.txt"_s));
    if (report.open(QIODevice::ReadOnly))
        reported = QString::fromUtf8(report.readAll());
    QVERIFY2(!reported.contains(u"stroke opacity"_s), qPrintable(reported));
    QVERIFY2(!reported.contains(u"Alpha Border\t"_s), qPrintable(reported));
}

QTEST_MAIN(tst_PsdExporterFigmaSlintStrokes)
#include "tst_psdexporter_figma_slint_strokes.moc"
