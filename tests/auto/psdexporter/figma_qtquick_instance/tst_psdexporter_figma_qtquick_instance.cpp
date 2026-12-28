// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtQml/QQmlComponent>
#include <QtQml/QQmlEngine>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickView>
#include <QtQuick/QQuickWindow>
#include <QtQuick/QSGRendererInterface>
#include <QtTest/QtTest>

#include <memory>

using namespace Qt::StringLiterals;

// Exports the synthetic Figma document (tests/auto/shared/figma_synthetic/
// document.json) with the QtQuick exporter and checks the component
// instances in it:
//
// - Badge (in Frame B) draws exactly its master, so the importer keeps only
//   a reference to the master (referencedComponent);
// - Chip (in the section) hides its Flag through a component property, so it
//   keeps its own children.
//
// With no export hints no master is written as a component file, so the
// exporter must not refer to a Badge type: the instance draws the master's
// content inline. MainWindow.ui.qml must load without errors, the Badge's Dot
// and the Chip's Body must be drawn in their colours and the hidden Flag must
// not. With Component hints on the masters (what the network import path
// sets) the instance still refers to Badge.ui.qml.
//
// Every expected position and colour is read from the fixture itself
// (absoluteBoundingBox, SOLID fills), never from another reader.
class tst_PsdExporterFigmaQtQuickInstance : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void loads_data();
    void loads();
    void instanceContent_data();
    void instanceContent();
    void componentReference_data();
    void componentReference();

private:
    enum Mode { NoHints, FolderIds, ComponentHints };
    struct Node {
        QString type;
        QRectF box; // canvas coordinates
        QColor fill;
        bool visible = true;
        QString parent;
    };
    struct Fixture {
        QString json;
        QList<QPair<QString, Node>> nodes; // document order
        QPointF origin;
        QSize canvas;
        QColor pageColor;
    };
    void addRows();
    bool loadFixture(int size);
    QString exportDocument(int size, Mode mode);
    Node node(int size, const QString &name, const QString &type = {}, const QString &parent = {}) const;
    static QColor pixel(const QImage &image, QPointF p);
    static bool near(const QColor &a, const QColor &b, int tolerance = 24);
    static int countItemsOfColor(QQuickItem *root, const QColor &color);

    QString m_fixture;
    QTemporaryDir m_images;
    QTemporaryDir m_out;
    QMap<int, Fixture> m_fixtures;
    QHash<QString, QString> m_exports;
    bool m_software = false;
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

void tst_PsdExporterFigmaQtQuickInstance::initTestCase()
{
    m_fixture = QFINDTESTDATA("../../shared/figma_synthetic/document.json");
    QVERIFY2(!m_fixture.isEmpty(), "document.json not found");
    QVERIFY(m_images.isValid());
    QVERIFY(m_out.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_images.path()));
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    for (int size : FigmaSynthetic::frameSizes())
        QVERIFY(loadFixture(size));

    QQuickWindow probe;
    probe.resize(16, 16);
    probe.show();
    QVERIFY(QTest::qWaitForWindowExposed(&probe));
    QTRY_VERIFY(probe.rendererInterface());
    m_software = probe.rendererInterface()->graphicsApi() == QSGRendererInterface::Software;
    qInfo() << "scene graph:" << (m_software ? "software" : "RHI");
}

