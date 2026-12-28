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
#include <QDirIterator>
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
    void exportWithoutHints_data() { addSizeRows(); }
    void exportWithoutHints();
    void noImagesForNativeLayers_data() { addSizeRows(); }
    void noImagesForNativeLayers();
    void exportWithFolderIds_data() { addSizeRows(); }
    void exportWithFolderIds();

    void framePositions_data();
    void framePositions();
    void frameFill_data();
    void frameFill();
    void roundedClip_data();
    void roundedClip();
    void hiddenInstanceChild_data();
    void hiddenInstanceChild();
    void instanceOverride_data();
    void instanceOverride();
    void autoLayoutRow_data();
    void autoLayoutRow();
    void rotatedBar_data();
    void rotatedBar();
    void rotatedTexts_data();
    void rotatedTexts();
    void arcRing_data();
    void arcRing();
    void frameStroke_data();
    void frameStroke();
    void canvasColor_data() { addSizeRows(); }
    void canvasColor();
    void noCanvasColor();

private:
    struct Node {
        QString type;
        QRectF box; // canvas coordinates
        QColor fill; // first visible SOLID fill, invalid if none
        qreal radius = 0;
        bool visible = true;
        bool clips = false;
        QString parent;
        QSizeF size; // the node's own (unrotated) size
        QTransform toCanvas; // node space (0,0,size) -> canvas, relativeTransforms composed
        QColor stroke; // first visible SOLID stroke, invalid if none
        qreal strokeWeight = 0;
        QString strokeAlign;
        bool hasArc = false;
        qreal arcStart = 0; // arcData, radians, clockwise from +x (y down)
        qreal arcEnd = 0;
        qreal arcInner = 0;
    };

    struct Render {
        QString dir;
        QImage image;
        bool software = false;
    };

    // The fixture runs at each of FigmaSynthetic::frameSizes(): selectSize()
    // makes the members below hold that variant's JSON, node table and renders
    struct State {
        QString json;
        QHash<QString, Node> nodes;
        QHash<QString, QList<Node>> nodesByName;
        QPointF origin;
        QSize canvas;
        QColor pageColor;
        Render render[2];
    };
    void loadFixture();
    void selectSize(int size);
    static void addSizeRows();
    void addHintRows();
    const Render &render(bool hints);
    static QColor pixel(const QImage &image, QPointF p);
    static bool near(const QColor &a, const QColor &b, int tolerance = 24);
    static QString describe(const QColor &c) { return c.name(QColor::HexArgb); }
    static int brightness(const QColor &c) { return c.isValid() ? qGray(c.rgb()) : -1; }

    QString m_json; // the selected variant's document
    QString m_fixture; // document.json, the 480 original
    QTemporaryDir m_images;
    QTemporaryDir m_out;
    QHash<QString, Node> m_nodes; // by name; the first node of a name in document order wins
    QHash<QString, QList<Node>> m_nodesByName;
    QPointF m_origin;
    QSize m_canvas;
    QColor m_pageColor;
    bool m_software = false;
    Render m_render[2];
    QMap<int, State> m_states; // the variants not currently selected
    int m_size = 0;
};

