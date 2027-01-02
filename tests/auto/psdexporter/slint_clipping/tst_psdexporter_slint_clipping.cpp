// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The Slint exporter puts the layers clipped to an opaque (rounded) rectangle
// into a Rectangle with clip: true at that place. Above any other base they
// stay as they are and "clipping mask" is reported.
//
// zoo() compares FemtoVG renders with the Photoshop-merged Image Data of
// psd-zoo files. The other tests use PsdWriter fixtures, whose merged image is
// a placeholder: they check elements, reports and flat colours only.

#include "policyfixtures.h"
#include "renderdiff.h"
#include "slintcapture.h"

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;
namespace PD = PolicyFixtures::detail;
using ExportHint = QPsdExporterTreeItemModel::ExportHint;

namespace {

const QRect Canvas(0, 0, PF::CanvasWidth, PF::CanvasHeight);
const QRect BaseRect = PF::FeatureRect; // 50,50 100x100
const quint32 BaseId = 20;
const quint32 ClippedId = 21;

// A vector mask of straight or curved knots: preceding, anchor, leaving
using Knot = std::array<QPointF, 3>;
QByteArray vectorMask(const QList<Knot> &knots)
{
    const auto record = [](quint16 type, QByteArray body) {
        body.prepend(PD::u16(type));
        body.append(QByteArray(26 - body.size(), '\0'));
        return body;
    };
    QByteArray out = PD::u32(3) + PD::u32(0);
    out += record(6, {});
    out += record(8, PD::u16(0));
    out += record(0, PD::u16(quint16(knots.size())) + PD::u16(0xffff) + PD::u16(0));
    for (const Knot &knot : knots) {
        QByteArray body;
        for (const QPointF &p : knot)
            body += PD::pathNumber(p.y() / PF::CanvasHeight) + PD::pathNumber(p.x() / PF::CanvasWidth);
        out += record(1, body);
    }
    return out;
}

QByteArray circle(const QRectF &r)
{
    const QPointF c = r.center();
    const double a = r.width() / 2;
    const double k = a * 0.5522847498;
    return vectorMask({ { c + QPointF(-k, -a), c + QPointF(0, -a), c + QPointF(k, -a) },
                        { c + QPointF(a, -k), c + QPointF(a, 0), c + QPointF(a, k) },
                        { c + QPointF(k, a), c + QPointF(0, a), c + QPointF(-k, a) },
                        { c + QPointF(-a, k), c + QPointF(-a, 0), c + QPointF(-a, -k) } });
}

QByteArray triangle(const QRectF &r)
{
    QList<Knot> knots;
    for (const QPointF &p : { r.topLeft(), r.topRight(), r.bottomLeft() })
        knots.append({ p, p, p });
    return vectorMask(knots);
}

using Info = QHash<QByteArray, QVariant>;

PD::Layer shape(const QByteArray &mask, const QRect &rect = BaseRect, const Info &more = {})
{
    Info info {
        { "lyid", PD::layerId(BaseId) },
        { "SoCo", PD::var(PD::descriptor("null", { { "Clr ", PD::rgb(Qt::red) } })) },
        { "vmsk", mask },
    };
    info.insert(more);
    return PD::makeLayer("Base", rect, QColor(), info);
}

PD::Layer image(const QByteArray &name, const QRect &rect, const QColor &color, quint8 opacity = 255,
                Info info = {}, quint32 id = BaseId)
{
    info.insert("lyid", PD::layerId(id));
    return PD::makeLayer(name, rect, color, info, QPsdBlend::Normal, opacity);
}

// A red image at BaseRect whose alpha is what paint() leaves on a black
// 100x100 mask
template <typename Paint>
PD::Layer alphaImage(Paint paint)
{
    QImage alpha(BaseRect.size(), QImage::Format_Grayscale8);
    alpha.fill(0);
    QPainter painter(&alpha);
    painter.setRenderHint(QPainter::Antialiasing);
    paint(painter);
    painter.end();
    auto layer = image("Base", BaseRect, Qt::red);
    QByteArray plane;
    for (int y = 0; y < alpha.height(); ++y)
        plane.append(reinterpret_cast<const char *>(alpha.constScanLine(y)), alpha.width());
    layer.channels.setChannelData(QPsdChannelInfo::TransparencyMask, plane);
    return layer;
}

PD::Layer clipped(PD::Layer layer)
{
    layer.record.setClipping(QPsdLayerRecord::NonBase);
    return layer;
}

PD::Layer hidden(PD::Layer layer)
{
    layer.record.setFlags(0x0a);
    return layer;
}

// The layer clipped to "Base" in most tests: blue, all over the canvas
PD::Layer subject()
{
    return clipped(image("Subject", Canvas, Qt::blue, 255, {}, ClippedId));
}

QList<PD::Layer> group(const QList<PD::Layer> &layers)
{
    const auto divider = [](QPsdSectionDividerSetting::Type type) {
        QPsdSectionDividerSetting s;
        s.setType(type);
        s.setKey(QPsdBlend::PassThrough);
        return QVariant::fromValue(s);
    };
    QList<PD::Layer> ret { PD::makeLayer("</Layer group>", QRect(), QColor(), {
        { "lyid", PD::layerId(10) },
        { "lsct", divider(QPsdSectionDividerSetting::BoundingSectionDivider) } }) };
    ret += layers;
    ret += PD::makeLayer("Group", QRect(), QColor(), {
        { "lyid", PD::layerId(11) },
        { "lsct", divider(QPsdSectionDividerSetting::OpenFolder) } }, QPsdBlend::PassThrough);
    return ret;
}

struct Exported {
    QString slint;
    QStringList reports; // "layer: attribute"
};

// Exports to <dir>/export; hints by layer id
bool exportLayers(const QList<PD::Layer> &layers, const QString &dir, Exported *out,
                  const QHash<quint32, ExportHint> &hints = {})
{
    const QString psd = PD::write(dir, u"fixture.psd"_s, layers, PD::mergedImage(), nullptr);
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    for (int row = 0; row < model.rowCount(); ++row) {
        const QModelIndex index = model.index(row, 0, {});
        const auto it = hints.constFind(model.layerItem(index)->id());
        if (it != hints.constEnd())
            model.setLayerHint(index, *it);
    }
    auto *exporter = QPsdExporterPlugin::plugin("Slint");
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString to = dir + u"/export"_s;
    if (psd.isEmpty() || !QDir().mkpath(to) || !exporter->exportTo(&model, to, config))
        return false;
    QFile file(to + u"/MainWindow.slint"_s);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    out->slint = QString::fromUtf8(file.readAll());
    out->reports.clear();
    for (const auto &u : exporter->unsupportedAttributes())
        out->reports.append(u.layerName + u": "_s + u.attribute);
    return true;
}

struct Node {
    QString head; // the type, with the id
    QHash<QString, QString> properties;
    int parent = -1;
};

// Every element in order of appearance
QList<Node> elements(const QString &slint)
{
    QList<Node> ret;
    QList<int> open { -1 };
    static const QRegularExpression property(u"^([\\w-]+): (.*);$"_s);
    for (const QString &full : slint.split(u'\n')) {
        const QString line = full.trimmed();
        if (line.endsWith(" {"_L1)) {
            ret.append({ line.chopped(2), {}, open.last() });
            open.append(int(ret.size()) - 1);
        } else if (line == "}"_L1) {
            open.removeLast();
        } else if (const auto m = property.match(line); m.hasMatch() && open.last() >= 0) {
            ret[open.last()].properties.insert(m.captured(1), m.captured(2));
        }
    }
    return ret;
}

// The element of the Image layer name, -1 without one
int imageOf(const QList<Node> &nodes, const QString &name)
{
    for (int i = 0; i < nodes.size(); ++i) {
        if (nodes.at(i).properties.value(u"source"_s).contains(u"images/"_s + name))
            return i;
    }
    return -1;
}

// "x y width height radius" of the nearest clip around node, empty without one
QString clipAround(const QList<Node> &nodes, int node)
{
    for (int i = nodes.at(node).parent; i >= 0; i = nodes.at(i).parent) {
        const auto &p = nodes.at(i).properties;
        if (p.value(u"clip"_s) != "true"_L1)
            continue;
        QStringList ret;
        for (const char *key : { "x", "y", "width", "height", "border-radius" })
            ret.append(p.value(QLatin1StringView(key), u"0px"_s).chopped(2));
        return ret.join(u' ');
    }
    return {};
}

bool isHidden(const QList<Node> &nodes, int node)
{
    for (int i = node; i >= 0; i = nodes.at(i).parent) {
        if (nodes.at(i).properties.value(u"visible"_s) == "false"_L1)
            return true;
    }
    return false;
}

const QString SubjectReport = u"Subject: clipping mask"_s;

} // namespace

