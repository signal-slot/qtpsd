// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdblend.h>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QColor>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <array>
#include <functional>
#include <optional>

#include "fluttercapture.h"

using namespace Qt::StringLiterals;

// The Flutter exporter's own widgets (PsdNativeBlend, PsdLayerEffect,
// PsdClipGroup, PsdClipped, PsdMaskGroup, PsdMaskApply) paint their child
// between canvas.saveLayer() and restore(). Opacity, ColorFiltered and
// ImageFiltered create a compositing layer, which ends that canvas: below
// such a widget their content misses the blend, opacity, clip or mask.
//
// structure*() and opacity*() check that no export nests them that way. The
// render tests capture the exporter's widget classes (and three exports) with
// Flutter; their expected colours are computed here from the W3C / Photoshop
// blend formulas and the layer attributes and pixels qtpsd decodes from the
// Photoshop-authored psd-zoo files. They are skipped without a Flutter SDK.
class tst_FlutterSaveLayerChildren : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void structure_data();
    void structure();
    void structureOfCategory_data();
    void structureOfCategory();
    void opacityInBlendedGroup();
    void opacityOfClipBase();
    void opacityInComponent();
    void renderWidgets_data();
    void renderWidgets();
    void renderExports_data();
    void renderExports();

private:
    using Change = std::function<void(QPsdExporterTreeItemModel &)>;
    QString exportPsd(const QString &file, const QString &outDir, const Change &change = {});
    void prepareCaptures();

    QString m_zoo;
    QTemporaryDir m_out;
    FlutterCapture::Batch m_batch;
};

using Rgb = std::array<double, 3>;

static const Rgb backdrop = { 200, 100, 50 };
static const Rgb green = { 0, 200, 0 };
static const Rgb blue = { 64, 128, 255 };

static Rgb combine(const Rgb &a, const Rgb &b, const std::function<double(double, double)> &f)
{
    Rgb r;
    for (int i = 0; i < 3; ++i)
        r[i] = f(a[i] / 255, b[i] / 255) * 255;
    return r;
}

static Rgb multiply(const Rgb &below, const Rgb &above)
{
    return combine(below, above, [](double b, double s) { return b * s; });
}

static Rgb difference(const Rgb &below, const Rgb &above)
{
    return combine(below, above, [](double b, double s) { return qAbs(b - s); });
}

static Rgb overlay(const Rgb &below, const Rgb &above)
{
    return combine(below, above, [](double b, double s) {
        return b <= 0.5 ? 2 * b * s : 1 - 2 * (1 - b) * (1 - s);
    });
}

// above at the given alpha over below
static Rgb mix(const Rgb &below, const Rgb &above, double alpha)
{
    return combine(below, above, [alpha](double b, double s) { return b + alpha * (s - b); });
}

static Rgb rgb(const QColor &c)
{
    return { double(c.red()), double(c.green()), double(c.blue()) };
}

static QString text(const Rgb &c)
{
    return u"(%1, %2, %3)"_s.arg(qRound(c[0])).arg(qRound(c[1])).arg(qRound(c[2]));
}

// The pixel over white, as the captures are compared with Image Data
static Rgb pixel(const QImage &image, const QPoint &p)
{
    const QColor c = image.pixelColor(p);
    return mix({ 255, 255, 255 }, rgb(c), c.alphaF());
}

static bool close(const Rgb &a, const Rgb &b)
{
    for (int i = 0; i < 3; ++i) {
        if (qAbs(a[i] - b[i]) > 2)
            return false;
    }
    return true;
}

static QString readFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll()).replace("\r\n"_L1, "\n"_L1);
}

// What build() returns: the widget tree without the helper classes below it
static QString widgetTree(const QString &dart)
{
    const qsizetype begin = dart.indexOf("return "_L1);
    const qsizetype end = dart.indexOf("\n  }\n}"_L1, begin);
    return begin < 0 || end < 0 ? QString() : dart.mid(begin, end - begin);
}

struct Nesting {
    QStringList escaping;   // "PsdNativeBlend > ... > ColorFiltered"
    int layerEffects = 0;   // PsdLayerEffects below a saveLayer widget
    bool valid = false;     // balanced and not empty
};

