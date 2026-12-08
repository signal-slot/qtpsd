// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Checks the C code the LVGL plugin generates for psd-zoo shape files
// (strokes, no-fill shapes, ellipses). Only psd-zoo files and their
// Photoshop-merged Image Data are used.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

class tst_PsdExporterLvglShapes : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void noFill();
    void ellipsesUseRaster_data();
    void ellipsesUseRaster();
    void strokedRoundedRect();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
    QImage mergedImage(const QString &rel) const;
    QString exportFile(const QString &rel, const QDir &out) const;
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

void tst_PsdExporterLvglShapes::ellipsesUseRaster_data()
{
    QTest::addColumn<QString>("psd");
    QTest::newRow("ellipse_tall") << "shape/ellipse_tall.psd";
    QTest::newRow("ellipse_wide") << "shape/ellipse_wide.psd";
}

void tst_PsdExporterLvglShapes::ellipsesUseRaster()
{
    QFETCH(QString, psd);
    QTemporaryDir tmp;
    const QString code = exportFile(psd, QDir(tmp.path()));
    QVERIFY(!code.isEmpty());
    // lv_obj radius would draw a stadium, not an ellipse
    QVERIFY2(code.contains("lv_image_create"), qPrintable(code));
    QVERIFY2(!code.contains("lv_obj_set_style_radius(obj_"), qPrintable(code));
    QVERIFY2(!code.contains("lv_obj_set_style_bg_color(obj_"), qPrintable(code));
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

QTEST_MAIN(tst_PsdExporterLvglShapes)
#include "tst_psdexporter_lvgl_shapes.moc"