class tst_PsdExporterSlintClipping : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void zoo_data();
    void zoo();
    void base_data();
    void base();
    void hiddenBase_data();
    void hiddenBase();
    void adjustment();
    void exportedLayers();
    void exportedVisibility_data();
    void exportedVisibility();
    void rendered();
};

void tst_PsdExporterSlintClipping::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_PsdExporterSlintClipping::zoo_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor"); // of the similarity score
    QTest::addColumn<QStringList>("reports");
    // Layer 1 has no pixels
    const QStringList empty { u"Layer 1: layer image"_s };
    // Comments: the score without the clip, then the measured one
    // (slint-viewer 1.19.1, FemtoVG). Where nothing is drawn the window of the
    // viewer shows through, which is #fafafa: 5 levels off white
    QTest::newRow("clipping_mask") << u"mask/clipping_mask.psd"_s << 99.50 << empty; // 26.01 -> 100.00
    QTest::newRow("clipping_chain") << u"mask/clipping_chain.psd"_s << 99.50 << QStringList(); // 37.21 -> 100.00
    QTest::newRow("clipping_mask_chain") << u"mask/clipping_mask_chain.psd"_s << 99.50 << empty; // 50.41 -> 100.00
}

void tst_PsdExporterSlintClipping::zoo()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    QFETCH(QStringList, reports);

    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto s = SlintCapture::exportScore(psd, dir.path());
    QVERIFY2(s.exported, qPrintable(s.log));
    QCOMPARE(s.report, reports);
    const QStringList unallowed = SlintCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(), qPrintable(unallowed.join(u", "_s)));

    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const QImage truth = SlintCapture::decodeImageData(psd);
    SlintCapture::renderScore(&s, truth, dir.path(), root);
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    const int diff = RenderDiff::maxChannelDiff(truth, QImage(dir.filePath(u"render.png"_s)), false);
    if (qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT")) {
        fprintf(stderr, "SCORE\t%s\t%.2f\t%d\n", qPrintable(file), s.score, diff);
        return;
    }
    QVERIFY2(s.score >= floor, qPrintable(u"score %1 < floor %2"_s.arg(s.score).arg(floor)));
    QVERIFY2(diff <= 5, qPrintable(u"channel difference %1"_s.arg(diff)));
}