static Nesting nesting(const QString &tree)
{
    static const QStringList saveLayer = {
        u"PsdNativeBlend"_s, u"PsdLayerEffect"_s, u"PsdClipGroup"_s,
        u"PsdClipped"_s, u"PsdMaskGroup"_s, u"PsdMaskApply"_s,
        u"PsdAdjustment"_s, u"PsdBlend"_s, u"PsdCameraRaw"_s,
        u"PsdBevel"_s,
    };
    static const QStringList compositing = {
        u"Opacity"_s, u"ColorFiltered"_s, u"ImageFiltered"_s,
    };
    // a string, a call or a closing parenthesis
    static const QRegularExpression token(uR"("(?:[^"\\]|\\.)*"|([A-Za-z_.]*)\(|\))"_s);
    Nesting result;
    QStringList open;
    bool any = false;
    for (auto it = token.globalMatch(tree); it.hasNext();) {
        const auto m = it.next();
        const QString all = m.captured(0);
        if (all.startsWith(u'"'))
            continue;
        if (all == ")"_L1) {
            if (open.isEmpty())
                return result;
            open.removeLast();
            continue;
        }
        any = true;
        const QString type = m.captured(1);
        for (qsizetype i = 0; i < open.size(); ++i) {
            if (!saveLayer.contains(open.at(i)))
                continue;
            if (compositing.contains(type))
                result.escaping.append(QStringList(open.mid(i) << type).join(" > "_L1));
            else if (type == "PsdLayerEffect"_L1)
                ++result.layerEffects;
            break;
        }
        open.append(type);
    }
    result.valid = any && open.isEmpty();
    return result;
}

static QPsdAbstractLayerItem *findItem(QPsdExporterTreeItemModel &model,
                                       const std::function<bool(const QPsdAbstractLayerItem *)> &accept,
                                       QModelIndex *found = nullptr, const QModelIndex &parent = {})
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && accept(item)) {
            if (found)
                *found = index;
            return const_cast<QPsdAbstractLayerItem *>(item);
        }
        if (auto *child = findItem(model, accept, found, index))
            return child;
    }
    return nullptr;
}

static QPsdAbstractLayerItem *findAsset(QPsdExporterTreeItemModel &model, const QString &name, QModelIndex *found = nullptr)
{
    return findItem(model, [name](const QPsdAbstractLayerItem *item) {
        return item->type() == QPsdAbstractLayerItem::Image
            && item->name().compare(name, Qt::CaseInsensitive) == 0;
    }, found);
}

void tst_FlutterSaveLayerChildren::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/effect/drop_shadow.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

// Returns the exported main_window.dart, or an empty string
QString tst_FlutterSaveLayerChildren::exportPsd(const QString &file, const QString &outDir, const Change &change)
{
    if (!QFileInfo::exists(m_zoo + "/" + file) || !QDir().mkpath(outDir))
        return {};
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + file);
    if (change)
        change(model);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, outDir, config))
        return {};
    const QString dart = outDir + "/main_window.dart";
    return QFileInfo::exists(dart) ? dart : QString();
}

void tst_FlutterSaveLayerChildren::structure_data()
{
    // The exports with an effect filter below a saveLayer widget
    QTest::addColumn<QString>("file");
    for (const char *file : {
             "effect/color_overlay_blendmode.psd", "effect/combined_3.psd", "effect/drop_shadow.psd",
             "effect/drop_shadow_knockout.psd", "effect/drop_shadow_noise.psd", "effect/drop_shadow_spread.psd",
             "effect/global_light.psd", "effect/multiple_effects.psd", "effect/multiple_styled_layers.psd",
             "effect/scaled.psd", "layer_comp/appearance.psd" }) {
        QTest::newRow(file) << QString::fromLatin1(file);
    }
}

void tst_FlutterSaveLayerChildren::structure()
{
    QFETCH(QString, file);
    QTemporaryDir dir;
    const QString path = exportPsd(file, dir.path());
    QVERIFY(!path.isEmpty());
    const QString dart = readFile(path);
    const Nesting n = nesting(widgetTree(dart));
    QVERIFY2(n.valid, qPrintable(dart));
    QVERIFY2(n.escaping.isEmpty(), qPrintable(n.escaping.join(u'\n')));
    // The filters are still there, as saveLayers of the same canvas
    QVERIFY2(n.layerEffects > 0, qPrintable(dart));
    QVERIFY(dart.contains("class PsdLayerEffect extends SingleChildRenderObjectWidget"_L1));
    QVERIFY(dart.contains("import 'dart:ui' as ui;"_L1));
    QVERIFY(dart.contains("import 'package:flutter/rendering.dart';"_L1));
}

