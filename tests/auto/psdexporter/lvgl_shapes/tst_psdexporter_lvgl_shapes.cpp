// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Checks the C code the LVGL plugin generates for psd-zoo shape files
// (strokes, no-fill shapes, ellipses, custom paths, pattern fills and
// strokes). Only psd-zoo files and their Photoshop-merged Image Data are
// used.
//
// What LVGL cannot draw of a shape stays unsupported (owner, 2026-12-23):
// the shape is kept as a native lv_obj, the attribute is reported, and no
// image of the shape is generated.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_PsdExporterLvglShapes : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void noFill();
    void ellipsesStayNative_data();
    void ellipsesStayNative();
    void strokedRoundedRect();
    void unsupportedStaysNative_data();
    void unsupportedStaysNative();

private:
    // What an export of a file with a single shape layer kept and reported
    struct ShapeExport {
        QString code;
        QString shapeName;    // the shape layer's name
        int imageLayers = 0;  // image layers of the file (each has an lv_image)
        QStringList pngs;     // files in images/
        QList<QPsdExporterPlugin::UnsupportedAttribute> omitted;
    };
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
    QImage mergedImage(const QString &rel) const;
    QString exportFile(const QString &rel, const QDir &out) const;
    ShapeExport exportShape(const QString &rel, const QDir &out) const;
    // The shape layer is an lv_obj, no image stands in for it, and attribute
    // is reported for it
    static void verifyKeptAndReported(const ShapeExport &e, const QString &attribute);
};

void tst_PsdExporterLvglShapes::initTestCase()
{
    if (zoo("shape/no_fill.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
}

QImage tst_PsdExporterLvglShapes::mergedImage(const QString &rel) const
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(rel));
    return model.guiLayerTreeItemModel()->mergedImage().convertToFormat(QImage::Format_ARGB32);
}

QString tst_PsdExporterLvglShapes::exportFile(const QString &rel, const QDir &out) const
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(rel));
    auto exporter = QPsdExporterPlugin::plugin("LVGL");
    Q_ASSERT(exporter);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    exporter->exportTo(&model, out.absolutePath(), config);
    QFile f(out.filePath("main_screen.c"));
    if (!f.open(QFile::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll());
}

void tst_PsdExporterLvglShapes::noFill()
{
    QTemporaryDir tmp;
    const QString code = exportFile("shape/no_fill.psd", QDir(tmp.path()));
    QVERIFY(!code.isEmpty());
    // A shape without fill must not paint a background, and its pen is a border
    QVERIFY2(code.contains("lv_obj_set_pos(obj_1, 28, 28);"), qPrintable(code));
    QVERIFY2(code.contains("lv_obj_set_size(obj_1, 144, 144);"), qPrintable(code));
    QVERIFY2(code.contains("lv_obj_set_style_bg_opa(obj_1, 0, 0);"), qPrintable(code));
    QVERIFY2(!code.contains("lv_obj_set_style_bg_color(obj_1"), qPrintable(code));
    QVERIFY2(code.contains("lv_obj_set_style_border_color(obj_1, lv_color_hex(0xff0000), 0);"), qPrintable(code));
    QVERIFY2(code.contains("lv_obj_set_style_border_width(obj_1, 3, 0);"), qPrintable(code));
    // Photoshop's merged image: the 3px red pen lies on the outline of this box
    const QImage truth = mergedImage("shape/no_fill.psd");
    // The red outline spans exactly the exported box (28,28 144x144)
    QCOMPARE(QColor(truth.pixel(28, 100)).red(), 255);
    QVERIFY(QColor(truth.pixel(28, 100)).green() < 160);
    QCOMPARE(QColor(truth.pixel(27, 100)).name(), QString("#ffffff"));
    QVERIFY(QColor(truth.pixel(70, 70)).green() > 200); // interior is not filled
}

tst_PsdExporterLvglShapes::ShapeExport tst_PsdExporterLvglShapes::exportShape(const QString &rel, const QDir &out) const
{
    ShapeExport e;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(rel));
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int i = 0; i < model.rowCount(parent); ++i) {
            const QModelIndex index = model.index(i, 0, parent);
            const auto *item = model.layerItem(index);
            if (item && item->type() == QPsdAbstractLayerItem::Image)
                ++e.imageLayers;
            if (item && item->type() == QPsdAbstractLayerItem::Shape)
                e.shapeName = item->name();
            walk(index);
        }
    };
    walk({});
    auto exporter = QPsdExporterPlugin::plugin("LVGL");
    Q_ASSERT(exporter);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    exporter->exportTo(&model, out.absolutePath(), config);
    e.omitted = exporter->unsupportedAttributes();
    e.pngs = QDir(out.filePath("images")).entryList({ "*.png" }, QDir::Files);
    QFile f(out.filePath("main_screen.c"));
    if (f.open(QFile::ReadOnly))
        e.code = QString::fromUtf8(f.readAll());
    return e;
}

