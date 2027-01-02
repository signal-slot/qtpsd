// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include "policyfixtures.h"
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

#include <functional>
#include <memory>

using namespace Qt::StringLiterals;

// Exports psd-zoo files through the LVGL plugin into the build tree and
// checks that nothing is baked (owner, 2026-12-23: what LVGL cannot express
// stays unsupported): blend modes other than Multiply, Linear Dodge,
// Subtract and Difference and the exact multi-pass forms of Screen, Linear
// Burn, Hard Light, Overlay, Darken and Lighten, other group blend modes, adjustment layers, clipping
// to a base whose alpha is not its box and effects LVGL does not draw keep the layer's own native object, are
// left out and reported as "layer name + attribute". No image is cut from
// the Photoshop-merged composite (no *_baked.png, no merged.png), an
// adjustment layer emits nothing, and the four native blend modes stay native.

namespace {

struct Document {
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
};

std::unique_ptr<Document> load(const QString &file)
{
    auto doc = std::make_unique<Document>();
    doc->model.setSourceModel(&doc->gui);
    doc->model.load(QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file));
    return doc;
}

// A minimal reader for the generated main_screen.c: one block per object
struct Object {
    QString var;
    QString type;   // lv_obj, lv_image, lv_label, lv_button
    QString parent; // parent variable ("root" at top level)
    QPoint pos;
    QSize size;
    QString src;    // file name below images/
    QString blendMode;
    bool hidden = false;
    bool hasOpacity = false;
};

class LvglSource
{
public:
    bool parse(const QString &path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
            return false;
        code = QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
        static const QRegularExpression create(uR"re(lv_obj_t \* (\w+) = (lv_\w+)_create\((\w+)\);)re"_s);
        static const QRegularExpression pos(uR"re(lv_obj_set_pos\((\w+), (-?\d+), (-?\d+)\);)re"_s);
        static const QRegularExpression size(uR"re(lv_obj_set_size\((\w+), (-?\d+), (-?\d+)\);)re"_s);
        static const QRegularExpression src(u"lv_image_set_src\\((\\w+), \"A:images/([^\"]+)\"\\);"_s);
        static const QRegularExpression blend(uR"re(lv_obj_set_style_blend_mode\((\w+), (\w+), 0\);)re"_s);
        static const QRegularExpression opa(uR"re(lv_obj_set_style_opa(_layered)?\((\w+), )re"_s);
        static const QRegularExpression hidden(uR"re(lv_obj_add_flag\((\w+), LV_OBJ_FLAG_HIDDEN\);)re"_s);
        for (const QString &raw : code.split(u'\n')) {
            const QString line = raw.trimmed();
            if (auto m = create.match(line); m.hasMatch()) {
                Object o;
                o.var = m.captured(1);
                o.type = m.captured(2);
                o.parent = m.captured(3);
                index.insert(o.var, objects.size());
                objects.append(o);
            } else if (auto m = pos.match(line); m.hasMatch()) {
                if (auto *o = find(m.captured(1)))
                    o->pos = QPoint(m.captured(2).toInt(), m.captured(3).toInt());
            } else if (auto m = size.match(line); m.hasMatch()) {
                if (auto *o = find(m.captured(1)))
                    o->size = QSize(m.captured(2).toInt(), m.captured(3).toInt());
            } else if (auto m = src.match(line); m.hasMatch()) {
                if (auto *o = find(m.captured(1)))
                    o->src = m.captured(2);
            } else if (auto m = blend.match(line); m.hasMatch()) {
                if (auto *o = find(m.captured(1)))
                    o->blendMode = m.captured(2);
            } else if (auto m = opa.match(line); m.hasMatch()) {
                if (auto *o = find(m.captured(2)))
                    o->hasOpacity = true;
            } else if (auto m = hidden.match(line); m.hasMatch()) {
                if (auto *o = find(m.captured(1)))
                    o->hidden = true;
            }
        }
        return !objects.isEmpty() || code.contains("lv_obj_t * root"_L1);
    }

