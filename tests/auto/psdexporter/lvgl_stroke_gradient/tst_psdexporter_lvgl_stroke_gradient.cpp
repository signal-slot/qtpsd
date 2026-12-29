// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

using namespace Qt::StringLiterals;

// LVGL borders are one colour, so a shape layer whose stroke is painted with a
// linear or radial gradient is drawn natively with LVGL's vector drawing: an
// lv_canvas at the layer's place whose generated code fills the shape and
// strokes it with an lv_draw_vector stroke gradient. That is draw commands,
// not an image: no image of the layer is generated, and the stroke is not
// reported (owner, 2026-12-23: only what LVGL cannot express stays
// unsupported). Fixtures: psd-zoo shape/stroke_gradient*.psd.

namespace {

const QPsdShapeLayerItem *findGradientStroke(const QPsdExporterTreeItemModel &model, const QModelIndex &parent = {})
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(index));
        if (shape && shape->pen().style() != Qt::NoPen && shape->pen().brush().gradient())
            return shape;
        if (const auto *found = findGradientStroke(model, index))
            return found;
    }
    return nullptr;
}

int imageLayerCount(const QPsdExporterTreeItemModel &model, const QModelIndex &parent = {})
{
    int n = 0;
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Image)
            ++n;
        n += imageLayerCount(model, index);
    }
    return n;
}

} // namespace

class tst_PsdExporterLvglStrokeGradient : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void strokeGradient_data();
    void strokeGradient();
};

void tst_PsdExporterLvglStrokeGradient::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::plugin("LVGL"));
    if (!QFileInfo::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/shape/stroke_gradient.psd")))
        QSKIP("psd-zoo submodule is not checked out");
}

void tst_PsdExporterLvglStrokeGradient::strokeGradient_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("stroke_gradient") << u"shape/stroke_gradient.psd"_s;
    QTest::newRow("stroke_gradient_perceptual") << u"shape/stroke_gradient_perceptual.psd"_s;
}

void tst_PsdExporterLvglStrokeGradient::strokeGradient()
{
    QFETCH(QString, file);
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file));
    QVERIFY(model.rowCount() > 0);

    const auto *shape = findGradientStroke(model);
    QVERIFY2(shape, "no shape layer with a gradient stroke");
    const QRect rect = shape->rect();
    const QString shapeName = shape->name();
    const int imageLayers = imageLayerCount(model);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto *plugin = QPsdExporterPlugin::plugin("LVGL");
    QVERIFY(plugin->exportTo(&model, dir.path(), config));
    QFile f(dir.filePath(u"main_screen.c"_s));
    QVERIFY(f.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString code = QString::fromUtf8(f.readAll());

    // No colour border stands in for the gradient stroke
    QVERIFY2(!code.contains(u"lv_obj_set_style_border_color"_s), "a colour border is left in the output");

    // The shape is kept: an lv_canvas at the layer's place
    static const QRegularExpression canvasRe(u"lv_obj_t \\* (\\w+) = lv_canvas_create\\("_s);
    bool kept = false;
    for (auto it = canvasRe.globalMatch(code); it.hasNext();) {
        const QString var = it.next().captured(1);
        const QRegularExpression posRe(u"lv_obj_set_pos\\(%1, (-?\\d+), (-?\\d+)\\)"_s.arg(var));
        const auto pm = posRe.match(code);
        if (pm.hasMatch() && pm.captured(1).toInt() == rect.x() && pm.captured(2).toInt() == rect.y()) {
            kept = true;
            break;
        }
    }
    QVERIFY2(kept, qPrintable(u"no lv_canvas for the gradient stroke layer:\n"_s + code));

    // The stroke is a vector stroke gradient with its stops
    QVERIFY2(code.contains(u"lv_draw_vector_dsc_set_stroke_linear_gradient(dsc, "_s)
                 || code.contains(u"lv_draw_vector_dsc_set_stroke_radial_gradient(dsc, "_s),
             qPrintable(code));
    QVERIFY2(code.contains(u"lv_draw_vector_dsc_set_stroke_gradient_color_stops(dsc, stroke_stops, "_s),
             qPrintable(code));
    QVERIFY2(!code.contains(u"lv_draw_vector_dsc_set_stroke_color("_s), qPrintable(code));
    // The canvas keeps its alpha
    QVERIFY2(code.contains(u"buf->header.cf = LV_COLOR_FORMAT_ARGB8888_PREMULTIPLIED;"_s), qPrintable(code));

    // No image is generated for it: only the image layers have one
    QCOMPARE(code.count(u"lv_image_create("_s), imageLayers);
    const QStringList pngs = QDir(dir.filePath(u"images"_s)).entryList({ u"*.png"_s }, QDir::Files);
    QVERIFY2(pngs.size() <= imageLayers, qPrintable(pngs.join(u", "_s)));

    // The stroke is drawn, so it is not reported
    const QPsdExporterPlugin::UnsupportedAttribute omitted { shapeName, u"gradient stroke"_s };
    QVERIFY2(!plugin->unsupportedAttributes().contains(omitted), qPrintable(shapeName));
}

QTEST_MAIN(tst_PsdExporterLvglStrokeGradient)
#include "tst_psdexporter_lvgl_stroke_gradient.moc"
