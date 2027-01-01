// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

#include <functional>
#include <memory>

#include "lvglcapture.h"

using namespace Qt::StringLiterals;

// Layer effects in the LVGL exporter (owner, 2026-12-23: what LVGL cannot
// express stays unsupported). LVGL draws a Normal color overlay (image
// recolor or the label's text color) and, for now, the gradient overlay,
// satin the shared layer image carries, and the inner shadow and inner glow
// (tst_psdexporter_lvgl_inner_effects) and the drop shadow or outer glow
// (tst_psdexporter_lvgl_box_shadow) of a layer that is an opaque box, and the
// edges of its bevel (bevel()).
// Every other effect (a drop shadow on text, a Screen outer glow, an outer
// bevel, pattern overlay, stroke on anything but an image layer's box) is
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
    void bevel_data();
    void bevel();
    void bevelComposite_data();
    void bevelComposite();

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
    QTest::newRow("bevel/emboss") << u"bevel/emboss.psd"_s << QString();
    QTest::newRow("bevel/pillow") << u"bevel/pillow.psd"_s << QString();
    QTest::newRow("bevel/outer") << u"bevel/outer.psd"_s << u"bevel and emboss effect"_s;
    QTest::newRow("bevel/stroke_emboss") << u"bevel/stroke_emboss.psd"_s << u"bevel and emboss effect"_s;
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

namespace {

// A bevel edge in main_screen.c: an object with a gradient, one stop per row
struct Strip {
    QRect rect; // in the layer's object
    QList<QColor> stops;
};

QList<Strip> bevelStrips(const QString &code)
{
    QList<Strip> ret;
    static const QRegularExpression object(
            u"lv_obj_set_pos\\((obj_\\d+), (-?\\d+), (-?\\d+)\\);\\s*lv_obj_set_size\\(\\1, (\\d+), (\\d+)\\);"_s);
    for (auto it = object.globalMatch(code); it.hasNext();) {
        const auto m = it.next();
        const QRegularExpression grad(u"lv_obj_set_style_bg_grad\\(%1, &grad_(\\w+), 0\\);"_s.arg(m.captured(1)));
        const auto g = grad.match(code);
        if (!g.hasMatch())
            continue;
        Strip strip;
        strip.rect = QRect(m.captured(2).toInt(), m.captured(3).toInt(), m.captured(4).toInt(), m.captured(5).toInt());
        const auto line = [&](const QString &what) {
            const qsizetype at = code.indexOf(u"stops_%1_%2[] = {"_s.arg(g.captured(1), what));
            return code.mid(at, code.indexOf(u'\n', at) - at);
        };
        static const QRegularExpression color(u"LV_COLOR_MAKE\\(0x(\\w+), 0x(\\w+), 0x(\\w+)\\)"_s);
        for (auto c = color.globalMatch(line(u"colors"_s)); c.hasNext();) {
            const auto cm = c.next();
            strip.stops << QColor(cm.captured(1).toInt(nullptr, 16), cm.captured(2).toInt(nullptr, 16),
                                  cm.captured(3).toInt(nullptr, 16));
        }
        const QStringList opa = line(u"opa"_s).section(u'{', 1).section(u'}', 0, 0).split(u',', Qt::SkipEmptyParts);
        for (qsizetype i = 0; i < qMin(strip.stops.size(), opa.size()); ++i)
            strip.stops[i].setAlpha(opa.at(i).trimmed().toInt());
        ret << strip;
    }
    return ret;
}

QByteArray number(double value)
{
    QByteArray ret(sizeof(double), Qt::Uninitialized);
    qToBigEndian(value, ret.data());
    return ret;
}

} // namespace