    Object *find(const QString &var)
    {
        const auto it = index.constFind(var);
        return it == index.constEnd() ? nullptr : &objects[*it];
    }
    const Object *find(const QString &var) const
    {
        const auto it = index.constFind(var);
        return it == index.constEnd() ? nullptr : &objects.at(*it);
    }

    // Canvas rect of an object (positions are relative to the parent object)
    QRect absoluteRect(const Object &o) const
    {
        QPoint p = o.pos;
        for (const Object *parent = find(o.parent); parent; parent = find(parent->parent))
            p += parent->pos;
        return QRect(p, o.size);
    }

    bool hiddenInTree(const Object &o) const
    {
        for (const Object *n = &o; n; n = find(n->parent)) {
            if (n->hidden)
                return true;
        }
        return false;
    }

    QString code;
    QList<Object> objects;
    QHash<QString, qsizetype> index;
};

bool visibleInModel(const QPsdExporterTreeItemModel &model, QModelIndex index)
{
    for (; index.isValid(); index = index.parent()) {
        const auto *item = model.layerItem(index);
        if (!item || !item->isVisible() || !model.layerHint(index).visible)
            return false;
    }
    return true;
}

} // namespace

class tst_PsdExporterLvglBake : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void exportBaked_data();
    void exportBaked();
    void nativeBlendModes_data();
    void nativeBlendModes();
    void policyFixtures_data();
    void policyFixtures();
    void clipRectBase_data();
    void clipRectBase();
    void radialClarity();
    void radialClarityFallback_data();
    void radialClarityFallback();

private:
    // Exports file into the build tree and parses main_screen.c
    bool exportFile(const QString &file, const QPsdExporterTreeItemModel &model, QDir *dir, LvglSource *source);

    QPsdExporterPlugin *plugin = nullptr;
};

void tst_PsdExporterLvglBake::initTestCase()
{
    plugin = QPsdExporterPlugin::plugin("LVGL");
    QVERIFY2(plugin, "LVGL exporter plugin not found");
    QVERIFY2(QFile::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/blend_mode/overlay.psd"_L1)),
             "psd-zoo submodule is not checked out");
}

bool tst_PsdExporterLvglBake::exportFile(const QString &file, const QPsdExporterTreeItemModel &model,
                                         QDir *dir, LvglSource *source)
{
    QString stem = file;
    stem.chop(4);
    const QString path = QCoreApplication::applicationDirPath() + "/lvgl_bake_exports/"_L1 + stem;
    QDir(path).removeRecursively();
    if (!QDir().mkpath(path))
        return false;
    *dir = QDir(path);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!plugin->exportTo(&model, path, config))
        return false;
    return source->parse(dir->filePath(u"main_screen.c"_s));
}

