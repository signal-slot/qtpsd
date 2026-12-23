// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// LVGL draws a text layer that has layer effects from the layer's own raster
// (never as an lv_label), and that raster only gets the overlays, satin and
// inner glow. Strokes, shadows, glows and bevels on text are therefore baked:
// the text becomes an lv_image of its region of the Photoshop-merged
// composite (images/<name>_baked.png). Composed the way LVGL draws, the
// exported images must reproduce the Photoshop-merged Image Data of the same
// file over that region. The Image Data is the only ground truth used here.
//
// Text without effects keeps its own path: an lv_label where LVGL can draw
// it, the (not baked) layer raster otherwise.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

namespace {

struct Obj {
    QString type; // lv_obj, lv_image, lv_label or lv_button
    int x = 0, y = 0;
    int width = 0, height = 0;
    QString src; // path below the export directory
    QRgb bgColor = 0;
    int bgOpa = 0; // only lv_obj_set_style_bg_opa() is read; unset counts as none
    int radius = 0;
    int opa = 255;
    bool blend = false;
};

// Objects of the generated C code, in creation (= paint) order
QList<Obj> parseC(const QString &code)
{
    QList<Obj> objs;
    QHash<QString, qsizetype> byVar;
    static const QRegularExpression create(R"(lv_obj_t \* (\w+) = (lv_\w+)_create\()");
    static const QRegularExpression pos(R"(lv_obj_set_pos\((\w+), (-?\d+), (-?\d+)\))");
    static const QRegularExpression size(R"(lv_obj_set_size\((\w+), (\d+), (\d+)\))");
    static const QRegularExpression src("lv_image_set_src\\((\\w+), \"A:([^\"]+)\"\\)");
    static const QRegularExpression bgColor(R"(lv_obj_set_style_bg_color\((\w+), lv_color_hex\(0x([0-9a-fA-F]+)\), 0\))");
    static const QRegularExpression bgOpa(R"(lv_obj_set_style_bg_opa\((\w+), (\d+), 0\))");
    static const QRegularExpression radius(R"(lv_obj_set_style_radius\((\w+), (\d+), 0\))");
    static const QRegularExpression opa(R"(lv_obj_set_style_opa\((\w+), (\d+), 0\))");
    static const QRegularExpression blend(R"(lv_obj_set_style_blend_mode\((\w+),)");
    for (const QString &line : code.split(u'\n')) {
        const QString t = line.trimmed();
        if (const auto m = create.match(t); m.hasMatch()) {
            byVar.insert(m.captured(1), objs.size());
            Obj o;
            o.type = m.captured(2);
            objs.append(o);
            continue;
        }
        auto obj = [&](const QRegularExpressionMatch &m) -> Obj * {
            const auto it = byVar.constFind(m.captured(1));
            return it == byVar.constEnd() ? nullptr : &objs[*it];
        };
        if (const auto m = pos.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) { o->x = m.captured(2).toInt(); o->y = m.captured(3).toInt(); }
        } else if (const auto m = size.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) { o->width = m.captured(2).toInt(); o->height = m.captured(3).toInt(); }
        } else if (const auto m = src.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) o->src = m.captured(2);
        } else if (const auto m = bgColor.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) o->bgColor = m.captured(2).toUInt(nullptr, 16);
        } else if (const auto m = bgOpa.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) o->bgOpa = m.captured(2).toInt();
        } else if (const auto m = radius.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) o->radius = m.captured(2).toInt();
        } else if (const auto m = opa.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) o->opa = m.captured(2).toInt();
        } else if (const auto m = blend.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) o->blend = true;
        }
    }
    return objs;
}

struct TextLayer {
    QString name;
    QRect rect;
    QImage image; // the layer's own raster
};

void collectTextLayers(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, QList<TextLayer> *out)
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(index)))
            out->append({ text->name(), text->rect(), text->image().convertToFormat(QImage::Format_ARGB32) });
        collectTextLayers(model, index, out);
    }
}

struct Score {
    qreal within = 0; // fraction of the pixels within the tolerance
    int maxDiff = 0;  // largest channel difference, in levels
};