void tst_PsdExporterSlintClipping::base_data()
{
    QTest::addColumn<PD::Layer>("base");
    QTest::addColumn<QString>("clip"); // empty: not clipped, reported
    const auto row = [](const char *name, const PD::Layer &base, const QString &clip) {
        QTest::newRow(name) << base << clip;
    };
    const QString whole = u"50 50 100 100 0"_s;
    const QByteArray rect = PD::rectangleVectorMask(BaseRect);
    const QVariant fill = PD::var(PD::descriptor("null", { { "Clr ", PD::rgb(Qt::red) } }));

    row("rectangle shape", shape(rect), whole);
    row("circle shape", shape(circle(BaseRect)), u"50 50 100 100 50"_s);
    row("image", image("Base", BaseRect, Qt::red), whole);
    row("image, rounded", alphaImage([](QPainter &p) {
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::white);
            p.drawRoundedRect(QRectF(0, 0, 100, 100), 20, 20);
        }), u"50 50 100 100 20"_s);
    row("image, transparent margin", alphaImage([](QPainter &p) { p.fillRect(10, 20, 60, 50, Qt::white); }),
        u"60 70 60 50 0"_s);
    row("image, opacity", image("Base", BaseRect, Qt::red, 128), whole);

    // Irregular
    row("triangle shape", shape(triangle(BaseRect)), {});
    row("image, triangle", alphaImage([](QPainter &p) {
            QPainterPath path;
            path.addPolygon(QPolygonF({ { 0, 0 }, { 100, 0 }, { 0, 100 } }));
            p.fillPath(path, Qt::white);
        }), {});
    row("image, hole", alphaImage([](QPainter &p) {
            p.fillRect(0, 0, 100, 100, Qt::white);
            p.fillRect(50, 50, 1, 1, Qt::black);
        }), {});
    row("image, translucent", alphaImage([](QPainter &p) { p.fillRect(0, 0, 100, 100, QColor(128, 128, 128)); }), {});
    row("image without pixels", alphaImage([](QPainter &) {}), {});
    row("text-like outline", alphaImage([](QPainter &p) {
            p.fillRect(0, 0, 100, 10, Qt::white);
            p.fillRect(45, 0, 10, 100, Qt::white);
        }), {});
    // Not just the base with the clipped layers on top
    row("effect", shape(rect, BaseRect, { { "lfx2", PD::effects({ { "FrFX", PD::stroke(Qt::red, 4.0) } }) } }), {});
    row("fill opacity", image("Base", BaseRect, Qt::red, 255, { { "iOpa", QVariant::fromValue<quint8>(128) } }), {});
    row("fill opacity, shape", shape(rect, BaseRect, { { "SoCo", fill }, { "iOpa", QVariant::fromValue<quint8>(128) } }), {});
    row("not blended as a group", image("Base", BaseRect, Qt::red, 128, { { "clbl", QVariant::fromValue<quint8>(0) } }), {});
}

