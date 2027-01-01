// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

#include <functional>
#include <memory>

using namespace Qt::StringLiterals;

// Layer effects in the LVGL exporter (owner, 2026-12-23: what LVGL cannot
// express stays unsupported). LVGL draws a Normal color overlay (image
// recolor or the label's text color) and, for now, the gradient overlay,
// satin the shared layer image carries, and the inner shadow and inner glow
// (tst_psdexporter_lvgl_inner_effects) and the drop shadow or outer glow
// (tst_psdexporter_lvgl_box_shadow) of a layer that is an opaque box.
// Every other effect (a drop shadow on text, a Screen outer glow, bevel and
// emboss, pattern overlay, stroke on anything but an image layer's box) is
// left out: the layer keeps
// its own native object, the effect is reported as "layer name + attribute",
// and nothing is cut from the Photoshop-merged composite (no *_baked.png).
// Every PNG the exporter writes is a real PNG file.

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

// An lv_image of main_screen.c with its canvas position
struct Image {
    QString var;
    QString parent;
    QPoint pos;
    QSize size;
    QString src;
};

struct Source {
    QString code;
    QHash<QString, QString> parents; // var -> parent var
    QHash<QString, QPoint> positions;
    QList<Image> images;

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
        QHash<QString, qsizetype> imageIndex;
        for (const QString &raw : code.split(u'\n')) {
            const QString line = raw.trimmed();
            if (auto m = create.match(line); m.hasMatch()) {
                parents.insert(m.captured(1), m.captured(3));
                if (m.captured(2) == "lv_image"_L1) {
                    imageIndex.insert(m.captured(1), images.size());
                    images.append({ m.captured(1), m.captured(3), {}, {}, {} });
                }
            } else if (auto m = pos.match(line); m.hasMatch()) {
                const QPoint p(m.captured(2).toInt(), m.captured(3).toInt());
                positions.insert(m.captured(1), p);
                if (const auto it = imageIndex.constFind(m.captured(1)); it != imageIndex.constEnd())
                    images[*it].pos = p;
            } else if (auto m = size.match(line); m.hasMatch()) {
                if (const auto it = imageIndex.constFind(m.captured(1)); it != imageIndex.constEnd())
                    images[*it].size = QSize(m.captured(2).toInt(), m.captured(3).toInt());
            } else if (auto m = src.match(line); m.hasMatch()) {
                if (const auto it = imageIndex.constFind(m.captured(1)); it != imageIndex.constEnd())
                    images[*it].src = m.captured(2);
            }
        }
        return code.contains("lv_obj_t * root"_L1);
    }

    // Canvas position (positions are relative to the parent object)
    QPoint absolutePos(const Image &image) const
    {
        QPoint p = image.pos;
        for (QString v = image.parent; parents.contains(v); v = parents.value(v))
            p += positions.value(v);
        return p;
    }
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

bool isPngFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    return file.read(8) == QByteArray("\x89PNG\r\n\x1a\n", 8);
}

} // namespace

class tst_PsdExporterLvglBakeCaps : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void bakedEffects_data();
    void bakedEffects();
    void nativeOverlays_data();
    void nativeOverlays();
    void shapeGradientOverlay();

private:
    bool exportFile(const QString &file, const QPsdExporterTreeItemModel &model, QDir *dir, Source *source);
    void checkPngFiles(const QDir &dir);

    QPsdExporterPlugin *plugin = nullptr;
};

void tst_PsdExporterLvglBakeCaps::initTestCase()
{
    plugin = QPsdExporterPlugin::plugin("LVGL");
    QVERIFY2(plugin, "LVGL exporter plugin not found");
    QVERIFY2(QFile::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/effect/drop_shadow.psd"_L1)),
             "psd-zoo submodule is not checked out");
}

