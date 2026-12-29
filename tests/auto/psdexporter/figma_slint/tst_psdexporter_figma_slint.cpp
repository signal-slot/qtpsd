// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QDirIterator>
#include <QtTest/QtTest>
#include <QRegularExpression>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QtMath>
#include <QtGui/QPainterPath>
#include <QtGui/QTransform>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <cmath>

using namespace Qt::StringLiterals;

// Exports the synthetic Figma document with the Slint exporter. Later items add
// assertions on the generated files.
class tst_PsdExporterFigmaSlint : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void exportWithoutHints_data() { sizeRows(); }
    void exportWithoutHints();
    void noImagesForNativeLayers_data() { sizeRows(); }
    void noImagesForNativeLayers();
    void exportWithFolderIds_data() { sizeRows(); }
    void exportWithFolderIds();
    void positionsWithoutHints_data() { sizeRows(); }
    void positionsWithoutHints();
    void instanceContent_data() { sizeHintRows(); }
    void instanceContent();
    void componentRoot();
    void roundedClip_data();
    void roundedClip();
    void rotationArcsStroke_data();
    void rotationArcsStroke();
    void rotationArcsPixels_data() { sizeRows(); }
    void rotationArcsPixels();
    void maskClips_data();
    void maskClips();
    void maskClipsInexpressible();
    void maskClipsWrapped();
    void maskClipsPixels();
    void vectorPrecision_data();
    void vectorPrecision();
    void vectorPixels();
        void styleBars();
    void styleCheckStroke();
    void fontWeights();
    void styleImageFit();

private:
    // The fixture at each frame size (FigmaSynthetic::frameSizes())
    static void sizeRows();
    static void sizeHintRows();
    QString jsonFor(int size);

    QString m_json;
    QTemporaryDir m_variants;
    QString m_masks;
    QString m_vector;
    QString m_style;
    QTemporaryDir m_maskImages; // img1.png and the node images of masks.json
    QTemporaryDir m_images;

    // pills.json: pills (rounded rectangles with a full radius) and an
    // ellipse control
private slots:
    void pills_data();
    void pills();
    void rectangleAlpha();
    void canvasBackground();
};

void tst_PsdExporterFigmaSlint::initTestCase()
{
    m_json = QFINDTESTDATA("../../shared/figma_synthetic/document.json");
    QVERIFY2(!m_json.isEmpty(), "document.json not found");
    m_masks = QFINDTESTDATA("../../shared/figma_synthetic/masks.json");
    QVERIFY2(!m_masks.isEmpty(), "masks.json not found");
    m_vector = QFINDTESTDATA("../../shared/figma_synthetic/vector.json");
    QVERIFY2(!m_vector.isEmpty(), "vector.json not found");
    m_style = QFINDTESTDATA("../../shared/figma_synthetic/style.json");
    QVERIFY2(!m_style.isEmpty(), "style.json not found");
    // The offline importer reads an IMAGE fill of a FRAME or INSTANCE from
    // <imageRef>.png and the picture of an image node (a RECTANGLE with an
    // IMAGE fill) from <node id>.png: write the synthetic picture under both
    QVERIFY(m_maskImages.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_maskImages.path()));
    {
        QFile jf(m_masks);
        QVERIFY(jf.open(QIODevice::ReadOnly));
        std::function<void(const QJsonObject &)> walk = [&](const QJsonObject &n) {
            const auto fills = n["fills"_L1].toArray();
            if (n["type"_L1].toString() == "RECTANGLE"_L1 && !fills.isEmpty()
                && fills.at(0).toObject()["type"_L1].toString() == "IMAGE"_L1) {
                const QString file = n["id"_L1].toString().replace(u':', u'_') + ".png"_L1;
                QVERIFY(QFile::copy(QDir(m_maskImages.path()).filePath(u"img1.png"_s),
                                    QDir(m_maskImages.path()).filePath(file)));
            }
            for (const auto &c : n["children"_L1].toArray())
                walk(c.toObject());
        };
        walk(QJsonDocument::fromJson(jf.readAll()).object()["document"_L1].toObject());
    }
    QVERIFY(m_variants.isValid());
    QVERIFY(m_images.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_images.path()));
    m_style = QFINDTESTDATA("../../shared/figma_synthetic/style.json");
    QVERIFY2(!m_style.isEmpty(), "style.json not found");
    // The image fills of style.json name the picture `stylechecker`
    const QString checker = QFINDTESTDATA("../../shared/figma_synthetic/style_checker.png");
    QVERIFY2(!checker.isEmpty(), "style_checker.png not found");
    QVERIFY(QFile::copy(checker, QDir(m_images.path()).filePath(u"stylechecker.png"_s)));
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_PsdExporterFigmaSlint::sizeRows()
{
    QTest::addColumn<int>("size");
    for (int size : FigmaSynthetic::frameSizes())
        QTest::newRow(qPrintable(QString::number(size))) << size;
}

void tst_PsdExporterFigmaSlint::sizeHintRows()
{
    QTest::addColumn<bool>("hinted");
    QTest::addColumn<int>("size");
    for (int size : FigmaSynthetic::frameSizes()) {
        QTest::newRow(qPrintable(u"no hints, %1"_s.arg(size))) << false << size;
        QTest::newRow(qPrintable(u"folder ids, %1"_s.arg(size))) << true << size;
    }
}

QString tst_PsdExporterFigmaSlint::jsonFor(int size)
{
    const QString path = m_variants.filePath(u"document%1.json"_s.arg(size));
    if (!QFileInfo::exists(path))
        FigmaSynthetic::writeScaledDocument(m_json, size, path);
    return path;
}

void tst_PsdExporterFigmaSlint::exportWithoutHints()
{
    QFETCH(int, size);
    const QString json = jsonFor(size);
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, json, m_images.path()));
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    QVERIFY(!QDir(out.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty());
}

void tst_PsdExporterFigmaSlint::exportWithFolderIds()
{
    QFETCH(int, size);
    const QString json = jsonFor(size);
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, json, m_images.path()));
    FigmaSynthetic::addFolderIds(&model);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    QVERIFY(!QDir(out.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty());
}

namespace {
struct SlintElement {
    QString type;
    QMap<QString, double> props; // x, y, width, height in px
    QMap<QString, QString> raw;  // every `name: value;` as written
    QPointF abs;                 // sum of x/y along the ancestors
    QList<int> children;
    int parent = -1;
};

// Minimal reader for the generated .slint: elements are `Type {` ... `}` blocks,
// properties are `name: 12.5px;`. Absolute position = sum of the ancestors' x/y.
QList<SlintElement> parseSlint(const QString &text)
{
    QList<SlintElement> els;
    QList<int> stack;
    static const QRegularExpression open(u"(?:^|\\s)([A-Z][A-Za-z0-9]*)\\s*(?:[a-z0-9-]+\\s*:=\\s*)?\\{\\s*$"_s);
    static const QRegularExpression openId(u"([a-z0-9-]+)\\s*:=\\s*([A-Z][A-Za-z0-9]*)\\s*\\{\\s*$"_s);
    static const QRegularExpression prop(u"^\\s*(x|y|width|height|border-radius)\\s*:\\s*(-?[0-9.]+)px;"_s);
    for (const QString &raw : text.split(u'\n')) {
        const QString line = raw.trimmed();
        if (line == "}"_L1 || line == "};"_L1) {
            if (!stack.isEmpty())
                stack.removeLast();
            continue;
        }
        QString type;
        if (auto m = openId.match(line); m.hasMatch())
            type = m.captured(2);
        else if (auto m2 = open.match(line); m2.hasMatch() && !line.contains(u':'))
            type = m2.captured(1);
        if (!type.isEmpty()) {
            SlintElement e;
            e.type = type;
            e.parent = stack.isEmpty() ? -1 : stack.last();
            els.append(e);
            if (e.parent >= 0)
                els[e.parent].children.append(els.size() - 1);
            stack.append(els.size() - 1);
            continue;
        }
        if (auto m = prop.match(line); m.hasMatch() && !stack.isEmpty())
            els[stack.last()].props.insert(m.captured(1), m.captured(2).toDouble());
        if (line == "clip: true;"_L1 && !stack.isEmpty())
            els[stack.last()].props.insert("clip"_L1, 1);
        static const QRegularExpression anyProp(u"^([a-z0-9-]+)\\s*:\\s*(.*);$"_s);
        if (auto m = anyProp.match(line); m.hasMatch() && !stack.isEmpty())
            els[stack.last()].raw.insert(m.captured(1), m.captured(2).trimmed());
    }
    for (int i = 0; i < els.size(); ++i) {
        const int p = els[i].parent;
        const QPointF base = p >= 0 ? els[p].abs : QPointF();
        els[i].abs = base + QPointF(els[i].props.value("x"_L1), els[i].props.value("y"_L1));
    }
    return els;
}

// Sizes of a scaled variant may be fractional; the importer rounds boxes to
// whole pixels, so allow half a pixel
bool nearlyEqual(double a, double b, double eps = 0.51) { return qAbs(a - b) <= eps; }

QList<int> findBySize(const QList<SlintElement> &els, double w, double h)
{
    QList<int> r;
    for (int i = 0; i < els.size(); ++i)
        if (nearlyEqual(els[i].props.value("width"_L1), w) && nearlyEqual(els[i].props.value("height"_L1), h))
            r.append(i);
    return r;
}
} // namespace

// Without export hints every folder is flattened or kept by the exporter; the
// children must still end up at their absolute place in the document.
void tst_PsdExporterFigmaSlint::positionsWithoutHints()
{
    QFETCH(int, size);
    const QString json = jsonFor(size);
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, json, m_images.path()));
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    QFile f(out.filePath("MainWindow.slint"));
    QVERIFY(f.open(QIODevice::ReadOnly));
    const auto src = QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    const auto els = parseSlint(src);

    // Every size and offset comes from the fixture's node table: frames sit
    // in the section at their relativeTransform, the row's cells in the row.
    QFile jf(json);
    QVERIFY(jf.open(QIODevice::ReadOnly));
    const auto root = QJsonDocument::fromJson(jf.readAll()).object()["document"_L1].toObject();
    auto node = [&](const QString &name) { return FigmaSynthetic::findNode(root, name); };
    auto sizeOf = [](const QJsonObject &n) {
        const auto sz = n["size"_L1].toObject();
        return QSizeF(sz["x"_L1].toDouble(), sz["y"_L1].toDouble());
    };
    auto originOf = [](const QJsonObject &n) {
        const auto m = n["relativeTransform"_L1].toArray();
        return QPointF(m.at(0).toArray().at(2).toDouble(), m.at(1).toArray().at(2).toDouble());
    };
    // the section's own fill is emitted as a second element of the same size inside it
    const QSizeF sectionSize = sizeOf(node(u"Section 1"_s));
    const auto section = findBySize(els, sectionSize.width(), sectionSize.height());
    QVERIFY(!section.isEmpty());
    const QPointF secPos = els[section.first()].abs;
    const QSizeF frameSize = sizeOf(node(u"Frame A"_s));
    QCOMPARE(frameSize.width(), double(size));
    const auto frames = findBySize(els, frameSize.width(), frameSize.height());
    QVERIFY2(frames.size() >= 2, "Frame A and Frame B are missing");
    QList<QPointF> framePos;
    for (int i : frames)
        if (els[i].parent == section.first())
            framePos.append(els[i].abs - secPos);
    std::sort(framePos.begin(), framePos.end(), [](const QPointF &a, const QPointF &b) { return a.x() < b.x(); });
    QVERIFY(framePos.size() >= 2);
    // whole-pixel rounding of the absolute boxes may move a fractional offset by one pixel
    auto closeTo = [](const QPointF &a, const QPointF &b) { return qAbs(a.x() - b.x()) < 1.01 && qAbs(a.y() - b.y()) < 1.01; };
    QVERIFY2(closeTo(framePos.first(), originOf(node(u"Frame A"_s))), qPrintable(u"%1,%2"_s.arg(framePos.first().x()).arg(framePos.first().y())));
    QVERIFY2(closeTo(framePos.last(), originOf(node(u"Frame B"_s))), qPrintable(u"%1,%2"_s.arg(framePos.last().x()).arg(framePos.last().y())));

    // Row and its three cells
    const QJsonObject rowNode = node(u"Row"_s);
    const QSizeF rowSize = sizeOf(rowNode);
    const auto rows = findBySize(els, rowSize.width(), rowSize.height());
    QVERIFY(!rows.isEmpty()); // the frame's own fill is a second, inner element
    QCOMPARE(els[rows.first()].parent, section.first());
    const auto &row = els[rows.first()];
    QVERIFY(closeTo(row.abs - secPos, originOf(rowNode)));
    const QSizeF cellSize = sizeOf(node(u"Cell 1"_s));
    const auto cells = findBySize(els, cellSize.width(), cellSize.height());
    QCOMPARE(cells.size(), 3);
    for (int n = 0; n < 3; ++n)
        QVERIFY2(closeTo(els[cells[n]].abs - row.abs, originOf(node(u"Cell %1"_s.arg(n + 1)))),
                 qPrintable(u"Cell %1"_s.arg(n + 1)));
}