static QColor solidFill(const QJsonObject &node, QLatin1StringView key = "fills"_L1)
{
    for (const auto &v : node.value(key).toArray()) {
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
    m_nodes.clear();
    m_nodesByName.clear();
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

    std::function<void(const QJsonObject &, const QString &, const QTransform &)> walk =
        [&](const QJsonObject &obj, const QString &parent, const QTransform &parentToCanvas) {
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
            const auto rt = obj.value("relativeTransform"_L1).toArray();
            QTransform relative;
            if (rt.size() == 2) {
                const auto r0 = rt.at(0).toArray();
                const auto r1 = rt.at(1).toArray();
                relative = QTransform(r0.at(0).toDouble(), r1.at(0).toDouble(), r0.at(1).toDouble(),
                                      r1.at(1).toDouble(), r0.at(2).toDouble(), r1.at(2).toDouble());
            }
            node.toCanvas = relative * parentToCanvas;
            const auto size = obj.value("size"_L1).toObject();
            node.size = QSizeF(size.value("x"_L1).toDouble(), size.value("y"_L1).toDouble());
            node.stroke = solidFill(obj, "strokes"_L1);
            node.strokeWeight = obj.value("strokeWeight"_L1).toDouble();
            node.strokeAlign = obj.value("strokeAlign"_L1).toString();
            const auto arc = obj.value("arcData"_L1).toObject();
            if (!arc.isEmpty()) {
                node.hasArc = true;
                node.arcStart = arc.value("startingAngle"_L1).toDouble();
                node.arcEnd = arc.value("endingAngle"_L1).toDouble();
                node.arcInner = arc.value("innerRadius"_L1).toDouble();
            }
            const QString name = obj.value("name"_L1).toString();
            if (!m_nodes.contains(name))
                m_nodes.insert(name, node);
            m_nodesByName[name].append(node);
            for (const auto &c : obj.value("children"_L1).toArray())
                walk(c.toObject(), name, node.toCanvas);
        };
    // Top-level relativeTransforms are page coordinates
    const QTransform pageToCanvas = QTransform::fromTranslate(-m_origin.x(), -m_origin.y());
    for (const auto &v : page.value("children"_L1).toArray())
        walk(v.toObject(), QString(), pageToCanvas);
}

void tst_PsdExporterFigmaQtQuick::initTestCase()
{
    m_json = QFINDTESTDATA("../../shared/figma_synthetic/document.json");
    QVERIFY2(!m_json.isEmpty(), "document.json not found");
    QVERIFY(m_images.isValid());
    QVERIFY(m_out.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_images.path()));
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    m_fixture = m_json;
    selectSize(FigmaSynthetic::frameSizes().first());
    QVERIFY(m_size);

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

}

void tst_PsdExporterFigmaQtQuick::addSizeRows()
{
    QTest::addColumn<int>("size");
    for (int size : FigmaSynthetic::frameSizes())
        QTest::newRow(qPrintable(QString::number(size))) << size;
}

void tst_PsdExporterFigmaQtQuick::selectSize(int size)
{
    if (size == m_size)
        return;
    if (m_size) {
        State &old = m_states[m_size];
        old.json = m_json;
        old.nodes = m_nodes;
        old.nodesByName = m_nodesByName;
        old.origin = m_origin;
        old.canvas = m_canvas;
        old.pageColor = m_pageColor;
        old.render[0] = m_render[0];
        old.render[1] = m_render[1];
    }
    m_size = 0;
    if (m_states.contains(size)) {
        const State &st = m_states[size];
        m_json = st.json;
        m_nodes = st.nodes;
        m_nodesByName = st.nodesByName;
        m_origin = st.origin;
        m_canvas = st.canvas;
        m_pageColor = st.pageColor;
        m_render[0] = st.render[0];
        m_render[1] = st.render[1];
    } else {
        m_json = m_out.filePath(u"document%1.json"_s.arg(size));
        QVERIFY(!qFuzzyIsNull(FigmaSynthetic::writeScaledDocument(m_fixture, size, m_json)));
        m_render[0] = m_render[1] = {};
        loadFixture();
        for (const auto &name : { u"Section 1"_s, u"Frame A"_s, u"Frame B"_s, u"Card"_s, u"Badge"_s,
                                  u"Overflow"_s, u"Inner"_s, u"Dot"_s, u"Hidden"_s, u"Arc"_s, u"Row"_s,
                                  u"Cell 1"_s, u"Cell 2"_s, u"Cell 3"_s, u"Bar"_s, u"Tilt Up"_s,
                                  u"Tilt Down"_s, u"Tilt Point"_s })
            QVERIFY2(m_nodes.contains(name), qPrintable(name));
    }
    m_size = size;
}