void tst_FlutterSaveLayerChildren::structureOfCategory_data()
{
    QTest::addColumn<QString>("category");
    for (const char *category : { "bevel", "effect", "blend_mode", "group", "mask", "layer_comp" })
        QTest::newRow(category) << QString::fromLatin1(category);
}

// The same for every file of the categories with blends, clips and masks
void tst_FlutterSaveLayerChildren::structureOfCategory()
{
    QFETCH(QString, category);
    const QStringList files = QDir(m_zoo + "/" + category).entryList({ "*.psd" }, QDir::Files, QDir::Name);
    QVERIFY(!files.isEmpty());
    for (const QString &file : files) {
        QTemporaryDir dir;
        const QString path = exportPsd(category + "/" + file, dir.path());
        QVERIFY2(!path.isEmpty(), qPrintable(file));
        const Nesting n = nesting(widgetTree(readFile(path)));
        QVERIFY2(n.valid, qPrintable(file));
        QVERIFY2(n.escaping.isEmpty(), qPrintable(file + u": "_s + n.escaping.join(u'\n')));
    }
}

static void halfContent(QPsdExporterTreeItemModel &model)
{
    auto *item = findAsset(model, u"Content"_s);
    QVERIFY(item);
    item->setOpacity(0.5);
}

static void halfClipBase(QPsdExporterTreeItemModel &model)
{
    auto *item = findAsset(model, u"Base Layer"_s);
    QVERIFY(item);
    item->setOpacity(0.5);
}

// A layer's Difference blend around its colour overlay
static void differenceOverlay(QPsdExporterTreeItemModel &model)
{
    auto *item = findItem(model, [](const QPsdAbstractLayerItem *i) { return !i->effects().isEmpty(); });
    QVERIFY(item);
    QPsdLayerRecord record = item->record();
    record.setBlendMode(QPsdBlend::Difference);
    item->setRecord(record);
}

// A layer with opacity in a group that blends
void tst_FlutterSaveLayerChildren::opacityInBlendedGroup()
{
    QTemporaryDir dir;
    const QString path = exportPsd(u"group/blend_multiply.psd"_s, dir.path(), halfContent);
    QVERIFY(!path.isEmpty());
    const QString dart = readFile(path);
    const Nesting n = nesting(widgetTree(dart));
    QVERIFY(n.valid);
    QVERIFY2(n.escaping.isEmpty(), qPrintable(n.escaping.join(u'\n')));
    QCOMPARE(n.layerEffects, 1);
    QVERIFY(widgetTree(dart).contains("opacity: 0.5,"_L1));
    QVERIFY(dart.contains("import 'dart:ui' as ui;"_L1));
}

// The base of a clipping group carries its own opacity inside PsdClipGroup
void tst_FlutterSaveLayerChildren::opacityOfClipBase()
{
    QTemporaryDir dir;
    const QString path = exportPsd(u"mask/clipping_mask.psd"_s, dir.path(), halfClipBase);
    QVERIFY(!path.isEmpty());
    const QString dart = readFile(path);
    const Nesting n = nesting(widgetTree(dart));
    QVERIFY(n.valid);
    QVERIFY2(n.escaping.isEmpty(), qPrintable(n.escaping.join(u'\n')));
    QCOMPARE(n.layerEffects, 1);
    QVERIFY(widgetTree(dart).contains("opacity: 0.5,"_L1));
}