bool tst_PsdExporterFigmaQtQuickInstance::loadFixture(int size)
{
    Fixture f;
    f.json = m_out.filePath(u"document%1.json"_s.arg(size));
    if (qFuzzyIsNull(FigmaSynthetic::writeScaledDocument(m_fixture, size, f.json)))
        return false;
    QFile file(f.json);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const auto doc = QJsonDocument::fromJson(file.readAll()).object();
    const auto page = doc.value("document"_L1).toObject().value("children"_L1).toArray().first().toObject();
    const auto bg = page.value("backgroundColor"_L1).toObject();
    f.pageColor = QColor::fromRgbF(bg.value("r"_L1).toDouble(), bg.value("g"_L1).toDouble(),
                                   bg.value("b"_L1).toDouble());
    // The importer puts the canvas at the union of the page's top-level nodes
    QRectF canvas;
    for (const auto &v : page.value("children"_L1).toArray()) {
        const auto bb = v.toObject().value("absoluteBoundingBox"_L1).toObject();
        canvas |= QRectF(qRound(bb.value("x"_L1).toDouble()), qRound(bb.value("y"_L1).toDouble()),
                         qRound(bb.value("width"_L1).toDouble()), qRound(bb.value("height"_L1).toDouble()));
    }
    f.origin = canvas.topLeft();
    f.canvas = canvas.size().toSize();
    std::function<void(const QJsonObject &, const QString &)> walk =
        [&](const QJsonObject &obj, const QString &parent) {
            const auto bb = obj.value("absoluteBoundingBox"_L1).toObject();
            Node n;
            n.type = obj.value("type"_L1).toString();
            n.box = QRectF(bb.value("x"_L1).toDouble(), bb.value("y"_L1).toDouble(),
                           bb.value("width"_L1).toDouble(), bb.value("height"_L1).toDouble())
                        .translated(-f.origin);
            n.fill = solidFill(obj);
            n.visible = obj.value("visible"_L1).toBool(true);
            n.parent = parent;
            const QString name = obj.value("name"_L1).toString();
            f.nodes.append({ name, n });
            for (const auto &c : obj.value("children"_L1).toArray())
                walk(c.toObject(), name);
        };
    for (const auto &v : page.value("children"_L1).toArray())
        walk(v.toObject(), QString());
    m_fixtures.insert(size, f);
    return true;
}

tst_PsdExporterFigmaQtQuickInstance::Node
tst_PsdExporterFigmaQtQuickInstance::node(int size, const QString &name, const QString &type,
                                          const QString &parent) const
{
    for (const auto &[n, node] : m_fixtures.value(size).nodes) {
        if (n == name && (type.isEmpty() || node.type == type)
            && (parent.isEmpty() || node.parent == parent))
            return node;
    }
    return {};
}

// Exports the fixture at size with the hints of mode into its own directory
// (once) and returns the directory, empty on failure.
QString tst_PsdExporterFigmaQtQuickInstance::exportDocument(int size, Mode mode)
{
    static const char *names[] = { "nohints", "folderids", "components" };
    const QString key = u"%1-%2"_s.arg(QLatin1StringView(names[mode])).arg(size);
    if (m_exports.contains(key))
        return m_exports.value(key);

    QPsdExporterTreeItemModel model;
    if (!FigmaSynthetic::importDocument(&model, m_fixtures.value(size).json, m_images.path()))
        return {};
    if (mode == ComponentHints) {
        // What the network import path of the figma importer gives every
        // COMPONENT master (applyComponentHints in figma.cpp)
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
    }
    if (mode != NoHints)
        FigmaSynthetic::addFolderIds(&model);

    const QString dir = m_out.filePath(key);
    if (!FigmaSynthetic::exportWith("QtQuick", &model, dir))
        return {};
    // FIGMA_QTQUICK_INSTANCE_KEEP=<dir> keeps the exported files
    if (qEnvironmentVariableIsSet("FIGMA_QTQUICK_INSTANCE_KEEP")) {
        const QString keep = qEnvironmentVariable("FIGMA_QTQUICK_INSTANCE_KEEP") + u'/' + key;
        QDir().mkpath(keep);
        for (const auto &name : QDir(dir).entryList(QDir::Files))
            QFile::copy(QDir(dir).filePath(name), keep + u'/' + name);
    }
    m_exports.insert(key, dir);
    return dir;
}

void tst_PsdExporterFigmaQtQuickInstance::addRows()
{
    QTest::addColumn<int>("mode");
    QTest::addColumn<int>("size");
    for (int size : FigmaSynthetic::frameSizes()) {
        QTest::newRow(qPrintable(u"no-hints-%1"_s.arg(size))) << int(NoHints) << size;
        QTest::newRow(qPrintable(u"folder-ids-%1"_s.arg(size))) << int(FolderIds) << size;
        QTest::newRow(qPrintable(u"component-hints-%1"_s.arg(size))) << int(ComponentHints) << size;
    }
}

QColor tst_PsdExporterFigmaQtQuickInstance::pixel(const QImage &image, QPointF p)
{
    const QPoint q = p.toPoint();
    if (!image.rect().contains(q))
        return {};
    return image.pixelColor(q);
}