void tst_PsdExporterLvglBakeCaps::bevel_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QByteArray>("from"); // bytes of the bevel's descriptor
    QTest::addColumn<QByteArray>("to");   // put in their place
    QTest::addColumn<int>("strips");      // objects drawn
    QTest::addColumn<bool>("reported");   // as "bevel and emboss effect"
    const QString inner = u"bevel/texture.psd"_s; // an inner bevel; its texture is off
    const QByteArray none;

    QTest::newRow("inner") << inner << none << none << 4 << false;
    QTest::newRow("emboss over the canvas") << u"bevel/emboss_style.psd"_s << none << none << 4 << false;
    QTest::newRow("pillow over the canvas") << u"bevel/pillow.psd"_s << none << none << 4 << false;
    // The half outside the layer's box is missing
    QTest::newRow("emboss inside the canvas") << u"bevel/emboss.psd"_s << "InrB"_ba << "Embs"_ba << 4 << true;
    QTest::newRow("pillow inside the canvas") << u"bevel/emboss.psd"_s << "InrB"_ba << "PlEb"_ba << 4 << true;

    QTest::newRow("outer bevel") << u"bevel/outer.psd"_s << none << none << 0 << true;
    QTest::newRow("stroke emboss") << u"bevel/stroke_emboss.psd"_s << none << none << 0 << true;
    QTest::newRow("chisel hard") << inner << "SfBL"_ba << "PrBL"_ba << 0 << true;
    QTest::newRow("chisel soft") << inner << "SfBL"_ba << "Slmt"_ba << 0 << true;
    QTest::newRow("depth 50") << inner << "srgRUntF#Prc"_ba + number(100) << "srgRUntF#Prc"_ba + number(50) << 0 << true;
    QTest::newRow("soften 3") << inner << "SftnUntF#Pxl"_ba + number(0) << "SftnUntF#Pxl"_ba + number(3) << 0 << true;
    // LVGL blends the strips as Normal
    QTest::newRow("highlight overlay") << inner << "Scrn"_ba << "Ovrl"_ba << 0 << true;
    QTest::newRow("shadow normal") << inner << "Mltp"_ba << "Nrml"_ba << 4 << false;
    QTest::newRow("box too small") << inner << "blurUntF#Pxl"_ba + number(5) << "blurUntF#Pxl"_ba + number(101) << 0 << true;

    // Drawn without what LVGL leaves out, or with a light not calibrated
    QTest::newRow("texture") << inner << "useTexturebool\0"_ba << "useTexturebool\1"_ba << 4 << true;
    QTest::newRow("contour") << inner << "useShapebool\0"_ba << "useShapebool\1"_ba << 4 << true;
    QTest::newRow("direction down") << inner << "In  "_ba << "Out "_ba << 4 << true;
    QTest::newRow("own light") << inner << "uglgbool\1"_ba << "uglgbool\0"_ba << 4 << true;
}

// Which bevels are drawn and which are reported, on the psd-zoo files with
// bytes of their bevel replaced in place by others of the same length
void tst_PsdExporterLvglBakeCaps::bevel()
{
    QFETCH(QString, file);
    QFETCH(QByteArray, from);
    QFETCH(QByteArray, to);
    QFETCH(int, strips);
    QFETCH(bool, reported);

    QFile in(QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file));
    QVERIFY(in.open(QIODevice::ReadOnly));
    QByteArray bytes = in.readAll();
    if (!from.isEmpty()) {
        QCOMPARE(to.size(), from.size());
        const qsizetype effect = bytes.indexOf("ebblObjc");
        QVERIFY(effect > 0);
        const qsizetype at = bytes.indexOf(from, effect);
        QVERIFY2(at > 0 && at < effect + 1200, from.constData());
        bytes.replace(at, to.size(), to);
    }
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString psd = tmp.filePath(u"bevel.psd"_s);
    QFile out(psd);
    QVERIFY(out.open(QIODevice::WriteOnly));
    out.write(bytes);
    out.close();

    const auto e = LvglCapture::exportLvgl(psd, tmp.filePath(u"export"_s));
    QVERIFY2(e.ok, qPrintable(e.error));
    QFile c(tmp.filePath(u"export/main_screen.c"_s));
    QVERIFY(c.open(QIODevice::ReadOnly | QIODevice::Text));
    const auto drawn = bevelStrips(QString::fromUtf8(c.readAll()));
    QCOMPARE(drawn.size(), strips);
    QStringList attributes;
    for (const auto &u : e.report)
        attributes << u.attribute;
    QCOMPARE(attributes, reported ? QStringList { u"bevel and emboss effect"_s } : QStringList());
    // The images are the two pixel layers' own, never one of the bevel
    QCOMPARE(e.images.size(), 2);
    QCOMPARE(LvglCapture::unallowedImages(psd, e.images), QStringList());
}