// A component is a file of its own and may be placed below any widget
void tst_FlutterSaveLayerChildren::opacityInComponent()
{
    QTemporaryDir dir;
    const QString path = exportPsd(u"group/blend_multiply.psd"_s, dir.path(), [](QPsdExporterTreeItemModel &model) {
        halfContent(model);
        QModelIndex folder;
        QVERIFY(findItem(model, [](const QPsdAbstractLayerItem *i) { return i->type() == QPsdAbstractLayerItem::Folder; }, &folder));
        QPsdExporterTreeItemModel::ExportHint hint;
        hint.type = QPsdExporterTreeItemModel::ExportHint::Component;
        hint.componentName = u"BlendGroup"_s;
        model.setLayerHint(folder, hint);
    });
    QVERIFY(!path.isEmpty());
    // The helper class and what it needs are in both files
    for (const char *file : { "/main_window.dart", "/blend_group.dart" }) {
        const QString dart = readFile(dir.path() + QLatin1StringView(file));
        QVERIFY2(!dart.isEmpty(), file);
        QVERIFY(!widgetTree(dart).contains("Opacity("_L1));
        QVERIFY(dart.contains("class PsdLayerEffect extends"_L1));
        QVERIFY(dart.contains("import 'dart:ui' as ui;"_L1));
        QVERIFY(dart.contains("import 'package:flutter/rendering.dart';"_L1));
    }
    QVERIFY(widgetTree(readFile(dir.path() + "/blend_group.dart")).contains("PsdLayerEffect("_L1));
}

// One 60 x 60 cell of the scene: the backdrop with a widget in the 40 x 40
// box in its middle, built from the classes of three exports (fx, clip, mask)
struct Cell {
    const char *name;
    QString widget;
    QPoint at;          // sampled in the cell
    Rgb expected;
};

static const QList<Cell> &cells()
{
    static const QPoint centre(30, 30);
    static const QPoint corner(11, 11); // in the box, outside the disc
    static const QString disc = u"Container(decoration: const BoxDecoration(color: Color(0xFF00C800), shape: BoxShape.circle))"_s;
    static const auto fill = [](const QString &child) { return u"Positioned.fill(child: %1)"_s.arg(child); };
    static const auto stack = [](const QStringList &children) {
        return u"Stack(clipBehavior: Clip.none, children: [%1])"_s.arg(children.join(", "_L1));
    };
    static const auto blend = [](const char *mode, const QString &child) {
        return u"fx.PsdNativeBlend(blendMode: BlendMode.%1, child: %2)"_s.arg(QLatin1StringView(mode), child);
    };
    static const auto effect = [](const char *args, const QString &child) {
        return u"fx.PsdLayerEffect(%1, child: %2)"_s.arg(QLatin1StringView(args), child);
    };
    static const char *blueFilter = "colorFilter: const ColorFilter.mode(Color(0xFF4080FF), BlendMode.srcATop)";
    static const char *blur = "imageFilter: ui.ImageFilter.blur(sigmaX: 1, sigmaY: 1, tileMode: TileMode.decal)";
    static const char *half = "opacity: 0.5";
    static const QString bar = stack({ u"Positioned(left: -8, top: 10, width: 6, height: 20, child: Container(color: const Color(0xFF00C800)))"_s });
    static const QPoint outside(5, 30); // in the bar, outside the box

    static const QString isolatedOverlay = blend("srcOver", stack({
        fill(effect("colorFilter: const ColorFilter.mode(Color(0xFF4080FF), BlendMode.overlay)", disc)),
        fill(blend("dstIn", disc)) }));
    static const auto clipped = [](const QString &child) {
        return u"clip.PsdClipGroup(child: %1)"_s.arg(stack({ fill(disc), fill(u"clip.PsdClipped(child: %1)"_s.arg(child)) }));
    };
    static const auto masked = [](const QString &child) {
        return u"mask.PsdMaskGroup(child: %1)"_s.arg(stack({ fill(child),
            fill(u"mask.PsdMaskApply(child: Container(color: const Color(0x80000000)))"_s) }));
    };
    static const double maskAlpha = 128 / 255.0;

    static const QList<Cell> list = {
        { "multiply around a colour overlay", blend("multiply", effect(blueFilter, disc)), centre, multiply(backdrop, blue) },
        { "multiply around a colour overlay, corner", blend("multiply", effect(blueFilter, disc)), corner, backdrop },
        { "opacity around a colour overlay", effect(half, effect(blueFilter, disc)), centre, mix(backdrop, blue, 0.5) },
        { "multiply around opacity", blend("multiply", effect(half, disc)), centre, mix(backdrop, multiply(backdrop, green), 0.5) },
        { "multiply around a blur", blend("multiply", effect(blur, disc)), centre, multiply(backdrop, green) },
        { "overlay-mode colour overlay", isolatedOverlay, centre, overlay(green, blue) },
        { "overlay-mode colour overlay, corner", isolatedOverlay, corner, backdrop },
        { "clip around opacity", clipped(effect(half, u"Container(color: const Color(0xFF4080FF))"_s)), centre, mix(green, blue, 0.5) },
        { "clip around opacity, corner", clipped(effect(half, u"Container(color: const Color(0xFF4080FF))"_s)), corner, backdrop },
        { "mask around a colour overlay", masked(effect(blueFilter, disc)), centre, mix(backdrop, blue, maskAlpha) },
        { "mask around opacity", masked(effect(half, disc)), centre, mix(backdrop, green, maskAlpha / 2) },
        { "multiply around content outside the box", blend("multiply", bar), outside, multiply(backdrop, green) },
        { "opacity around content outside the box", effect(half, bar), outside, mix(backdrop, green, 0.5) },
    };
    return list;
}