bool tst_PsdExporterFigmaQtQuickInstance::near(const QColor &a, const QColor &b, int tolerance)
{
    return a.isValid() && b.isValid() && qAbs(a.red() - b.red()) <= tolerance
        && qAbs(a.green() - b.green()) <= tolerance && qAbs(a.blue() - b.blue()) <= tolerance;
}

// Visible, non-empty items whose color property is color
int tst_PsdExporterFigmaQtQuickInstance::countItemsOfColor(QQuickItem *root, const QColor &color)
{
    int found = 0;
    std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
        if (!item->isVisible())
            return;
        const QVariant c = item->property("color");
        if (c.isValid() && near(c.value<QColor>(), color, 2) && item->width() > 0 && item->height() > 0)
            ++found;
        for (auto *child : item->childItems())
            walk(child);
    };
    walk(root);
    return found;
}

void tst_PsdExporterFigmaQtQuickInstance::loads_data() { addRows(); }

// Every QML file the export wrote loads with QQmlComponent without errors;
// in particular MainWindow.ui.qml refers to no type that was not written.
void tst_PsdExporterFigmaQtQuickInstance::loads()
{
    QFETCH(int, mode);
    QFETCH(int, size);
    const QString dir = exportDocument(size, Mode(mode));
    QVERIFY(!dir.isEmpty());
    const QStringList files = QDir(dir).entryList({ u"*.qml"_s }, QDir::Files);
    QVERIFY(files.contains(u"MainWindow.ui.qml"_s));
    for (const auto &name : files) {
        QQmlEngine engine;
        QQmlComponent component(&engine, QUrl::fromLocalFile(QDir(dir).filePath(name)));
        QTRY_VERIFY(!component.isLoading());
        QVERIFY2(!component.isError(), qPrintable(name + u": "_s + component.errorString()));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(name + u": "_s + component.errorString()));
    }
}

void tst_PsdExporterFigmaQtQuickInstance::instanceContent_data() { addRows(); }

