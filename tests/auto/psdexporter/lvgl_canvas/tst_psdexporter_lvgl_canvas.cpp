// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Text sizing of the LVGL exporter on large and high-dpi canvases. LVGL only
// ships Montserrat up to 48 px, so larger text is exported from the text
// layer's own raster; point text must not wrap, and labels sit on the
// Photoshop baseline. Pixel checks compare with the Photoshop-merged Image
// Data of the same file, the only ground truth used here.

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

// Fraction of the pixels of `area` that are within a small tolerance, both
// images flattened over white
qreal similarity(const QImage &a, const QImage &b, const QRect &area)
{
    auto flat = [&](const QImage &i) {
        QImage out(area.size(), QImage::Format_RGB32);
        out.fill(Qt::white);
        QPainter p(&out);
        p.drawImage(QPoint(0, 0), i, area);
        return out;
    };
    const QImage x = flat(a), y = flat(b);
    qint64 good = 0;
    for (int j = 0; j < x.height(); ++j) {
        const QRgb *l1 = reinterpret_cast<const QRgb *>(x.constScanLine(j));
        const QRgb *l2 = reinterpret_cast<const QRgb *>(y.constScanLine(j));
        for (int i = 0; i < x.width(); ++i) {
            if (qAbs(qRed(l1[i]) - qRed(l2[i])) <= 24 && qAbs(qGreen(l1[i]) - qGreen(l2[i])) <= 24
                && qAbs(qBlue(l1[i]) - qBlue(l2[i])) <= 24)
                ++good;
        }
    }
    return qreal(good) / qMax(1, x.width() * x.height());
}

} // namespace

class tst_PsdExporterLvglCanvas : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void canvasText_data();
    void canvasText();
    void paragraphTextWraps();
    void alignedPointText_data();
    void alignedPointText();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
    // Exports into dir; returns the generated C code
    QString exportFile(const QString &rel, const QDir &out, QImage *truth, QSize *size,
                       QList<TextLayer> *texts) const;
};

void tst_PsdExporterLvglCanvas::initTestCase()
{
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
    return QString::fromUtf8(f.readAll());
}

void tst_PsdExporterLvglCanvas::canvasText_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<bool>("raster"); // the text is larger than 48 px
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
    QFETCH(bool, raster);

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
    QCOMPARE(text.largestFont > 48, raster);

    // LVGL has no Montserrat above 48 px
    static const QRegularExpression anyFont(R"(lv_font_montserrat_(\d+))");
    for (auto it = anyFont.globalMatch(code); it.hasNext();) {
        const int font = it.next().captured(1).toInt();
        QVERIFY2(font <= 48, qPrintable(u"font %1 in %2"_s.arg(font).arg(psd)));
    }

    const QList<Obj> objs = parseC(code);
    QList<Obj> labels;
    for (const Obj &o : objs) {
        if (o.type == "lv_label"_L1)
            labels.append(o);
    }
    for (const Obj &label : labels) {
        QVERIFY(label.font >= 8 && label.font <= 48);
        // Point text keeps its lines: a non-wrapping long mode is set
        QVERIFY2(!label.longMode.isEmpty(), "point text label must set a long mode");
        QVERIFY2(!label.longMode.contains("WRAP"_L1), qPrintable(label.longMode));
    }

    if (raster) {
        // Large text is drawn from the text layer's own raster
        QVERIFY2(labels.isEmpty(), "text above 48 px must not become an lv_label");
        const Obj *image = nullptr;
        for (const Obj &o : objs) {
            if (o.type == "lv_image"_L1 && o.x == text.rect.x() && o.y == text.rect.y()
                && o.width.toInt() == text.rect.width() && o.height.toInt() == text.rect.height())
                image = &o;
        }
        QVERIFY2(image, "large text must become an lv_image at the layer's position");
        QVERIFY(image->src.startsWith("images/"_L1));
        const QImage png(dir.filePath(image->src));
        QVERIFY(!png.isNull());
        // It is the layer raster, not a crop of the merged composite
        QCOMPARE(png.size(), text.image.size());
        QCOMPARE(png.convertToFormat(QImage::Format_ARGB32),
                 text.image.convertToFormat(QImage::Format_ARGB32));

        // Composed in order, the images reproduce the Image Data where the
        // text is. The layer raster measures 0.92 to 0.97 here; moving it by
        // 3 px drops that to 0.59 to 0.86.
        QImage canvas(size, QImage::Format_ARGB32_Premultiplied);
        canvas.fill(Qt::transparent);
        {
            QPainter p(&canvas);
            for (const Obj &o : objs) {
                if (o.type != "lv_image"_L1)
                    continue;
                const QImage img(dir.filePath(o.src));
                p.drawImage(QRect(o.x, o.y, o.width.toInt(), o.height.toInt()), img);
            }
        }
        const QRect area = text.rect.intersected(QRect(QPoint(0, 0), size));
        QVERIFY(!area.isEmpty());
        const qreal s = similarity(canvas, truth, area);
        qInfo() << psd << "text area similarity to Image Data" << s;
        QVERIFY2(s >= 0.9,qPrintable(QString::number(s)));
    } else {
        QCOMPARE(labels.size(), 1);
        const Obj &label = labels.first();
        QCOMPARE(label.font, 48);
        QCOMPARE(label.text, text.name);
        // Left-aligned point text grows with its content
        QCOMPARE(label.width, "LV_SIZE_CONTENT"_L1);
        // Montserrat 48: line_height 52, base_line 9. The baseline is on the
        // Photoshop text origin, so the label is not pushed down by the
        // Roboto-measured box.
        QCOMPARE(label.height, "52"_L1);
        QCOMPARE(label.y + 52 - 9, qRound(text.origin.y()));
        QVERIFY(label.y >= 0 && label.y + 52 <= size.height());
    }
}