static const char sceneKey[] = "scene";
static const char overlayKey[] = "difference around a colour overlay";
static const char groupKey[] = "opacity in a multiply group";
static const char clipKey[] = "opacity of a clip base";

void tst_FlutterSaveLayerChildren::prepareCaptures()
{
    if (m_batch.isPrepared())
        return;
    m_batch.add(QLatin1StringView(sceneKey), [this]() -> QString {
        const QString dir = m_out.filePath("scene");
        // The widget classes are the ones the exporter writes
        if (exportPsd(u"effect/drop_shadow.psd"_s, dir + "/fx").isEmpty()
            || exportPsd(u"mask/clipping_mask.psd"_s, dir + "/clip").isEmpty()
            || exportPsd(u"mask/multiple_masks.psd"_s, dir + "/mask").isEmpty())
            return {};
        QString children;
        for (qsizetype i = 0; i < cells().size(); ++i) {
            children += u"      Positioned(left: %1, top: 0, width: 60, height: 60, child: Stack(children: [\n"
                         "        Container(color: const Color(0xFFC86432)),\n"
                         "        Positioned(left: 10, top: 10, width: 40, height: 40, child: %2),\n"
                         "      ])),\n"_s.arg(i * 60).arg(cells().at(i).widget);
        }
        QFile f(dir + "/main_window.dart");
        if (!f.open(QIODevice::WriteOnly))
            return {};
        f.write(u"import 'dart:ui' as ui;\n"
                 "import 'package:flutter/material.dart';\n"
                 "import './fx/main_window.dart' as fx;\n"
                 "import './clip/main_window.dart' as clip;\n"
                 "import './mask/main_window.dart' as mask;\n\n"
                 "class MainWindow extends StatelessWidget {\n"
                 "  const MainWindow({super.key});\n\n"
                 "  @override\n"
                 "  Widget build(BuildContext context) {\n"
                 "    return SizedBox(width: %1, height: 60, child: Stack(children: [\n%2    ]));\n"
                 "  }\n}\n"_s.arg(cells().size() * 60).arg(children).toUtf8());
        return f.fileName();
    });
    m_batch.add(QLatin1StringView(overlayKey), [this] {
        return exportPsd(u"effect/color_overlay.psd"_s, m_out.filePath("overlay"), differenceOverlay);
    });
    m_batch.add(QLatin1StringView(groupKey), [this] {
        return exportPsd(u"group/blend_multiply.psd"_s, m_out.filePath("group"), halfContent);
    });
    m_batch.add(QLatin1StringView(clipKey), [this] {
        return exportPsd(u"mask/clipping_mask.psd"_s, m_out.filePath("clip"), halfClipBase);
    });
    m_batch.prepare(QStringLiteral(PROJECT_ROOT));
}

#define LOAD_CAPTURE(image, key) \
    if (FlutterCapture::flutterExecutable().isEmpty()) \
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)"); \
    prepareCaptures(); \
    const FlutterCapture::Result c = m_batch.result(key); \
    QVERIFY2(c.exported, "export failed"); \
    if (c.timedOut) \
        QFAIL(qPrintable(c.log)); \
    /* Generated code that does not compile is a defect, not a missing tool */ \
    if (c.log.contains("Error: "_L1) && c.log.contains(".dart:"_L1)) \
        QFAIL(qPrintable(c.log.right(4000))); \
    if (!c.ok) \
        QSKIP(qPrintable("Flutter capture failed: " + c.log.right(2000))); \
    const QImage image(c.png); \
    QVERIFY(!image.isNull())