// The Badge instance draws its Dot, the Chip instance its Body; neither the
// Badge's Hidden nor the Chip's Flag (both hidden in the instance) is drawn.
void tst_PsdExporterFigmaQtQuickInstance::instanceContent()
{
    QFETCH(int, mode);
    QFETCH(int, size);
    const Fixture &f = m_fixtures[size];
    const QString dir = exportDocument(size, Mode(mode));
    QVERIFY(!dir.isEmpty());

    const Node badge = node(size, u"Badge"_s, u"INSTANCE"_s);
    const Node dot = node(size, u"Dot"_s, {}, u"Badge"_s); // the instance's (document order)
    const Node hidden = node(size, u"Hidden"_s, {}, u"Badge"_s);
    const Node chip = node(size, u"Chip"_s, u"INSTANCE"_s);
    const Node body = node(size, u"Chip Body"_s);
    const Node flag = node(size, u"Flag"_s);
    QVERIFY(badge.box.contains(dot.box) && dot.fill.isValid());
    QVERIFY(badge.box.contains(hidden.box) && !hidden.visible);
    QVERIFY(chip.box.contains(body.box) && body.fill.isValid());
    QVERIFY(chip.box.adjusted(-1, -1, 1, 1).contains(flag.box) && !flag.visible);
    QVERIFY(chip.fill.isValid());

    // The software scene graph cannot run MultiEffect (the Badge's circular
    // clip); it drops the masked item. Strip the effects of a copy there, as
    // the other QtQuick render tests do: the probes below do not depend on
    // the clip (Dot lies inside the Badge's circle).
    QString renderDir = dir;
    if (m_software) {
        renderDir = dir + u"-software"_s;
        QDir().mkpath(renderDir);
        for (const auto &name : QDir(dir).entryList({ u"*.qml"_s }, QDir::Files)) {
            QFile in(QDir(dir).filePath(name));
            QVERIFY(in.open(QIODevice::ReadOnly));
            QString qml = QString::fromUtf8(in.readAll());
            qml.remove(QRegularExpression(u"layer\\.effect: MultiEffect \\{[^}]*\\}"_s));
            qml.remove(QRegularExpression(u"layer\\.enabled: true"_s));
            QFile out(QDir(renderDir).filePath(name));
            QVERIFY(out.open(QIODevice::WriteOnly | QIODevice::Truncate));
            out.write(qml.toUtf8());
        }
        if (QDir(dir).exists(u"images"_s))
            QFile::link(QDir(dir).filePath(u"images"_s), QDir(renderDir).filePath(u"images"_s));
    }

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(renderDir + "/MainWindow.ui.qml"_L1));
    QVERIFY2(view.status() == QQuickView::Ready, qPrintable(QDebug::toString(view.errors())));
    view.setColor(f.pageColor);
    view.resize(f.canvas);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    const QImage image = view.grabWindow().convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(image.size(), f.canvas);

    const auto expect = [&](const QPointF &p, const QColor &expected) {
        const QColor got = pixel(image, p);
        return std::make_pair(near(got, expected),
                              u"at %1,%2 got %3, expected %4"_s.arg(p.x()).arg(p.y())
                                  .arg(got.name(QColor::HexArgb), expected.name(QColor::HexArgb)));
    };
    {
        const auto [ok, what] = expect(dot.box.center(), dot.fill);
        QVERIFY2(ok, qPrintable(u"Badge Dot: "_s + what));
    }
    {
        const auto [ok, what] = expect(body.box.center(), body.fill);
        QVERIFY2(ok, qPrintable(u"Chip Body: "_s + what));
    }
    {
        // The Chip's own fill shows where the hidden Flag would be
        const QColor got = pixel(image, flag.box.center());
        QVERIFY2(!near(got, flag.fill), qPrintable(u"Flag drawn: "_s + got.name()));
        const auto [ok, what] = expect(flag.box.center(), chip.fill);
        QVERIFY2(ok, qPrintable(u"Chip fill at the hidden Flag: "_s + what));
    }
    {
        const QColor got = pixel(image, hidden.box.center());
        QVERIFY2(!near(got, hidden.fill), qPrintable(u"Hidden drawn: "_s + got.name()));
    }

    // Item level: the Dot is drawn by the instance and by the master (a
    // top-level frame of the page), the hidden layers by nobody, the Flag
    // by the master only
    QCOMPARE(countItemsOfColor(view.rootObject(), dot.fill), 2);
    QCOMPARE(countItemsOfColor(view.rootObject(), hidden.fill), 0);
    QCOMPARE(countItemsOfColor(view.rootObject(), flag.fill), 1);
}

void tst_PsdExporterFigmaQtQuickInstance::componentReference_data() { addRows(); }

// The Badge instance refers to the Badge type only when Badge.ui.qml is
// written (the master has a Component hint); otherwise its content is in
// MainWindow.ui.qml.
void tst_PsdExporterFigmaQtQuickInstance::componentReference()
{
    QFETCH(int, mode);
    QFETCH(int, size);
    const QString dir = exportDocument(size, Mode(mode));
    QVERIFY(!dir.isEmpty());
    QFile main(QDir(dir).filePath(u"MainWindow.ui.qml"_s));
    QVERIFY(main.open(QIODevice::ReadOnly));
    const QString qml = QString::fromUtf8(main.readAll());
    static const QRegularExpression badgeType(u"^\\s*Badge\\s*\\{"_s, QRegularExpression::MultilineOption);
    const bool written = QDir(dir).exists(u"Badge.ui.qml"_s);
    QCOMPARE(written, mode == ComponentHints);
    QCOMPARE(qml.contains(badgeType), written);

    // The inline copy repeats no export id of the master (QML would refuse
    // the duplicate): every id in the file is unique.
    QStringList ids;
    static const QRegularExpression idLine(u"^\\s*id:\\s*(\\w+)"_s, QRegularExpression::MultilineOption);
    for (auto it = idLine.globalMatch(qml); it.hasNext();)
        ids.append(it.next().captured(1));
    QCOMPARE(QSet<QString>(ids.cbegin(), ids.cend()).size(), ids.size());
}

QTEST_MAIN(tst_PsdExporterFigmaQtQuickInstance)
#include "tst_psdexporter_figma_qtquick_instance.moc"