// Which bases clip; the clipped layer keeps its element either way
void tst_PsdExporterSlintClipping::base()
{
    QFETCH(PD::Layer, base);
    QFETCH(QString, clip);

    QTemporaryDir dir;
    Exported e;
    QVERIFY(exportLayers({ PD::pixelLayer(), base, subject() }, dir.path(), &e));
    QCOMPARE(e.reports.contains(SubjectReport), clip.isEmpty());
    const auto nodes = elements(e.slint);
    const int node = imageOf(nodes, u"subject"_s);
    QVERIFY2(node >= 0, qPrintable(e.slint));
    QCOMPARE(clipAround(nodes, node), clip);
    QVERIFY(!isHidden(nodes, node));
    // At its place on the canvas
    QPointF at;
    for (int i = node; nodes.at(i).parent >= 0; i = nodes.at(i).parent) {
        const auto &p = nodes.at(i).properties;
        at += QPointF(p.value(u"x"_s, u"0px"_s).chopped(2).toDouble(), p.value(u"y"_s, u"0px"_s).chopped(2).toDouble());
    }
    QCOMPARE(at, QPointF(0, 0));
    QCOMPARE(nodes.at(node).properties.value(u"width"_s), u"200px"_s);
}

void tst_PsdExporterSlintClipping::hiddenBase_data()
{
    QTest::addColumn<PD::Layer>("base");
    QTest::addColumn<QStringList>("reports");
    QTest::newRow("rectangle") << hidden(shape(PD::rectangleVectorMask(BaseRect))) << QStringList();
    QTest::newRow("triangle") << hidden(shape(triangle(BaseRect))) << QStringList { SubjectReport };
}

// A hidden base hides the layers clipped to it, whatever its shape, and no other
void tst_PsdExporterSlintClipping::hiddenBase()
{
    QFETCH(PD::Layer, base);
    QFETCH(QStringList, reports);
    QTemporaryDir dir;
    Exported e;
    QVERIFY(exportLayers({ PD::pixelLayer(), base, subject(), image("Above", BaseRect, Qt::green, 255, {}, 30) }, dir.path(), &e));
    QCOMPARE(e.reports, reports);
    const auto nodes = elements(e.slint);
    QVERIFY(imageOf(nodes, u"subject"_s) >= 0 && imageOf(nodes, u"above"_s) >= 0);
    QVERIFY(isHidden(nodes, imageOf(nodes, u"subject"_s)));
    QVERIFY(!isHidden(nodes, imageOf(nodes, u"above"_s)));
}

