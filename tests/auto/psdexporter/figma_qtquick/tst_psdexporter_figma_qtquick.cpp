// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtGui/QPainter>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickView>
#include <QtQuick/QQuickWindow>
#include <QtQuick/QSGRendererInterface>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Exports the synthetic Figma document (tests/auto/shared/figma_synthetic)
// with the QtQuick exporter, with no export hints and with an id hint on every
// folder, renders MainWindow.ui.qml with QQuickView and probes pixels.
//
// Every expected position and colour is read from document.json
// (absoluteBoundingBox, SOLID fills, cornerRadius) so that the probes do not
// depend on one fixture size.
//
// The rounded clips (Frame A, Card, the Badge instance) are MultiEffect masks,
// which need the RHI. Under the software scene graph (QT_QPA_PLATFORM=offscreen
// on a machine without GL) MultiEffect is not available: the effect is stripped
// before loading, as the other QtQuick render tests do, and the clip probes are
// skipped. The CMake file registers a second run under xvfb-run with RHI/OpenGL
// where every probe runs.
class tst_PsdExporterFigmaQtQuick : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void exportWithoutHints();
    void exportWithFolderIds();

    void framePositions_data();
    void framePositions();
    void frameFill_data();
    void frameFill();
    void roundedClip_data();
    void roundedClip();
    void hiddenInstanceChild_data();
    void hiddenInstanceChild();
    void autoLayoutRow_data();
    void autoLayoutRow();

private:
    struct Node {
        QString type;
        QRectF box; // canvas coordinates
        QColor fill; // first visible SOLID fill, invalid if none
        qreal radius = 0;
        bool visible = true;
        bool clips = false;
        QString parent;
    };

    struct Render {
        QString dir;
        QImage image;
        bool software = false;
    };

    void loadFixture();
    void addHintRows();
    const Render &render(bool hints);
    static QColor pixel(const QImage &image, QPointF p);
    static bool near(const QColor &a, const QColor &b, int tolerance = 24);
    static QString describe(const QColor &c) { return c.name(QColor::HexArgb); }

    QString m_json;
    QTemporaryDir m_images;
    QTemporaryDir m_out;
    QHash<QString, Node> m_nodes; // by name; the first node of a name in document order wins
    QHash<QString, QList<Node>> m_nodesByName;
    QPointF m_origin;
    QSize m_canvas;
    QColor m_pageColor;
    bool m_software = false;
    Render m_render[2];
};

static QColor solidFill(const QJsonObject &node)
{
    for (const auto &v : node.value("fills"_L1).toArray()) {
        const auto fill = v.toObject();
        if (!fill.value("visible"_L1).toBool(true) || fill.value("type"_L1).toString() != "SOLID"_L1)
            continue;
        const auto c = fill.value("color"_L1).toObject();
        return QColor::fromRgbF(c.value("r"_L1).toDouble(), c.value("g"_L1).toDouble(),
                                c.value("b"_L1).toDouble(),
                                c.value("a"_L1).toDouble(1) * fill.value("opacity"_L1).toDouble(1));
    }
    return {};
}