void tst_PsdExporterLvglBake::exportBaked_data()
{
    QTest::addColumn<QString>("file");
    // Start of an attribute some layer of the file must report (empty: none)
    QTest::addColumn<QString>("reported");

    const char *blendModes[] = {
        "color", "colorburn", "colordodge", "darkercolor", "dissolve", "divide",
        "exclusion", "hardmix", "hue", "lightercolor",
        "linearlight", "luminosity", "pinlight",
        "saturation", "softlight", "vividlight",
    };
    for (const char *mode : blendModes) {
        const QString file = u"blend_mode/%1.psd"_s.arg(QLatin1StringView(mode));
        QTest::newRow(qPrintable(file)) << file << u"blend mode "_s;
    }
    // Not drawn exactly: Clarity/Dehaze looks at neighbours, Grain has no
    // native form, and the clipped Brightness/Contrast is only approximated
    for (const char *adjustment : { "clipped", "clarity_dehaze_max", "dehaze_positive", "grain" }) {
        const QString file = u"adjustment/%1.psd"_s.arg(QLatin1StringView(adjustment));
        QTest::newRow(qPrintable(file)) << file << u"adjustment layer "_s;
    }
    // Drawn exactly on the covered colours as LVGL blend-mode overlays
    // fitted on them (outputAdjustment), so not reported
    const char *exactAdjustments[] = {
        "black_white", "brightness", "brightness_legacy", "exposure", "threshold",
        "posterize", "levels_perchannel", "gradient_map_custom", "with_mask", "gradient_map",
    };
    for (const char *adjustment : exactAdjustments) {
        const QString file = u"adjustment/%1.psd"_s.arg(QLatin1StringView(adjustment));
        QTest::newRow(qPrintable(file)) << file << QString();
    }
    // Drawn exactly as LVGL blend-mode passes over the layer (appendBlendRecipe),
    // Overlay, Darken and Lighten over a copy of the backdrop
    for (const char *mode : { "hardlight", "linearburn", "screen", "overlay", "opacity_fill_blend_combined",
                              "darken", "lighten" }) {
        const QString file = u"blend_mode/%1.psd"_s.arg(QLatin1StringView(mode));
        QTest::newRow(qPrintable(file)) << file << QString();
    }
    QTest::newRow("group/nested_groups_blend") << u"group/nested_groups_blend.psd"_s << QString();
    // An Overlay color overlay on a one-color layer: a recolor in the blended color
    QTest::newRow("effect/color_overlay_blendmode") << u"effect/color_overlay_blendmode.psd"_s << QString();
    QTest::newRow("effect/stroke_inside") << u"effect/stroke_inside.psd"_s << QString();
    QTest::newRow("effect/satin") << u"effect/satin.psd"_s << QString();
    QTest::newRow("effect/inner_glow_center") << u"effect/inner_glow_center.psd"_s << QString();
    // Native features stay native and are not reported
    QTest::newRow("mask/mask") << u"mask/mask.psd"_s << QString();
    QTest::newRow("effect/color_overlay") << u"effect/color_overlay.psd"_s << QString();
    QTest::newRow("effect/gradient_overlay") << u"effect/gradient_overlay.psd"_s << QString();
    QTest::newRow("group/blend_normal") << u"group/blend_normal.psd"_s << QString();
    QTest::newRow("group/blend_multiply") << u"group/blend_multiply.psd"_s << QString();
    // A Multiply group: a native LVGL blend mode on the group container
    QTest::newRow("group/blend_mode") << u"group/blend_mode.psd"_s << QString();
    // Invert: drawn exactly as a DIFFERENCE overlay (outputAdjustment)
    QTest::newRow("adjustment/invert") << u"adjustment/invert.psd"_s << QString();
    // Clipped to opaque rectangular image layers: clipped natively (clipRectBase)
    QTest::newRow("mask/clipping_mask") << u"mask/clipping_mask.psd"_s << QString();
    QTest::newRow("mask/clipping_chain") << u"mask/clipping_chain.psd"_s << QString();
    QTest::newRow("mask/clipping_mask_chain") << u"mask/clipping_mask_chain.psd"_s << QString();
}

