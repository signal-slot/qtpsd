// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Text of the LVGL exporter on large and high-dpi canvases. LVGL only ships
// Montserrat up to 48 px, and these files are set in Roboto: the text stays a
// native lv_label with the nearest built-in Montserrat (owner, 2026-12-23: no
// image of the text), and the font family, and a size above 48 px, are
// reported for the layer.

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

// One object of the generated C code
struct Obj {
    QString type; // lv_obj, lv_image, lv_label or lv_button
    int x = 0, y = 0;
    QString width, height;
    QString src;      // path below the export directory
    int font = -1;    // Montserrat size, -1 when unset
    QString longMode; // empty when lv_label_set_long_mode is not called
    QString text;
};

QList<Obj> parseC(const QString &code)
{
    QList<Obj> objs;
    QHash<QString, qsizetype> byVar;
    static const QRegularExpression create(R"(lv_obj_t \* (\w+) = (lv_\w+)_create\()");
    static const QRegularExpression pos(R"(lv_obj_set_pos\((\w+), (-?\d+), (-?\d+)\))");
    static const QRegularExpression size(R"(lv_obj_set_size\((\w+), (\w+), (\w+)\))");
    static const QRegularExpression src("lv_image_set_src\\((\\w+), \"A:([^\"]+)\"\\)");
    static const QRegularExpression font(R"(lv_obj_set_style_text_font\((\w+), &lv_font_montserrat_(\d+), 0\))");
    static const QRegularExpression longMode(R"(lv_label_set_long_mode\((\w+), (\w+)\))");
    static const QRegularExpression text("lv_label_set_text\\((\\w+), \"(.*)\"\\);");
    for (const QString &line : code.split('\n')) {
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
            if (Obj *o = obj(m)) { o->width = m.captured(2); o->height = m.captured(3); }
        } else if (const auto m = src.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) o->src = m.captured(2);
        } else if (const auto m = font.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) o->font = m.captured(2).toInt();
        } else if (const auto m = longMode.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) o->longMode = m.captured(2);
        } else if (const auto m = text.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) o->text = m.captured(2);
        }
    }
    return objs;
}

struct TextLayer {
    QString name;
    int largestFont = 0; // px, rounded
    QPsdTextLayerItem::TextType type = QPsdTextLayerItem::TextType::PointText;
    QRect rect;
    QPointF origin;
    QImage image;
    Qt::Alignment alignment;
    QRectF bounds;
};

void collectTextLayers(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, QList<TextLayer> *out)
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        const auto *item = model.layerItem(index);
        if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(item)) {
            TextLayer layer;
            layer.name = text->name();
            for (const auto &run : text->runs())
                layer.largestFont = qMax(layer.largestFont, qRound(run.font.pointSizeF()));
            if (!text->runs().isEmpty())
                layer.alignment = text->runs().first().alignment;
            layer.type = text->textType();
            layer.rect = text->rect();
            layer.origin = text->textOrigin();
            layer.image = text->image();
            layer.bounds = text->bounds();
            out->append(layer);
        }
        collectTextLayers(model, index, out);
    }
}

} // namespace

class tst_PsdExporterLvglCanvas : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void canvasText_data();
    void canvasText();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
    // Exports into dir; returns the generated C code
    QString exportFile(const QString &rel, const QDir &out, QImage *truth, QSize *size,
                       QList<TextLayer> *texts) const;
};

void tst_PsdExporterLvglCanvas::initTestCase()
{
    // The expectations are those of the built-in Montserrat fonts, whatever
    // font files the host has for TinyTTF
    qputenv("QTPSD_LVGL_TTF_FONTS", "0");
    if (zoo("canvas/landscape.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("LVGL"));
}

QString tst_PsdExporterLvglCanvas::exportFile(const QString &rel, const QDir &out, QImage *truth,
                                              QSize *size, QList<TextLayer> *texts) const
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(rel));
    if (truth)
        *truth = model.guiLayerTreeItemModel()->mergedImage();
    if (size)
        *size = model.size();
    if (texts)
        collectTextLayers(model, {}, texts);
    auto exporter = QPsdExporterPlugin::plugin("LVGL");
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!exporter->exportTo(&model, out.absolutePath(), config))
        return {};
    QFile f(out.filePath("main_screen.c"));
    if (!f.open(QFile::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
}

void tst_PsdExporterLvglCanvas::canvasText_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<bool>("large"); // the text is larger than 48 px
    QTest::newRow("canvas/landscape") << "canvas/landscape.psd" << false;
    QTest::newRow("canvas/portrait") << "canvas/portrait.psd" << false;
    QTest::newRow("canvas/large") << "canvas/large.psd" << true;
    QTest::newRow("document/dpi_300") << "document/dpi_300.psd" << true;
    QTest::newRow("document/resolution_150dpi") << "document/resolution_150dpi.psd" << true;
    QTest::newRow("document/high_resolution") << "document/high_resolution.psd" << true;
    QTest::newRow("document/resolution_600dpi") << "document/resolution_600dpi.psd" << true;
}

void tst_PsdExporterLvglCanvas::canvasText()
{
    QFETCH(QString, psd);
    QFETCH(bool, large);

    QTemporaryDir tmp;
    tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    const QDir dir(tmp.path());
    QImage truth;
    QSize size;
    QList<TextLayer> texts;
    const QString code = exportFile(psd, dir, &truth, &size, &texts);
    QVERIFY(!code.isEmpty());
    QCOMPARE(texts.size(), 1);
    const TextLayer &text = texts.first();
    QCOMPARE(text.type, QPsdTextLayerItem::TextType::PointText);
    QCOMPARE(text.largestFont > 48, large);

    // LVGL has no Montserrat above 48 px
    static const QRegularExpression anyFont(R"(lv_font_montserrat_(\d+))");
    for (auto it = anyFont.globalMatch(code); it.hasNext();) {
        const int font = it.next().captured(1).toInt();
        QVERIFY2(font <= 48, qPrintable(u"font %1 in %2"_s.arg(font).arg(psd)));
    }

    // The text is one label at the layer's place; no image shows it
    const QList<Obj> objs = parseC(code);
    int labels = 0;
    for (const Obj &o : objs) {
        if (o.type == "lv_label"_L1) {
            ++labels;
            QVERIFY(o.font >= 8 && o.font <= 48);
        } else if (o.type == "lv_image"_L1) {
            QVERIFY2(!(o.x == text.rect.x() && o.y == text.rect.y()
                       && o.width.toInt() == text.rect.width() && o.height.toInt() == text.rect.height()),
                     qPrintable(o.src));
        }
    }
    QCOMPARE(labels, 1);
    QVERIFY(!code.contains("_baked"_L1));

    bool family = false;
    bool tooLarge = false;
    for (const auto &u : QPsdExporterPlugin::plugin("LVGL")->unsupportedAttributes()) {
        QCOMPARE(u.layerName, text.name);
        family |= u.attribute.startsWith("font family "_L1);
        tooLarge |= u.attribute.startsWith("font size "_L1);
    }
    QVERIFY(family);
    QCOMPARE(tooLarge, large);
}

QTEST_MAIN(tst_PsdExporterLvglCanvas)
#include "tst_psdexporter_lvgl_canvas.moc"