// A Figma INSTANCE draws its content. The Badge instance draws exactly its
// master: the importer keeps only a reference to the master and the exporter
// draws the master's content inside the instance. The Chip instance hides
// (visible: false, a boolean component property) the Flag its master shows:
// it keeps its own children, so the Flag is not drawn in it, while the
// master still draws it.
void tst_PsdExporterFigmaSlint::instanceContent()
{
    QFETCH(bool, hinted);
    QFETCH(int, size);
    const QString json = jsonFor(size);
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, json, m_images.path()));
    if (hinted)
        FigmaSynthetic::addFolderIds(&model);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    QFile f(out.filePath("MainWindow.slint"));
    QVERIFY(f.open(QIODevice::ReadOnly));
    const auto els = parseSlint(QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")));

    QFile jf(json);
    QVERIFY(jf.open(QIODevice::ReadOnly));
    const auto root = QJsonDocument::fromJson(jf.readAll()).object()["document"_L1].toObject();
    // The instance nodes are in the section, the masters on the page
    const auto section = FigmaSynthetic::findNode(root, u"Section 1"_s);
    auto bbox = [](const QJsonObject &n) {
        const auto b = n["absoluteBoundingBox"_L1].toObject();
        return QRectF(b["x"_L1].toDouble(), b["y"_L1].toDouble(),
                      b["width"_L1].toDouble(), b["height"_L1].toDouble());
    };
    auto color = [](const QJsonObject &n) {
        const auto c = n["fills"_L1].toArray().at(0).toObject()["color"_L1].toObject();
        return QColor::fromRgbF(c["r"_L1].toDouble(), c["g"_L1].toDouble(), c["b"_L1].toDouble()).name();
    };
    // Elements filled with colour, in the subtree of element `top` (all if -1)
    auto filled = [&](const QString &c, int top) {
        QList<int> r;
        for (int i = 0; i < els.size(); ++i) {
            if (els[i].raw.value(u"background"_s) != c && els[i].raw.value(u"fill"_s) != c)
                continue;
            for (int a = i; a >= 0; a = els[a].parent) {
                if (top < 0 || a == top) {
                    r.append(i);
                    break;
                }
            }
        }
        return r;
    };
    // The canvas is the page's bounding box: the section's element gives the
    // offset of document coordinates in the window
    const QRectF sectionBox = bbox(section);
    const auto sections = findBySize(els, sectionBox.width(), sectionBox.height());
    QVERIFY(!sections.isEmpty());
    const QPointF origin = els[sections.first()].abs - sectionBox.topLeft();
    auto closeTo = [](const QPointF &a, const QPointF &b) {
        return qAbs(a.x() - b.x()) < 1.01 && qAbs(a.y() - b.y()) < 1.01;
    };
    // The instance's element: its size at its place
    auto elementAt = [&](const QRectF &box) {
        for (int i = 0; i < els.size(); ++i) {
            if (nearlyEqual(els[i].props.value("width"_L1), box.width())
                && nearlyEqual(els[i].props.value("height"_L1), box.height())
                && closeTo(els[i].abs, origin + box.topLeft()))
                return i;
        }
        return -1;
    };
    auto describe = [&](const QList<int> &list) {
        QStringList s;
        for (int i : list)
            s << u"%1 at %2,%3"_s.arg(els[i].type).arg(els[i].abs.x()).arg(els[i].abs.y());
        return s.join(u"; "_s);
    };

    // Badge: the instance draws the master's Dot at the Dot's place
    const auto badge = FigmaSynthetic::findNode(section, u"Badge"_s);
    QCOMPARE(badge["type"_L1].toString(), u"INSTANCE"_s);
    const int badgeEl = elementAt(bbox(badge));
    QVERIFY2(badgeEl >= 0, "no element for the Badge instance");
    const auto dot = FigmaSynthetic::findNode(badge, u"Dot"_s);
    const auto dots = filled(color(dot), badgeEl);
    QCOMPARE(dots.size(), 1);
    QVERIFY2(closeTo(els[dots.first()].abs, origin + bbox(dot).topLeft()), qPrintable(describe(dots)));
    // and the master draws its own copy
    QCOMPARE(filled(color(dot), -1).size(), 2);

    // Chip: the instance draws its body but not the Flag it hides
    const auto chip = FigmaSynthetic::findNode(section, u"Chip"_s);
    QCOMPARE(chip["type"_L1].toString(), u"INSTANCE"_s);
    const int chipEl = elementAt(bbox(chip));
    QVERIFY2(chipEl >= 0, "no element for the Chip instance");
    const auto body = FigmaSynthetic::findNode(chip, u"Chip Body"_s);
    const auto bodies = filled(color(body), chipEl);
    QCOMPARE(bodies.size(), 1);
    QVERIFY2(closeTo(els[bodies.first()].abs, origin + bbox(body).topLeft()), qPrintable(describe(bodies)));
    const auto flag = FigmaSynthetic::findNode(chip, u"Flag"_s);
    QVERIFY(!flag["visible"_L1].toBool(true));
    QVERIFY2(filled(color(flag), chipEl).isEmpty(), qPrintable(describe(filled(color(flag), chipEl))));
    // the master shows the Flag: one element in the whole window, outside the instance
    QJsonObject master;
    for (const auto &c : root["children"_L1].toArray().at(0).toObject()["children"_L1].toArray()) {
        if (c["type"_L1].toString() == "COMPONENT"_L1 && c["name"_L1].toString() == "Chip"_L1)
            master = c.toObject();
    }
    const auto masterFlag = FigmaSynthetic::findNode(master, u"Flag"_s);
    QVERIFY(masterFlag["visible"_L1].toBool(true));
    const auto flags = filled(color(flag), -1);
    QCOMPARE(flags.size(), 1);
    QVERIFY2(closeTo(els[flags.first()].abs, origin + bbox(masterFlag).topLeft()), qPrintable(describe(flags)));
}

// With Component hints (the importer's network path) the Badge master is
// written as its own component, Badge.slint. The master is a rounded, clipping
// frame: its root carries border-radius and clip, which only Rectangle has, so
// the root must inherit Rectangle (a bare component root is rejected by
// slint-viewer: "Unknown property border-radius").
void tst_PsdExporterFigmaSlint::componentRoot()
{
    const QString json = jsonFor(FigmaSynthetic::frameSizes().first());
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, json, m_images.path()));
    int hinted = 0;
    std::function<void(const QModelIndex &)> componentHints = [&](const QModelIndex &parent) {
        for (int row = 0; row < model.rowCount(parent); ++row) {
            const QModelIndex index = model.index(row, 0, parent);
            const auto *item = model.layerItem(index);
            if (item && !item->componentName().isEmpty()) {
                auto hint = model.layerHint(index);
                hint.type = QPsdExporterTreeItemModel::ExportHint::Component;
                hint.componentName = item->componentName();
                model.setLayerHint(index, hint);
                ++hinted;
            }
            componentHints(index);
        }
    };
    componentHints({});
    QVERIFY(hinted > 0);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));

    QFile f(out.filePath("Badge.slint"));
    QVERIFY2(f.open(QIODevice::ReadOnly), "no Badge.slint");
    const QString badge = QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    const qsizetype root = badge.indexOf("export component Badge"_L1);
    QVERIFY(root >= 0);
    const QString head = badge.mid(root, badge.indexOf(u'{', root) - root);
    // the master clips with a radius, so the root has both
    QVERIFY2(badge.contains("border-radius"_L1), qPrintable(badge));
    QVERIFY2(badge.contains("clip: true"_L1), qPrintable(badge));
    QVERIFY2(head.contains("inherits Rectangle"_L1), qPrintable(head));
    // the root keeps the master's size
    QVERIFY(badge.contains("width:"_L1) && badge.contains("height:"_L1));

    // the main window still uses the component
    QFile mf(out.filePath("MainWindow.slint"));
    QVERIFY(mf.open(QIODevice::ReadOnly));
    QVERIFY(QString::fromUtf8(mf.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")).contains("Badge"_L1));

    // slint-viewer must accept the component file (--check compiles only)
    const QString viewer = qEnvironmentVariableIsEmpty("QTPSD_SLINT_VIEWER")
        ? QStandardPaths::findExecutable(u"slint-viewer"_s)
        : qEnvironmentVariable("QTPSD_SLINT_VIEWER");
    if (viewer.isEmpty())
        QSKIP("slint-viewer not found (set QTPSD_SLINT_VIEWER); text checks passed");
    QProcess p;
    p.start(viewer, { u"--check"_s, out.filePath("Badge.slint") });
    QVERIFY(p.waitForFinished(60000));
    const QString err = QString::fromUtf8(p.readAllStandardError());
    QVERIFY2(p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0
                 && !err.contains("Unknown property"_L1), qPrintable(err));
}

void tst_PsdExporterFigmaSlint::roundedClip_data()
{
    sizeHintRows();
}

// A frame with clipsContent and a corner radius becomes a Rectangle with the
// same border-radius and clip: true; Slint clips children to that shape
// natively. Judged from the generated .slint text, not from pixels.
void tst_PsdExporterFigmaSlint::roundedClip()
{
    QFETCH(int, size);
    const QString json = jsonFor(size);
    QFETCH(bool, hinted);
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, json, m_images.path()));
    if (hinted)
        FigmaSynthetic::addFolderIds(&model);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    QFile f(out.filePath("MainWindow.slint"));
    QVERIFY(f.open(QIODevice::ReadOnly));
    const auto src = QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    const auto els = parseSlint(src);

    // sizes and radii come from the document so that no frame size is hardcoded
    QFile jf(json);
    QVERIFY(jf.open(QIODevice::ReadOnly));
    const auto doc = QJsonDocument::fromJson(jf.readAll()).object();
    QMultiMap<QString, QPair<double, double>> wanted; // name -> (size, radius)
    std::function<void(const QJsonObject &)> walk = [&](const QJsonObject &n) {
        const auto name = n["name"_L1].toString();
        if (n["type"_L1].toString() != "COMPONENT"_L1
            && (name == "Frame A"_L1 || name == "Frame B"_L1 || name == "Card"_L1 || name == "Badge"_L1))
            wanted.insert(name, { n["size"_L1].toObject()["x"_L1].toDouble(), n["cornerRadius"_L1].toDouble() });
        for (const auto &c : n["children"_L1].toArray())
            walk(c.toObject());
    };
    walk(doc.contains("document"_L1) ? doc["document"_L1].toObject() : doc);
    QCOMPARE(wanted.size(), 4);

    for (auto it = wanted.cbegin(); it != wanted.cend(); ++it) {
        const double size = it.value().first;
        const double radius = it.value().second;
        QVERIFY2(radius > 0, qPrintable(it.key()));
        bool found = false;
        for (const auto &e : els) {
            if (e.props.contains("clip"_L1) && nearlyEqual(e.props.value("width"_L1), size)
                && nearlyEqual(e.props.value("height"_L1), size)
                && nearlyEqual(e.props.value("border-radius"_L1), radius))
                found = true;
        }
        QVERIFY2(found, qPrintable(u"no clipping Rectangle for %1 (%2, radius %3)"_s.arg(it.key()).arg(size).arg(radius)));
    }
    // two frames of the same size: Frame A and Frame B both clip
    int clipCount = 0;
    for (const auto &e : els)
        clipCount += e.props.contains("clip"_L1);
    QVERIFY(clipCount >= 4);

    // the frame fill is emitted as an inner background shape that has the frame's radius
    for (const QString &name : { u"Frame A"_s, u"Frame B"_s }) {
        const auto [size, radius] = wanted.value(name);
        bool background = false;
        for (const auto &e : els) {
            background |= !e.props.contains("clip"_L1) && e.parent >= 0
                && els[e.parent].props.contains("clip"_L1)
                && nearlyEqual(e.props.value("width"_L1), size)
                && nearlyEqual(e.props.value("border-radius"_L1), radius);
        }
        QVERIFY2(background, qPrintable(name + " background has no border-radius"_L1));
    }

    // the clips are native: the images directory holds only the Figma image fills, none for the frames
    const QStringList images = QDir(out.filePath("images")).entryList(QDir::Files);
    for (const QString &img : images) {
        QVERIFY2(!img.contains("frame"_L1, Qt::CaseInsensitive), qPrintable(img));
        QVERIFY2(!img.contains("card"_L1, Qt::CaseInsensitive), qPrintable(img));
    }
}