void tst_PsdExporterLvglBake::exportBaked()
{
    QFETCH(QString, file);
    QFETCH(QString, reported);

    auto doc = load(file);
    const auto &model = doc->model;
    QVERIFY2(model.rowCount() > 0, "document has no layers");

    QDir dir;
    LvglSource source;
    QVERIFY(exportFile(file, model, &dir, &source));

    // Nothing is cut from the merged composite
    QVERIFY(!QFile::exists(dir.filePath(u"images/merged.png"_s)));
    QVERIFY(!source.code.contains("merged.png"_L1));
    QVERIFY(!source.code.contains("_baked"_L1));
    const auto baked = QDir(dir.filePath(u"images"_s)).entryList({ u"*_baked*"_s }, QDir::Files);
    QVERIFY2(baked.isEmpty(), qPrintable(baked.join(u", "_s)));

    int nativeObjects = 0;
    for (const Object &o : std::as_const(source.objects)) {
        if (!source.hiddenInTree(o))
            ++nativeObjects;
    }

    // Every visible layer keeps a native object; adjustment layers are
    // reported, unless drawn exactly as blend-mode overlays (Invert, ...)
    QStringList layerNames;
    QStringList adjustments;
    QStringList exactKinds; // kinds outputAdjustment may draw exactly
    int nativeLeaves = 0;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int r = 0; r < model.rowCount(parent); ++r) {
            const QModelIndex index = model.index(r, 0, parent);
            const auto *item = model.layerItem(index);
            QVERIFY(item);
            layerNames << item->name();
            if (item->type() == QPsdAbstractLayerItem::Adjustment) {
                const QByteArray key = static_cast<const QPsdAdjustmentLayerItem *>(item)->adjustmentKey();
                if (QList<QByteArray> { "brit", "levl", "curv", "expA", "nvrt", "thrs", "post", "blwh", "grdm",
                                        "hue2", "selc", "phfl", "blnc", "vibA", "mixr", "clrL" }.contains(key))
                    exactKinds << item->name();
                adjustments << item->name();
            }
            else if (visibleInModel(model, index) && item->type() != QPsdAbstractLayerItem::Folder
                     && !item->rect().isEmpty())
                ++nativeLeaves;
            walk(index);
        }
    };
    walk({});
    QVERIFY2(nativeObjects >= nativeLeaves,
             qPrintable(u"%1 native objects for %2 visible layers"_s.arg(nativeObjects).arg(nativeLeaves)));

    const auto omitted = plugin->unsupportedAttributes();
    for (const QString &name : std::as_const(adjustments)) {
        bool found = false;
        for (const auto &u : omitted)
            found |= u.layerName == name && u.attribute.startsWith("adjustment layer "_L1);
        if (!found && exactKinds.contains(name) && source.code.contains("LV_BLEND_MODE_"_L1))
            continue;
        QVERIFY2(found, qPrintable(u"adjustment layer '%1' is not reported"_s.arg(name)));
    }
    for (const auto &u : omitted)
        QVERIFY2(layerNames.contains(u.layerName), qPrintable(u.layerName));
    if (!reported.isEmpty()) {
        bool found = false;
        for (const auto &u : omitted)
            found |= u.attribute.startsWith(reported);
        QVERIFY2(found, qPrintable(u"no layer reports '%1'"_s.arg(reported)));
        QVERIFY(QFile::exists(dir.filePath(QPsdExporterPlugin::unsupportedReportFileName())));
    }
    // Native blend modes and Normal overlays are never reported
    for (const auto &u : omitted) {
        for (const char *native : { "Multiply", "LinearDodge", "Subtract", "Difference" })
            QVERIFY2(!u.attribute.endsWith(QLatin1StringView(native)), qPrintable(u.attribute));
    }
}

void tst_PsdExporterLvglBake::nativeBlendModes_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QPsdBlend::Mode>("mode");
    QTest::addColumn<QString>("lvgl");
    QTest::newRow("multiply") << u"blend_mode/multiply.psd"_s << QPsdBlend::Mode::Multiply << u"LV_BLEND_MODE_MULTIPLY"_s;
    QTest::newRow("lineardodge") << u"blend_mode/lineardodge.psd"_s << QPsdBlend::Mode::LinearDodge << u"LV_BLEND_MODE_ADDITIVE"_s;
    QTest::newRow("subtract") << u"blend_mode/subtract.psd"_s << QPsdBlend::Mode::Subtract << u"LV_BLEND_MODE_SUBTRACTIVE"_s;
    QTest::newRow("difference") << u"blend_mode/difference.psd"_s << QPsdBlend::Mode::Difference << u"LV_BLEND_MODE_DIFFERENCE"_s;
}