void tst_PsdExporterFigmaQtQuick::loadFixture()
{
    QFile file(m_json);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto doc = QJsonDocument::fromJson(file.readAll()).object();
    const auto page = doc.value("document"_L1).toObject().value("children"_L1).toArray().first().toObject();
    const auto bg = page.value("backgroundColor"_L1).toObject();
    m_pageColor = QColor::fromRgbF(bg.value("r"_L1).toDouble(), bg.value("g"_L1).toDouble(),
                                   bg.value("b"_L1).toDouble());

    // The importer puts the canvas at the union of the page's top-level nodes.
    QRectF canvas;
    for (const auto &v : page.value("children"_L1).toArray()) {
        const auto bb = v.toObject().value("absoluteBoundingBox"_L1).toObject();
        canvas |= QRectF(qRound(bb.value("x"_L1).toDouble()), qRound(bb.value("y"_L1).toDouble()),
                         qRound(bb.value("width"_L1).toDouble()), qRound(bb.value("height"_L1).toDouble()));
    }
    m_origin = canvas.topLeft();
    m_canvas = canvas.size().toSize();

    std::function<void(const QJsonObject &, const QString &)> walk =
        [&](const QJsonObject &obj, const QString &parent) {
            const auto bb = obj.value("absoluteBoundingBox"_L1).toObject();
            Node node;
            node.type = obj.value("type"_L1).toString();
            node.box = QRectF(bb.value("x"_L1).toDouble(), bb.value("y"_L1).toDouble(),
                              bb.value("width"_L1).toDouble(), bb.value("height"_L1).toDouble())
                           .translated(-m_origin);
            node.fill = solidFill(obj);
            node.radius = obj.value("cornerRadius"_L1).toDouble();
            node.visible = obj.value("visible"_L1).toBool(true);
            node.clips = obj.value("clipsContent"_L1).toBool();
            node.parent = parent;
            const QString name = obj.value("name"_L1).toString();
            if (!m_nodes.contains(name))
                m_nodes.insert(name, node);
            m_nodesByName[name].append(node);
            for (const auto &c : obj.value("children"_L1).toArray())
                walk(c.toObject(), name);
        };
    for (const auto &v : page.value("children"_L1).toArray())
        walk(v.toObject(), QString());
}

void tst_PsdExporterFigmaQtQuick::initTestCase()
{
    m_json = QFINDTESTDATA("../../shared/figma_synthetic/document.json");
    QVERIFY2(!m_json.isEmpty(), "document.json not found");
    QVERIFY(m_images.isValid());
    QVERIFY(m_out.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_images.path()));
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    loadFixture();

    // Which scene graph renders here: MultiEffect needs the RHI.
    {
        QQuickWindow probe;
        probe.resize(16, 16);
        probe.show();
        QVERIFY(QTest::qWaitForWindowExposed(&probe));
        QTRY_VERIFY(probe.rendererInterface());
        m_software = probe.rendererInterface()->graphicsApi() == QSGRendererInterface::Software;
        qInfo() << "scene graph:" << (m_software ? "software" : "RHI")
                << probe.rendererInterface()->graphicsApi();
    }

    for (const auto &name : { u"Section 1"_s, u"Frame A"_s, u"Frame B"_s, u"Card"_s, u"Badge"_s,
                              u"Overflow"_s, u"Inner"_s, u"Dot"_s, u"Hidden"_s, u"Arc"_s, u"Row"_s,
                              u"Cell 1"_s, u"Cell 2"_s, u"Cell 3"_s })
        QVERIFY2(m_nodes.contains(name), qPrintable(name));
}

void tst_PsdExporterFigmaQtQuick::exportWithoutHints()
{
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_json, m_images.path()));
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("QtQuick", &model, out.path()));
    QVERIFY(!QDir(out.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty());
}

void tst_PsdExporterFigmaQtQuick::exportWithFolderIds()
{
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_json, m_images.path()));
    FigmaSynthetic::addFolderIds(&model);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("QtQuick", &model, out.path()));
    QVERIFY(!QDir(out.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty());

    // A top-level frame with an id hint is aliased once: the artboard alias
    // and the alias of the exported id used to be written both, and QML
    // refuses a duplicate alias name.
    QFile main(out.filePath(u"MainWindow.ui.qml"_s));
    QVERIFY(main.open(QIODevice::ReadOnly));
    QStringList aliases;
    const QRegularExpression aliasLine(u"^\\s*property alias (\\w+):"_s,
                                       QRegularExpression::MultilineOption);
    for (auto it = aliasLine.globalMatch(QString::fromUtf8(main.readAll())); it.hasNext();)
        aliases.append(it.next().captured(1));
    QVERIFY(!aliases.isEmpty());
    QCOMPARE(QSet<QString>(aliases.cbegin(), aliases.cend()).size(), aliases.size());
}