namespace {
// A node of document.json by name, outside the COMPONENT masters
QJsonObject findNode(const QJsonObject &node, const QString &name)
{
    if (node["name"_L1].toString() == name)
        return node;
    if (node["type"_L1].toString() == "COMPONENT"_L1)
        return {};
    for (const auto &c : node["children"_L1].toArray()) {
        const auto found = findNode(c.toObject(), name);
        if (!found.isEmpty())
            return found;
    }
    return {};
}

// The node's relativeTransform (parent coordinates) as a QTransform
QTransform relativeTransform(const QJsonObject &node)
{
    const auto rt = node["relativeTransform"_L1].toArray();
    const auto r0 = rt.at(0).toArray();
    const auto r1 = rt.at(1).toArray();
    return QTransform(r0.at(0).toDouble(), r1.at(0).toDouble(), r0.at(1).toDouble(),
                      r1.at(1).toDouble(), r0.at(2).toDouble(), r1.at(2).toDouble());
}

QSizeF nodeSize(const QJsonObject &node)
{
    const auto s = node["size"_L1].toObject();
    return { s["x"_L1].toDouble(), s["y"_L1].toDouble() };
}

QString firstFillColor(const QJsonObject &node, const char *key = "fills")
{
    const auto c = node[QLatin1String(key)].toArray().at(0).toObject()["color"_L1].toObject();
    return QColor::fromRgbF(c["r"_L1].toDouble(), c["g"_L1].toDouble(), c["b"_L1].toDouble()).name();
}

double rawNumber(const SlintElement &e, const QString &key)
{
    QString v = e.raw.value(key);
    v.remove("px"_L1).remove("deg"_L1);
    return v.toDouble();
}

// End points of the path commands of a Path element, in element coordinates
QList<QPointF> pathPoints(const QList<SlintElement> &els, int path)
{
    QList<QPointF> points;
    for (int c : els[path].children) {
        const auto &cmd = els[c];
        if (cmd.type == "MoveTo"_L1 || cmd.type == "LineTo"_L1 || cmd.type == "CubicTo"_L1)
            points.append({ rawNumber(cmd, u"x"_s), rawNumber(cmd, u"y"_s) });
    }
    return points;
}

// The Text element showing `text`
int findText(const QList<SlintElement> &els, const QString &text)
{
    for (int i = 0; i < els.size(); ++i)
        if (els[i].type == "Text"_L1 && els[i].raw.value(u"text"_s) == u"\"%1\""_s.arg(text))
            return i;
    return -1;
}

// The direct child of parent with the given type whose box is rect (+-1px)
int findChildElement(const QList<SlintElement> &els, int parent, const QString &type, const QRectF &rect)
{
    for (int c : els[parent].children) {
        const auto &e = els[c];
        if (e.type == type && qAbs(e.props.value("x"_L1) - rect.x()) <= 1
            && qAbs(e.props.value("y"_L1) - rect.y()) <= 1
            && qAbs(e.props.value("width"_L1) - rect.width()) <= 1
            && qAbs(e.props.value("height"_L1) - rect.height()) <= 1)
            return c;
    }
    return -1;
}

struct Fixture {
    QJsonObject frame, bar, arc, sector, up, down, point, card;
};

bool loadFixture(const QString &json, Fixture *f)
{
    QFile jf(json);
    if (!jf.open(QIODevice::ReadOnly))
        return false;
    auto doc = QJsonDocument::fromJson(jf.readAll()).object();
    if (doc.contains("document"_L1))
        doc = doc["document"_L1].toObject();
    f->frame = findNode(doc, u"Frame A"_s);
    f->bar = findNode(doc, u"Bar"_s);
    f->arc = findNode(doc, u"Arc"_s);
    f->sector = findNode(doc, u"Sector"_s);
    f->up = findNode(doc, u"Tilt Up"_s);
    f->down = findNode(doc, u"Tilt Down"_s);
    f->point = findNode(doc, u"Tilt Point"_s);
    f->card = findNode(doc, u"Card"_s);
    return !f->frame.isEmpty() && !f->bar.isEmpty() && !f->arc.isEmpty() && !f->sector.isEmpty()
        && !f->up.isEmpty() && !f->down.isEmpty() && !f->point.isEmpty() && !f->card.isEmpty();
}
} // namespace

void tst_PsdExporterFigmaSlint::rotationArcsStroke_data()
{
    sizeHintRows();
}

// Rotated shapes and texts, arc ellipses and the frame stroke are native Slint
// elements: the rotated Bar and the arcs are Paths (the arcs with a viewbox, so
// that Slint does not stretch them over their box), the rotated texts are Text
// elements with transform-rotation about their top-left corner, and Card's
// stroke is a Rectangle border inside its rounded box. Judged from the
// generated .slint text; rotationArcsPixels checks the rendering. Every
// expected value comes from document.json.
void tst_PsdExporterFigmaSlint::rotationArcsStroke()
{
    QFETCH(int, size);
    const QString json = jsonFor(size);
    QFETCH(bool, hinted);
    Fixture fx;
    QVERIFY(loadFixture(json, &fx));

    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, json, m_images.path()));
    if (hinted)
        FigmaSynthetic::addFolderIds(&model);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    QFile f(out.filePath("MainWindow.slint"));
    QVERIFY(f.open(QIODevice::ReadOnly));
    const auto els = parseSlint(QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")));

    // The texts sit in Frame A's element; positions below are relative to it
    const int up = findText(els, fx.up["characters"_L1].toString());
    const int down = findText(els, fx.down["characters"_L1].toString());
    QVERIFY(up >= 0);
    QVERIFY(down >= 0);
    const int frame = els[up].parent;
    QVERIFY(frame >= 0);
    QCOMPARE(els[down].parent, frame);
    QCOMPARE(els[frame].props.value("width"_L1), nodeSize(fx.frame).width());

    // Rotated texts: the unrotated box at the node's origin, turned by the
    // node's angle about that corner
    for (const auto &node : { fx.up, fx.down }) {
        const auto &e = els[node == fx.up ? up : down];
        const QTransform t = relativeTransform(node);
        const QString name = node["name"_L1].toString();
        const double angle = qRadiansToDegrees(std::atan2(t.m12(), t.m11()));
        QVERIFY2(qAbs(angle) > 1, qPrintable(name));
        QVERIFY2(e.raw.contains(u"transform-rotation"_s), qPrintable(name));
        QVERIFY2(qAbs(rawNumber(e, u"transform-rotation"_s) - angle) < 0.05,
                 qPrintable(u"%1: %2 != %3"_s.arg(name, e.raw.value(u"transform-rotation"_s)).arg(angle)));
        QCOMPARE(e.raw.value(u"transform-origin"_s), u"{ x: 0px, y: 0px }"_s);
        QVERIFY2(qAbs(e.props.value("x"_L1) - t.dx()) <= 1, qPrintable(name));
        QVERIFY2(qAbs(e.props.value("y"_L1) - t.dy()) <= 1, qPrintable(name));
        QVERIFY2(qAbs(e.props.value("width"_L1) - nodeSize(node).width()) <= 1, qPrintable(name));
        QVERIFY2(qAbs(e.props.value("height"_L1) - nodeSize(node).height()) <= 1, qPrintable(name));
    }
    // The unrotated Label has no rotation
    const int label = findText(els, u"Label"_s);
    QVERIFY(label >= 0);
    QVERIFY(!els[label].raw.contains(u"transform-rotation"_s));

    // Tilt Point, a rotated point text (textAutoResize WIDTH_AND_HEIGHT): the
    // same native rotation. Its box is the node's own size at the node's
    // origin (relativeTransform), turned by the node's angle about that
    // corner, and it neither wraps nor clips like a paragraph box.
    {
        QCOMPARE(fx.point["style"_L1]["textAutoResize"_L1].toString(), u"WIDTH_AND_HEIGHT"_s);
        const int point = findText(els, fx.point["characters"_L1].toString());
        QVERIFY(point >= 0);
        QCOMPARE(els[point].parent, frame);
        const auto &e = els[point];
        const QTransform t = relativeTransform(fx.point);
        const double angle = qRadiansToDegrees(std::atan2(t.m12(), t.m11()));
        QVERIFY(qAbs(angle) > 1);
        QVERIFY2(qAbs(rawNumber(e, u"transform-rotation"_s) - angle) < 0.05,
                 qPrintable(u"Tilt Point: %1 != %2"_s.arg(e.raw.value(u"transform-rotation"_s)).arg(angle)));
        QCOMPARE(e.raw.value(u"transform-origin"_s), u"{ x: 0px, y: 0px }"_s);
        QVERIFY2(qAbs(e.props.value("x"_L1) - t.dx()) <= 1,
                 qPrintable(u"Tilt Point x %1, expected %2"_s.arg(e.props.value("x"_L1)).arg(t.dx())));
        QVERIFY2(qAbs(e.props.value("y"_L1) - t.dy()) <= 1,
                 qPrintable(u"Tilt Point y %1, expected %2"_s.arg(e.props.value("y"_L1)).arg(t.dy())));
        QVERIFY(qAbs(e.props.value("width"_L1) - nodeSize(fx.point).width()) <= 1);
        QVERIFY(qAbs(e.props.value("height"_L1) - nodeSize(fx.point).height()) <= 1);
        QVERIFY(!e.raw.contains(u"wrap"_s));
        QCOMPARE(e.raw.value(u"horizontal-alignment"_s), u"left"_s);
    }

    // The rotation is drawn, so it is not reported as omitted
    QFile report(out.filePath("unsupported_attributes.txt"));
    const QString reported = report.open(QIODevice::ReadOnly) ? QString::fromUtf8(report.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")) : QString();
    for (const auto &node : { fx.up, fx.down, fx.point })
        QVERIFY2(!reported.contains(node["name"_L1].toString() + "\ttext transform"_L1), qPrintable(reported));

    // Bar: a Path over the rotated bounding box whose outline encloses the
    // area of the unrotated 200x4 rectangle (a thick bar would enclose its
    // whole bounding box)
    {
        const QTransform t = relativeTransform(fx.bar);
        const QSizeF size = nodeSize(fx.bar);
        const QRectF bbox = t.mapRect(QRectF(QPointF(0, 0), size));
        const int bar = findChildElement(els, frame, u"Path"_s, bbox);
        QVERIFY2(bar >= 0, "Bar is not a Path over its rotated bounding box");
        QCOMPARE(els[bar].raw.value(u"fill"_s), firstFillColor(fx.bar));
        const auto pts = pathPoints(els, bar);
        QVERIFY(pts.size() >= 4);
        double area = 0;
        for (int i = 0; i < pts.size(); ++i) {
            const QPointF &a = pts[i];
            const QPointF &b = pts[(i + 1) % pts.size()];
            area += a.x() * b.y() - b.x() * a.y();
        }
        area = qAbs(area) / 2;
        const double expected = size.width() * size.height();
        QVERIFY2(area > expected * 0.8 && area < expected * 1.2,
                 qPrintable(u"Bar encloses %1, expected %2"_s.arg(area).arg(expected)));
    }

    // Arcs: Paths with a viewbox of their own size; the ring's points lie
    // between its inner and outer radius, the sector has its centre point
    for (const auto &node : { fx.arc, fx.sector }) {
        const QString name = node["name"_L1].toString();
        const QTransform t = relativeTransform(node);
        const QSizeF size = nodeSize(node);
        const int arc = findChildElement(els, frame, u"Path"_s, QRectF(QPointF(t.dx(), t.dy()), size));
        QVERIFY2(arc >= 0, qPrintable(name + " is not a Path of its node's size"_L1));
        const auto &e = els[arc];
        QCOMPARE(e.raw.value(u"fill"_s), firstFillColor(node));
        // A fill-only Path has no stroke-width: FemtoVG would shrink its viewbox
        QVERIFY2(!e.raw.contains(u"stroke-width"_s), qPrintable(name));
        QVERIFY2(!e.raw.contains(u"stroke"_s), qPrintable(name));
        QCOMPARE(rawNumber(e, u"viewbox-x"_s), 0.);
        QCOMPARE(rawNumber(e, u"viewbox-y"_s), 0.);
        QCOMPARE(rawNumber(e, u"viewbox-width"_s), e.props.value("width"_L1));
        QCOMPARE(rawNumber(e, u"viewbox-height"_s), e.props.value("height"_L1));
        const auto arcData = node["arcData"_L1].toObject();
        const double inner = arcData["innerRadius"_L1].toDouble();
        const double radius = size.width() / 2;
        const QPointF centre(size.width() / 2, size.height() / 2);
        double minR = 1e9, maxR = 0;
        for (const QPointF &p : pathPoints(els, arc)) {
            const double r = std::hypot(p.x() - centre.x(), p.y() - centre.y());
            minR = qMin(minR, r);
            maxR = qMax(maxR, r);
        }
        QVERIFY2(maxR <= radius + 1.5, qPrintable(name));
        QVERIFY2(minR >= inner * radius - 1.5, qPrintable(name));
        if (inner > 0)
            QVERIFY2(minR <= inner * radius + 1.5, qPrintable(name + " has no inner edge"_L1));
        else
            QVERIFY2(minR <= 1.5, qPrintable(name + " has no centre point"_L1));
    }

    // Card's stroke: a border of the stroke colour on a box of Card's size
    // and radius at 0,0 inside Card's clipping element, i.e. inside the outline
    {
        const QTransform t = relativeTransform(fx.card);
        const QSizeF size = nodeSize(fx.card);
        const double radius = fx.card["cornerRadius"_L1].toDouble();
        const double weight = fx.card["strokeWeight"_L1].toDouble();
        QCOMPARE(fx.card["strokeAlign"_L1].toString(), u"INSIDE"_s);
        const int card = findChildElement(els, frame, u"Rectangle"_s, QRectF(QPointF(t.dx(), t.dy()), size));
        QVERIFY2(card >= 0, "Card has no element");
        QVERIFY(els[card].props.contains("clip"_L1));
        const int stroke = findChildElement(els, card, u"Rectangle"_s, QRectF(QPointF(0, 0), size));
        QVERIFY2(stroke >= 0, "Card's stroke is not a Rectangle of Card's box");
        const auto &e = els[stroke];
        QVERIFY(nearlyEqual(e.props.value("border-radius"_L1), radius, 0.01));
        QCOMPARE(e.raw.value(u"border-color"_s), firstFillColor(fx.card, "strokes"));
        // The real stroke weight (it was rounded to whole pixels, 1.5 -> 2)
        QCOMPARE(rawNumber(e, u"border-width"_s), weight);
        QVERIFY(!e.raw.contains(u"background"_s));
    }

    // Native elements: no image stands in for these layers
    const QStringList images = QDir(out.filePath("images")).entryList(QDir::Files);
    for (const QString &img : images) {
        for (const char *word : { "bar", "arc", "sector", "tilt", "card", "stroke" })
            QVERIFY2(!img.contains(QLatin1String(word), Qt::CaseInsensitive), qPrintable(img));
    }
}

// A capture of one colour (blank white or black) means the window was not
// drawn yet; comparing it would only give misleading probe failures.
static bool isBlankCapture(const QImage &img)
{
    if (img.isNull())
        return true;
    const QRgb first = img.pixel(0, 0);
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            if (img.pixel(x, y) != first)
                return false;
    return true;
}

// Pixel probes of the same output, captured with scripts/slint2png.sh
// (slint-viewer under X). Skipped without the capture tools, without a display
// at least as large as the window, or when the capture fails; then the text
// assertions of rotationArcsStroke stand alone. Run with e.g.
//   xvfb-run -a -s "-screen 0 1600x1600x24" ctest -R figma_slint
void tst_PsdExporterFigmaSlint::rotationArcsPixels()
{
    QFETCH(int, size);
    const QString json = jsonFor(size);
    const QString script = QFINDTESTDATA("../../../../scripts/slint2png.sh");
    if (script.isEmpty())
        QSKIP("scripts/slint2png.sh not found");
    const QString viewer = qEnvironmentVariableIsEmpty("QTPSD_SLINT_VIEWER")
        ? QStandardPaths::findExecutable(u"slint-viewer"_s)
        : qEnvironmentVariable("QTPSD_SLINT_VIEWER");
    if (viewer.isEmpty())
        QSKIP("slint-viewer not found (set QTPSD_SLINT_VIEWER)");
    if (qEnvironmentVariableIsEmpty("DISPLAY"))
        QSKIP("DISPLAY is not set (run under Xvfb)");
    if (QStandardPaths::findExecutable(u"xdotool"_s).isEmpty()
        || QStandardPaths::findExecutable(u"import"_s).isEmpty())
        QSKIP("xdotool or ImageMagick import not found");

    Fixture fx;
    QVERIFY(loadFixture(json, &fx));
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, json, m_images.path()));
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    QFile f(out.filePath("MainWindow.slint"));
    QVERIFY(f.open(QIODevice::ReadOnly));
    const auto els = parseSlint(QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")));
    QVERIFY(!els.isEmpty());
    const QSize window(els[0].props.value("width"_L1), els[0].props.value("height"_L1));

    const QString png = out.filePath("render.png");
    QProcess p;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(u"SLINT_VIEWER_BIN"_s, viewer);
    p.setProcessEnvironment(env);
    p.start(script, { out.filePath("MainWindow.slint"), png });
    if (!p.waitForFinished(120000)) {
        p.kill();
        p.waitForFinished();
        QSKIP("capture timed out");
    }
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
        QSKIP(qPrintable(u"capture failed: "_s + QString::fromUtf8(p.readAllStandardError())));
    const QImage img = QImage(png).convertToFormat(QImage::Format_RGB32);
    QVERIFY2(!isBlankCapture(img), "the capture is empty or a single colour (window not drawn)");
    if (img.size() != window)
        QSKIP(qPrintable(u"capture is %1x%2, the window %3x%4 (screen too small?)"_s
                             .arg(img.width()).arg(img.height()).arg(window.width()).arg(window.height())));

    // Frame A's origin in the window
    const int up = findText(els, fx.up["characters"_L1].toString());
    QVERIFY(up >= 0);
    const QPointF origin = els[els[up].parent].abs;
    const auto pixel = [&](const QPointF &local) {
        return QColor(img.pixel((origin + local).toPoint()));
    };
    const auto light = [](const QColor &c) { return c.red() > 200 && c.green() > 200 && c.blue() > 200; };
    const auto dark = [](const QColor &c) { return c.red() < 60 && c.green() < 60 && c.blue() < 60; };
    QCOMPARE(firstFillColor(fx.frame), u"#000000"_s);

    // Bar: light along its axis, the frame's black fill 10px beside it
    {
        const QTransform t = relativeTransform(fx.bar);
        const QSizeF s = nodeSize(fx.bar);
        for (double u : { 0.2, 0.5, 0.8 }) {
            const QPointF on = t.map(QPointF(u * s.width(), s.height() / 2));
            QVERIFY2(light(pixel(on)), qPrintable(u"Bar axis at %1,%2: %3"_s.arg(on.x()).arg(on.y()).arg(pixel(on).name())));
            for (double off : { -10.0, 10.0 + s.height() }) {
                const QPointF beside = t.map(QPointF(u * s.width(), off));
                QVERIFY2(dark(pixel(beside)), qPrintable(u"beside Bar at %1,%2: %3"_s.arg(beside.x()).arg(beside.y()).arg(pixel(beside).name())));
            }
        }
    }

    // Ring: light midway between its radii at its middle angle, dark inside
    // its hole and beyond its angular range
    {
        const QTransform t = relativeTransform(fx.arc);
        const QSizeF s = nodeSize(fx.arc);
        const auto arcData = fx.arc["arcData"_L1].toObject();
        const double a0 = arcData["startingAngle"_L1].toDouble();
        const double a1 = arcData["endingAngle"_L1].toDouble();
        const double inner = arcData["innerRadius"_L1].toDouble();
        const double r = s.width() / 2;
        const QPointF c = t.map(QPointF(s.width() / 2, s.height() / 2));
        const auto at = [&](double angle, double radius) {
            return c + QPointF(std::cos(angle), std::sin(angle)) * radius;
        };
        const double mid = (a0 + a1) / 2;
        const double ringR = r * (1 + inner) / 2;
        QVERIFY2(light(pixel(at(mid, ringR))), qPrintable(pixel(at(mid, ringR)).name()));
        QVERIFY2(dark(pixel(at(mid, r * inner - 12))), qPrintable(pixel(at(mid, r * inner - 12)).name()));
        QVERIFY2(dark(pixel(at(a0 - 0.4, ringR))), qPrintable(pixel(at(a0 - 0.4, ringR)).name()));
    }

    // Rotated texts: light ink inside each turned box
    for (const auto &node : { fx.up, fx.down, fx.point }) {
        const QTransform t = relativeTransform(node);
        const QSizeF s = nodeSize(node);
        int ink = 0;
        for (double u = 0.1; u <= 0.9; u += 0.02)
            for (double v = 0.1; v <= 0.9; v += 0.05)
                ink += light(pixel(t.map(QPointF(u * s.width(), v * s.height()))));
        QVERIFY2(ink >= 10, qPrintable(u"%1: %2 ink samples"_s.arg(node["name"_L1].toString()).arg(ink)));
    }

    // Tilt Point (rotated point text): its ink lies in its turned box. Count
    // the light pixels of its bounding box inside the turned box and those
    // more than 4px away from it; a wrong angle or origin moves the ink out.
    {
        const QTransform t = relativeTransform(fx.point);
        const QRectF local(QPointF(0, 0), nodeSize(fx.point));
        const QRectF grown = local.adjusted(-4, -4, 4, 4);
        const QTransform toLocal = t.inverted();
        const QRect area = t.mapRect(local).toAlignedRect();
        int inside = 0;
        int outside = 0;
        for (int y = area.top(); y <= area.bottom(); ++y) {
            for (int x = area.left(); x <= area.right(); ++x) {
                if (!light(pixel(QPointF(x, y))))
                    continue;
                const QPointF l = toLocal.map(QPointF(x + 0.5, y + 0.5));
                if (local.contains(l))
                    ++inside;
                else if (!grown.contains(l))
                    ++outside;
            }
        }
        QVERIFY2(inside >= 20, qPrintable(u"Tilt Point: %1 ink pixels in its turned box"_s.arg(inside)));
        QVERIFY2(outside * 5 <= inside,
                 qPrintable(u"Tilt Point: %1 ink pixels outside its turned box, %2 inside"_s.arg(outside).arg(inside)));
        qInfo("Tilt Point: %d ink pixels inside its turned box, %d outside", inside, outside);
    }
}