void tst_PsdExporterFigmaQtQuick::exportWithoutHints()
{
    QFETCH(int, size);
    selectSize(size);
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_json, m_images.path()));
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("QtQuick", &model, out.path()));
    QVERIFY(!QDir(out.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty());
}

void tst_PsdExporterFigmaQtQuick::exportWithFolderIds()
{
    QFETCH(int, size);
    selectSize(size);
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
    r.dir = m_out.filePath((hints ? u"hints"_s : u"nohints"_s) + QString::number(m_size));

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
        keepDir = qEnvironmentVariable("FIGMA_QTQUICK_KEEP") + (hints ? "/hints"_L1 : "/nohints"_L1) + QString::number(m_size);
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
    QTest::addColumn<int>("size");
    for (int size : FigmaSynthetic::frameSizes()) {
        QTest::newRow(qPrintable(u"no-hints-%1"_s.arg(size))) << false << size;
        QTest::newRow(qPrintable(u"folder-ids-%1"_s.arg(size))) << true << size;
    }
}

#define RENDER_OR_FAIL(r)                                                         \
    QFETCH(int, size);                                                            \
    selectSize(size);                                                             \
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

void tst_PsdExporterFigmaQtQuick::instanceOverride_data() { addHintRows(); }

// (4b) An instance that hides a node its master shows (Chip: the boolean
// component property "Show Flag" is false, so the instance's copy of Flag has
// visible=false) draws its own content without that node; the master still
// draws it. The instance keeps its own children instead of a reference to
// the master, which would draw the Flag.
void tst_PsdExporterFigmaQtQuick::instanceOverride()
{
    QFETCH(bool, hints);
    RENDER_OR_FAIL(r);

    const QList<Node> chips = m_nodesByName.value(u"Chip"_s);
    const auto instance = std::find_if(chips.cbegin(), chips.cend(),
                                       [](const Node &n) { return n.type == "INSTANCE"_L1; });
    const auto master = std::find_if(chips.cbegin(), chips.cend(),
                                     [](const Node &n) { return n.type == "COMPONENT"_L1; });
    QVERIFY(instance != chips.cend());
    QVERIFY(master != chips.cend());
    const QList<Node> flags = m_nodesByName.value(u"Flag"_s);
    const QList<Node> bodies = m_nodesByName.value(u"Chip Body"_s);
    QCOMPARE(flags.size(), 2);
    QCOMPARE(bodies.size(), 2);
    // Document order: the instance (in the section) before the master (on the page)
    QVERIFY(!flags.at(0).visible);
    QVERIFY(flags.at(1).visible);
    QVERIFY(master->box.adjusted(-1, -1, 1, 1).contains(flags.at(1).box));

    for (const Node &body : bodies)
        PROBE(r.image, body.box.center(), body.fill);
    for (const Node &flag : flags) {
        if (flag.visible) {
            PROBE(r.image, flag.box.center(), flag.fill); // the master's
        } else {
            QVERIFY(instance->box.adjusted(-1, -1, 1, 1).contains(flag.box));
            const QColor got = pixel(r.image, flag.box.center());
            QVERIFY2(!near(got, flag.fill), qPrintable(describe(got)));
            PROBE(r.image, flag.box.center(), instance->fill);
        }
    }

    // The generated instance has no Flag item: one visible item in the whole
    // window has its colour, the master's
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(r.dir + "/MainWindow.ui.qml"_L1));
    QCOMPARE(view.status(), QQuickView::Ready);
    int found = 0;
    std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
        if (!item->isVisible())
            return;
        const QVariant color = item->property("color");
        if (color.isValid() && near(color.value<QColor>(), flags.first().fill, 2)
            && item->width() > 0 && item->height() > 0)
            ++found;
        for (auto *child : item->childItems())
            walk(child);
    };
    walk(view.rootObject());
    QCOMPARE(found, 1);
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

static QString readQml(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll());
}

