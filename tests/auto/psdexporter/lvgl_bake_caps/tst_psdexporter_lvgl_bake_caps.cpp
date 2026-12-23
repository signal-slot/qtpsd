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

// The LVGL exporter draws only two layer effects itself: the Normal color
// overlay and the gradient overlay, both applied to the layer image. Every
// other effect (drop and inner shadow, outer and inner glow, bevel and
// emboss, satin, pattern overlay, stroke) has to send its layer through the
// per-layer bake. This exports psd-zoo files with such effects through the
// LVGL plugin and checks, for every visible layer that has one of them:
//
// - main_screen.c shows the layer as an lv_image of images/<name>_baked.png
//   and that PNG exists,
// - every pixel the PNG draws matches the Photoshop-merged Image Data at the
//   place main_screen.c puts it (within 2/255 per channel).
//
// The overlay-only files stay native (no _baked.png), and every PNG the
// exporter writes is a real PNG file.
//
// Ground truth is only the Photoshop-merged Image Data inside the psd-zoo
// files (QPsdGuiLayerTreeItemModel::mergedImage()).

using Caps = QPsdLayerBake::Capabilities;

namespace {

constexpr int Tolerance = 2;

// Effects the LVGL exporter cannot draw
constexpr Caps::Effects UnsupportedEffects =
    Caps::DropShadow | Caps::InnerShadow | Caps::OuterGlow | Caps::InnerGlow | Caps::BevelEmboss
    | Caps::Satin | Caps::PatternOverlay | Caps::Stroke;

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

// Does the stored file name belong to the baked file name (QPsdImageStore
// appends _N to keep names unique)?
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

bool isPngFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    return file.read(8) == QByteArray("\x89PNG\r\n\x1a\n", 8);
}

// Every pixel png draws at pos matches the merged Image Data; returns the
// first mismatch, or an empty string. drawn counts the drawn pixels.
QString comparePixels(const QImage &png, const QPoint &pos, const QImage &merged, int *drawn)
{
    *drawn = 0;
    if (png.isNull())
        return u"cannot read the PNG"_s;
    const QImage a = png.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const int cy = pos.y() + y;
        for (int x = 0; x < a.width(); ++x) {
            const int cx = pos.x() + x;
            if (qAlpha(line[x]) == 0)
                continue;
            if (cx < 0 || cy < 0 || cx >= merged.width() || cy >= merged.height())
                return u"pixel (%1, %2) lies outside the canvas"_s.arg(x).arg(y);
            const QRgb truth = merged.pixel(cx, cy);
            const QRgb p = line[x];
            if (qAbs(qRed(p) - qRed(truth)) > Tolerance || qAbs(qGreen(p) - qGreen(truth)) > Tolerance
                || qAbs(qBlue(p) - qBlue(truth)) > Tolerance || qAbs(qAlpha(p) - qAlpha(truth)) > Tolerance) {
                return u"pixel (%1, %2) is #%3, the Image Data at (%4, %5) is #%6"_s.arg(x).arg(y)
                    .arg(p, 8, 16, u'0').arg(cx).arg(cy).arg(truth, 8, 16, u'0');
            }
            ++*drawn;
        }
    }
    return {};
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
    // Effect(s) at least one baked layer of the file has
    QTest::addColumn<int>("effect");

    QTest::newRow("drop_shadow") << u"effect/drop_shadow.psd"_s << int(Caps::DropShadow);
    QTest::newRow("drop_shadow_knockout") << u"effect/drop_shadow_knockout.psd"_s << int(Caps::DropShadow);
    QTest::newRow("inner_shadow") << u"effect/inner_shadow.psd"_s << int(Caps::InnerShadow);
    QTest::newRow("outer_glow") << u"effect/outer_glow.psd"_s << int(Caps::OuterGlow);
    QTest::newRow("bevel/emboss") << u"bevel/emboss.psd"_s << int(Caps::BevelEmboss);
    QTest::newRow("bevel/pillow") << u"bevel/pillow.psd"_s << int(Caps::BevelEmboss);
    QTest::newRow("stroke_center") << u"effect/stroke_center.psd"_s << int(Caps::Stroke);
    QTest::newRow("stroke_inside") << u"effect/stroke_inside.psd"_s << int(Caps::Stroke);
    QTest::newRow("stroke_outside") << u"effect/stroke_outside.psd"_s << int(Caps::Stroke);
    QTest::newRow("multiple_effects") << u"effect/multiple_effects.psd"_s << int(UnsupportedEffects);
    QTest::newRow("combined_3") << u"effect/combined_3.psd"_s << int(UnsupportedEffects);
    QTest::newRow("text/with_effect") << u"text/with_effect.psd"_s << int(UnsupportedEffects);
    QTest::newRow("text/drop_shadow") << u"text/drop_shadow.psd"_s << int(Caps::DropShadow);
}

