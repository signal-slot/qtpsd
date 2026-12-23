// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdExporter/qpsdlayerbake.h>

#include <functional>
#include <memory>

using namespace Qt::StringLiterals;

// Exports psd-zoo files through the LVGL plugin into the build tree and
// checks the per-layer bake: every layer LVGL cannot express (blend modes
// other than Multiply, Linear Dodge, Subtract and Difference, group blend
// modes, adjustments, clipping, overlays with a non-Normal blend mode, and
// every effect other than a color or gradient overlay) is an lv_image showing
// images/<name>_baked.png at the layer's own place, the four native blend
// modes stay native, every other layer keeps its own object, and no layered
// document falls back to the whole-document merged.png.
//
// Ground truth is only the Photoshop-merged Image Data inside the psd-zoo
// files (QPsdGuiLayerTreeItemModel::mergedImage()).

using Caps = QPsdLayerBake::Capabilities;

namespace {

// What LVGL expresses natively, as specified for the exporter
Caps lvglCapabilities()
{
    Caps caps;
    caps.blendModes = { QPsdBlend::Mode::Multiply, QPsdBlend::Mode::LinearDodge,
                        QPsdBlend::Mode::Subtract, QPsdBlend::Mode::Difference };
    caps.layerMasks = true;
    // Only the color overlay and the gradient overlay are drawn on the layer image
    caps.effects = Caps::ColorOverlay | Caps::GradientOverlay;
    return caps;
}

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
        code = QString::fromUtf8(file.readAll());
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

bool isBakedSource(const QString &source)
{
    static const QRegularExpression re(u"_baked(_\\d+)?\\.png$"_s);
    return re.match(source).hasMatch();
}

// Does the stored file name belong to the layer (QPsdImageStore appends _N
// to keep names unique)?
bool sourceMatches(const QString &source, const QString &bakedFileName)
{
    const QString stem = bakedFileName.chopped(4);
    const QRegularExpression re(u"^%1(_\\d+)?\\.png$"_s.arg(QRegularExpression::escape(stem)));
    return re.match(source).hasMatch();
}

bool visibleInModel(const QPsdExporterTreeItemModel &model, QModelIndex index)
{
    for (; index.isValid(); index = index.parent()) {
        const auto *item = model.layerItem(index);
        if (!item || !item->isVisible() || !model.layerHint(index).visible)
            return false;
    }
    return true;
}

// The baked PNG equals the merged Image Data inside the coverage (within
// 1/255 per channel) and is transparent outside it
QString comparePixels(const QImage &png, const QImage &merged, const QPsdLayerBake::Result &result)
{
    if (png.isNull())
        return u"cannot read the PNG"_s;
    if (png.size() != result.rect.size())
        return u"size %1x%2, expected %3x%4"_s.arg(png.width()).arg(png.height())
            .arg(result.rect.width()).arg(result.rect.height());
    const QImage a = png.convertToFormat(QImage::Format_ARGB32);
    const auto near = [](QRgb p, QRgb q) {
        return qAbs(qRed(p) - qRed(q)) <= 1 && qAbs(qGreen(p) - qGreen(q)) <= 1
            && qAbs(qBlue(p) - qBlue(q)) <= 1 && qAbs(qAlpha(p) - qAlpha(q)) <= 1;
    };
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *truth = reinterpret_cast<const QRgb *>(merged.constScanLine(result.rect.y() + y)) + result.rect.x();
        const uchar *cov = result.coverage.constScanLine(y);
        for (int x = 0; x < a.width(); ++x) {
            if (!cov[x]) {
                if (qAlpha(line[x]) != 0)
                    return u"pixel (%1, %2) outside the coverage is not transparent"_s.arg(x).arg(y);
                continue;
            }
            if (qAlpha(truth[x]) == 0 && qAlpha(line[x]) == 0)
                continue;
            if (!near(line[x], truth[x]))
                return u"pixel (%1, %2) is #%3, the Image Data is #%4"_s.arg(x).arg(y)
                    .arg(line[x], 8, 16, u'0').arg(truth[x], 8, 16, u'0');
        }
    }
    return {};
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
    // Number of layers that must be baked (at least; 0 means none)
    QTest::addColumn<int>("minBaked");

    const char *blendModes[] = {
        "color", "colorburn", "colordodge", "darken", "darkercolor", "dissolve", "divide",
        "exclusion", "hardlight", "hardmix", "hue", "lighten", "lightercolor", "linearburn",
        "linearlight", "luminosity", "opacity_fill_blend_combined", "overlay", "pinlight",
        "saturation", "screen", "softlight", "vividlight",
    };
    for (const char *mode : blendModes) {
        const QString file = u"blend_mode/%1.psd"_s.arg(QLatin1StringView(mode));
        QTest::newRow(qPrintable(file)) << file << 1;
    }
    const char *adjustments[] = {
        "black_white", "brightness", "brightness_legacy", "exposure", "invert", "threshold",
        "posterize", "levels_perchannel", "gradient_map_custom", "with_mask", "clipped",
        "gradient_map",
    };
    for (const char *adjustment : adjustments) {
        const QString file = u"adjustment/%1.psd"_s.arg(QLatin1StringView(adjustment));
        QTest::newRow(qPrintable(file)) << file << 1;
    }
    QTest::newRow("mask/clipping_mask") << u"mask/clipping_mask.psd"_s << 1;
    QTest::newRow("mask/clipping_chain") << u"mask/clipping_chain.psd"_s << 2;
    QTest::newRow("mask/clipping_mask_chain") << u"mask/clipping_mask_chain.psd"_s << 2;
    QTest::newRow("group/blend_mode") << u"group/blend_mode.psd"_s << 1;
    QTest::newRow("group/blend_multiply") << u"group/blend_multiply.psd"_s << 1;
    QTest::newRow("group/nested_groups_blend") << u"group/nested_groups_blend.psd"_s << 1;
    QTest::newRow("effect/satin") << u"effect/satin.psd"_s << 1;
    QTest::newRow("effect/inner_glow_center") << u"effect/inner_glow_center.psd"_s << 1;
    QTest::newRow("effect/color_overlay_blendmode") << u"effect/color_overlay_blendmode.psd"_s << 1;
    QTest::newRow("effect/stroke_inside") << u"effect/stroke_inside.psd"_s << 1;
    // Native features stay native
    QTest::newRow("mask/mask") << u"mask/mask.psd"_s << 0;
    QTest::newRow("effect/color_overlay") << u"effect/color_overlay.psd"_s << 0;
    QTest::newRow("effect/gradient_overlay") << u"effect/gradient_overlay.psd"_s << 0;
    QTest::newRow("group/blend_normal") << u"group/blend_normal.psd"_s << 0;
}