namespace {
// The masks.json nodes the mask tests use, read by name
struct MaskFixture {
    QJsonObject section, card, corner, outline, circle, maskFrame, maskedRect, triangle;
};

bool loadMaskFixture(const QString &json, MaskFixture *f)
{
    QFile jf(json);
    if (!jf.open(QIODevice::ReadOnly))
        return false;
    const auto doc = QJsonDocument::fromJson(jf.readAll()).object()["document"_L1].toObject();
    f->section = findNode(doc, u"Section 1"_s);
    f->card = findNode(doc, u"Photo Card"_s);
    f->corner = findNode(doc, u"Corner Frame"_s);
    f->outline = findNode(doc, u"Outline Frame"_s);
    f->circle = findNode(doc, u"Circle Clip"_s);
    f->maskFrame = findNode(doc, u"Mask Frame"_s);
    f->maskedRect = findNode(doc, u"Masked Rect"_s);
    f->triangle = findNode(doc, u"Triangle Mask"_s);
    return !f->section.isEmpty() && !f->card.isEmpty() && !f->corner.isEmpty() && !f->outline.isEmpty()
        && !f->circle.isEmpty() && !f->maskFrame.isEmpty() && !f->maskedRect.isEmpty()
        && !f->triangle.isEmpty();
}

// The element of a direct child of the section: the one of the node's size
// whose position in the section is the node's relativeTransform offset
int findSectionChild(const QList<SlintElement> &els, int section, const QJsonObject &node)
{
    const QTransform t = relativeTransform(node);
    const QSizeF size = nodeSize(node);
    for (int i = 0; i < els.size(); ++i) {
        const auto &e = els[i];
        if (qAbs(e.props.value("width"_L1) - size.width()) <= 0.5
            && qAbs(e.props.value("height"_L1) - size.height()) <= 0.5
            && (e.abs - els[section].abs - QPointF(t.dx(), t.dy())).manhattanLength() <= 1) {
            return i;
        }
    }
    return -1;
}

// The section's element: the Window's child of the section's size
int findSection(const QList<SlintElement> &els, const QJsonObject &section)
{
    for (int i : findBySize(els, nodeSize(section).width(), nodeSize(section).height())) {
        if (els[i].parent == 0)
            return i;
    }
    return -1;
}

bool hasClipAncestor(const QList<SlintElement> &els, int i)
{
    for (int p = els[i].parent; p >= 0; p = els[p].parent) {
        if (els[p].props.contains("clip"_L1))
            return true;
    }
    return false;
}

int countDescendants(const QList<SlintElement> &els, int i, const QString &type)
{
    int n = 0;
    for (int c : els[i].children)
        n += (els[c].type == type) + countDescendants(els, c, type);
    return n;
}

int countLayers(const QPsdExporterTreeItemModel *model, QPsdAbstractLayerItem::Type type,
                const QModelIndex &parent = {})
{
    int n = 0;
    for (int i = 0; i < model->rowCount(parent); ++i) {
        const auto index = model->index(i, 0, parent);
        n += model->layerItem(index)->type() == type;
        n += countLayers(model, type, index);
    }
    return n;
}

struct MaskExport {
    QList<SlintElement> els;
    QString reported;
    QStringList images;      // files in images/
    QStringList imageSources; // images/... referenced by the .slint
};

bool exportMasks(const QPsdExporterTreeItemModel *model, QTemporaryDir *out, MaskExport *result)
{
    if (!out->isValid() || !FigmaSynthetic::exportWith("Slint", model, out->path()))
        return false;
    QFile f(out->filePath("MainWindow.slint"));
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QString src = QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    result->els = parseSlint(src);
    QFile report(out->filePath("unsupported_attributes.txt"));
    result->reported = report.open(QIODevice::ReadOnly) ? QString::fromUtf8(report.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")) : QString();
    result->images = QDir(out->filePath("images")).entryList(QDir::Files);
    static const QRegularExpression source(u"@image-url\\(\"images/([^\"]+)\"\\)"_s);
    for (auto it = source.globalMatch(src); it.hasNext();)
        result->imageSources.append(it.next().captured(1));
    return true;
}

// The clip radii of an element in Figma order (tl, tr, br, bl)
QList<double> clipRadii(const SlintElement &e)
{
    if (e.raw.contains(u"border-radius"_s)) {
        const double r = e.props.value("border-radius"_L1);
        return { r, r, r, r };
    }
    QList<double> radii;
    for (const char *corner : { "top-left", "top-right", "bottom-right", "bottom-left" })
        radii.append(rawNumber(e, u"border-%1-radius"_s.arg(QLatin1String(corner))));
    return radii;
}

// The radii Figma draws for a node: rectangleCornerRadii, or cornerRadius
// limited to half the shorter side
QList<double> figmaRadii(const QJsonObject &node)
{
    QList<double> radii;
    const auto perCorner = node["rectangleCornerRadii"_L1].toArray();
    if (perCorner.size() == 4) {
        for (const auto &r : perCorner)
            radii.append(r.toDouble());
        return radii;
    }
    const QSizeF size = nodeSize(node);
    const double r = qMin(node["cornerRadius"_L1].toDouble(), qMin(size.width(), size.height()) / 2);
    return { r, r, r, r };
}

QPainterPath figmaTriangle(const QJsonObject &triangle)
{
    // fillGeometry "M100 0L200 160L0 160L100 0Z" in the node's own space
    QPainterPath path;
    const QString d = triangle["fillGeometry"_L1].toArray().at(0).toObject()["path"_L1].toString();
    static const QRegularExpression cmd(u"([ML])\\s*(-?[0-9.]+)[ ,]+(-?[0-9.]+)"_s);
    for (auto it = cmd.globalMatch(d); it.hasNext();) {
        const auto m = it.next();
        const QPointF p(m.captured(2).toDouble(), m.captured(3).toDouble());
        if (m.captured(1) == "M"_L1)
            path.moveTo(p);
        else
            path.lineTo(p);
    }
    path.closeSubpath();
    return path;
}

QPsdAbstractLayerItem *mutableLayer(QPsdExporterTreeItemModel *model, const QString &name)
{
    const auto index = FigmaSynthetic::findLayer(model, name);
    // the model's items are not const; the test changes their vector mask
    return index.isValid() ? const_cast<QPsdAbstractLayerItem *>(model->layerItem(index)) : nullptr;
}
} // namespace

void tst_PsdExporterFigmaSlint::maskClips_data()
{
    QTest::addColumn<bool>("hinted");
    QTest::newRow("no hints") << false;
    QTest::newRow("folder ids") << true;
}

// The vector masks the importer gives clipping frames of masks.json are all
// rounded rectangles: the uniform radius of Photo Card, the per-corner radii
// of Corner Frame and the circle of Circle Clip. Each becomes the frame's own
// Rectangle at the frame's place with clip: true and the frame's radii (one
// border-radius, or the four border-*-radius properties), with the content
// that sticks out inside it. Nothing of them is reported or written as an
// image. The isMask triangle of Mask Frame has no native clip: its clipping is
// reported and the masked image stays unclipped. Every expected value comes
// from masks.json.
void tst_PsdExporterFigmaSlint::maskClips()
{
    QFETCH(bool, hinted);
    MaskFixture fx;
    QVERIFY(loadMaskFixture(m_masks, &fx));
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_masks, m_maskImages.path()));
    if (hinted)
        FigmaSynthetic::addFolderIds(&model);
    QTemporaryDir out;
    MaskExport ex;
    QVERIFY(exportMasks(&model, &out, &ex));
    const auto &els = ex.els;

    const int section = findSection(els, fx.section);
    QVERIFY(section >= 0);

    struct Clip { QJsonObject node; int images; };
    for (const auto &[node, images] : { Clip { fx.card, 1 }, Clip { fx.corner, 0 }, Clip { fx.circle, 1 } }) {
        const QString name = node["name"_L1].toString();
        QVERIFY2(node["clipsContent"_L1].toBool(), qPrintable(name));
        const int e = findSectionChild(els, section, node);
        QVERIFY2(e >= 0, qPrintable(name + " has no element at its place"_L1));
        QVERIFY2(els[e].props.contains("clip"_L1), qPrintable(name + " does not clip"_L1));
        QCOMPARE(clipRadii(els[e]), figmaRadii(node));
        // the children that stick out are inside the clipping element
        QVERIFY2(!els[e].children.isEmpty(), qPrintable(name));
        // the image layers stay images; the frame is not one
        QCOMPARE(countDescendants(els, e, u"Image"_s), images);
        QVERIFY2(!ex.reported.contains(name + "\tvector mask"_L1), qPrintable(ex.reported));
    }
    // per-corner radii are written per corner
    {
        const int e = findSectionChild(els, section, fx.corner);
        for (const char *corner : { "top-left", "top-right", "bottom-right", "bottom-left" })
            QVERIFY(els[e].raw.contains(u"border-%1-radius"_s.arg(QLatin1String(corner))));
        QVERIFY(!els[e].raw.contains(u"border-radius"_s));
    }
    // the circle: a radius of half the side
    QCOMPARE(figmaRadii(fx.circle).first(), nodeSize(fx.circle).width() / 2);
    QVERIFY(!ex.reported.contains("vector mask"_L1));

    // Outline Frame does not clip; its rounded stroke is a border of the frame's box
    {
        QVERIFY(!fx.outline["clipsContent"_L1].toBool());
        const int e = findSectionChild(els, section, fx.outline);
        QVERIFY(e >= 0);
        QVERIFY(!els[e].props.contains("clip"_L1));
        const int stroke = findChildElement(els, e, u"Rectangle"_s, QRectF(QPointF(0, 0), nodeSize(fx.outline)));
        QVERIFY(stroke >= 0);
        QCOMPARE(els[stroke].props.value("border-radius"_L1), fx.outline["cornerRadius"_L1].toDouble());
        QVERIFY(!els[stroke].props.contains("clip"_L1));
    }

    // Mask Frame: the isMask triangle cannot clip natively. The masked image
    // is kept unclipped and the clipping is reported with its layer name.
    {
        QVERIFY(fx.triangle["isMask"_L1].toBool());
        const int e = findSectionChild(els, section, fx.maskFrame);
        QVERIFY(e >= 0);
        QVERIFY(!els[e].props.contains("clip"_L1));
        QCOMPARE(countDescendants(els, e, u"Image"_s), 1);
        for (int i = 0; i < els.size(); ++i) {
            if (els[i].type == "Image"_L1 && els[i].parent == e)
                QVERIFY(!hasClipAncestor(els, i));
        }
        QVERIFY2(ex.reported.contains(fx.maskedRect["name"_L1].toString() + "\tclipping mask"_L1),
                 qPrintable(ex.reported));
    }

    // No image stands in for a clip: every image file is the picture of an
    // image layer, referenced by an Image element
    QVERIFY(ex.images.size() <= countLayers(&model, QPsdAbstractLayerItem::Image));
    for (const QString &img : ex.images)
        QVERIFY2(ex.imageSources.contains(img), qPrintable(img));
    int imageElements = 0;
    for (const auto &e : els)
        imageElements += e.type == "Image"_L1;
    QCOMPARE(imageElements, countLayers(&model, QPsdAbstractLayerItem::Image));
}