// The four blend modes LVGL draws itself are never baked nor reported
void tst_PsdExporterLvglBake::nativeBlendModes()
{
    QFETCH(QString, file);
    QFETCH(QPsdBlend::Mode, mode);
    QFETCH(QString, lvgl);

    auto doc = load(file);
    const auto &model = doc->model;
    QVERIFY(model.rowCount() > 0);
    bool hasMode = false;
    for (int r = 0; r < model.rowCount(); ++r) {
        if (const auto *item = model.layerItem(model.index(r, 0)))
            hasMode |= item->record().blendMode() == mode;
    }
    QVERIFY2(hasMode, "the file has no layer with the blend mode");

    QDir dir;
    LvglSource source;
    QVERIFY(exportFile(file, model, &dir, &source));

    QVERIFY(!source.code.contains("_baked"_L1));
    QVERIFY(QDir(dir.filePath(u"images"_s)).entryList({ u"*_baked*"_s }, QDir::Files).isEmpty());
    QVERIFY(!QFile::exists(dir.filePath(u"images/merged.png"_s)));
    for (const auto &u : plugin->unsupportedAttributes())
        QVERIFY2(!u.attribute.startsWith("blend mode"_L1), qPrintable(u.layerName + u": "_s + u.attribute));
    QVERIFY2(source.code.contains(u"lv_obj_set_style_blend_mode(obj_"_s) && source.code.contains(lvgl),
             qPrintable(lvgl));
    bool blended = false;
    for (const Object &o : std::as_const(source.objects))
        blended |= o.blendMode == lvgl;
    QVERIFY(blended);
}

void tst_PsdExporterLvglBake::policyFixtures_data()
{
    QTest::addColumn<QString>("fixture");
    QTest::addColumn<QString>("layer");
    // Expected report for the layer, in order
    QTest::addColumn<QStringList>("attributes");
    // Objects the layer is exported as (an adjustment layer: its blend-mode
    // overlays, none when it has no native form)
    QTest::addColumn<int>("objects");
    namespace PF = PolicyFixtures;
    QTest::newRow("dissolve") << QString::fromLatin1(PF::DissolveId) << QString::fromLatin1(PF::DissolveLayerName)
                              << QStringList { u"blend mode Dissolve"_s } << 1;
    // Drawn exactly on the one covered colour (ADDITIVE and SUBTRACTIVE)
    QTest::newRow("levels") << QString::fromLatin1(PF::LevelsId) << QString::fromLatin1(PF::LevelsLayerName)
                            << QStringList() << 2;
    QTest::newRow("multiply") << QString::fromLatin1(PF::MultiplyId) << QString::fromLatin1(PF::MultiplyLayerName)
                              << QStringList() << 1;
    // The stroke is the outline; the Screen glow in yellow is an object behind
    // the shape, both in a container
    QTest::newRow("effects_shape") << QString::fromLatin1(PF::EffectsShapeId) << QString::fromLatin1(PF::EffectsShapeLayerName)
                                   << QStringList() << 3;
}

// PsdWriter-made documents (tests/auto/psdexporter/shared/policyfixtures.h):
// the feature layer keeps its native object (an adjustment layer has none),
// its unsupported attributes are reported in order, and nothing is baked
void tst_PsdExporterLvglBake::policyFixtures()
{
    QFETCH(QString, fixture);
    QFETCH(QString, layer);
    QFETCH(QStringList, attributes);
    QFETCH(int, objects);

    QTemporaryDir tmp;
    const auto paths = PolicyFixtures::writeAll(tmp.path());
    const QString path = paths.value(fixture);
    QVERIFY2(!path.isEmpty(), qPrintable(fixture));
    auto doc = std::make_unique<Document>();
    doc->model.setSourceModel(&doc->gui);
    doc->model.load(path);
    QVERIFY(doc->model.rowCount() > 0);

    QDir dir;
    LvglSource source;
    QVERIFY(exportFile(u"policy_"_s + fixture + u".psd"_s, doc->model, &dir, &source));
    QVERIFY(!source.code.contains("_baked"_L1));
    QVERIFY(!QFile::exists(dir.filePath(u"images/merged.png"_s)));
    // The root, the pixel layer and the feature layer (if it emits anything)
    QCOMPARE(source.objects.size(), 2 + objects);

    QList<QPsdExporterPlugin::UnsupportedAttribute> expected;
    for (const QString &attribute : std::as_const(attributes))
        expected.append({ layer, attribute });
    QCOMPARE(plugin->unsupportedAttributes(), expected);
    QCOMPARE(QFile::exists(dir.filePath(QPsdExporterPlugin::unsupportedReportFileName())), !expected.isEmpty());
    // The glow is cast by the stroked shape: its object is the 100 px box
    // grown by the 4 px outline
    if (fixture == QLatin1StringView(PolicyFixtures::EffectsShapeId))
        QVERIFY2(source.code.contains(", 108, 108);"_L1), qPrintable(source.code));
    if (fixture == QLatin1StringView(PolicyFixtures::MultiplyId))
        QVERIFY(source.code.contains("LV_BLEND_MODE_MULTIPLY"_L1));
}