void tst_PsdExporterFigmaQtQuick::rotatedBar_data() { addHintRows(); }

// (6) 'Bar', a long thin RECTANGLE rotated by its relativeTransform: drawn
// along its rotated axis and thin across it (not as its axis-aligned
// bounding box, which is thick).
void tst_PsdExporterFigmaQtQuick::rotatedBar()
{
    QFETCH(bool, hints);
    RENDER_OR_FAIL(r);

    const Node bar = m_nodes.value(u"Bar"_s);
    const Node parent = m_nodes.value(bar.parent);
    QVERIFY(bar.fill.isValid() && parent.fill.isValid());
    // The fixture's Bar is long and thin and turned away from the axes, so
    // its bounding box is much thicker than the bar itself.
    QVERIFY(bar.size.height() * 10 < bar.size.width());
    QVERIFY(qAbs(bar.toCanvas.m12()) > 0.1 && qAbs(bar.toCanvas.m11()) > 0.01);
    QVERIFY(qMin(bar.box.width(), bar.box.height()) > bar.size.height() * 3);

    const qreal w = bar.size.width();
    const qreal h = bar.size.height();
    // Along the axis: the bar's colour
    for (const qreal t : { 0.15, 0.5, 0.85 })
        PROBE(r.image, bar.toCanvas.map(QPointF(w * t, h / 2)), bar.fill);
    // Across the axis, a few pixels off either long edge (still inside the
    // bounding box): the parent frame's fill
    const qreal off = h / 2 + 5;
    for (const qreal t : { 0.3, 0.7 }) {
        for (const qreal side : { -1.0, 1.0 }) {
            const QPointF p = bar.toCanvas.map(QPointF(w * t, h / 2 + side * off));
            QVERIFY(bar.box.contains(p));
            PROBE(r.image, p, parent.fill);
        }
    }
}

void tst_PsdExporterFigmaQtQuick::rotatedTexts_data() { addHintRows(); }