// Masks Slint cannot clip to stay omitted and are reported with the layer
// name: a triangle (the isMask path of masks.json, put on Mask Frame as its
// vector mask), an ellipse that is not a circle and a rectangle with chamfered
// corners. Their layers keep their elements unclipped, and no image is
// written for them.
void tst_PsdExporterFigmaSlint::maskClipsInexpressible()
{
    MaskFixture fx;
    QVERIFY(loadMaskFixture(m_masks, &fx));
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_masks, m_maskImages.path()));
    const int imagesBefore = countLayers(&model, QPsdAbstractLayerItem::Image);

    using PathInfo = QPsdAbstractLayerItem::PathInfo;
    // the triangle in Mask Frame's space
    {
        auto *frame = mutableLayer(&model, u"Mask Frame"_s);
        QVERIFY(frame);
        PathInfo info;
        info.type = PathInfo::Path;
        const QTransform t = relativeTransform(fx.triangle);
        info.path = figmaTriangle(fx.triangle).translated(t.dx(), t.dy());
        info.rect = info.path.boundingRect();
        frame->setVectorMask(info);
    }
    // an ellipse over Outline Frame (wider than high)
    {
        auto *frame = mutableLayer(&model, u"Outline Frame"_s);
        QVERIFY(frame);
        const QSizeF size = nodeSize(fx.outline);
        QVERIFY(size.width() != size.height());
        PathInfo info;
        info.type = PathInfo::Path;
        info.rect = QRectF(QPointF(0, 0), size);
        info.path.addEllipse(info.rect);
        frame->setVectorMask(info);
    }
    // Corner Frame's box with its corners cut off straight
    {
        auto *frame = mutableLayer(&model, u"Corner Frame"_s);
        QVERIFY(frame);
        const QSizeF s = nodeSize(fx.corner);
        const double c = figmaRadii(fx.corner).first();
        QVERIFY(c > 0);
        PathInfo info;
        info.type = PathInfo::Path;
        info.rect = QRectF(QPointF(0, 0), s);
        info.path.moveTo(c, 0);
        info.path.lineTo(s.width() - c, 0);
        info.path.lineTo(s.width(), c);
        info.path.lineTo(s.width(), s.height() - c);
        info.path.lineTo(s.width() - c, s.height());
        info.path.lineTo(c, s.height());
        info.path.lineTo(0, s.height() - c);
        info.path.lineTo(0, c);
        info.path.closeSubpath();
        frame->setVectorMask(info);
    }

    QTemporaryDir out;
    MaskExport ex;
    QVERIFY(exportMasks(&model, &out, &ex));
    const auto &els = ex.els;
    const int section = findSection(els, fx.section);
    QVERIFY(section >= 0);
    for (const auto &node : { fx.maskFrame, fx.outline, fx.corner }) {
        const QString name = node["name"_L1].toString();
        QVERIFY2(ex.reported.contains(name + "\tvector mask"_L1), qPrintable(ex.reported));
        const int e = findSectionChild(els, section, node);
        QVERIFY2(e >= 0, qPrintable(name));
        QVERIFY2(!els[e].props.contains("clip"_L1), qPrintable(name));
        QVERIFY2(!hasClipAncestor(els, e), qPrintable(name));
        QVERIFY2(!els[e].raw.contains(u"border-radius"_s), qPrintable(name));
        QVERIFY2(!els[e].raw.contains(u"border-top-left-radius"_s), qPrintable(name));
    }
    QVERIFY(ex.images.size() <= imagesBefore);
    for (const QString &img : ex.images)
        QVERIFY2(ex.imageSources.contains(img), qPrintable(img));
}

// A mask smaller than its layer (as PSD vector masks are) clips through a
// Rectangle at the mask's rect that holds the layer's element: a rounded
// rectangle inset into Outline Frame, and a circle over the image of Circle
// Photo. The layer keeps its place in the document.
void tst_PsdExporterFigmaSlint::maskClipsWrapped()
{
    MaskFixture fx;
    QVERIFY(loadMaskFixture(m_masks, &fx));
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_masks, m_maskImages.path()));

    using PathInfo = QPsdAbstractLayerItem::PathInfo;
    const QSizeF outlineSize = nodeSize(fx.outline);
    const double inset = outlineSize.height() / 8;
    const QRectF outlineMask = QRectF(QPointF(0, 0), outlineSize).adjusted(inset, inset, -inset, -inset);
    const double outlineRadius = fx.outline["cornerRadius"_L1].toDouble() / 2;
    {
        auto *frame = mutableLayer(&model, u"Outline Frame"_s);
        QVERIFY(frame);
        PathInfo info;
        info.type = PathInfo::RoundedRectangle;
        info.rect = outlineMask;
        info.radius = outlineRadius;
        frame->setVectorMask(info);
    }
    // Circle Photo: a circle of its height at its centre, as a Path
    const QJsonObject photo = findNode(QJsonDocument::fromJson([&] {
        QFile f(m_masks);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }()).object()["document"_L1].toObject(), u"Circle Photo"_s);
    QVERIFY(!photo.isEmpty());
    const QSizeF photoSize = nodeSize(photo);
    const double d = photoSize.height();
    const QRectF photoMask((photoSize.width() - d) / 2, 0, d, d);
    {
        auto *image = mutableLayer(&model, u"Circle Photo"_s);
        QVERIFY(image);
        QCOMPARE(image->type(), QPsdAbstractLayerItem::Image);
        PathInfo info;
        info.type = PathInfo::Path;
        info.rect = photoMask;
        info.path.addEllipse(photoMask);
        image->setVectorMask(info);
    }

    QTemporaryDir out;
    MaskExport ex;
    QVERIFY(exportMasks(&model, &out, &ex));
    const auto &els = ex.els;
    QVERIFY2(!ex.reported.contains("vector mask"_L1), qPrintable(ex.reported));
    const int section = findSection(els, fx.section);
    QVERIFY(section >= 0);

    // Outline Frame: the clip at the mask's place in the section, the frame
    // inside it at its own place
    {
        const QTransform t = relativeTransform(fx.outline);
        const int frame = findSectionChild(els, section, fx.outline);
        QVERIFY(frame >= 0);
        QVERIFY(!els[frame].props.contains("clip"_L1));
        const int clip = els[frame].parent;
        QVERIFY(clip >= 0 && clip != section);
        QVERIFY(els[clip].props.contains("clip"_L1));
        QCOMPARE(els[clip].parent, section);
        QCOMPARE(els[clip].abs - els[section].abs, outlineMask.translated(t.dx(), t.dy()).topLeft());
        QCOMPARE(els[clip].props.value("width"_L1), outlineMask.width());
        QCOMPARE(els[clip].props.value("height"_L1), outlineMask.height());
        QCOMPARE(els[clip].props.value("border-radius"_L1), outlineRadius);
    }
    // Circle Photo: an Image in a circular clip at the mask's place in Circle Clip
    {
        const int circle = findSectionChild(els, section, fx.circle);
        QVERIFY(circle >= 0);
        int image = -1;
        for (int i = 0; i < els.size(); ++i) {
            if (els[i].type == "Image"_L1 && qAbs(els[i].props.value("width"_L1) - photoSize.width()) <= 0.5)
                image = i;
        }
        QVERIFY(image >= 0);
        const int clip = els[image].parent;
        QVERIFY(els[clip].props.contains("clip"_L1));
        QCOMPARE(els[clip].parent, circle);
        const QTransform t = relativeTransform(photo);
        QCOMPARE(els[clip].abs - els[circle].abs, photoMask.translated(t.dx(), t.dy()).topLeft());
        QCOMPARE(els[clip].props.value("width"_L1), d);
        QCOMPARE(els[clip].props.value("height"_L1), d);
        QCOMPARE(els[clip].props.value("border-radius"_L1), d / 2);
        QCOMPARE(els[image].abs - els[circle].abs, QPointF(t.dx(), t.dy()));
    }
    for (const QString &img : ex.images)
        QVERIFY2(ex.imageSources.contains(img), qPrintable(img));
    QVERIFY(ex.images.size() <= countLayers(&model, QPsdAbstractLayerItem::Image));
}