void tst_PsdExporterLvglCanvas::paragraphTextWraps()
{
    QTemporaryDir tmp;
    tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QList<TextLayer> texts;
    const QString code = exportFile("text/paragraph_box.psd", QDir(tmp.path()), nullptr, nullptr, &texts);
    QVERIFY(!code.isEmpty());
    QCOMPARE(texts.size(), 1);
    QCOMPARE(texts.first().type, QPsdTextLayerItem::TextType::ParagraphText);
    QVERIFY(texts.first().largestFont <= 48);

    const QList<Obj> objs = parseC(code);
    int labels = 0;
    for (const Obj &o : objs) {
        if (o.type != "lv_label"_L1)
            continue;
        ++labels;
        // Paragraph text keeps LVGL's default wrapping inside its frame
        QVERIFY2(o.longMode.isEmpty(), qPrintable(o.longMode));
        QVERIFY(o.width.toInt() > 0);
    }
    QCOMPARE(labels, 1);
}

void tst_PsdExporterLvglCanvas::alignedPointText_data()
{
    QTest::addColumn<QString>("psd");
    QTest::newRow("text/align_center") << "text/align_center.psd";
    QTest::newRow("text/align_right") << "text/align_right.psd";
}

void tst_PsdExporterLvglCanvas::alignedPointText()
{
    QFETCH(QString, psd);
    QTemporaryDir tmp;
    tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QList<TextLayer> texts;
    const QString code = exportFile(psd, QDir(tmp.path()), nullptr, nullptr, &texts);
    QVERIFY(!code.isEmpty());
    QCOMPARE(texts.size(), 1);
    const TextLayer &text = texts.first();
    if (text.type != QPsdTextLayerItem::TextType::PointText)
        QSKIP("not point text");

    QList<Obj> labels;
    for (const Obj &o : parseC(code)) {
        if (o.type == "lv_label"_L1)
            labels.append(o);
    }
    QCOMPARE(labels.size(), 1);
    const Obj &label = labels.first();
    QCOMPARE(label.longMode, "LV_LABEL_LONG_MODE_CLIP"_L1);
    // The box is wider than the PSD-measured text so Montserrat fits, and
    // stays anchored where the alignment anchors it
    const int width = label.width.toInt();
    QVERIFY(width >= 2 * qFloor(text.bounds.width()));
    if (text.alignment & Qt::AlignHCenter)
        QVERIFY(qAbs(label.x + width / 2.0 - text.bounds.center().x()) <= 1.5);
    else if (text.alignment & Qt::AlignRight)
        QVERIFY(qAbs(label.x + width - text.bounds.right()) <= 1.5);
    else
        QFAIL("unexpected alignment");
}

QTEST_MAIN(tst_PsdExporterLvglCanvas)
#include "tst_psdexporter_lvgl_canvas.moc"