void tst_PsdExporterLvglBakeCaps::bevelComposite_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QRect>("box"); // of the bevelled layer
    QTest::addColumn<int>("rows");  // the bevel reaches into it
    const QRect full(0, 0, 200, 200);
    QTest::newRow("chisel_hard") << u"bevel/chisel_hard.psd"_s << full << 5;
    QTest::newRow("chisel_soft") << u"bevel/chisel_soft.psd"_s << full << 5;
    QTest::newRow("texture") << u"bevel/texture.psd"_s << full << 5;
    QTest::newRow("emboss") << u"bevel/emboss.psd"_s << QRect(50, 50, 200, 100) << 5;
    QTest::newRow("emboss_style") << u"bevel/emboss_style.psd"_s << full << 4;
    QTest::newRow("pillow") << u"bevel/pillow.psd"_s << full << 3;
}

// Each stop over the layer's flat color is the color Photoshop's composite has
// in that row, in the middle of the edge
void tst_PsdExporterLvglBakeCaps::bevelComposite()
{
    QFETCH(QString, file);
    QFETCH(QRect, box);
    QFETCH(int, rows);

    const QString psd = QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file);
    const QImage composite = LvglCapture::decodeImageData(psd);
    QVERIFY(!composite.isNull());
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const auto e = LvglCapture::exportLvgl(psd, tmp.path());
    QVERIFY2(e.ok, qPrintable(e.error));
    QFile c(tmp.filePath(u"main_screen.c"_s));
    QVERIFY(c.open(QIODevice::ReadOnly | QIODevice::Text));
    const auto strips = bevelStrips(QString::fromUtf8(c.readAll()));

    const int w = box.width();
    const int h = box.height();
    QList<QRect> rects;
    for (const Strip &strip : strips)
        rects << strip.rect;
    // The top, bottom, left and right edge, in the order they are painted
    QCOMPARE(rects, (QList<QRect> { QRect(0, 0, w, rows), QRect(0, h - rows, w, rows),
                                    QRect(0, 0, rows, h), QRect(w - rows, 0, rows, h) }));
    const QColor base = composite.pixelColor(box.center());
    for (const Strip &strip : strips) {
        QCOMPARE(strip.stops.size(), rows);
        for (int row = 0; row < rows; ++row) {
            const QPoint p = box.topLeft() + strip.rect.topLeft()
                    + (strip.rect.width() == rows ? QPoint(row, h / 2) : QPoint(w / 2, row));
            const QColor expected = composite.pixelColor(p);
            const QColor stop = strip.stops.at(row);
            const auto over = [&](int below, int above) {
                return qRound(below + (above - below) * stop.alphaF());
            };
            const QColor actual(over(base.red(), stop.red()), over(base.green(), stop.green()),
                                over(base.blue(), stop.blue()));
            const int difference = qMax(qAbs(actual.red() - expected.red()),
                                        qMax(qAbs(actual.green() - expected.green()),
                                             qAbs(actual.blue() - expected.blue())));
            QVERIFY2(difference <= 2, qPrintable(u"%1, %2: %3, Photoshop has %4"_s.arg(p.x()).arg(p.y())
                                                     .arg(actual.name(), expected.name())));
        }
    }
}

QTEST_MAIN(tst_PsdExporterLvglBakeCaps)
#include "tst_psdexporter_lvgl_bake_caps.moc"