const tst_PsdExporterFigmaQtQuick::Render &tst_PsdExporterFigmaQtQuick::render(bool hints)
{
    Render &r = m_render[hints ? 1 : 0];
    if (!r.dir.isEmpty())
        return r;
    r.dir = m_out.filePath(hints ? u"hints"_s : u"nohints"_s);

    QPsdExporterTreeItemModel model;
    if (!FigmaSynthetic::importDocument(&model, m_json, m_images.path()))
        return r;
    // The network import path of the figma importer gives every COMPONENT
    // master an ExportHint::Component so that the instances can refer to its
    // own .ui.qml (src/plugins/psdimporter/figma/figma.cpp, applyComponentHints).
    // The offline JSON path does not do this yet, so do it here the same way.
    std::function<void(const QModelIndex &)> componentHints = [&](const QModelIndex &parent) {
        for (int row = 0; row < model.rowCount(parent); ++row) {
            const QModelIndex index = model.index(row, 0, parent);
            const auto *item = model.layerItem(index);
            if (item && !item->componentName().isEmpty()) {
                auto hint = model.layerHint(index);
                hint.type = QPsdExporterTreeItemModel::ExportHint::Component;
                hint.componentName = item->componentName();
                model.setLayerHint(index, hint);
            }
            componentHints(index);
        }
    };
    componentHints({});
    if (hints)
        FigmaSynthetic::addFolderIds(&model);
    if (!FigmaSynthetic::exportWith("QtQuick", &model, r.dir))
        return r;

    // The software scene graph cannot run MultiEffect; it drops the item the
    // effect is attached to. Strip the effects there (as the other QtQuick
    // render tests do) so that the remaining probes still see the content.
    r.software = m_software;
    if (r.software) {
        const auto files = QDir(r.dir).entryList({ u"*.qml"_s }, QDir::Files);
        for (const auto &name : files) {
            QFile file(QDir(r.dir).filePath(name));
            if (!file.open(QIODevice::ReadWrite))
                continue;
            QString qml = QString::fromUtf8(file.readAll());
            qml.remove(QRegularExpression(u"layer\\.effect: MultiEffect \\{[^}]*\\}"_s));
            qml.remove(QRegularExpression(u"layer\\.enabled: true"_s));
            file.resize(0);
            file.seek(0);
            file.write(qml.toUtf8());
        }
    }

    // FIGMA_QTQUICK_KEEP=<dir> keeps the exported files and the render.
    QString keepDir;
    if (qEnvironmentVariableIsSet("FIGMA_QTQUICK_KEEP")) {
        keepDir = qEnvironmentVariable("FIGMA_QTQUICK_KEEP") + (hints ? "/hints"_L1 : "/nohints"_L1);
        QDir().mkpath(keepDir);
        for (const auto &name : QDir(r.dir).entryList(QDir::Files))
            QFile::copy(QDir(r.dir).filePath(name), keepDir + "/"_L1 + name);
    }

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(r.dir + "/MainWindow.ui.qml"_L1));
    if (view.status() != QQuickView::Ready) {
        qWarning() << view.errors();
        return r;
    }
    view.setColor(m_pageColor);
    view.resize(m_canvas);
    view.show();
    if (!QTest::qWaitForWindowExposed(&view))
        return r;
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        return r;
    r.image = grabbed.convertToFormat(QImage::Format_ARGB32);
    if (qEnvironmentVariableIsSet("FIGMA_QTQUICK_KEEP"))
        r.image.save(keepDir + "/render.png"_L1);
    return r;
}

QColor tst_PsdExporterFigmaQtQuick::pixel(const QImage &image, QPointF p)
{
    const QPoint q = p.toPoint();
    if (!image.rect().contains(q))
        return {};
    return image.pixelColor(q);
}