// (7) 'Tilt Up' and 'Tilt Down', TEXT nodes rotated by their
// relativeTransform: a native Text turned by `rotation` (never an image),
// with its ink inside the rotated box.
void tst_PsdExporterFigmaQtQuick::rotatedTexts()
{
    QFETCH(bool, hints);
    RENDER_OR_FAIL(r);

    const QString qml = readQml(r.dir + "/MainWindow.ui.qml"_L1);
    QList<qreal> rotations;
    const QRegularExpression rotationLine(u"^\\s*rotation: (-?[0-9.]+)\\s*$"_s,
                                          QRegularExpression::MultilineOption);
    for (auto it = rotationLine.globalMatch(qml); it.hasNext();)
        rotations.append(it.next().captured(1).toDouble());

    for (const auto &name : { u"Tilt Up"_s, u"Tilt Down"_s, u"Tilt Point"_s }) {
        const Node text = m_nodes.value(name);
        QCOMPARE(text.type, u"TEXT"_s);
        const Node parent = m_nodes.value(text.parent);
        QVERIFY(parent.fill.isValid());

        const qreal angle = qRadiansToDegrees(std::atan2(text.toCanvas.m12(), text.toCanvas.m11()));
        QVERIFY2(qAbs(angle) > 5, qPrintable(name));
        QVERIFY2(std::any_of(rotations.cbegin(), rotations.cend(),
                             [angle](qreal a) { return qAbs(a - angle) < 0.1; }),
                 qPrintable(u"no Text with rotation %1 for %2"_s.arg(angle).arg(name)));

        // Ink: pixels that differ clearly from the frame's fill. Count the
        // ink inside the rotated box and the ink in the bounding box away
        // from the rotated box. Card's border ring may cross the bounding
        // box; its pixels are left out.
        const Node card = m_nodes.value(u"Card"_s);
        const QTransform toLocal = text.toCanvas.inverted();
        const QRectF local(QPointF(0, 0), text.size);
        const QRectF grown = local.adjusted(-4, -4, 4, 4);
        int inside = 0;
        int outside = 0;
        const QRect area = text.box.toAlignedRect();
        for (int y = area.top(); y <= area.bottom(); ++y) {
            for (int x = area.left(); x <= area.right(); ++x) {
                const QColor c = pixel(r.image, QPointF(x, y));
                if (!c.isValid() || near(c, parent.fill, 64))
                    continue;
                const qreal fromCard = QLineF(card.box.center(), QPointF(x + 0.5, y + 0.5)).length();
                if (qAbs(fromCard - card.radius) < card.strokeWeight + 3)
                    continue;
                const QPointF l = toLocal.map(QPointF(x + 0.5, y + 0.5));
                if (local.contains(l))
                    ++inside;
                else if (!grown.contains(l))
                    ++outside;
            }
        }
        QVERIFY2(inside >= 20, qPrintable(u"%1: %2 ink pixels in its rotated box"_s.arg(name).arg(inside)));
        QVERIFY2(outside * 5 <= inside,
                 qPrintable(u"%1: %2 ink pixels outside its rotated box, %3 inside"_s
                                .arg(name).arg(outside).arg(inside)));
    }

    // 'Tilt Point', a rotated point text (textAutoResize WIDTH_AND_HEIGHT):
    // its own Text element carries the node's angle, turns about its top left
    // corner, and that corner (position in Frame A plus the Translate of the
    // rounded-off fraction) lies on the node's rotated left edge: 0 along the
    // node's x axis from the node's origin. Along the node's y axis the box
    // top is the first baseline minus the font's ascent in whole pixels
    // (computeTextBounds), so it may sit up to 2px off the Figma box top.
    {
        QFile file(m_json);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject node = FigmaSynthetic::findNode(
            QJsonDocument::fromJson(file.readAll()).object().value("document"_L1).toObject(), u"Tilt Point"_s);
        QCOMPARE(node.value("style"_L1).toObject().value("textAutoResize"_L1).toString(), u"WIDTH_AND_HEIGHT"_s);
        const QString characters = node.value("characters"_L1).toString();
        const auto rt = node.value("relativeTransform"_L1).toArray();
        const auto r0 = rt.at(0).toArray();
        const auto r1 = rt.at(1).toArray();
        const QTransform t(r0.at(0).toDouble(), r1.at(0).toDouble(), r0.at(1).toDouble(),
                           r1.at(1).toDouble(), r0.at(2).toDouble(), r1.at(2).toDouble());
        const qreal angle = qRadiansToDegrees(std::atan2(t.m12(), t.m11()));

        // The Text block: from its 'Text {' line to the closing brace at the
        // same indentation
        const QStringList lines = qml.split(u'\n');
        const QString textLine = u"text: \"%1\""_s.arg(characters);
        qsizetype at = -1;
        for (qsizetype i = 0; i < lines.size(); ++i) {
            if (lines.at(i).trimmed() == textLine) {
                at = i;
                break;
            }
        }
        QVERIFY2(at >= 0, qPrintable(u"no Text shows %1"_s.arg(characters)));
        qsizetype begin = at;
        while (begin >= 0 && lines.at(begin).trimmed() != "Text {"_L1)
            --begin;
        QVERIFY(begin >= 0);
        const QString indent = lines.at(begin).left(lines.at(begin).indexOf(u'T'));
        QHash<QString, qreal> props;
        QPointF translate;
        bool inTranslate = false;
        for (qsizetype i = begin + 1; i < lines.size() && lines.at(i) != indent + u'}'; ++i) {
            const QString l = lines.at(i).trimmed();
            if (l.startsWith("transform: Translate"_L1)) {
                inTranslate = true;
                continue;
            }
            if (inTranslate && l == "}"_L1) {
                inTranslate = false;
                continue;
            }
            const qsizetype colon = l.indexOf(u':');
            if (colon < 0)
                continue;
            const QString key = l.left(colon);
            const QString value = l.mid(colon + 1).trimmed();
            if (inTranslate)
                (key == "x"_L1 ? translate.rx() : translate.ry()) = value.toDouble();
            else if (key == "transformOrigin"_L1)
                QCOMPARE(value, u"Item.TopLeft"_s);
            else if (key != "text"_L1)
                props.insert(key, value.toDouble());
        }
        QVERIFY2(props.contains(u"rotation"_s), "Tilt Point has no rotation");
        QVERIFY2(qAbs(props.value(u"rotation"_s) - angle) < 0.05,
                 qPrintable(u"Tilt Point rotation %1, expected %2"_s.arg(props.value(u"rotation"_s)).arg(angle)));
        const qreal x = props.contains(u"x"_s) ? props.value(u"x"_s) : props.value(u"anchors.leftMargin"_s);
        const qreal y = props.contains(u"y"_s) ? props.value(u"y"_s) : props.value(u"anchors.topMargin"_s);
        QVERIFY(props.contains(u"x"_s) || props.contains(u"anchors.leftMargin"_s));
        QVERIFY(props.contains(u"y"_s) || props.contains(u"anchors.topMargin"_s));
        const QPointF d = QPointF(x, y) + translate - QPointF(t.dx(), t.dy());
        const qreal scale = std::hypot(t.m11(), t.m12());
        const qreal along = (d.x() * t.m11() + d.y() * t.m12()) / scale;
        const qreal across = (d.x() * t.m21() + d.y() * t.m22()) / scale;
        qInfo("Tilt Point: rotation %g, corner %g,%g (node origin %g,%g): %g along, %g across",
              props.value(u"rotation"_s), x + translate.x(), y + translate.y(), t.dx(), t.dy(), along, across);
        QVERIFY2(qAbs(along) <= 0.5, qPrintable(u"Tilt Point corner %1px along the node's x axis"_s.arg(along)));
        QVERIFY2(qAbs(across) <= 2, qPrintable(u"Tilt Point corner %1px along the node's y axis"_s.arg(across)));
        QVERIFY2(!props.contains(u"wrapMode"_s), "a point text does not wrap");
    }
}