void tst_PsdExporterLvglBake::clipRectBase_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("mask/clipping_mask") << u"mask/clipping_mask.psd"_s;
    QTest::newRow("mask/clipping_chain") << u"mask/clipping_chain.psd"_s;
    QTest::newRow("mask/clipping_mask_chain") << u"mask/clipping_mask_chain.psd"_s;
}

// Layers clipped to an opaque rectangular image layer are clipped natively:
// the base and its clipped layers sit, in their stacking order, in a plain
// lv_obj at the base's rect (LVGL clips children to their parent's box), the
// layers keep their canvas rects, and no "clipping mask" is reported
void tst_PsdExporterLvglBake::clipRectBase()
{
    QFETCH(QString, file);

    auto doc = load(file);
    const auto &model = doc->model;
    QVERIFY(model.rowCount() > 0);

    // The base and the layers clipped to it, bottom to top (top level)
    QModelIndex baseIndex;
    QList<QModelIndex> clipped;
    for (int r = model.rowCount() - 1; r >= 0; --r) {
        const QModelIndex index = model.index(r, 0);
        const auto *item = model.layerItem(index);
        QVERIFY(item);
        if (item->record().clipping() == QPsdLayerRecord::NonBase) {
            QVERIFY(baseIndex.isValid());
            clipped.append(index);
        } else if (clipped.isEmpty()) {
            baseIndex = index;
        }
    }
    QVERIFY2(!clipped.isEmpty(), "the file has no clipped layer");
    const auto *base = model.layerItem(baseIndex);
    QCOMPARE(base->type(), QPsdAbstractLayerItem::Image);

    QDir dir;
    LvglSource source;
    QVERIFY(exportFile(file, model, &dir, &source));

    // The container: an lv_obj at the base's rect holding 1 + clipped objects
    const Object *container = nullptr;
    for (const Object &o : std::as_const(source.objects)) {
        if (o.type == "lv_obj"_L1 && source.absoluteRect(o) == base->rect())
            container = &o;
    }
    QVERIFY2(container, qPrintable(source.code));
    QList<const Object *> children;
    for (const Object &o : std::as_const(source.objects)) {
        if (o.parent == container->var)
            children.append(&o);
    }
    QCOMPARE(children.size(), 1 + clipped.size());
    // A plain container: no background, border or padding; scrollbars off
    for (const QString &call : { u"lv_obj_set_style_bg_opa(%1, 0, 0);"_s,
                                 u"lv_obj_set_style_border_width(%1, 0, 0);"_s,
                                 u"lv_obj_set_style_pad_all(%1, 0, 0);"_s,
                                 u"lv_obj_set_scrollbar_mode(%1, LV_SCROLLBAR_MODE_OFF);"_s }) {
        QVERIFY2(source.code.contains(call.arg(container->var)), qPrintable(call.arg(container->var)));
    }
    QVERIFY(!container->hasOpacity);

    // The base first, at the container's origin, then the clipped layers in
    // stacking order at their canvas rects
    QCOMPARE(children.first()->type, u"lv_image"_s);
    QCOMPARE(children.first()->pos, QPoint(0, 0));
    QCOMPARE(source.absoluteRect(*children.first()), base->rect());
    for (qsizetype i = 0; i < clipped.size(); ++i) {
        const auto *item = model.layerItem(clipped.at(i));
        const Object *o = children.at(i + 1);
        QCOMPARE(o->type, u"lv_image"_s);
        QCOMPARE(source.absoluteRect(*o), item->rect());
        // A clipped layer's own opacity stays on its object
        QCOMPARE(o->hasOpacity, item->opacity() < 1.0);
    }

    // Narrowed report: nothing about clipping
    for (const auto &u : plugin->unsupportedAttributes())
        QVERIFY2(u.attribute != "clipping mask"_L1, qPrintable(u.layerName + u": "_s + u.attribute));
}