void tst_PsdExporterLvglShapes::verifyKeptAndReported(const ShapeExport &e, const QString &attribute)
{
    QVERIFY(!e.code.isEmpty());
    QVERIFY(!e.shapeName.isEmpty());
    // Kept: one lv_obj per shape, beside the root's own
    QVERIFY2(e.code.count("lv_obj_create(") >= 2, qPrintable(e.code));
    // No generated image: only the image layers have one
    QCOMPARE(e.code.count("lv_image_create("), e.imageLayers);
    QVERIFY2(e.pngs.size() <= e.imageLayers, qPrintable(e.pngs.join(", ")));
    // Reported
    const QPsdExporterPlugin::UnsupportedAttribute expected { e.shapeName, attribute };
    QVERIFY2(e.omitted.contains(expected), qPrintable(e.shapeName + ": " + attribute));
}

void tst_PsdExporterLvglShapes::ellipsesStayNative_data()
{
    QTest::addColumn<QString>("psd");
    QTest::newRow("ellipse_tall") << "shape/ellipse_tall.psd";
    QTest::newRow("ellipse_wide") << "shape/ellipse_wide.psd";
}

void tst_PsdExporterLvglShapes::ellipsesStayNative()
{
    QFETCH(QString, psd);
    QTemporaryDir tmp;
    const ShapeExport e = exportShape(psd, QDir(tmp.path()));
    // lv_obj radius draws a stadium, the nearest shape LVGL has; the
    // ellipse geometry is reported
    verifyKeptAndReported(e, "ellipse geometry");
    QVERIFY2(e.code.contains("lv_obj_set_style_radius(obj_"), qPrintable(e.code));
    QVERIFY2(e.code.contains("lv_obj_set_style_bg_color(obj_"), qPrintable(e.code));
}

void tst_PsdExporterLvglShapes::strokedRoundedRect()
{
    QTemporaryDir tmp;
    const QString code = exportFile("shape/vector_stroke.psd", QDir(tmp.path()));
    QVERIFY(!code.isEmpty());
    const QImage truth = mergedImage("shape/vector_stroke.psd");
    QRect bb;
    for (int y = 0; y < truth.height(); ++y)
        for (int x = 0; x < truth.width(); ++x)
            if (truth.pixel(x, y) != 0xffffffff)
                bb |= QRect(x, y, 1, 1);
    QCOMPARE(bb, QRect(28, 28, 144, 144));
    QVERIFY2(code.contains("lv_obj_set_pos(obj_1, 28, 28);"), qPrintable(code));
    QVERIFY2(code.contains("lv_obj_set_size(obj_1, 144, 144);"), qPrintable(code));
    QVERIFY2(code.contains("lv_obj_set_style_bg_color(obj_1, lv_color_hex(0x6496c8), 0);"), qPrintable(code));
    QVERIFY2(code.contains("lv_obj_set_style_border_color(obj_1, lv_color_hex(0xff0000), 0);"), qPrintable(code));
    QVERIFY2(code.contains("lv_obj_set_style_border_width(obj_1, 3, 0);"), qPrintable(code));
}

void tst_PsdExporterLvglShapes::unsupportedStaysNative_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<QString>("attribute");
    // Two rectangles on one layer: a custom path
    QTest::newRow("multiple_on_layer") << "shape/multiple_on_layer.psd" << "path geometry";
    QTest::newRow("pattern_fill_angle") << "shape/pattern_fill_angle.psd" << "pattern fill";
    QTest::newRow("fill_pattern") << "fill/pattern.psd" << "pattern fill";
    QTest::newRow("multiple_masks") << "mask/multiple_masks.psd" << "layer mask";
    QTest::newRow("stroke_pattern_angle") << "shape/stroke_pattern_angle.psd" << "pattern stroke";
}

// Shapes LVGL cannot draw in full keep their lv_obj; only the attribute is
// left out and reported
void tst_PsdExporterLvglShapes::unsupportedStaysNative()
{
    QFETCH(QString, psd);
    QFETCH(QString, attribute);
    QTemporaryDir tmp;
    const ShapeExport e = exportShape(psd, QDir(tmp.path()));
    verifyKeptAndReported(e, attribute);
    if (attribute == "path geometry"_L1) {
        // A placeholder: neither fill nor stroke stands in for the path
        QVERIFY2(!e.code.contains("lv_obj_set_style_bg_color(obj_"), qPrintable(e.code));
        QVERIFY2(!e.code.contains("lv_obj_set_style_border_color(obj_"), qPrintable(e.code));
    } else if (attribute == "pattern stroke"_L1) {
        // No solid border stands in for the pattern
        QVERIFY2(!e.code.contains("lv_obj_set_style_border_color(obj_"), qPrintable(e.code));
    }
}

QTEST_MAIN(tst_PsdExporterLvglShapes)
#include "tst_psdexporter_lvgl_shapes.moc"