void tst_PsdExporterFigmaQtQuick::arcRing_data() { addHintRows(); }

// (8) 'Arc', an ELLIPSE with arcData (a ring sector, innerRadius close to
// 1): ink at 0.99 of the radius in the middle of its angle range, none at
// 0.5 of the radius (the frame's fill shows) nor past its ending angle.
void tst_PsdExporterFigmaQtQuick::arcRing()
{
    QFETCH(bool, hints);
    RENDER_OR_FAIL(r);

    const Node arc = m_nodes.value(u"Arc"_s);
    QVERIFY(arc.hasArc);
    QVERIFY(arc.arcInner > 0.5 && arc.arcInner < 0.99);
    QVERIFY(arc.arcEnd > arc.arcStart);
    const Node parent = m_nodes.value(arc.parent);
    QVERIFY(arc.fill.isValid() && parent.fill.isValid());
    QVERIFY(!near(arc.fill, parent.fill));

    const QPointF c(arc.size.width() / 2, arc.size.height() / 2);
    auto at = [&](qreal angle, qreal fraction) {
        return arc.toCanvas.map(c + QPointF(c.x() * fraction * std::cos(angle),
                                            c.y() * fraction * std::sin(angle)));
    };
    const qreal mid = (arc.arcStart + arc.arcEnd) / 2;
    PROBE(r.image, at(mid, 0.99), arc.fill);
    PROBE(r.image, at(mid, 0.5), parent.fill);
    // A little past the ending angle, on the ring's radius: not the ring
    const QColor past = pixel(r.image, at(arc.arcEnd + 0.15, 0.99));
    QVERIFY2(!near(past, arc.fill), qPrintable(describe(past)));
}

void tst_PsdExporterFigmaQtQuick::frameStroke_data() { addHintRows(); }