void tst_PsdExporterLvglBake::exportBaked()
{
    QFETCH(QString, file);
    QFETCH(int, minBaked);

    auto doc = load(file);
    const auto &model = doc->model;
    QVERIFY2(model.rowCount() > 0, "document has no layers");
    const QImage merged = doc->gui.mergedImage().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!merged.isNull());

    QDir dir;
    LvglSource source;
    QVERIFY(exportFile(file, model, &dir, &source));

    // Layered documents never fall back to the whole-document image
    QVERIFY(!QFile::exists(dir.filePath(u"images/merged.png"_s)));
    QVERIFY(!source.code.contains("merged.png"_L1));

    QList<const Object *> bakedObjects;
    int nativeObjects = 0;
    for (const Object &o : std::as_const(source.objects)) {
        if (o.type == "lv_image"_L1 && isBakedSource(o.src)) {
            bakedObjects.append(&o);
            // Baked rasters are drawn as they are
            QVERIFY2(!o.hasOpacity, qPrintable(o.src));
            QVERIFY2(o.blendMode.isEmpty(), qPrintable(o.src));
        } else if (!source.hiddenInTree(o)) {
            ++nativeObjects;
        }
    }

    const Caps caps = lvglCapabilities();
    int expectedBaked = 0;
    int nativeLeaves = 0;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int r = 0; r < model.rowCount(parent); ++r) {
            const QModelIndex index = model.index(r, 0, parent);
            const auto *item = model.layerItem(index);
            QVERIFY(item);
            const auto decision = QPsdLayerBake::decide(&model, index, caps);
            const auto result = decision.bake ? QPsdLayerBake::bake(&model, index, caps)
                                              : QPsdLayerBake::Result();
            const QString name = QPsdLayerBake::bakedFileName(item->name(), item->id());
            if (decision.bake && !result.isNull() && result.exact) {
                ++expectedBaked;
                QString failure = u"no lv_image showing %1"_s.arg(name);
                bool found = false;
                for (const Object *o : std::as_const(bakedObjects)) {
                    if (!sourceMatches(o->src, name))
                        continue;
                    const QRect rect = source.absoluteRect(*o);
                    if (rect != result.rect) {
                        failure = u"%1 placed at %2,%3 %4x%5, expected %6,%7 %8x%9"_s.arg(o->src)
                            .arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height())
                            .arg(result.rect.x()).arg(result.rect.y())
                            .arg(result.rect.width()).arg(result.rect.height());
                        continue;
                    }
                    const QString pixels = comparePixels(QImage(dir.filePath(u"images/"_s + o->src)), merged, result);
                    if (!pixels.isEmpty()) {
                        failure = o->src + u": "_s + pixels;
                        continue;
                    }
                    found = true;
                    break;
                }
                QVERIFY2(found, qPrintable(u"layer '%1' (%2): %3"_s.arg(item->name(), decision.why, failure)));
                // The baked raster replaces a folder's children
                continue;
            }
            if (decision.bake && !result.isNull()) {
                // An inexact bake keeps the native export
                qInfo() << "inexact bake of" << item->name() << result.inexactReason;
                for (const Object *o : std::as_const(bakedObjects))
                    QVERIFY2(!sourceMatches(o->src, name), qPrintable(o->src));
            }
            if (visibleInModel(model, index) && item->type() != QPsdAbstractLayerItem::Folder
                && item->type() != QPsdAbstractLayerItem::Adjustment && !item->rect().isEmpty()) {
                ++nativeLeaves;
            }
            walk(index);
        }
    };
    walk({});

    QCOMPARE(bakedObjects.size(), expectedBaked);
    if (minBaked == 0)
        QCOMPARE(expectedBaked, 0);
    else
        QVERIFY2(expectedBaked >= minBaked, qPrintable(u"%1 baked layers"_s.arg(expectedBaked)));
    // Every visible layer that is not baked keeps at least one native object
    QVERIFY2(nativeObjects >= nativeLeaves,
             qPrintable(u"%1 native objects for %2 native layers"_s.arg(nativeObjects).arg(nativeLeaves)));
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

// The four blend modes LVGL draws itself are never baked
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
    QVERIFY2(source.code.contains(u"lv_obj_set_style_blend_mode(obj_"_s) && source.code.contains(lvgl),
             qPrintable(lvgl));
    bool blended = false;
    for (const Object &o : std::as_const(source.objects))
        blended |= o.blendMode == lvgl;
    QVERIFY(blended);
}

QTEST_MAIN(tst_PsdExporterLvglBake)
#include "tst_psdexporter_lvgl_bake.moc"