// Pixel probes of the masks.json output, captured like rotationArcsPixels:
// the parts of Photo Tag and Sticking Rect beyond the rounded corners and
// edges of their clipping frames show the section's white, the parts inside
// their own colour. Skipped without the capture tools.
void tst_PsdExporterFigmaSlint::maskClipsPixels()
{
    const QString script = QFINDTESTDATA("../../../../scripts/slint2png.sh");
    if (script.isEmpty())
        QSKIP("scripts/slint2png.sh not found");
    const QString viewer = qEnvironmentVariableIsEmpty("QTPSD_SLINT_VIEWER")
        ? QStandardPaths::findExecutable(u"slint-viewer"_s)
        : qEnvironmentVariable("QTPSD_SLINT_VIEWER");
    if (viewer.isEmpty())
        QSKIP("slint-viewer not found (set QTPSD_SLINT_VIEWER)");
    if (qEnvironmentVariableIsEmpty("DISPLAY"))
        QSKIP("DISPLAY is not set (run under Xvfb)");
    if (QStandardPaths::findExecutable(u"xdotool"_s).isEmpty()
        || QStandardPaths::findExecutable(u"import"_s).isEmpty())
        QSKIP("xdotool or ImageMagick import not found");

    MaskFixture fx;
    QVERIFY(loadMaskFixture(m_masks, &fx));
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_masks, m_maskImages.path()));
    QTemporaryDir out;
    MaskExport ex;
    QVERIFY(exportMasks(&model, &out, &ex));
    const auto &els = ex.els;
    QVERIFY(!els.isEmpty());
    const QSize window(els[0].props.value("width"_L1), els[0].props.value("height"_L1));

    const QString png = out.filePath("render.png");
    QProcess p;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(u"SLINT_VIEWER_BIN"_s, viewer);
    p.setProcessEnvironment(env);
    p.start(script, { out.filePath("MainWindow.slint"), png });
    if (!p.waitForFinished(120000)) {
        p.kill();
        p.waitForFinished();
        QSKIP("capture timed out");
    }
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
        QSKIP(qPrintable(u"capture failed: "_s + QString::fromUtf8(p.readAllStandardError())));
    const QImage img = QImage(png).convertToFormat(QImage::Format_RGB32);
    QVERIFY2(!isBlankCapture(img), "the capture is empty or a single colour (window not drawn)");
    if (img.size() != window)
        QSKIP(qPrintable(u"capture is %1x%2, the window %3x%4 (screen too small?)"_s
                             .arg(img.width()).arg(img.height()).arg(window.width()).arg(window.height())));

    const int section = findSection(els, fx.section);
    QVERIFY(section >= 0);
    QCOMPARE(firstFillColor(fx.section), u"#ffffff"_s);
    const auto near = [](const QColor &a, const QString &b) {
        const QColor c(b);
        return qAbs(a.red() - c.red()) < 24 && qAbs(a.green() - c.green()) < 24 && qAbs(a.blue() - c.blue()) < 24;
    };
    // The child sticking out of the frame's bottom-right corner, and where
    // it is beyond that corner's arc, beyond the frame's right edge and well
    // inside the frame
    QFile jf(m_masks);
    QVERIFY(jf.open(QIODevice::ReadOnly));
    const auto doc = QJsonDocument::fromJson(jf.readAll()).object()["document"_L1].toObject();
    for (const auto &[frame, childName] : { std::pair { fx.card, u"Photo Tag"_s }, std::pair { fx.corner, u"Sticking Rect"_s } }) {
        const QJsonObject child = findNode(doc, childName);
        QVERIFY(!child.isEmpty());
        const QString colour = firstFillColor(child);
        const QPointF origin = els[section].abs + QPointF(relativeTransform(frame).dx(), relativeTransform(frame).dy());
        const QSizeF s = nodeSize(frame);
        const double r = figmaRadii(frame).at(2); // bottom-right
        QVERIFY(r > 4);
        const QRectF childRect = relativeTransform(child).mapRect(QRectF(QPointF(0, 0), nodeSize(child)));
        QVERIFY(childRect.right() > s.width() && childRect.bottom() > s.height());
        const auto pixel = [&](const QPointF &local) { return QColor(img.pixel((origin + local).toPoint())); };
        const QPointF cornerOut(s.width() - 2, s.height() - 2); // beyond the arc
        const QPointF edgeOut(s.width() + 8, childRect.top() + 8);
        const QPointF inside(childRect.left() + 8, childRect.top() + 8);
        QVERIFY2(near(pixel(cornerOut), u"#ffffff"_s), qPrintable(childName + ": corner "_L1 + pixel(cornerOut).name()));
        QVERIFY2(near(pixel(edgeOut), u"#ffffff"_s), qPrintable(childName + ": edge "_L1 + pixel(edgeOut).name()));
        QVERIFY2(near(pixel(inside), colour), qPrintable(childName + ": inside "_L1 + pixel(inside).name()));
        // just inside the arc, on the diagonal, the child shows
        const QPointF arcIn = QPointF(s.width() - r, s.height() - r) + QPointF(r, r) * (0.6 / std::sqrt(2.0));
        QVERIFY2(near(pixel(arcIn), colour), qPrintable(childName + ": in arc "_L1 + pixel(arcIn).name()));
    }
}

// Pixel probe of the Waveform (fill-only Path, no stroke-width): FemtoVG fits a
// Path's viewbox into width - stroke-width, so a stray "stroke-width: 1px" used
// to pull both ends of the 800px wave about 6.7px inwards. The left and right
// ends of the drawn wave sit within ~1.5px of the node box. Skipped without
// the capture tools (run under Xvfb like rotationArcsPixels).
void tst_PsdExporterFigmaSlint::vectorPixels()
{
    const QString script = QFINDTESTDATA("../../../../scripts/slint2png.sh");
    if (script.isEmpty())
        QSKIP("scripts/slint2png.sh not found");
    const QString viewer = qEnvironmentVariableIsEmpty("QTPSD_SLINT_VIEWER")
        ? QStandardPaths::findExecutable(u"slint-viewer"_s)
        : qEnvironmentVariable("QTPSD_SLINT_VIEWER");
    if (viewer.isEmpty())
        QSKIP("slint-viewer not found (set QTPSD_SLINT_VIEWER)");
    if (qEnvironmentVariableIsEmpty("DISPLAY"))
        QSKIP("DISPLAY is not set (run under Xvfb)");
    if (QStandardPaths::findExecutable(u"xdotool"_s).isEmpty()
        || QStandardPaths::findExecutable(u"import"_s).isEmpty())
        QSKIP("xdotool or ImageMagick import not found");

    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_vector, m_images.path()));
    QTemporaryDir out;
    MaskExport ex;
    QVERIFY(exportMasks(&model, &out, &ex));
    const auto &els = ex.els;
    QVERIFY(!els.isEmpty());
    const QSize window(els[0].props.value("width"_L1), els[0].props.value("height"_L1));

    const auto index = FigmaSynthetic::findLayer(&model, u"Waveform"_s);
    QVERIFY(index.isValid());
    const QRectF box = model.layerItem(index)->rect();
    int wave = -1;
    for (int i = 0; i < els.size(); ++i) {
        if (els[i].type == "Path"_L1 && qAbs(els[i].props.value("width"_L1) - box.width()) <= 1
            && qAbs(els[i].props.value("height"_L1) - box.height()) <= 1) {
            QVERIFY2(wave < 0, "more than one Path of the Waveform's size");
            wave = i;
        }
    }
    QVERIFY(wave >= 0);

    const QString png = out.filePath("render.png");
    QProcess p;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(u"SLINT_VIEWER_BIN"_s, viewer);
    p.setProcessEnvironment(env);
    p.start(script, { out.filePath("MainWindow.slint"), png });
    if (!p.waitForFinished(120000)) {
        p.kill();
        p.waitForFinished();
        QSKIP("capture timed out");
    }
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
        QSKIP(qPrintable(u"capture failed: "_s + QString::fromUtf8(p.readAllStandardError())));
    const QImage img = QImage(png).convertToFormat(QImage::Format_RGB32);
    QVERIFY2(!isBlankCapture(img), "the capture is empty or a single colour (window not drawn)");
    if (img.size() != window)
        QSKIP(qPrintable(u"capture is %1x%2, the window %3x%4 (screen too small?)"_s
                             .arg(img.width()).arg(img.height()).arg(window.width()).arg(window.height())));

    // Columns inside the node's rows that have the fill colour
    const QColor fill(0x1a, 0x66, 0xcc);
    const QRectF abs(els[wave].abs, QSizeF(els[wave].props.value("width"_L1), els[wave].props.value("height"_L1)));
    int left = img.width(), right = -1;
    for (int y = qMax(0, int(abs.top())); y < qMin(img.height(), int(abs.bottom()) + 1); ++y) {
        for (int x = qMax(0, int(abs.left()) - 20); x < qMin(img.width(), int(abs.right()) + 21); ++x) {
            const QColor c(img.pixel(x, y));
            if (qAbs(c.red() - fill.red()) < 40 && qAbs(c.green() - fill.green()) < 40
                && qAbs(c.blue() - fill.blue()) < 40) {
                left = qMin(left, x);
                right = qMax(right, x);
            }
        }
    }
    QVERIFY2(right >= 0, "the Waveform is not drawn");
    // The ends of the drawn wave are those of its path commands, in the
    // node's own coordinates (viewbox = element size, no scaling)
    double minX = 1e9, maxX = -1e9;
    for (const QPointF &pt : pathPoints(els, wave)) {
        minX = qMin(minX, pt.x());
        maxX = qMax(maxX, pt.x());
    }
    QVERIFY2(qAbs(left - (abs.left() + minX)) <= 1.5, qPrintable(u"left end %1, expected %2"_s.arg(left).arg(abs.left() + minX)));
    QVERIFY2(qAbs(right + 1 - (abs.left() + maxX)) <= 1.5, qPrintable(u"right end %1, expected %2"_s.arg(right + 1).arg(abs.left() + maxX)));
}

void tst_PsdExporterFigmaSlint::vectorPrecision_data()
{
    QTest::addColumn<QString>("layerName");
    QTest::newRow("waveform") << u"Waveform"_s;
    QTest::newRow("outline strokes") << u"Outline strokes"_s;
}

