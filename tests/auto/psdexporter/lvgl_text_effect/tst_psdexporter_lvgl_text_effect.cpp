// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// LVGL draws a text layer with layer effects as a native lv_label and leaves
// out the effects lv_label cannot draw (owner, 2026-12-23: what LVGL cannot
// express stays unsupported). Strokes, shadows, glows and bevels on text
// used to be baked from the Photoshop-merged composite; now the label is
// kept, each effect is reported as "layer name + attribute", and no image of
// the text is written (no *_baked.png, no layer raster).
//
// Text without effects is an lv_label as well and reports no effect.

#include "policyfixtures.h"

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

struct Export {
    QTemporaryDir tmp;
    QString code;
    QList<Obj> objs;
};

bool exportLvgl(const QPsdExporterTreeItemModel &model, Export *out)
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
    out->code = QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    out->objs = parseC(out->code);
    return true;
}

// The text is a label, reports effect and has no image
void checkText(const QPsdExporterTreeItemModel &model, const TextLayer &text, const QString &effect)
{
    Export ex;
    QVERIFY(exportLvgl(model, &ex));
    const QDir dir(ex.tmp.path());

    // The text is an lv_label; no image shows it. The other labels are the
    // copies that draw its drop shadow, commented as such.
    QCOMPARE(ex.code.count("lv_label_create("_L1) - ex.code.count("/* drop shadow of the text */"_L1), 1);
    QVERIFY(ex.code.contains(u"lv_label_set_text("_s));
    QVERIFY(!ex.code.contains("_baked"_L1));
    for (const Obj &o : ex.objs) {
        if (o.type != "lv_image"_L1)
            continue;
        QVERIFY2(QRect(o.x, o.y, o.width, o.height) != text.rect, qPrintable(o.src));
        QVERIFY2(QImage(dir.filePath(o.src)).convertToFormat(QImage::Format_ARGB32) != text.image,
                 qPrintable(o.src + u" is the text raster"_s));
    }

    // The effect is reported for the text layer, in the warning and the report file
    const auto omitted = QPsdExporterPlugin::plugin("LVGL")->unsupportedAttributes();
    bool found = false;
    for (const auto &u : omitted)
        found |= u.layerName == text.name && u.attribute == effect;
    QVERIFY2(found, qPrintable(u"'%1' is not reported for '%2'"_s.arg(effect, text.name)));
    QFile report(dir.filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    QVERIFY(report.open(QIODevice::ReadOnly | QIODevice::Text));
    QVERIFY(QString::fromUtf8(report.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")).contains(text.name + u'\t' + effect));
}

} // namespace

class tst_PsdExporterLvglTextEffect : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void textEffect_data();
    void textEffect();
    void textStrokeFixture();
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
    QTest::addColumn<QString>("effect");
    // Drop shadow on the text (its stroke is disabled in the file)
    QTest::newRow("text/with_effect") << u"text/with_effect.psd"_s << u"drop shadow effect"_s;
    // A bulleted list with effects
    QTest::newRow("text/list_bullet_with_effect") << u"text/list_bullet_with_effect.psd"_s << u"drop shadow effect"_s;
    // A drop shadow on the text
    QTest::newRow("text/drop_shadow") << u"text/drop_shadow.psd"_s << u"drop shadow effect"_s;
}

void tst_PsdExporterLvglTextEffect::textEffect()
{
    QFETCH(QString, psd);
    QFETCH(QString, effect);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(psd));
    QList<TextLayer> texts;
    collectTextLayers(model, {}, &texts);
    QCOMPARE(texts.size(), 1);
    checkText(model, texts.first(), effect);
}

// A PsdWriter-made text layer with a stroke effect (tests/auto/psdexporter/
// shared/policyfixtures.h): the label is kept, the stroke is reported
void tst_PsdExporterLvglTextEffect::textStrokeFixture()
{
    QTemporaryDir tmp;
    QString error;
    const QString path = PolicyFixtures::writeTextStroke(tmp.path(), &error);
    QVERIFY2(!path.isEmpty(), qPrintable(error));
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(path);
    QList<TextLayer> texts;
    collectTextLayers(model, {}, &texts);
    QCOMPARE(texts.size(), 1);
    QCOMPARE(texts.first().name, QString::fromLatin1(PolicyFixtures::TextLayerName));
    checkText(model, texts.first(), u"stroke effect"_s);
}

void tst_PsdExporterLvglTextEffect::textWithoutEffect_data()
{
    QTest::addColumn<QString>("psd");
    QTest::newRow("text/nobreak") << u"text/nobreak.psd"_s;
    QTest::newRow("text/small_font") << u"text/small_font.psd"_s;
}

void tst_PsdExporterLvglTextEffect::textWithoutEffect()
{
    QFETCH(QString, psd);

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
    QCOMPARE(ex.code.count("lv_label_create("_L1), 1);
    for (const auto &u : QPsdExporterPlugin::plugin("LVGL")->unsupportedAttributes())
        QVERIFY2(!u.attribute.endsWith(" effect"_L1), qPrintable(u.attribute));
}

QTEST_MAIN(tst_PsdExporterLvglTextEffect)
#include "tst_psdexporter_lvgl_text_effect.moc"