bool tst_PsdExporterLvglBakeCaps::exportFile(const QString &file, const QPsdExporterTreeItemModel &model,
                                             QDir *dir, Source *source)
{
    QString stem = file;
    stem.chop(4);
    const QString path = QCoreApplication::applicationDirPath() + "/lvgl_bake_caps_exports/"_L1 + stem;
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

// Every image the exporter wrote is a PNG file, whatever its name
void tst_PsdExporterLvglBakeCaps::checkPngFiles(const QDir &dir)
{
    const QDir images(dir.filePath(u"images"_s));
    const auto files = images.entryList({ u"*.png"_s }, QDir::Files);
    for (const QString &f : files)
        QVERIFY2(isPngFile(images.filePath(f)), qPrintable(f + u" is not a PNG file"_s));
}

void tst_PsdExporterLvglBakeCaps::bakedEffects_data()
{
    QTest::addColumn<QString>("file");
    // Attribute at least one layer of the file reports; empty when LVGL
    // draws all of it (a stroke on an image layer's box is its border, a
    // drop shadow or outer glow its box shadow)
    QTest::addColumn<QString>("attribute");

    QTest::newRow("drop_shadow") << u"effect/drop_shadow.psd"_s << QString();
    QTest::newRow("drop_shadow_knockout") << u"effect/drop_shadow_knockout.psd"_s << QString();
    QTest::newRow("outer_glow") << u"effect/outer_glow.psd"_s << QString();
    QTest::newRow("bevel/emboss") << u"bevel/emboss.psd"_s << u"bevel and emboss effect"_s;
    QTest::newRow("bevel/pillow") << u"bevel/pillow.psd"_s << u"bevel and emboss effect"_s;
    QTest::newRow("stroke_center") << u"effect/stroke_center.psd"_s << QString();
    QTest::newRow("stroke_inside") << u"effect/stroke_inside.psd"_s << QString();
    QTest::newRow("stroke_outside") << u"effect/stroke_outside.psd"_s << QString();
    QTest::newRow("multiple_effects") << u"effect/multiple_effects.psd"_s << QString();
    QTest::newRow("combined_3") << u"effect/combined_3.psd"_s << QString();
    QTest::newRow("text/with_effect") << u"text/with_effect.psd"_s << u"drop shadow effect"_s;
    QTest::newRow("text/drop_shadow") << u"text/drop_shadow.psd"_s << u"drop shadow effect"_s;
}

void tst_PsdExporterLvglBakeCaps::bakedEffects()
{
    QFETCH(QString, file);
    QFETCH(QString, attribute);

    auto doc = load(file);
    const auto &model = doc->model;
    QVERIFY2(model.rowCount() > 0, "document has no layers");

    QDir dir;
    Source source;
    QVERIFY(exportFile(file, model, &dir, &source));
    // Nothing is cut from the merged composite
    QVERIFY(!QFile::exists(dir.filePath(u"images/merged.png"_s)));
    QVERIFY(!source.code.contains("_baked"_L1));
    const auto baked = QDir(dir.filePath(u"images"_s)).entryList({ u"*_baked*"_s }, QDir::Files);
    QVERIFY2(baked.isEmpty(), qPrintable(baked.join(u", "_s)));

    // The effect is reported for a layer that keeps its native object
    int visibleLeaves = 0;
    QStringList names;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int r = 0; r < model.rowCount(parent); ++r) {
            const QModelIndex index = model.index(r, 0, parent);
            const auto *item = model.layerItem(index);
            QVERIFY(item);
            names << item->name();
            if (visibleInModel(model, index) && item->type() != QPsdAbstractLayerItem::Folder
                && item->type() != QPsdAbstractLayerItem::Adjustment && !item->rect().isEmpty())
                ++visibleLeaves;
            walk(index);
        }
    };
    walk({});
    const int objects = source.code.count("_create(obj_"_L1) + source.code.count("_create(root)"_L1);
    QVERIFY2(objects >= visibleLeaves, qPrintable(u"%1 objects for %2 layers"_s.arg(objects).arg(visibleLeaves)));

    bool found = false;
    for (const auto &u : plugin->unsupportedAttributes()) {
        QVERIFY2(names.contains(u.layerName), qPrintable(u.layerName));
        found |= u.attribute == attribute;
    }
    if (attribute.isEmpty()) {
        QVERIFY(plugin->unsupportedAttributes().isEmpty());
        const bool shadow = file.contains("drop_shadow"_L1) || file.contains("outer_glow"_L1);
        QVERIFY(source.code.contains(shadow ? "lv_obj_set_style_shadow_width("_L1
                                            : "lv_obj_set_style_border_width("_L1));
        checkPngFiles(dir);
        return;
    }
    QVERIFY2(found, qPrintable(u"'%1' is not reported"_s.arg(attribute)));
    QFile report(dir.filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    QVERIFY(report.open(QIODevice::ReadOnly | QIODevice::Text));
    QVERIFY(QString::fromUtf8(report.readAll()).contains(attribute));
    checkPngFiles(dir);
}

