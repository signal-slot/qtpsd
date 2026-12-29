// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// LVGL text that lv_label cannot match exactly (any font but the built-in
// Montserrat at an even size of 8..48 px, a non-default anti-aliasing, ...)
// used to be exported as an lv_image of the text layer's own raster, with its
// coverage remapped to the Photoshop-merged composite. That is a raster
// fallback (owner, 2026-12-23: what LVGL cannot express stays unsupported):
// the text is now an lv_label at the layer's place, no image of the text is
// written, and what the label leaves out is reported for the layer.

#include "../shared/policyassert.h"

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
    for (const QString &line : code.split(u'\n')) {
        const QString t = line.trimmed();
        if (const auto m = create.match(t); m.hasMatch()) {
            byVar.insert(m.captured(1), objs.size());
            objs.append(Obj { m.captured(2) });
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

} // namespace

class tst_PsdExporterLvglTextRaster : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void textRaster_data();
    void textRaster();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + rel); }
};

void tst_PsdExporterLvglTextRaster::initTestCase()
{
    // The expectations are those of the built-in Montserrat fonts, whatever
    // font files the host has for TinyTTF
    qputenv("QTPSD_LVGL_TTF_FONTS", "0");
    if (zoo("canvas/portrait.psd"_L1).isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("LVGL"));
}

void tst_PsdExporterLvglTextRaster::textRaster_data()
{
    QTest::addColumn<QString>("psd");
    // What the label leaves out, as unsupported_attributes.txt must name it
    // for the text layer (sorted). Roboto is not bundled, so every fixture
    // reports its font family; anything else the label draws natively.
    QTest::addColumn<QStringList>("omitted");
    // Roboto 48 px: LVGL would draw lv_font_montserrat_48 instead
    QTest::newRow("canvas/portrait") << u"canvas/portrait.psd"_s << QStringList { u"font family Roboto-Regular"_s };
    QTest::newRow("canvas/landscape") << u"canvas/landscape.psd"_s << QStringList { u"font family Roboto-Regular"_s };
    // Tracking, decorations and anti-aliasing modes lv_label has no match for
    QTest::newRow("text/tracking") << u"text/tracking.psd"_s << QStringList { u"font family Roboto-Regular"_s };
    QTest::newRow("text/underline") << u"text/underline.psd"_s << QStringList { u"font family Roboto-Regular"_s };
    QTest::newRow("text/strikethrough") << u"text/strikethrough.psd"_s << QStringList { u"font family Roboto-Regular"_s };
    QTest::newRow("text/anti_alias_none") << u"text/anti_alias_none.psd"_s << QStringList { u"anti-aliasing None"_s, u"font family Roboto-Regular"_s };
    QTest::newRow("text/anti_alias_strong") << u"text/anti_alias_strong.psd"_s << QStringList { u"anti-aliasing Strong"_s, u"font family Roboto-Regular"_s };
    // Small dark text on white, where the text gamma matters most
    QTest::newRow("text/small_font") << u"text/small_font.psd"_s << QStringList { u"font family Roboto-Regular"_s };
    // Light text on a dark background: the remap goes the other way
    QTest::newRow("text/white_on_black") << u"text/white_on_black.psd"_s << QStringList { u"font family Roboto-Regular"_s };
}

void tst_PsdExporterLvglTextRaster::textRaster()
{
    QFETCH(QString, psd);
    QFETCH(QStringList, omitted);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(psd));
    const QImage truth = guiModel.mergedImage().convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(!truth.isNull(), "the file has no Image Data");
    QCOMPARE(truth.size(), model.size());
    QList<TextLayer> texts;
    collectTextLayers(model, {}, &texts);
    QCOMPARE(texts.size(), 1);
    const TextLayer &text = texts.first();
    QVERIFY(!text.image.isNull());

    QTemporaryDir tmp;
    tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(QPsdExporterPlugin::plugin("LVGL")->exportTo(&model, dir.absolutePath(), config));
    QFile file(dir.filePath(u"main_screen.c"_s));
    QVERIFY(file.open(QFile::ReadOnly));
    const QString code = QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));

    // The text layer is one lv_label; no lv_image shows it and no PNG of
    // its raster is written
    QCOMPARE(code.count("lv_label_create("_L1), 1);
    const QList<Obj> objs = parseC(code);
    const QDir images(dir.filePath(u"images"_s));
    for (const Obj &o : objs) {
        if (o.type != "lv_image"_L1)
            continue;
        QVERIFY2(QRect(o.x, o.y, o.width, o.height) != text.rect, qPrintable(o.src));
        const QImage png = QImage(dir.filePath(o.src)).convertToFormat(QImage::Format_ARGB32);
        QVERIFY2(png != text.image, qPrintable(o.src + u" is the text raster"_s));
    }
    QVERIFY(!code.contains("_baked"_L1));
    QVERIFY(!QFile::exists(images.filePath(u"merged.png"_s)));
    const Obj *label = nullptr;
    for (const Obj &o : objs) {
        if (o.type == "lv_label"_L1)
            label = &o;
    }
    QVERIFY(label);
    // At the text's place: the label's box overlaps the layer's rect
    QVERIFY2(QRect(label->x, label->y, qMax(1, label->width), qMax(1, label->height)).intersects(text.rect)
                 || label->width == 0,
             qPrintable(u"label at %1,%2"_s.arg(label->x).arg(label->y)));

    // No generated image stands in for the text layer: every image written
    // is not the text layer's (by name; the PNG content was compared above)
    const QStringList written = PolicyAssert::listImageFiles(dir.absolutePath());
    const QString snake = text.name.toLower().replace(u' ', u'_');
    for (const QString &image : written)
        QVERIFY2(!QFileInfo(image).completeBaseName().contains(snake, Qt::CaseInsensitive),
                 qPrintable(image + u" is generated for the text layer"_s));

    // unsupported_attributes.txt is exactly the omitted attributes of the
    // text layer, each named with the layer; no other layer is reported
    const auto report = PolicyAssert::readUnsupportedReport(dir.absolutePath());
    QStringList reported;
    for (const auto &entry : report) {
        QCOMPARE(entry.first, text.name);
        reported.append(entry.second);
    }
    reported.sort();
    QStringList expected = omitted;
    expected.sort();
    QCOMPARE(reported, expected);
    // The warning (in-memory list) agrees with the file
    QStringList warned;
    for (const auto &u : QPsdExporterPlugin::plugin("LVGL")->unsupportedAttributes()) {
        QCOMPARE(u.layerName, text.name);
        warned.append(u.attribute);
    }
    warned.sort();
    QCOMPARE(warned, expected);
}

QTEST_MAIN(tst_PsdExporterLvglTextRaster)
#include "tst_psdexporter_lvgl_text_raster.moc"