bool tst_PsdExporterFigmaQtQuick::near(const QColor &a, const QColor &b, int tolerance)
{
    return a.isValid() && b.isValid() && qAbs(a.red() - b.red()) <= tolerance
        && qAbs(a.green() - b.green()) <= tolerance && qAbs(a.blue() - b.blue()) <= tolerance;
}

void tst_PsdExporterFigmaQtQuick::addHintRows()
{
    QTest::addColumn<bool>("hints");
    QTest::newRow("no-hints") << false;
    QTest::newRow("folder-ids") << true;
}

#define RENDER_OR_FAIL(r)                                                         \
    const Render &r = render(hints);                                              \
    QVERIFY2(!r.image.isNull(), "MainWindow.ui.qml could not be rendered");       \
    QCOMPARE(r.image.size(), m_canvas)

#define PROBE(image, point, expected)                                             \
    do {                                                                          \
        const QPointF _p = (point);                                               \
        const QColor _got = pixel(image, _p);                                     \
        QVERIFY2(near(_got, (expected)),                                          \
                 qPrintable(u"at %1,%2 got %3, expected %4"_s.arg(_p.x()).arg(_p.y()) \
                                .arg(describe(_got), describe(expected))));       \
    } while (false)

void tst_PsdExporterFigmaQtQuick::framePositions_data() { addHintRows(); }

// (1) Frame A at its offset in the section, Frame B next to it: the solid
// children keep their place inside the frames.
void tst_PsdExporterFigmaQtQuick::framePositions()
{
    QFETCH(bool, hints);
    RENDER_OR_FAIL(r);

    const Node frameA = m_nodes.value(u"Frame A"_s);
    const Node frameB = m_nodes.value(u"Frame B"_s);
    const Node section = m_nodes.value(u"Section 1"_s);
    // The fixture places Frame B to the right of Frame A, at the same y.
    QVERIFY(frameB.box.left() > frameA.box.right());
    QCOMPARE(frameB.box.top(), frameA.box.top());
    QVERIFY(frameA.box.left() > section.box.left());

    // Inner (inside Card inside Frame A) and Dot (inside the Badge instance
    // inside Frame B) at their own centres.
    for (const auto &name : { u"Inner"_s, u"Dot"_s }) {
        const Node n = m_nodes.value(name);
        PROBE(r.image, n.box.center(), n.fill);
    }

    // Frame B's fill shows between its circle and the Badge circle, on the
    // horizontal centre line (outside the Badge's box too). Probing at the
    // same offset from Frame A would find Frame A, so this fails if Frame B
    // is drawn at Frame A's place.
    const Node badge = m_nodesByName.value(u"Badge"_s).first();
    const qreal bx = (frameB.box.right() + badge.box.right()) / 2.0;
    PROBE(r.image, QPointF(bx, frameB.box.center().y()), frameB.fill);
    // Left of Frame B's box (between the frames) is the section's fill.
    PROBE(r.image, QPointF((frameA.box.right() + frameB.box.left()) / 2.0, frameB.box.center().y()),
          section.fill);
}

void tst_PsdExporterFigmaQtQuick::frameFill_data() { addHintRows(); }

// (2) The frames' black fill (the "<frame> background" child) inside the
// circle but outside the Arc ellipse's box.
void tst_PsdExporterFigmaQtQuick::frameFill()
{
    QFETCH(bool, hints);
    RENDER_OR_FAIL(r);

    const Node frameA = m_nodes.value(u"Frame A"_s);
    const Node arc = m_nodes.value(u"Arc"_s);
    QVERIFY(frameA.fill.isValid());
    QVERIFY(arc.box.left() - frameA.box.left() >= 2);
    const QPointF p((frameA.box.left() + arc.box.left()) / 2.0, frameA.box.center().y());
    PROBE(r.image, p, frameA.fill);
    // And at the right edge, also outside the Arc box.
    const QPointF q((frameA.box.right() + arc.box.right()) / 2.0, frameA.box.center().y());
    PROBE(r.image, q, frameA.fill);
}

void tst_PsdExporterFigmaQtQuick::roundedClip_data() { addHintRows(); }