// A detailed VECTOR keeps every point and curve of the imported path in the
// Slint Path, to 0.01 px (path coordinates used to be rounded to whole
// pixels), and is never written as an image
void tst_PsdExporterFigmaSlint::vectorPrecision()
{
    QFETCH(QString, layerName);
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_vector, m_images.path()));
    const auto index = FigmaSynthetic::findLayer(&model, layerName);
    QVERIFY(index.isValid());
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(index));
    QVERIFY(shape);
    QCOMPARE(shape->pathInfo().type, QPsdAbstractLayerItem::PathInfo::Path);

    // The imported path as commands: a MoveTo / LineTo element is one
    // command, a CurveTo element and its two data elements one CubicTo
    struct Cmd { QString type; QList<QPointF> points; };
    QList<Cmd> expected;
    const QPainterPath &path = shape->pathInfo().path;
    int curves = 0;
    for (int i = 0; i < path.elementCount(); ++i) {
        const auto e = path.elementAt(i);
        switch (e.type) {
        case QPainterPath::MoveToElement:
            expected.append({ u"MoveTo"_s, { QPointF(e.x, e.y) } });
            break;
        case QPainterPath::LineToElement:
            expected.append({ u"LineTo"_s, { QPointF(e.x, e.y) } });
            break;
        case QPainterPath::CurveToElement:
            QVERIFY(i + 2 < path.elementCount());
            expected.append({ u"CubicTo"_s, { QPointF(e.x, e.y),
                                              QPointF(path.elementAt(i + 1).x, path.elementAt(i + 1).y),
                                              QPointF(path.elementAt(i + 2).x, path.elementAt(i + 2).y) } });
            ++curves;
            i += 2;
            break;
        case QPainterPath::CurveToDataElement:
            QFAIL("unexpected curve data element");
        }
    }
    QVERIFY(expected.size() > 1);
    if (layerName == "Waveform"_L1)
        QVERIFY(curves > 0);

    QTemporaryDir out;
    MaskExport result;
    QVERIFY(exportMasks(&model, &out, &result));
    QVERIFY2(result.images.isEmpty(), qPrintable(result.images.join(u", "_s)));
    QVERIFY2(result.imageSources.isEmpty(), qPrintable(result.imageSources.join(u", "_s)));

    // The Path element of the layer: the one with as many commands
    const auto &els = result.els;
    const auto commandsOf = [&](int p) {
        QList<int> cmds;
        for (int c : els[p].children)
            if (els[c].type == "MoveTo"_L1 || els[c].type == "LineTo"_L1 || els[c].type == "CubicTo"_L1)
                cmds.append(c);
        return cmds;
    };
    QList<int> candidates;
    for (int i = 0; i < els.size(); ++i)
        if (els[i].type == "Path"_L1 && commandsOf(i).size() == expected.size())
            candidates.append(i);
    QCOMPARE(candidates.size(), 1);
    const QList<int> cmds = commandsOf(candidates.first());
    // Both layers are fill-only: no stroke-width (FemtoVG fits the viewbox
    // into width - stroke-width and would shrink the shape)
    QVERIFY2(!els[candidates.first()].raw.contains(u"stroke-width"_s), qPrintable(layerName));
    QVERIFY2(!els[candidates.first()].raw.contains(u"stroke"_s), qPrintable(layerName));

    const auto near = [](double a, double b) { return qAbs(a - b) <= 0.01; };
    for (qsizetype k = 0; k < expected.size(); ++k) {
        const auto &cmd = els[cmds.at(k)];
        const auto &want = expected.at(k);
        QVERIFY2(cmd.type == want.type, qPrintable(u"command %1: %2, expected %3"_s
                                                       .arg(k).arg(cmd.type, want.type)));
        QList<QPointF> got;
        if (cmd.type == "CubicTo"_L1)
            got = { { rawNumber(cmd, u"control-1-x"_s), rawNumber(cmd, u"control-1-y"_s) },
                    { rawNumber(cmd, u"control-2-x"_s), rawNumber(cmd, u"control-2-y"_s) },
                    { rawNumber(cmd, u"x"_s), rawNumber(cmd, u"y"_s) } };
        else
            got = { { rawNumber(cmd, u"x"_s), rawNumber(cmd, u"y"_s) } };
        for (qsizetype j = 0; j < want.points.size(); ++j)
            QVERIFY2(near(got.at(j).x(), want.points.at(j).x()) && near(got.at(j).y(), want.points.at(j).y()),
                     qPrintable(u"command %1 (%2) point %3: (%4, %5), expected (%6, %7)"_s
                                    .arg(k).arg(cmd.type).arg(j).arg(got.at(j).x()).arg(got.at(j).y())
                                    .arg(want.points.at(j).x()).arg(want.points.at(j).y())));
    }
}

// 20 bars of 2 x 40 at x = 0.75 + 3.5 * i in "Style Bars": each bar stays a
// 2px Rectangle at its own place (the x and width the model holds, to 3
// decimals); neighbours do not overlap, so the rows do not merge into a band
void tst_PsdExporterFigmaSlint::styleBars()
{
    QFile jf(m_style);
    QVERIFY(jf.open(QIODevice::ReadOnly));
    const QJsonObject document = QJsonDocument::fromJson(jf.readAll()).object()["document"_L1].toObject();
    QMap<QString, QJsonObject> nodes;
    std::function<void(const QJsonObject &)> walk = [&](const QJsonObject &n) {
        nodes.insert(n["name"_L1].toString(), n);
        for (const auto &c : n["children"_L1].toArray())
            walk(c.toObject());
    };
    walk(document);
    const auto box = [&](const QString &name) {
        const auto b = nodes.value(name)["absoluteBoundingBox"_L1].toObject();
        return QRectF(b["x"_L1].toDouble(), b["y"_L1].toDouble(), b["width"_L1].toDouble(), b["height"_L1].toDouble());
    };
    const QRectF frameBox = box(u"Style Bars"_s);

    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_style, m_images.path()));
    QList<double> expectedX; // relative to the frame
    for (int i = 0; i < 20; ++i) {
        const QString name = u"Style Bar %1"_s.arg(i, 2, 10, QLatin1Char('0'));
        const QRectF b = box(name);
        QVERIFY2(!qFuzzyIsNull(b.x() - std::floor(b.x())), qPrintable(name));
        const auto index = FigmaSynthetic::findLayer(&model, name);
        QVERIFY2(index.isValid(), qPrintable(name));
        auto *bar = const_cast<QPsdShapeLayerItem *>(dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(index)));
        QVERIFY2(bar, qPrintable(name));
        QCOMPARE(bar->pathInfo().type, QPsdAbstractLayerItem::PathInfo::Rectangle);
        expectedX.append(b.x() - frameBox.x());
    }

    QTemporaryDir out;
    MaskExport ex;
    QVERIFY(exportMasks(&model, &out, &ex));
    const auto &els = ex.els;
    // The frame: the element of its size whose descendants hold the bars
    QList<int> bars;
    for (int i = 0; i < els.size(); ++i)
        if (els[i].type == "Rectangle"_L1 && els[i].children.isEmpty()
            && els[i].props.value("width"_L1) == 2 && els[i].props.value("height"_L1) == 40)
            bars.append(i);
    QCOMPARE(bars.size(), 20);
    QCOMPARE(els[bars.first()].raw.value(u"background"_s), u"#000000"_s);
    const auto frames = findBySize(els, frameBox.width(), frameBox.height());
    QVERIFY(!frames.isEmpty());
    const QPointF frame = els[frames.first()].abs;
    QList<double> xs;
    for (int i : bars) {
        QCOMPARE(els[i].raw.value(u"width"_s), u"2px"_s);
        xs.append(els[i].abs.x() - frame.x());
    }
    std::sort(xs.begin(), xs.end());
    for (int i = 0; i < 20; ++i) {
        QVERIFY2(qAbs(xs.at(i) - expectedX.at(i)) < 1e-6,
                 qPrintable(u"bar %1 at %2, expected %3"_s.arg(i).arg(xs.at(i)).arg(expectedX.at(i))));
        if (i > 0)
            QVERIFY2(xs.at(i - 1) + 2 < xs.at(i), qPrintable(u"bars %1 and %2 overlap"_s.arg(i - 1).arg(i)));
    }
    {
        // Written with their fraction, e.g. `x: 0.75px;`, not as whole pixels
        int fractionalX = 0;
        for (int i : bars)
            if (els[i].raw.value(u"x"_s).contains(u'.'))
                ++fractionalX;
        QCOMPARE(fractionalX, 20);
    }
    // A native Rectangle each, no image
    QVERIFY2(ex.images.filter(u"bar"_s, Qt::CaseInsensitive).isEmpty(), qPrintable(ex.images.join(u", "_s)));
}

// "Style Check": a 1.5px ring (ELLIPSE) and a 1.5px check mark (VECTOR) with
// round caps and joins. The stroke width is the real one (QPen::width() made
// it 2px) and the mark's caps and joins are Path properties, so they are
// not reported
void tst_PsdExporterFigmaSlint::styleCheckStroke()
{
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_style, m_images.path()));
    QTemporaryDir out;
    MaskExport ex;
    QVERIFY(exportMasks(&model, &out, &ex));
    const auto &els = ex.els;
    const auto pathOfSize = [&](double w, double h) {
        int found = -1;
        for (int i = 0; i < els.size(); ++i) {
            if (els[i].type == "Path"_L1 && els[i].props.value("width"_L1) == w
                && els[i].props.value("height"_L1) == h) {
                if (found >= 0)
                    return -2;
                found = i;
            }
        }
        return found;
    };
    const int ring = pathOfSize(60, 60);
    const int mark = pathOfSize(30, 20);
    QVERIFY2(ring >= 0, "the ring is not one Path of 60x60");
    QVERIFY2(mark >= 0, "the check mark is not one Path of 30x20");
    for (int i : { ring, mark }) {
        QCOMPARE(els[i].raw.value(u"stroke-width"_s), u"1.5px"_s);
        QCOMPARE(els[i].raw.value(u"stroke"_s), u"#1a9933"_s);
    }
    QCOMPARE(els[mark].raw.value(u"stroke-line-cap"_s), u"round"_s);
    QCOMPARE(els[mark].raw.value(u"stroke-line-join"_s), u"round"_s);
    // The ring has Figma's default caps and joins: Slint's defaults, unwritten
    QVERIFY(!els[ring].raw.contains(u"stroke-line-cap"_s));
    QVERIFY(!els[ring].raw.contains(u"stroke-line-join"_s));
    QVERIFY2(!ex.reported.contains(u"Style Check Mark\tstroke cap"_s), qPrintable(ex.reported));
    QVERIFY2(!ex.reported.contains(u"Style Check Mark\tstroke join"_s), qPrintable(ex.reported));
    QVERIFY2(ex.images.filter(u"check"_s, Qt::CaseInsensitive).isEmpty(), qPrintable(ex.images.join(u", "_s)));
}

// The numeric weight of a Figma text reaches Slint: 500 and 600 as such,
// 700 for the bold one, nothing for Regular (400)
void tst_PsdExporterFigmaSlint::fontWeights()
{
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_style, m_images.path()));
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    QFile f(out.filePath("MainWindow.slint"));
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QStringList lines = QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")).split(u'\n');

    // The properties of the Text element whose text is "42" or ".5", in the
    // order of the document: 500, 600, 400, 700 (and 500 with letter spacing)
    // for "42"; .5 is 400 each time
    QList<QStringList> big, small;
    for (int i = 0; i < lines.size(); ++i) {
        const QString t = lines.at(i).trimmed();
        if (t != u"text: \"42\";"_s && t != u"text: \".5\";"_s)
            continue;
        QStringList props;
        int a = i, b = i;
        while (a > 0 && !lines.at(a - 1).contains(u"Text {"_s))
            --a;
        while (b + 1 < lines.size() && lines.at(b + 1).trimmed() != u"}"_s)
            ++b;
        for (int k = a; k <= b; ++k)
            props.append(lines.at(k).trimmed());
        (t.contains(u"42"_s) ? big : small).append(props);
    }
    auto weightOf = [](const QStringList &props) {
        for (const auto &p : props)
            if (p.startsWith(u"font-weight:"_s))
                return p.mid(12).chopped(1).trimmed();
        return QString();
    };
    QCOMPARE(big.size(), 5);
    QCOMPARE(small.size(), 2);
    QCOMPARE(weightOf(big.at(0)), u"500"_s);
    QCOMPARE(weightOf(big.at(1)), u"600"_s);
    QVERIFY2(weightOf(big.at(2)).isEmpty(), "400 text must not carry font-weight");
    QCOMPARE(weightOf(big.at(3)), u"700"_s);
    QCOMPARE(weightOf(big.at(4)), u"500"_s);
    for (const auto &p : small)
        QVERIFY2(weightOf(p).isEmpty(), "400 text must not carry font-weight");
}