void tst_FlutterSaveLayerChildren::renderWidgets_data()
{
    QTest::addColumn<int>("cell");
    for (qsizetype i = 0; i < cells().size(); ++i)
        QTest::newRow(cells().at(i).name) << int(i);
}

void tst_FlutterSaveLayerChildren::renderWidgets()
{
    QFETCH(int, cell);
    LOAD_CAPTURE(image, QLatin1StringView(sceneKey));
    const Cell &row = cells().at(cell);
    const Rgb actual = pixel(image, row.at + QPoint(cell * 60, 0));
    if (qEnvironmentVariableIsSet("QTPSD_SAVELAYER_REPORT"))
        qInfo().noquote() << "COLOR" << row.name << text(actual) << "expected" << text(row.expected);
    QVERIFY2(close(actual, row.expected), qPrintable(text(actual) + u", expected "_s + text(row.expected)));
}

void tst_FlutterSaveLayerChildren::renderExports_data()
{
    QTest::addColumn<QString>("key");
    for (const char *key : { overlayKey, groupKey, clipKey })
        QTest::newRow(key) << QString::fromLatin1(key);
}

// The exports themselves, with one decoded attribute changed
void tst_FlutterSaveLayerChildren::renderExports()
{
    QFETCH(QString, key);
    LOAD_CAPTURE(image, key);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    const auto load = [&](const char *file) { model.load(m_zoo + "/" + QLatin1StringView(file)); };
    const auto colorAt = [](const QPsdAbstractLayerItem *item, const QPoint &p) {
        return rgb(item->image().pixelColor(p - item->rect().topLeft()));
    };

    QPoint at;
    Rgb expected;
    if (key == QLatin1StringView(overlayKey)) {
        load("effect/color_overlay.psd");
        const auto *layer = findItem(model, [](const QPsdAbstractLayerItem *i) { return !i->effects().isEmpty(); });
        const auto *background = findAsset(model, u"Background"_s);
        QVERIFY(layer && background);
        std::optional<QPsdSofiEffect> sofi;
        for (const auto &e : layer->effects()) {
            if (e.metaType() == QMetaType::fromType<QPsdSofiEffect>())
                sofi = e.value<QPsdSofiEffect>();
        }
        QVERIFY(sofi);
        QCOMPARE(int(sofi->blendMode()), int(QPsdBlend::Normal));
        at = layer->rect().center();
        const Rgb content = mix(colorAt(layer, at), rgb(QColor(sofi->nativeColor())), sofi->opacity());
        expected = difference(colorAt(background, at), content);
    } else if (key == QLatin1StringView(groupKey)) {
        load("group/blend_multiply.psd");
        const auto *layer = findAsset(model, u"Content"_s);
        const auto *below = findItem(model, [](const QPsdAbstractLayerItem *i) {
            return i->type() == QPsdAbstractLayerItem::Image && i->name() != "Content"_L1; });
        QVERIFY(layer && below);
        at = layer->rect().center();
        expected = mix(colorAt(below, at), multiply(colorAt(below, at), colorAt(layer, at)), 0.5);
    } else {
        load("mask/clipping_mask.psd");
        const auto *base = findAsset(model, u"Base Layer"_s);
        const auto *clipped = findAsset(model, u"Clipped Layer"_s);
        QVERIFY(base && clipped);
        at = base->rect().center();
        // The clipped layer keeps the base's alpha
        expected = mix({ 255, 255, 255 }, colorAt(clipped, at), 0.5);
    }
    const Rgb actual = pixel(image, at);
    if (qEnvironmentVariableIsSet("QTPSD_SAVELAYER_REPORT"))
        qInfo().noquote() << "COLOR" << key << text(actual) << "expected" << text(expected);
    QVERIFY2(close(actual, expected), qPrintable(text(actual) + u", expected "_s + text(expected)));
}

QTEST_MAIN(tst_FlutterSaveLayerChildren)
#include "tst_psdexporter_flutter_savelayer_children.moc"