// A clipped adjustment layer draws nothing: it is reported and leaves no clip
void tst_PsdExporterSlintClipping::adjustment()
{
    const auto invert = clipped(PD::makeLayer("Invert", QRect(), QColor(), {
        { "lyid", PD::layerId(40) }, { "nvrt", QByteArray() } }));
    QTemporaryDir dir;
    Exported e;
    QVERIFY(exportLayers({ PD::pixelLayer(), image("Base", BaseRect, Qt::red, 128), invert }, dir.path(), &e));
    QCOMPARE(e.reports, QStringList { u"Invert: adjustment layer Invert"_s });
    QVERIFY2(!e.slint.contains("clip:"_L1), qPrintable(e.slint));
    QVERIFY2(e.slint.contains("opacity: 0.50"_L1), qPrintable(e.slint));
}

// The clip would not follow a base that moves at run time: reported. A clipped
// layer that moves keeps its coordinates on the canvas.
void tst_PsdExporterSlintClipping::exportedLayers()
{
    ExportHint hint;
    hint.id = u"moving"_s;
    hint.properties = { u"position"_s };
    const QList<PD::Layer> layers { PD::pixelLayer(), image("Base", BaseRect, Qt::red),
                                    clipped(image("Subject", QRect(60, 70, 120, 20), Qt::blue, 255, {}, ClippedId)) };
    QTemporaryDir dir;
    Exported e;
    QVERIFY(exportLayers(layers, dir.path(), &e, { { BaseId, hint } }));
    QCOMPARE(e.reports, QStringList { SubjectReport });
    QVERIFY(!e.slint.contains("clip: true"_L1));

    QVERIFY(exportLayers(layers, dir.path(), &e, { { ClippedId, hint } }));
    QCOMPARE(e.reports, QStringList());
    const auto nodes = elements(e.slint);
    const int node = imageOf(nodes, u"subject"_s);
    QCOMPARE(clipAround(nodes, node), u"50 50 100 100 0"_s);
    QCOMPARE(nodes.at(node).properties.value(u"x"_s), u"root.moving-x"_s);
    QVERIFY2(e.slint.contains("moving-x: 60px;"_L1), qPrintable(e.slint));
    QVERIFY2(e.slint.contains("moving-y: 70px;"_L1), qPrintable(e.slint));
}

void tst_PsdExporterSlintClipping::exportedVisibility_data()
{
    QTest::addColumn<PD::Layer>("base");
    QTest::addColumn<bool>("interactive");
    QTest::addColumn<bool>("component");
    QTest::addColumn<bool>("shown");
    const auto base = image("Base", BaseRect, Qt::red);
    QTest::newRow("hidden") << hidden(base) << false << false << false;
    QTest::newRow("shown") << base << false << false << true;
    QTest::newRow("hidden, interactive") << hidden(base) << true << false << false;
    QTest::newRow("shown, interactive") << base << true << false << true;
    QTest::newRow("hidden, shape") << hidden(shape(triangle(BaseRect))) << false << false << false;
    // The exporter writes the property of a hidden component as true
    QTest::newRow("hidden, component") << hidden(base) << false << true << true;
}