void tst_PsdExporterLvglBakeCaps::nativeOverlays_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("omitted");
    QTest::newRow("color_overlay") << u"effect/color_overlay.psd"_s << QString();
    QTest::newRow("gradient_overlay") << u"effect/gradient_overlay.psd"_s << QString();
}

// A gradient overlay on a shape drawn as lv_obj is its native background
// gradient (style_bg_grad, see tst_psdexporter_lvgl_gradient_overlay): not
// baked and not reported
void tst_PsdExporterLvglBakeCaps::shapeGradientOverlay()
{
    auto doc = load(u"effect/gradient_overlay_linear.psd"_s);
    const auto &model = doc->model;
    QDir dir;
    Source source;
    QVERIFY(exportFile(u"effect/gradient_overlay_linear.psd"_s, model, &dir, &source));
    QVERIFY(!source.code.contains("_baked"_L1));
    QVERIFY(source.code.contains("lv_obj_create(root)"_L1));
    QVERIFY(source.code.contains("lv_obj_set_style_bg_grad("_L1));
    QCOMPARE(plugin->unsupportedAttributes(), QList<QPsdExporterPlugin::UnsupportedAttribute>());
}

// A Normal color overlay is LVGL's image recolor and is not reported. A
// gradient overlay on an opaque pixel layer is a full-size child of the
// lv_image with the gradient as its bg_grad (outputPixelGradientOverlay):
// the layer image keeps its own pixels and nothing is reported. Nothing is
// baked in either case (policy of 2026-12-23, docs/export_policy.md).
void tst_PsdExporterLvglBakeCaps::nativeOverlays()
{
    QFETCH(QString, file);
    QFETCH(QString, omitted);

    auto doc = load(file);
    const auto &model = doc->model;
    QVERIFY(model.rowCount() > 0);
    QDir dir;
    Source source;
    QVERIFY(exportFile(file, model, &dir, &source));
    const auto baked = QDir(dir.filePath(u"images"_s)).entryList({ u"*_baked*.png"_s }, QDir::Files);
    QVERIFY2(baked.isEmpty(), qPrintable(baked.join(u", "_s)));
    QVERIFY(!QFile::exists(dir.filePath(u"images/merged.png"_s)));
    QVERIFY(!source.images.isEmpty());
    bool omittedReported = false;
    for (const auto &u : plugin->unsupportedAttributes()) {
        if (!omitted.isEmpty() && u.attribute == omitted) {
            omittedReported = true;
            continue;
        }
        QVERIFY2(!u.attribute.contains("overlay"_L1), qPrintable(u.layerName + u": "_s + u.attribute));
    }
    if (!omitted.isEmpty()) {
        QVERIFY2(omittedReported, qPrintable(u"'%1' is not reported"_s.arg(omitted)));
        QFile report(dir.filePath(QPsdExporterPlugin::unsupportedReportFileName()));
        QVERIFY(report.open(QIODevice::ReadOnly | QIODevice::Text));
        QVERIFY(QString::fromUtf8(report.readAll()).contains(omitted));
    }
    if (file.contains("color_overlay"_L1))
        QVERIFY(source.code.contains("lv_obj_set_style_image_recolor("_L1));
    if (file.contains("gradient_overlay"_L1))
        QVERIFY(source.code.contains("lv_obj_set_style_bg_grad("_L1));
    checkPngFiles(dir);
}

QTEST_MAIN(tst_PsdExporterLvglBakeCaps)
#include "tst_psdexporter_lvgl_bake_caps.moc"