void tst_PsdExporterLvglBakeCaps::bakedEffects()
{
    QFETCH(QString, file);
    QFETCH(int, effect);

    auto doc = load(file);
    const auto &model = doc->model;
    QVERIFY2(model.rowCount() > 0, "document has no layers");
    const QImage merged = doc->gui.mergedImage().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!merged.isNull());
    QCOMPARE(merged.size(), model.size());

    QDir dir;
    Source source;
    QVERIFY(exportFile(file, model, &dir, &source));
    // A layered document never falls back to the whole-document image
    QVERIFY(!QFile::exists(dir.filePath(u"images/merged.png"_s)));

    int matching = 0;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int r = 0; r < model.rowCount(parent); ++r) {
            const QModelIndex index = model.index(r, 0, parent);
            const auto *item = model.layerItem(index);
            QVERIFY(item);
            walk(index);
            const auto effects = QPsdLayerBake::layerEffects(item) & UnsupportedEffects;
            if (!effects || !visibleInModel(model, index) || item->rect().isEmpty())
                continue;
            if (effects & Caps::Effects(effect))
                ++matching;
            const QString name = QPsdLayerBake::bakedFileName(item->name(), item->id());
            const Image *shown = nullptr;
            for (const Image &image : std::as_const(source.images)) {
                if (sourceMatches(image.src, name)) {
                    shown = &image;
                    break;
                }
            }
            QVERIFY2(shown, qPrintable(u"layer '%1' with effects 0x%2 is not baked: no lv_image of %3"_s
                                           .arg(item->name()).arg(int(effects), 0, 16).arg(name)));
            const QString path = dir.filePath(u"images/"_s + shown->src);
            QVERIFY2(QFile::exists(path), qPrintable(path));
            const QImage png(path);
            QCOMPARE(png.size(), shown->size);
            int drawn = 0;
            const QString mismatch = comparePixels(png, source.absolutePos(*shown), merged, &drawn);
            QVERIFY2(mismatch.isEmpty(), qPrintable(shown->src + u": "_s + mismatch));
            QVERIFY2(drawn > 0, qPrintable(shown->src + u" draws nothing"_s));
        }
    };
    walk({});
    QVERIFY2(matching > 0, "no visible layer of the file has the effect");
    checkPngFiles(dir);
}

void tst_PsdExporterLvglBakeCaps::nativeOverlays_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("color_overlay") << u"effect/color_overlay.psd"_s;
    QTest::newRow("gradient_overlay") << u"effect/gradient_overlay.psd"_s;
    QTest::newRow("gradient_overlay_linear") << u"effect/gradient_overlay_linear.psd"_s;
}

// Normal color overlays and gradient overlays are drawn on the layer image
void tst_PsdExporterLvglBakeCaps::nativeOverlays()
{
    QFETCH(QString, file);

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
    checkPngFiles(dir);
}

QTEST_MAIN(tst_PsdExporterLvglBakeCaps)
#include "tst_psdexporter_lvgl_bake_caps.moc"