// A base that the application shows and hides takes its clipped layers along
void tst_PsdExporterSlintClipping::exportedVisibility()
{
    QFETCH(PD::Layer, base);
    QFETCH(bool, interactive);
    QFETCH(bool, component);
    QFETCH(bool, shown);
    ExportHint hint;
    hint.id = u"toggle"_s;
    hint.interactive = interactive;
    hint.properties = { u"visible"_s };
    if (component) {
        hint.type = ExportHint::Component;
        hint.componentName = u"Toggle"_s;
        hint.baseElement = ExportHint::NativeComponent::Container;
    }
    QTemporaryDir dir;
    Exported e;
    QVERIFY(exportLayers({ PD::pixelLayer(), base, subject() }, dir.path(), &e, { { BaseId, hint } }));
    QCOMPARE(e.reports, QStringList { SubjectReport });
    const auto nodes = elements(e.slint);
    const int node = imageOf(nodes, u"subject"_s);
    QVERIFY2(node >= 0, qPrintable(e.slint));
    QVERIFY2(!isHidden(nodes, node), qPrintable(e.slint));
    const int group = nodes.at(node).parent;
    QCOMPARE(nodes.at(group).properties.value(u"visible"_s), u"root.toggle-visible"_s);
    QVERIFY2(e.slint.contains(u"in-out property<bool> toggle-visible: %1;"_s.arg(shown ? u"true"_s : u"false"_s)),
             qPrintable(e.slint));

    // Both states, as the application would set them
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    for (const bool state : { false, true }) {
        QString slint = e.slint;
        slint.replace(u"toggle-visible: %1;"_s.arg(shown ? u"true"_s : u"false"_s),
                      u"toggle-visible: %1;"_s.arg(state ? u"true"_s : u"false"_s));
        QFile file(dir.filePath(u"export/MainWindow.slint"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(slint.toUtf8());
        file.close();
        const auto r = SlintCapture::render(dir.filePath(u"export"_s), dir.filePath(u"render.png"_s), root, Canvas.size());
        QVERIFY2(r.ok, qPrintable(r.log.right(2000)));
        const QColor got = QImage(dir.filePath(u"render.png"_s)).pixelColor(100, 100);
        QCOMPARE(got, state ? QColor(Qt::blue) : QColor(PF::PixelLayerColor));
    }
}

// Flat colours of a render against the compositing arithmetic
void tst_PsdExporterSlintClipping::rendered()
{
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));

    const QRect left(0, 0, 40, 200);
    const QRect circleRect(110, 10, 60, 60);
    QList<PD::Layer> layers { PD::pixelLayer(),
        // The opacity of the base fades the group as a whole
        image("Faded", QRect(10, 10, 60, 60), Qt::red, 128), clipped(image("Faded clipped", left, Qt::blue)),
        shape(circle(circleRect), circleRect), clipped(image("Round clipped", Canvas, Qt::green)),
        hidden(image("Hidden", QRect(10, 110, 60, 60), Qt::red)), clipped(image("Hidden clipped", Canvas, Qt::green)) };
    layers += group({ image("Inner", QRect(110, 110, 60, 60), Qt::red), clipped(image("Chain 1", Canvas, Qt::green)),
                      clipped(image("Chain 2", QRect(0, 0, 140, 200), Qt::blue, 128)) });

    QTemporaryDir dir;
    Exported e;
    QVERIFY(exportLayers(layers, dir.path(), &e));
    QCOMPARE(e.reports, QStringList());
    const auto r = SlintCapture::render(dir.filePath(u"export"_s), dir.filePath(u"render.png"_s), root, Canvas.size());
    QVERIFY2(r.ok, qPrintable(r.log.right(2000)));
    const QImage image(dir.filePath(u"render.png"_s));

    const double half = 128 / 255.0;
    const auto near = [&](const QPoint &at, const QColor &above, double alpha, const QColor &below = PF::PixelLayerColor) {
        const QColor got = image.pixelColor(at);
        const auto off = [&](int value, int b, int a) { return qAbs(value - (b + (a - b) * alpha)) > 2.5; };
        const bool ok = !off(got.red(), below.red(), above.red()) && !off(got.green(), below.green(), above.green())
            && !off(got.blue(), below.blue(), above.blue());
        if (!ok)
            qWarning() << at << got << "expected" << above << "at" << alpha << "over" << below;
        return ok;
    };
    const QColor none;
    QVERIFY(near({ 20, 40 }, Qt::blue, half));
    QVERIFY(near({ 60, 40 }, Qt::red, half));
    QVERIFY(near({ 5, 40 }, none, 0));
    QVERIFY(near({ 20, 75 }, none, 0));
    QVERIFY(near({ 140, 40 }, Qt::green, 1));
    QVERIFY(near({ 113, 13 }, none, 0)); // outside the circle
    QVERIFY(near({ 167, 67 }, none, 0));
    QVERIFY(near({ 40, 140 }, none, 0)); // below the hidden base
    QVERIFY(near({ 125, 140 }, Qt::blue, half, Qt::green));
    QVERIFY(near({ 155, 140 }, Qt::green, 1));
    QVERIFY(near({ 155, 105 }, none, 0));
    QVERIFY(near({ 175, 140 }, none, 0));
}

QTEST_MAIN(tst_PsdExporterSlintClipping)
#include "tst_psdexporter_slint_clipping.moc"