// (9) 'Card', a FRAME with an INSIDE stroke on its circular outline: a
// native border of the stroke's weight, drawn on the rounded path inside the
// outline (the frame's own fill, none here, lets the parent show).
void tst_PsdExporterFigmaQtQuick::frameStroke()
{
    QFETCH(bool, hints);
    RENDER_OR_FAIL(r);

    const Node card = m_nodes.value(u"Card"_s);
    QVERIFY(card.stroke.isValid());
    QVERIFY(card.strokeWeight > 0);
    QCOMPARE(card.strokeAlign, u"INSIDE"_s);
    QVERIFY(qFuzzyCompare(card.box.width(), card.box.height()));
    QVERIFY(qAbs(card.radius * 2 - card.box.width()) < 0.01);
    const Node parent = m_nodes.value(card.parent);
    QVERIFY(parent.fill.isValid());
    QVERIFY(!near(card.stroke, parent.fill));

    // The border is a live element with the stroke's (fractional) weight
    const QString qml = readQml(r.dir + "/MainWindow.ui.qml"_L1);
    QVERIFY2(qml.contains(u"border.width: %1\n"_s.arg(card.strokeWeight)),
             qPrintable(u"no border of width %1"_s.arg(card.strokeWeight)));

    // Pixels by the distance of their centre from the circle's centre: the
    // band of the stroke, just inside the outline, is ink; a band just
    // outside the outline (where an OUTSIDE or CENTER stroke would draw)
    // is the parent's fill. Other nodes cross the circle in places, so most
    // of the band is enough.
    const QPointF centre = card.box.center();
    const qreal radius = card.radius;
    const qreal weight = card.strokeWeight;
    int band = 0, bandInk = 0, outer = 0, outerClean = 0;
    const QRect area = card.box.adjusted(-4, -4, 4, 4).toAlignedRect();
    const int strokeGray = brightness(card.stroke);
    const int parentGray = brightness(parent.fill);
    for (int y = area.top(); y <= area.bottom(); ++y) {
        for (int x = area.left(); x <= area.right(); ++x) {
            const qreal d = QLineF(centre, QPointF(x + 0.5, y + 0.5)).length();
            const int g = brightness(pixel(r.image, QPointF(x, y)));
            if (d >= radius - weight + 0.25 && d <= radius - 0.25) {
                ++band;
                if (qAbs(g - strokeGray) < qAbs(g - parentGray))
                    ++bandInk;
            } else if (d >= radius + 1 && d <= radius + 3) {
                ++outer;
                if (qAbs(g - parentGray) <= 32)
                    ++outerClean;
            }
        }
    }
    QVERIFY(band > 0 && outer > 0);
    QVERIFY2(bandInk * 10 >= band * 7,
             qPrintable(u"stroke band: %1 of %2 pixels ink"_s.arg(bandInk).arg(band)));
    QVERIFY2(outerClean * 10 >= outer * 7,
             qPrintable(u"outside the outline: %1 of %2 pixels clean"_s.arg(outerClean).arg(outer)));
}