// adjustment/clarity_dehaze_max: an image hidden under a gradient fill, and a
// disc in its centre, under a Clarity/Dehaze layer, whose result changes with the distance from the
// centre. Each covered layer that shows is followed by its own MULTIPLY object with a
// radial bg_grad, of its box and radius; the layers' own objects stay as
// they are without the adjustment, and the adjustment stays reported
void tst_PsdExporterLvglBake::radialClarity()
{
    const QString file = u"adjustment/clarity_dehaze_max.psd"_s;
    const auto radius = [](const LvglSource &source, const Object &o) {
        const QRegularExpression re(u"lv_obj_set_style_radius\\(%1, (\\d+), 0\\);"_s.arg(o.var));
        return re.match(source.code).captured(1).toInt();
    };
    const auto gradient = [](const LvglSource &source, const Object &o) {
        const QRegularExpression re(u"lv_obj_set_style_bg_grad\\(%1, &grad_(\\w+), 0\\);"_s.arg(o.var));
        return re.match(source.code).captured(1);
    };

    // The layers without the adjustment
    auto plain = load(file);
    QModelIndex adjustment;
    for (int r = 0; r < plain->model.rowCount(); ++r) {
        if (plain->model.layerItem(plain->model.index(r, 0))->type() == QPsdAbstractLayerItem::Adjustment)
            adjustment = plain->model.index(r, 0);
    }
    QVERIFY(adjustment.isValid());
    const QString name = plain->model.layerItem(adjustment)->name();
    auto hint = plain->model.layerHint(adjustment);
    hint.type = QPsdExporterTreeItemModel::ExportHint::Skip;
    plain->model.setLayerHint(adjustment, hint);
    QDir dir;
    LvglSource layers;
    QVERIFY(exportFile(u"adjustment/clarity_dehaze_max_plain.psd"_s, plain->model, &dir, &layers));

    auto doc = load(file);
    LvglSource source;
    QVERIFY(exportFile(file, doc->model, &dir, &source));
    const auto content = [](const LvglSource &s) {
        QList<Object> list;
        for (const Object &o : s.objects) {
            if (o.parent == "root"_L1)
                list.append(o);
        }
        return list;
    };
    auto covered = content(layers);
    auto drawn = content(source);
    QCOMPARE(covered.size(), 3); // the hidden image, the fill and the disc
    QCOMPARE(drawn.size(), 5);
    QCOMPARE(drawn.takeFirst().src, covered.takeFirst().src); // hidden: no overlay
    QCOMPARE(drawn.size(), 2 * covered.size());
    for (qsizetype i = 0; i < covered.size(); ++i) {
        const Object &layer = drawn.at(2 * i);
        const Object &overlay = drawn.at(2 * i + 1);
        QCOMPARE(layer.type, covered.at(i).type);
        QCOMPARE(layer.src, covered.at(i).src);
        QCOMPARE(layer.pos, covered.at(i).pos);
        QCOMPARE(layer.size, covered.at(i).size);
        QCOMPARE(layer.blendMode, QString());
        static const QRegularExpression color(u"lv_obj_set_style_bg_color\\(\\w+, (lv_color_hex\\(\\w+\\)), 0\\);"_s);
        const auto colorOf = [&](const LvglSource &s, const Object &o) {
            for (auto it = color.globalMatch(s.code); it.hasNext();) {
                const auto m = it.next();
                if (m.captured(0).contains(u"("_s + o.var + u","_s))
                    return m.captured(1);
            }
            return QString();
        };
        QCOMPARE(colorOf(source, layer), colorOf(layers, covered.at(i)));

        QCOMPARE(overlay.type, u"lv_obj"_s);
        QCOMPARE(overlay.blendMode, u"LV_BLEND_MODE_MULTIPLY"_s);
        QCOMPARE(overlay.pos, layer.pos);
        QCOMPARE(overlay.size, layer.size);
        QCOMPARE(radius(source, overlay), radius(source, layer));
        const QString grad = gradient(source, overlay);
        QVERIFY(!grad.isEmpty());
        const QRegularExpression init(u"lv_grad_radial_init\\(&grad_%1, %2, %3, "_s.arg(grad)
                                          .arg(layer.size.width() / 2).arg(layer.size.height() / 2));
        QVERIFY2(source.code.contains(init), qPrintable(grad));
    }
    QVERIFY(radius(source, drawn.last()) > 0); // the disc's overlay is a disc

    const QList<QPsdExporterPlugin::UnsupportedAttribute> expected { { name, u"adjustment layer Clarity and Dehaze"_s } };
    QCOMPARE(plugin->unsupportedAttributes(), expected);
}