// (3) Frame A, Card and the Badge instance clip their content to their
// rounded (circular) outline.
void tst_PsdExporterFigmaQtQuick::roundedClip()
{
    QFETCH(bool, hints);
    RENDER_OR_FAIL(r);

    // The clip masks must be live QML elements (MultiEffect with a rounded
    // Rectangle as mask source), never a baked image of the result.
    {
        QFile main(r.dir + "/MainWindow.ui.qml"_L1);
        QVERIFY(main.open(QIODevice::ReadOnly));
        const QString qml = QString::fromUtf8(main.readAll());
        for (const auto &name : { u"Frame A"_s, u"Card"_s }) {
            const Node n = m_nodes.value(name);
            QVERIFY(n.clips);
            QVERIFY2(qml.contains(u"radius: %1"_s.arg(n.radius)),
                     qPrintable(u"no rounded mask of radius %1 for %2"_s.arg(n.radius).arg(name)));
        }
    }

    if (r.software)
        QSKIP("MultiEffect masks need the RHI; the software scene graph cannot clip to a "
              "rounded shape (Frame A, Card, Badge: clip). The xvfb/RHI run checks it.");

    const Node frameA = m_nodes.value(u"Frame A"_s);
    const Node overflow = m_nodes.value(u"Overflow"_s);
    const Node section = m_nodes.value(u"Section 1"_s);
    // The top-left corner of Frame A's box, where Overflow overlaps it but
    // the circle does not reach: the section shows through.
    const QRectF overlap = frameA.box & overflow.box;
    QVERIFY(!overlap.isEmpty());
    const QPointF corner = frameA.box.topLeft() + QPointF(3, 3);
    QVERIFY(overlap.contains(corner));
    PROBE(r.image, corner, section.fill);
    // Overflow is still drawn inside the circle.
    const QPointF inside = overlap.bottomRight() - QPointF(3, 3);
    QVERIFY(QLineF(frameA.box.center(), inside).length() < frameA.radius - 3);
    PROBE(r.image, inside, overflow.fill);

    // Badge instance inside Frame B: on the diagonal between the Badge's
    // circle and its box corner (and still inside Frame B's circle) Frame B's
    // fill shows, not the Badge's image fill.
    const Node frameB = m_nodes.value(u"Frame B"_s);
    const Node badge = m_nodesByName.value(u"Badge"_s).first();
    QCOMPARE(badge.type, u"INSTANCE"_s);
    const QPointF bc = badge.box.center();
    const qreal d = (badge.radius + qMin(frameB.radius, badge.radius * std::sqrt(2.0))) / 2.0;
    const QPointF diag = bc + QPointF(-d, -d) / std::sqrt(2.0);
    QVERIFY(badge.box.contains(diag));
    PROBE(r.image, diag, frameB.fill);

    // The Badge COMPONENT master is a top-level frame of the page (an
    // artboard, emitted as Badge.ui.qml and placed where it is on the page):
    // the corner of its box outside its circle shows the page.
    const auto badges = m_nodesByName.value(u"Badge"_s);
    const auto master = std::find_if(badges.cbegin(), badges.cend(),
                                     [](const Node &n) { return n.type == "COMPONENT"_L1; });
    QVERIFY(master != badges.cend());
    QVERIFY(master->clips && master->radius > 0);
    PROBE(r.image, master->box.topLeft() + QPointF(3, 3), m_pageColor);
    PROBE(r.image, master->box.bottomRight() - QPointF(4, 4), m_pageColor);

    // Badge.ui.qml on its own (as an application would use the component):
    // its root clips to the circle too, not only to its box.
    {
        QQuickView view;
        view.setSource(QUrl::fromLocalFile(r.dir + "/Badge.ui.qml"_L1));
        QCOMPARE(view.status(), QQuickView::Ready);
        view.setColor(m_pageColor);
        view.resize(master->box.size().toSize());
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        const QImage alone = view.grabWindow().convertToFormat(QImage::Format_ARGB32);
        const QRectF box(QPointF(0, 0), master->box.size());
        PROBE(alone, box.topLeft() + QPointF(3, 3), m_pageColor);
        PROBE(alone, box.bottomRight() - QPointF(4, 4), m_pageColor);
        const Node dot = m_nodes.value(u"Dot"_s);
        PROBE(alone, dot.box.center() - badge.box.topLeft(), dot.fill);
    }

    // Card has no fill and its child lies inside the circle: its mask is
    // checked by the element test above, and its child is still drawn.
    const Node inner = m_nodes.value(u"Inner"_s);
    PROBE(r.image, inner.box.center(), inner.fill);
}