namespace {
// Every image file an export wrote (relative paths, sorted), found by suffix
// anywhere under the output directory.
QStringList writtenImages(const QString &dir)
{
    QStringList files;
    const QStringList filters { u"*.png"_s, u"*.jpg"_s, u"*.jpeg"_s, u"*.webp"_s, u"*.bmp"_s, u"*.gif"_s, u"*.svg"_s };
    QDirIterator it(dir, filters, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        files.append(QDir(dir).relativeFilePath(it.next()));
    files.sort();
    return files;
}
} // namespace

// Rotated, arc and clip layers are native elements; the export must not write
// an image file for any of them. The whole set of image files written is
// compared with the list of genuine image layers (the picture of the Badge
// image fill), and no file may carry the name of a rotated, arc or
// rounded-clip layer (the Badge clip is covered by the set comparison, its
// file being named after the image fill).
void tst_PsdExporterFigmaQtQuick::noImagesForNativeLayers()
{
    QFETCH(int, size);
    selectSize(size);
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_json, m_images.path()));
    const QStringList native { u"Bar"_s, u"Tilt Up"_s, u"Tilt Down"_s, u"Tilt Point"_s, u"Arc"_s,
                               u"Sector"_s, u"Frame A"_s, u"Frame B"_s, u"Card"_s };
    for (const QString &name : native + QStringList { u"Badge"_s })
        QVERIFY2(FigmaSynthetic::findLayer(&model, name).isValid(), qPrintable(name));
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("QtQuick", &model, out.path()));
    const QStringList images = writtenImages(out.path());
    QCOMPARE(images, QStringList { u"images/badge_image.png"_s });
    for (const QString &img : images) {
        const QString base = QFileInfo(img).completeBaseName().toLower().remove(u' ').remove(u'_').remove(u'-');
        for (const QString &name : native) {
            const QString n = name.toLower().remove(u' ');
            QVERIFY2(!base.contains(n), qPrintable(u"%1 is an image of layer %2"_s.arg(img, name)));
        }
    }
}

// The Figma page colour is the root's background, emitted natively as a
// Rectangle (the root is an Item). The view colour is set to a different
// colour here, so a page pixel outside every top-level node can only get the
// page colour from the exported QML.
void tst_PsdExporterFigmaQtQuick::canvasColor()
{
    QFETCH(int, size);
    selectSize(size);
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_json, m_images.path()));
    QCOMPARE(model.canvasColor().name(), m_pageColor.name());
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("QtQuick", &model, out.path()));
    QFile file(out.filePath(u"MainWindow.ui.qml"_s));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString qml = QString::fromUtf8(file.readAll());
    QVERIFY2(qml.contains(u"color: \"%1\""_s.arg(model.canvasColor().name(QColor::HexArgb))),
             qPrintable(qml.left(600)));

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(out.filePath(u"MainWindow.ui.qml"_s)));
    QCOMPARE(view.status(), QQuickView::Ready);
    view.setColor(Qt::magenta);
    view.resize(m_canvas);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    const QImage image = view.grabWindow().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!image.isNull());
    // Right of the Chip component: the Section ends above it and no other
    // top-level node is there.
    Node chip; // the top-level one: instances of it sit elsewhere
    for (const Node &n : m_nodesByName.value(u"Chip"_s)) {
        if (n.parent.isEmpty())
            chip = n;
    }
    QVERIFY(!chip.box.isEmpty());
    const Node section = m_nodes.value(u"Section 1"_s);
    QVERIFY(section.box.bottom() < chip.box.top());
    const QPointF p(chip.box.right() + chip.box.width() * 0.1, chip.box.center().y());
    const QColor c = pixel(image, p);
    QVERIFY2(near(c, m_pageColor, 3), qPrintable(u"page pixel %1 is %2, expected %3"_s.arg(
        QString::number(p.x()) + u","_s + QString::number(p.y()), describe(c), describe(m_pageColor))));
}

// Without a canvas colour (a PSD model never has one) no colour is emitted.
void tst_PsdExporterFigmaQtQuick::noCanvasColor()
{
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_json, m_images.path()));
    model.setCanvasColor(QColor());
    QVERIFY(!model.canvasColor().isValid());
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("QtQuick", &model, out.path()));
    QFile file(out.filePath(u"MainWindow.ui.qml"_s));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString qml = QString::fromUtf8(file.readAll());
    QVERIFY(!qml.contains(u"#fff5f5f5"_s));
    QVERIFY(!qml.contains(u"#fff4f4f4"_s));
    const QString head = qml.left(qml.indexOf(u"Item {"_s) + 400);
    QVERIFY2(!head.contains(u"anchors.fill: parent"_s), qPrintable(head));
}

QTEST_MAIN(tst_PsdExporterFigmaQtQuick)
#include "tst_psdexporter_figma_qtquick.moc"