// Per channel difference of two opaque images over area
Score compare(const QImage &a, const QImage &b, const QRect &area, int tolerance)
{
    Score s;
    qint64 good = 0;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        const QRgb *l1 = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *l2 = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = area.left(); x <= area.right(); ++x) {
            const int d = qMax(qAbs(qRed(l1[x]) - qRed(l2[x])),
                               qMax(qAbs(qGreen(l1[x]) - qGreen(l2[x])), qAbs(qBlue(l1[x]) - qBlue(l2[x]))));
            s.maxDiff = qMax(s.maxDiff, d);
            if (d <= tolerance)
                ++good;
        }
    }
    s.within = qreal(good) / qMax<qint64>(1, qint64(area.width()) * area.height());
    return s;
}

struct Export {
    QTemporaryDir tmp;
    QString code;
    QList<Obj> objs;
};

bool exportLvgl(QPsdExporterTreeItemModel &model, Export *out)
{
    out->tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    if (!out->tmp.isValid())
        return false;
    const QDir dir(out->tmp.path());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!QPsdExporterPlugin::plugin("LVGL")->exportTo(&model, dir.absolutePath(), config))
        return false;
    QFile file(dir.filePath(u"main_screen.c"_s));
    if (!file.open(QFile::ReadOnly))
        return false;
    out->code = QString::fromUtf8(file.readAll());
    out->objs = parseC(out->code);
    return true;
}

} // namespace

class tst_PsdExporterLvglTextEffect : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void textEffect_data();
    void textEffect();
    void textWithoutEffect_data();
    void textWithoutEffect();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + rel); }
};

void tst_PsdExporterLvglTextEffect::initTestCase()
{
    if (zoo("text/with_effect.psd"_L1).isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("LVGL"));
}

void tst_PsdExporterLvglTextEffect::textEffect_data()
{
    QTest::addColumn<QString>("psd");
    // Stroke and drop shadow on the text
    QTest::newRow("text/with_effect") << u"text/with_effect.psd"_s;
    // A bulleted list with effects
    QTest::newRow("text/list_bullet_with_effect") << u"text/list_bullet_with_effect.psd"_s;
    // A drop shadow on the text
    QTest::newRow("text/drop_shadow") << u"text/drop_shadow.psd"_s;
}