// "Style Image Fill/Fit/Tile/Stretch": the emitted image-fit follows the Figma
// scale mode, the rounded frame around the FILL image is a native clip, the
// modes Slint cannot express are reported, and no image is written besides
// the layers' own source images
void tst_PsdExporterFigmaSlint::styleImageFit()
{
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_style, m_images.path()));
    QTemporaryDir out;
    MaskExport ex;
    QVERIFY(exportMasks(&model, &out, &ex));
    const auto &els = ex.els;
    QList<int> pics;
    for (int i = 0; i < els.size(); ++i)
        if (els[i].type == "Image"_L1 && els[i].props.value("width"_L1) == 200
            && els[i].props.value("height"_L1) == 150)
            pics.append(i);
    std::sort(pics.begin(), pics.end(), [&](int a, int b) { return els[a].abs.x() < els[b].abs.x(); });
    QCOMPARE(pics.size(), 4); // Fill, Fit, Tile, Stretch from left to right
    const auto &fill = els[pics[0]];
    const auto &fit = els[pics[1]];
    const auto &tile = els[pics[2]];
    const auto &stretch = els[pics[3]];
    QCOMPARE(fill.raw.value(u"image-fit"_s), u"cover"_s);
    QCOMPARE(fit.raw.value(u"image-fit"_s), u"contain"_s);
    QCOMPARE(tile.raw.value(u"horizontal-tiling"_s), u"repeat"_s);
    QCOMPARE(tile.raw.value(u"vertical-tiling"_s), u"repeat"_s);
    QVERIFY(!tile.raw.contains(u"image-fit"_s));
    QCOMPARE(stretch.raw.value(u"image-fit"_s), u"fill"_s);

    // The FILL image sits in a native rounded clip: border-radius + clip
    QVERIFY(fill.parent >= 0);
    bool clipped = false;
    for (int p = fill.parent; p >= 0 && !clipped; p = els[p].parent)
        clipped = els[p].raw.value(u"clip"_s) == u"true"_s
            && els[p].props.value("border-radius"_L1) == 24;
    QVERIFY2(clipped, "the FILL image has no ancestor with border-radius: 24px and clip: true");

    // What Slint cannot express stays reported, with the layer name
    QVERIFY2(ex.reported.contains(u"Style Image Tile image\timage fill tile scale"_s), qPrintable(ex.reported));
    QVERIFY2(ex.reported.contains(u"Style Image Stretch image\timage fill transform"_s), qPrintable(ex.reported));
    QVERIFY2(!ex.reported.contains(u"Style Image Fill image\timage fill"_s), qPrintable(ex.reported));
    QVERIFY2(!ex.reported.contains(u"Style Image Fit image\timage fill"_s), qPrintable(ex.reported));

    // Nothing baked or resampled: every written image is a source image
    QCOMPARE(ex.images.size(), QSet<QString>(ex.imageSources.cbegin(), ex.imageSources.cend()).size());
    for (const QString &img : ex.images) {
        // saveLayerImage names a file after its image layer ("<frame> image")
        QVERIFY2(img.startsWith(u"style_image_"_s) && img.contains(u"_image"_s), qPrintable(img));
    }
}

void tst_PsdExporterFigmaSlint::pills_data()
{
    QTest::addColumn<bool>("hinted");
    QTest::newRow("no hints") << false;
    QTest::newRow("folder ids") << true;
}

// pills.json: a RECTANGLE whose corner radius reaches half its shorter side is
// a pill (a semicircle at each end, straight sides). Each stays one native
// Rectangle of its size with border-radius half the shorter side, not an
// elliptic Path; the non-square ELLIPSE control stays an elliptic Path. Every
// size, radius and colour comes from the fixture; nothing is rasterized.
void tst_PsdExporterFigmaSlint::pills()
{
    QFETCH(bool, hinted);
    const QString json = QFINDTESTDATA("../../shared/figma_synthetic/pills.json");
    QVERIFY2(!json.isEmpty(), "pills.json not found");
    QFile jf(json);
    QVERIFY(jf.open(QIODevice::ReadOnly));
    QMap<QString, QJsonObject> nodes;
    std::function<void(const QJsonObject &)> walk = [&](const QJsonObject &n) {
        nodes.insert(n["name"_L1].toString(), n);
        for (const auto &c : n["children"_L1].toArray())
            walk(c.toObject());
    };
    walk(QJsonDocument::fromJson(jf.readAll()).object()["document"_L1].toObject());
    const auto sizeOf = [](const QJsonObject &n) {
        const auto s = n["size"_L1].toObject();
        return QSizeF(s["x"_L1].toDouble(), s["y"_L1].toDouble());
    };
    const auto colorOf = [](const QJsonObject &n) {
        const auto c = n["fills"_L1].toArray().at(0).toObject()["color"_L1].toObject();
        return QColor::fromRgbF(c["r"_L1].toDouble(), c["g"_L1].toDouble(), c["b"_L1].toDouble()).name();
    };

    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, json, m_images.path()));
    if (hinted)
        FigmaSynthetic::addFolderIds(&model);
    QTemporaryDir out;
    MaskExport ex;
    QVERIFY(exportMasks(&model, &out, &ex));
    const auto &els = ex.els;

    // The elements of a size
    const auto ofSize = [&](const QSizeF &size, const QString &type) {
        QList<int> found;
        for (int i = 0; i < els.size(); ++i)
            if (els[i].type == type && els[i].props.value("width"_L1) == size.width()
                && els[i].props.value("height"_L1) == size.height())
                found.append(i);
        return found;
    };

    const QStringList pillNames = { u"Pill Wide"_s, u"Pill Wide Over"_s, u"Pill Tall"_s };
    for (const QString &name : pillNames) {
        QVERIFY2(nodes.contains(name), qPrintable(name));
        const QJsonObject node = nodes.value(name);
        const QSizeF size = sizeOf(node);
        const double half = qMin(size.width(), size.height()) / 2;
        // The fixture is a pill: not square, radius at least half the shorter side
        QVERIFY2(size.width() != size.height(), qPrintable(name));
        QVERIFY2(node["cornerRadius"_L1].toDouble() >= half, qPrintable(name));

        // The model keeps it a rounded rectangle with the clamped radius
        const auto index = FigmaSynthetic::findLayer(&model, name);
        QVERIFY2(index.isValid(), qPrintable(name));
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(index));
        QVERIFY2(shape, qPrintable(name));
        QCOMPARE(shape->pathInfo().type, QPsdAbstractLayerItem::PathInfo::RoundedRectangle);
        QCOMPARE(shape->pathInfo().radius, half);

        const auto rects = ofSize(size, u"Rectangle"_s);
        QVERIFY2(rects.size() == 1, qPrintable(u"%1: %2 Rectangles of its size"_s.arg(name).arg(rects.size())));
        const auto &rect = els[rects.first()];
        QVERIFY2(rect.raw.contains(u"border-radius"_s), qPrintable(name));
        QCOMPARE(rect.props.value("border-radius"_L1), half);
        QCOMPARE(rect.raw.value(u"background"_s), colorOf(node));
        QVERIFY2(ofSize(size, u"Path"_s).isEmpty(), qPrintable(name + u" is drawn as a Path"_s));
        QVERIFY2(!ex.reported.contains(name + u'\t'), qPrintable(ex.reported));
    }

    // The control: a non-square ELLIPSE stays one elliptic Path (four CubicTo,
    // no straight edge) with its fill
    const QJsonObject ellipse = nodes.value(u"Ellipse Control"_s);
    const QSizeF ellipseSize = sizeOf(ellipse);
    QVERIFY(ellipseSize.width() != ellipseSize.height());
    const auto paths = ofSize(ellipseSize, u"Path"_s);
    QCOMPARE(paths.size(), 1);
    const auto &path = els[paths.first()];
    QCOMPARE(path.raw.value(u"fill"_s), colorOf(ellipse));
    int cubics = 0, lines = 0;
    for (int c : path.children) {
        if (els[c].type == "CubicTo"_L1)
            ++cubics;
        else if (els[c].type == "LineTo"_L1)
            ++lines;
    }
    QCOMPARE(cubics, 4);
    QCOMPARE(lines, 0);
    QVERIFY(ofSize(ellipseSize, u"Rectangle"_s).isEmpty());

    // Nothing rasterized
    QVERIFY2(ex.images.isEmpty(), qPrintable(ex.images.join(u", "_s)));
    QVERIFY2(ex.imageSources.isEmpty(), qPrintable(ex.imageSources.join(u", "_s)));
}

// alpha.json: a SOLID paint with opacity 0.5 keeps its alpha in the Slint
// colour of a Rectangle, a rounded Rectangle, an inside stroke (border-color)
// and a frame fill, while an opaque fill is still written as #rrggbb.
void tst_PsdExporterFigmaSlint::rectangleAlpha()
{
    const QString json = QFINDTESTDATA("../../shared/figma_synthetic/alpha.json");
    QVERIFY2(!json.isEmpty(), "alpha.json not found");
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, json, m_images.path()));
    QTemporaryDir out;
    MaskExport ex;
    QVERIFY(exportMasks(&model, &out, &ex));

    // #rrggbbaa with the given colour and the alpha of a half opaque paint
    const auto isHalf = [](const QString &value, const QColor &rgb) {
        if (value.size() != 9 || !value.startsWith(rgb.name()))
            return false;
        const int a = value.mid(7).toInt(nullptr, 16);
        return a == 127 || a == 128;
    };
    // Every property of an element named by its Slint size and type
    const auto elements = [&](const QString &type, double w, double h) {
        QList<const SlintElement *> found;
        for (const auto &e : ex.els)
            if (e.type == type && e.props.value("width"_L1) == w && e.props.value("height"_L1) == h)
                found.append(&e);
        return found;
    };

    const QColor red = QColor::fromRgbF(0.8, 0.2, 0.2);
    const QColor green = QColor::fromRgbF(0.2, 0.6, 0.2);
    const QColor blue = QColor::fromRgbF(0.2, 0.4, 0.8);

    // Alpha Rect: plain Rectangle, no radius
    bool rect = false, rounded = false, opaque = false, border = false, panel = false;
    for (const auto &e : ex.els) {
        if (e.type != u"Rectangle"_s)
            continue;
        const QString bg = e.raw.value(u"background"_s);
        if (isHalf(bg, red) && !e.raw.contains(u"border-radius"_s))
            rect = true;
        if (isHalf(bg, green) && e.raw.contains(u"border-radius"_s))
            rounded = true;
        if (bg == blue.name() && e.props.value("width"_L1) == 100 && e.props.value("height"_L1) == 60)
            opaque = true;
        if (isHalf(e.raw.value(u"border-color"_s), blue))
            border = true;
        if (isHalf(bg, QColor::fromRgbF(0.1, 0.3, 0.7)))
            panel = true;
    }
    QVERIFY2(rect, "Alpha Rect keeps the alpha of its fill");
    QVERIFY2(rounded, "Alpha Rounded keeps the alpha of its fill");
    QVERIFY2(border, "Alpha Border keeps the alpha of its inside stroke");
    QVERIFY2(opaque, "Opaque Rect stays #rrggbb");
    // The translucent frame fill is drawn by a Rectangle (the synthetic
    // background shape) or the artboard background
    QVERIFY2(panel || !elements(u"Rectangle"_s, 300, 120).isEmpty(), "Alpha Panel fill");
    QVERIFY2(panel, "Alpha Panel keeps the alpha of its fill");

    // No opaque version of a translucent colour is written for those shapes
    for (const auto &e : ex.els) {
        for (const QString &key : { u"background"_s, u"border-color"_s }) {
            const QString v = e.raw.value(key);
            QVERIFY2(v != red.name() && v != green.name(), qPrintable(key + u" "_s + v));
        }
    }
    QVERIFY2(ex.images.isEmpty(), qPrintable(ex.images.join(u", "_s)));
}

// Rotated, arc and clip layers are native elements; the export must not write
// an image file for any of them. The whole set of image files written is
// compared with the list of genuine image layers (the picture of the Badge
// image fill), and no file may carry the name of a rotated, arc or
// rounded-clip layer (the Badge clip is covered by the set comparison, its
// file being named after the image fill).
void tst_PsdExporterFigmaSlint::noImagesForNativeLayers()
{
    QFETCH(int, size);
    const QString json = jsonFor(size);
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, json, m_images.path()));
    const QStringList native { u"Bar"_s, u"Tilt Up"_s, u"Tilt Down"_s, u"Tilt Point"_s, u"Arc"_s,
                               u"Sector"_s, u"Frame A"_s, u"Frame B"_s, u"Card"_s };
    for (const QString &name : native + QStringList { u"Badge"_s })
        QVERIFY2(FigmaSynthetic::findLayer(&model, name).isValid(), qPrintable(name));
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    const QStringList images = FigmaSynthetic::writtenImages(out.path());
    QCOMPARE(images, QStringList { u"images/badge_image.png"_s });
    for (const QString &img : images) {
        const QString base = QFileInfo(img).completeBaseName().toLower().remove(u' ').remove(u'_').remove(u'-');
        for (const QString &name : native) {
            const QString n = name.toLower().remove(u' ');
            QVERIFY2(!base.contains(n), qPrintable(u"%1 is an image of layer %2"_s.arg(img, name)));
        }
    }
}

// The Figma page colour is the Window's background; a model without one emits none
void tst_PsdExporterFigmaSlint::canvasBackground()
{
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_json, m_images.path()));
    QVERIFY(model.canvasColor().isValid());
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    QFile f(out.filePath("MainWindow.slint"));
    QVERIFY(f.open(QIODevice::ReadOnly));
    const auto els = parseSlint(QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")));
    QVERIFY(!els.isEmpty());
    const QColor want = QColor::fromRgbF(0.96, 0.96, 0.96);
    QCOMPARE(els.first().raw.value("background"_L1), want.name());

    QPsdExporterTreeItemModel none;
    QVERIFY(FigmaSynthetic::importDocument(&none, m_json, m_images.path()));
    none.setCanvasColor(QColor());
    QTemporaryDir out2;
    QVERIFY(out2.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &none, out2.path()));
    QFile f2(out2.filePath("MainWindow.slint"));
    QVERIFY(f2.open(QIODevice::ReadOnly));
    const auto els2 = parseSlint(QString::fromUtf8(f2.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")));
    QVERIFY(!els2.isEmpty());
    QVERIFY(!els2.first().raw.contains("background"_L1));
}

QTEST_MAIN(tst_PsdExporterFigmaSlint)
#include "tst_psdexporter_figma_slint.moc"