void tst_PsdExporterFigmaQtQuick::hiddenInstanceChild_data() { addHintRows(); }

// (4) The child the instance hides (visible: false) is not drawn: no visible
// item carries its colour, and its place shows what is behind it.
void tst_PsdExporterFigmaQtQuick::hiddenInstanceChild()
{
    QFETCH(bool, hints);
    RENDER_OR_FAIL(r);

    QList<Node> hidden = m_nodesByName.value(u"Hidden"_s);
    QVERIFY(!hidden.isEmpty());
    for (const Node &h : hidden)
        QVERIFY(!h.visible);
    const QColor hiddenColor = hidden.first().fill;

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(r.dir + "/MainWindow.ui.qml"_L1));
    QCOMPARE(view.status(), QQuickView::Ready);
    int found = 0;
    std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
        if (!item->isVisible())
            return;
        const QVariant color = item->property("color");
        if (color.isValid() && near(color.value<QColor>(), hiddenColor, 2)
            && item->width() > 0 && item->height() > 0)
            ++found;
        for (auto *child : item->childItems())
            walk(child);
    };
    walk(view.rootObject());
    QCOMPARE(found, 0);

    // The Hidden child of the instance (the one inside the section) at its
    // centre does not show its colour.
    for (const Node &h : hidden) {
        if (h.parent != "Badge"_L1 || !m_nodes.value(u"Section 1"_s).box.contains(h.box))
            continue;
        const QColor got = pixel(r.image, h.box.center());
        QVERIFY2(!near(got, hiddenColor), qPrintable(describe(got)));
    }
}

void tst_PsdExporterFigmaQtQuick::autoLayoutRow_data() { addHintRows(); }

// (5) The Auto Layout row: every cell at the position Figma laid it out at,
// the row's fill in the gaps and padding.
void tst_PsdExporterFigmaQtQuick::autoLayoutRow()
{
    QFETCH(bool, hints);
    RENDER_OR_FAIL(r);

    const Node row = m_nodes.value(u"Row"_s);
    QList<Node> cells;
    for (int i = 1; i <= 3; ++i)
        cells.append(m_nodes.value(u"Cell %1"_s.arg(i)));
    for (const Node &cell : cells) {
        // Centre and just inside each corner.
        PROBE(r.image, cell.box.center(), cell.fill);
        PROBE(r.image, cell.box.topLeft() + QPointF(2, 2), cell.fill);
        PROBE(r.image, cell.box.bottomRight() - QPointF(3, 3), cell.fill);
    }
    // The gaps between the cells and the padding show the row's fill.
    for (int i = 0; i + 1 < cells.size(); ++i) {
        const QPointF gap((cells[i].box.right() + cells[i + 1].box.left()) / 2.0, cells[i].box.center().y());
        PROBE(r.image, gap, row.fill);
    }
    PROBE(r.image, QPointF((row.box.left() + cells.first().box.left()) / 2.0, row.box.center().y()), row.fill);
    PROBE(r.image, QPointF(row.box.center().x(), (row.box.top() + cells.first().box.top()) / 2.0), row.fill);
}

QTEST_MAIN(tst_PsdExporterFigmaQtQuick)
#include "tst_psdexporter_figma_qtquick.moc"