void tst_PsdExporterLvglTextEffect::textEffect()
{
    QFETCH(QString, psd);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(psd));
    const QImage truth = guiModel.mergedImage().convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(!truth.isNull(), "the file has no Image Data");
    QCOMPARE(truth.size(), model.size());
    for (int y = 0; y < truth.height(); ++y) {
        const QRgb *l = reinterpret_cast<const QRgb *>(truth.constScanLine(y));
        for (int x = 0; x < truth.width(); ++x)
            QVERIFY2(qAlpha(l[x]) == 255, "the Image Data must be opaque");
    }
    QList<TextLayer> texts;
    collectTextLayers(model, {}, &texts);
    QCOMPARE(texts.size(), 1);
    const TextLayer &text = texts.first();
    QVERIFY(!text.image.isNull());

    Export ex;
    QVERIFY(exportLvgl(model, &ex));
    const QDir dir(ex.tmp.path());

    // The text is an lv_image of its baked region, drawn as it is
    QVERIFY2(!ex.code.contains("lv_label_create"_L1), "the text must not become an lv_label");
    const Obj *baked = nullptr;
    for (const Obj &o : ex.objs) {
        if (o.type == "lv_image"_L1 && o.src.endsWith("_baked.png"_L1)) {
            QVERIFY2(!baked, "only the text layer is baked");
            baked = &o;
        }
    }
    QVERIFY2(baked, "the text must become a baked lv_image");
    const QRect bakedRect(baked->x, baked->y, baked->width, baked->height);
    QVERIFY2(bakedRect.contains(text.rect.intersected(truth.rect())),
             qPrintable(u"baked rect does not cover the text"_s));
    QCOMPARE(baked->opa, 255);
    QVERIFY(!baked->blend);
    QCOMPARE(QImage(dir.filePath(baked->src)).size(), bakedRect.size());

    // Compose the images and the plain filled rectangles in paint order the
    // way LVGL draws them (sRGB source-over), once as exported and once with
    // the text layer's raw raster at its own rect in place of the bake
    auto compose = [&](bool raw) {
        QImage canvas(model.size(), QImage::Format_ARGB32_Premultiplied);
        canvas.fill(Qt::transparent);
        QPainter p(&canvas);
        for (const Obj &o : ex.objs) {
            if (o.type == "lv_obj"_L1 && o.bgOpa > 0 && o.radius == 0) {
                QColor c = QColor::fromRgb(o.bgColor);
                c.setAlpha(o.bgOpa);
                p.fillRect(QRect(o.x, o.y, o.width, o.height), c);
                continue;
            }
            if (o.type != "lv_image"_L1)
                continue;
            if (raw && &o == baked) {
                p.drawImage(text.rect.topLeft(), text.image);
                continue;
            }
            const QImage img(dir.filePath(o.src));
            if (img.isNull())
                return QImage();
            p.setOpacity(o.opa / 255.0);
            p.drawImage(QPoint(o.x, o.y), img);
            p.setOpacity(1.0);
        }
        p.end();
        return canvas.convertToFormat(QImage::Format_ARGB32);
    };
    const QImage exported = compose(false);
    const QImage rawRaster = compose(true);
    QVERIFY(!exported.isNull());
    QVERIFY(!rawRaster.isNull());

    // Tolerance: 2 levels per channel. The bake copies the Image Data, so
    // measured, every pixel of the baked region and of the whole canvas is
    // exact on these files (max difference 0). The text layer's raw raster
    // in its place, which is what was exported before the bake, misses the
    // effects: measured 0.63 (with_effect), 0.67 (list_bullet_with_effect)
    // and 0.69 (drop_shadow) of the region within the tolerance.
    constexpr int Tolerance = 2;
    const QRect area = bakedRect.intersected(truth.rect());
    QVERIFY(!area.isEmpty());
    const Score s = compare(exported, truth, area, Tolerance);
    const Score whole = compare(exported, truth, truth.rect(), Tolerance);
    const Score raw = compare(rawRaster, truth, area, Tolerance);
    qInfo().noquote() << psd << u"within %1 levels over %2: exported %3 (max %4), raw layer raster %5 (max %6); whole canvas %7 (max %8)"_s
                                     .arg(Tolerance).arg(u"%1x%2+%3+%4"_s.arg(area.width()).arg(area.height()).arg(area.x()).arg(area.y()))
                                     .arg(s.within, 0, 'f', 4).arg(s.maxDiff)
                                     .arg(raw.within, 0, 'f', 4).arg(raw.maxDiff)
                                     .arg(whole.within, 0, 'f', 4).arg(whole.maxDiff);
    QVERIFY2(s.within >= 0.999, qPrintable(QString::number(s.within)));
    QVERIFY2(whole.within >= 0.999, qPrintable(QString::number(whole.within)));
    // The effects are what the raw raster misses
    QVERIFY2(raw.within < 0.9,
             qPrintable(u"raw %1 (max %2)"_s.arg(raw.within).arg(raw.maxDiff)));
}

void tst_PsdExporterLvglTextEffect::textWithoutEffect_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<bool>("label");
    // Montserrat at a size LVGL has: an lv_label
    QTest::newRow("text/nobreak") << u"text/nobreak.psd"_s << true;
    // Not drawable by lv_label: the layer raster, not a bake
    QTest::newRow("text/small_font") << u"text/small_font.psd"_s << false;
}

void tst_PsdExporterLvglTextEffect::textWithoutEffect()
{
    QFETCH(QString, psd);
    QFETCH(bool, label);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(psd));
    QList<TextLayer> texts;
    collectTextLayers(model, {}, &texts);
    QCOMPARE(texts.size(), 1);

    Export ex;
    QVERIFY(exportLvgl(model, &ex));
    QVERIFY2(!ex.code.contains("_baked"_L1), "text without effects is not baked");
    QCOMPARE(ex.code.contains("lv_label_create"_L1), label);
}

QTEST_MAIN(tst_PsdExporterLvglTextEffect)
#include "tst_psdexporter_lvgl_text_effect.moc"