void tst_PsdExporterLvglBake::radialClarityFallback_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("change");
    const QString max = u"adjustment/clarity_dehaze_max.psd"_s;
    // The disc off centre: the background's change is not radial any more
    QTest::newRow("not radial") << max << u"move"_s;
    // A translucent layer shows the one beneath, and its overlay would too
    QTest::newRow("translucent layer") << max << u"opacity"_s;
    // A program can hide an object with an id, but not its overlay
    QTest::newRow("layer with an id") << max << u"id"_s;
    // Haze is added: the colours get brighter
    QTest::newRow("brighter") << u"adjustment/dehaze_negative.psd"_s << QString();
    QTest::newRow("clipped") << u"adjustment/clarity_clipped.psd"_s << QString();
}

// Layouts radial overlays cannot express get none, and the adjustment is
// reported
void tst_PsdExporterLvglBake::radialClarityFallback()
{
    QFETCH(QString, file);
    QFETCH(QString, change);

    auto doc = load(file);
    auto &model = doc->model;
    QVERIFY(model.rowCount() > 0);
    QString name;
    bool changed = change.isEmpty();
    for (int r = 0; r < model.rowCount(); ++r) {
        const QModelIndex index = model.index(r, 0);
        const auto *item = model.layerItem(index);
        if (item->type() == QPsdAbstractLayerItem::Adjustment) {
            name = item->name();
        } else if (!changed) { // the top layer, the disc
            changed = true;
            auto *disc = const_cast<QPsdAbstractLayerItem *>(item);
            if (change == "move"_L1) {
                disc->setRect(disc->rect().translated(-50, -30));
            } else if (change == "opacity"_L1) {
                disc->setOpacity(0.5);
            } else {
                auto hint = model.layerHint(index);
                hint.id = u"disc"_s;
                hint.properties.insert(u"visible"_s);
                model.setLayerHint(index, hint);
            }
        }
    }
    QVERIFY(changed);
    QVERIFY(!name.isEmpty());

    QDir dir;
    LvglSource source;
    QString out = file;
    out.chop(4);
    QVERIFY(exportFile(out + u"_fallback_"_s + change + u".psd"_s, model, &dir, &source));
    for (const Object &o : std::as_const(source.objects)) {
        if (o.blendMode == "LV_BLEND_MODE_MULTIPLY"_L1)
            QVERIFY2(!source.code.contains(u"lv_obj_set_style_bg_grad(%1, "_s.arg(o.var)), qPrintable(o.var));
    }
    const QPsdExporterPlugin::UnsupportedAttribute omission { name, u"adjustment layer Clarity and Dehaze"_s };
    QVERIFY(plugin->unsupportedAttributes().contains(omission));
}

QTEST_MAIN(tst_PsdExporterLvglBake)
#include "tst_psdexporter_lvgl_bake.moc"
