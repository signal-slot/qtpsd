// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Checks the C code the LVGL plugin generates for psd-zoo shape files
// (strokes, no-fill shapes, ellipses, custom paths, pattern fills and
// strokes). Only psd-zoo files and their Photoshop-merged Image Data are
// used.
//
// What LVGL cannot draw of a shape stays unsupported (owner, 2026-12-23):
// the shape is kept as a native lv_obj, the attribute is reported, and no
// image of the shape is generated. Ellipses and custom paths are drawn with
// LVGL's vector drawing (lv_draw_vector on an lv_canvas): draw commands in
// the generated C, no image file either.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QRegularExpression>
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
    void pathIsVectorDrawn();
    void vectorFillAndStroke_data();
    void vectorFillAndStroke();
    void strokedRoundedRect();
    void unsupportedStaysNative_data();
    void unsupportedStaysNative();
    void patternFillDrawn_data();
    void patternFillDrawn();
    void patternStrokeDrawn_data();
    void patternStrokeDrawn();

private:
    // What an export of a file with a single shape layer kept and reported
    struct ShapeExport {
        QString code;
        QString shapeName;    // the shape layer's name
        int imageLayers = 0;  // image layers of the file (each has an lv_image)
        QStringList pngs;     // files in images/
        QList<QPsdExporterPlugin::UnsupportedAttribute> omitted;
    };
    QString zoo(const QString &rel) const { return QDir::isAbsolutePath(rel) ? rel : QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
    // shape/stroke_pattern_angle.psd as a copy in dir with from replaced by
    // to, of the same length, in its vector stroke (vstk); its path
    QString changedPatternStroke(const QDir &dir, const QByteArray &from, const QByteArray &to) const;
    QImage mergedImage(const QString &rel) const;
    QString exportFile(const QString &rel, const QDir &out) const;
    // change, when set, alters the shape layer before the export
    ShapeExport exportShape(const QString &rel, const QDir &out,
                            const std::function<void(QPsdShapeLayerItem *)> &change = {}) const;
    // The shape layer is an lv_obj, no image stands in for it, and attribute
    // is reported for it
    static void verifyKeptAndReported(const ShapeExport &e, const QString &attribute);
    // The shape layer is an lv_canvas whose path the generated code draws
    // with lv_draw_vector (guarded by LV_USE_VECTOR_GRAPHIC, with a plain
    // lv_obj as fallback), no image stands in for it, and its geometry is
    // not reported
    static void verifyVectorDrawn(const ShapeExport &e);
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
    if (!f.open(QFile::ReadOnly | QFile::Text))
        return {};
    return QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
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

tst_PsdExporterLvglShapes::ShapeExport tst_PsdExporterLvglShapes::exportShape(const QString &rel, const QDir &out,
                                                                             const std::function<void(QPsdShapeLayerItem *)> &change) const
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
            if (item && item->type() == QPsdAbstractLayerItem::Shape) {
                e.shapeName = item->name();
                if (change)
                    change(const_cast<QPsdShapeLayerItem *>(static_cast<const QPsdShapeLayerItem *>(item)));
            }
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
    if (f.open(QFile::ReadOnly | QFile::Text))
        e.code = QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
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

void tst_PsdExporterLvglShapes::verifyVectorDrawn(const ShapeExport &e)
{
    QVERIFY(!e.code.isEmpty());
    QVERIFY(!e.shapeName.isEmpty());
    // Kept: one canvas for the shape, drawn by the generated code
    QCOMPARE(e.code.count("lv_canvas_create("), 1);
    QCOMPARE(e.code.count("lv_draw_vector(dsc);"), 1);
    QCOMPARE(e.code.count("lv_draw_vector_dsc_add_path(dsc, path);"), 1);
    // Guarded: the canvas, its drawing and the buffer's delete callback
    QCOMPARE(e.code.count("#if LV_USE_VECTOR_GRAPHIC && LV_USE_CANVAS\n"), 3);
    QCOMPARE(e.code.count("#else\n"), 1);
    QCOMPARE(e.code.count("#endif\n"), 3);
    // No generated image: only the image layers have one, and the canvas
    // has no image source
    QCOMPARE(e.code.count("lv_image_create("), e.imageLayers);
    QCOMPARE(e.code.count("lv_image_set_src("), e.imageLayers);
    QVERIFY2(e.pngs.size() <= e.imageLayers, qPrintable(e.pngs.join(", ")));
    // Drawn, so not reported
    for (const auto &u : e.omitted) {
        QVERIFY2(u.attribute != "path geometry"_L1 && u.attribute != "ellipse geometry"_L1,
                 qPrintable(u.layerName + ": " + u.attribute));
    }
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
    // The ellipse is drawn as a vector path of four curves, filled with the
    // shape's color
    verifyVectorDrawn(e);
    if (QTest::currentTestFailed())
        return;
    QCOMPARE(e.code.count("lv_vector_path_cubic_to(path, "), 4);
    QCOMPARE(e.code.count("lv_vector_path_close(path);"), 1);
    QVERIFY2(e.code.contains("lv_draw_vector_dsc_set_fill_color(dsc, lv_color_hex(0x"), qPrintable(e.code));
    QVERIFY2(!e.code.contains("lv_draw_vector_dsc_set_stroke_"), qPrintable(e.code));
    // Without LV_USE_VECTOR_GRAPHIC: lv_obj radius draws a stadium, the
    // nearest shape LVGL has
    const qsizetype elseAt = e.code.indexOf("#else");
    const qsizetype endifAt = e.code.indexOf("#endif", elseAt);
    QVERIFY(elseAt > 0 && endifAt > elseAt);
    const QString fallback = e.code.mid(elseAt, endifAt - elseAt);
    QVERIFY2(fallback.contains("lv_obj_set_style_radius(obj_"), qPrintable(fallback));
    QVERIFY2(fallback.contains("lv_obj_set_style_bg_color(obj_"), qPrintable(fallback));
}

// Two rectangles on one layer are a custom path of two subpaths
void tst_PsdExporterLvglShapes::pathIsVectorDrawn()
{
    QTemporaryDir tmp;
    const ShapeExport e = exportShape("shape/multiple_on_layer.psd", QDir(tmp.path()));
    verifyVectorDrawn(e);
    if (QTest::currentTestFailed())
        return;
    // Both subpaths, with straight segments, closed; the fill rule is kept
    QCOMPARE(e.code.count("lv_vector_path_move_to(path, "), 2);
    QCOMPARE(e.code.count("lv_vector_path_line_to(path, "), 6);
    QCOMPARE(e.code.count("lv_vector_path_close(path);"), 2);
    QVERIFY2(!e.code.contains("lv_vector_path_cubic_to("), qPrintable(e.code));
    QVERIFY2(e.code.contains("lv_draw_vector_dsc_set_fill_rule(dsc, LV_VECTOR_FILL_EVENODD);"), qPrintable(e.code));
    // Photoshop's merged image: the shape's fill color is the one drawn
    const QImage truth = mergedImage("shape/multiple_on_layer.psd");
    const QRegularExpression fill("lv_draw_vector_dsc_set_fill_color\\(dsc, lv_color_hex\\(0x([0-9a-f]{6})\\)\\);");
    const auto m = fill.match(e.code);
    QVERIFY2(m.hasMatch(), qPrintable(e.code));
    const QRegularExpression pos("lv_obj_set_pos\\(obj_1, (\\d+), (\\d+)\\);");
    const auto at = pos.match(e.code);
    QVERIFY2(at.hasMatch(), qPrintable(e.code));
    // 10 px inside the layer's corner lies inside the first rectangle
    const QColor inside(truth.pixel(at.captured(1).toInt() + 10, at.captured(2).toInt() + 10));
    QCOMPARE(inside.name().mid(1), m.captured(1));
    // Without LV_USE_VECTOR_GRAPHIC an empty object keeps the layer's place
    const qsizetype elseAt = e.code.indexOf("#else");
    const qsizetype endifAt = e.code.indexOf("#endif", elseAt);
    QVERIFY(elseAt > 0 && endifAt > elseAt);
    const QString fallback = e.code.mid(elseAt, endifAt - elseAt);
    QVERIFY2(fallback.contains("lv_obj_set_style_bg_opa(obj_1, 0, 0);"), qPrintable(fallback));
    QVERIFY2(!fallback.contains("bg_color"), qPrintable(fallback));
}

void tst_PsdExporterLvglShapes::vectorFillAndStroke_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<QString>("change");
    QTest::addColumn<bool>("canvas");         // drawn with lv_draw_vector
    QTest::addColumn<QStringList>("code");    // lines the drawing has
    QTest::addColumn<QStringList>("reported"); // everything reported for the shape

    const QString ellipse = "shape/ellipse_wide.psd";
    const QString path = "shape/multiple_on_layer.psd";
    const QStringList stroke {
        "lv_draw_vector_dsc_set_stroke_color(dsc, lv_color_hex(0xff0000));",
        "lv_draw_vector_dsc_set_stroke_opa(dsc, 255);",
        "lv_draw_vector_dsc_set_stroke_width(dsc, 4.0f);",
    };
    // A centered stroke lies on the path: one path, filled and stroked
    QTest::newRow("ellipse stroke center") << ellipse << "pen center" << true << stroke << QStringList();
    QTest::newRow("path stroke center") << path << "pen center" << true << stroke << QStringList();
    // An ellipse is stroked along the ellipse half the width inside or
    // outside: a second path
    QTest::newRow("ellipse stroke inside") << ellipse << "pen inside" << true
        << (stroke + QStringList { "static const lv_fpoint_t stroke_pts[] = {", "lv_vector_path_clear(path);" })
        << QStringList();
    QTest::newRow("ellipse stroke outside") << ellipse << "pen outside" << true
        << (stroke + QStringList { "static const lv_fpoint_t stroke_pts[] = {", "lv_vector_path_clear(path);" })
        << QStringList();
    // Another path is stroked on its center line: the alignment is reported
    QTest::newRow("path stroke inside") << path << "pen inside" << true << stroke
                                        << QStringList { "stroke alignment Inside" };
    QTest::newRow("path stroke outside") << path << "pen outside" << true << stroke
                                         << QStringList { "stroke alignment Outside" };
    // Dashes stay reported; the stroke is drawn solid
    QTest::newRow("path stroke dash") << path << "pen center dash" << true << stroke
                                      << QStringList { "stroke dash" };
    QTest::newRow("path stroke round") << path << "pen center round" << true
        << (stroke + QStringList { "lv_draw_vector_dsc_set_stroke_cap(dsc, LV_VECTOR_STROKE_CAP_ROUND);",
                                   "lv_draw_vector_dsc_set_stroke_join(dsc, LV_VECTOR_STROKE_JOIN_ROUND);" })
        << QStringList();
    // Gradient fills lv_draw_vector has
    QTest::newRow("path linear gradient") << path << "linear" << true
        << QStringList { "lv_draw_vector_dsc_set_fill_linear_gradient(dsc, 10.0f, 20.0f, 110.0f, 20.5f);",
                         "static const lv_grad_stop_t stops[] = { { LV_COLOR_MAKE(0xff, 0x00, 0x00), 255, 0 },"
                         " { LV_COLOR_MAKE(0x00, 0x00, 0xff), 128, 255 }, };",
                         "lv_draw_vector_dsc_set_fill_gradient_color_stops(dsc, stops, 2);" }
        << QStringList();
    QTest::newRow("ellipse radial gradient") << ellipse << "radial" << true
        << QStringList { "lv_draw_vector_dsc_set_fill_radial_gradient(dsc, 60.0f, 40.0f, 50.0f);",
                         "lv_draw_vector_dsc_set_fill_gradient_color_stops(dsc, stops, 2);" }
        << QStringList();
    // An angle gradient is not a vector fill: reported. The path keeps its
    // stroke; without one nothing is left to draw; the ellipse stays an
    // lv_obj with LVGL's conical gradient, its geometry reported
    QTest::newRow("path angle gradient stroke") << path << "conical pen center" << true
        << (stroke + QStringList { "lv_draw_vector_dsc_set_fill_opa(dsc, LV_OPA_TRANSP);" })
        << QStringList { "angle gradient fill" };
    QTest::newRow("path angle gradient") << path << "conical" << false
        << QStringList { "lv_obj_set_style_bg_opa(obj_1, 0, 0);" } << QStringList { "angle gradient fill" };
    QTest::newRow("ellipse angle gradient") << ellipse << "conical" << false
        << QStringList { "lv_grad_conical_init(", "lv_obj_set_style_radius(obj_1, " }
        << QStringList { "ellipse geometry" };
}

// Fill and stroke of a vector-drawn shape, on psd-zoo shapes whose fill or
// pen is changed here (psd-zoo has no stroked or gradient-filled path)
void tst_PsdExporterLvglShapes::vectorFillAndStroke()
{
    QFETCH(QString, psd);
    QFETCH(QString, change);
    QFETCH(bool, canvas);
    QFETCH(QStringList, code);
    QFETCH(QStringList, reported);

    const QStringList words = change.split(' ');
    QTemporaryDir tmp;
    const ShapeExport e = exportShape(psd, QDir(tmp.path()), [&](QPsdShapeLayerItem *shape) {
        if (words.contains("pen")) {
            QPen pen(QColor(255, 0, 0), 4);
            pen.setCapStyle(Qt::FlatCap);
            pen.setJoinStyle(Qt::MiterJoin);
            if (words.contains("dash"))
                pen.setStyle(Qt::DashLine);
            if (words.contains("round")) {
                pen.setCapStyle(Qt::RoundCap);
                pen.setJoinStyle(Qt::RoundJoin);
            }
            shape->setPen(pen);
            shape->setStrokeAlignment(words.contains("inside") ? QPsdShapeLayerItem::StrokeInside
                                      : words.contains("outside") ? QPsdShapeLayerItem::StrokeOutside
                                                                  : QPsdShapeLayerItem::StrokeCenter);
        }
        const QGradientStops stops { { 0.0, QColor(255, 0, 0) }, { 1.0, QColor(0, 0, 255, 128) } };
        if (words.contains("linear")) {
            QLinearGradient g(10, 20, 110, 20.5);
            g.setStops(stops);
            shape->setBrush(g);
        } else if (words.contains("radial")) {
            QRadialGradient g(60, 40, 50);
            g.setStops(stops);
            shape->setBrush(g);
        } else if (words.contains("conical")) {
            QConicalGradient g(60, 40, 0);
            g.setStops(stops);
            shape->setBrush(g);
        }
    });
    QVERIFY(!e.code.isEmpty());
    QCOMPARE(e.code.count("lv_canvas_create("), canvas ? 1 : 0);
    QCOMPARE(e.code.count("lv_draw_vector(dsc);"), canvas ? 1 : 0);
    for (const QString &line : std::as_const(code))
        QVERIFY2(e.code.contains(line), qPrintable(line + "\n" + e.code));
    // A stroke along its own ellipse is a second path, drawn without fill
    QCOMPARE(e.code.count("lv_draw_vector_dsc_add_path(dsc, path);"),
             !canvas ? 0 : e.code.contains("stroke_pts") ? 2 : 1);
    if (!words.contains("pen"))
        QVERIFY2(!e.code.contains("lv_draw_vector_dsc_set_stroke_"), qPrintable(e.code));
    // No generated image
    QCOMPARE(e.code.count("lv_image_create("), e.imageLayers);
    QVERIFY2(e.pngs.size() <= e.imageLayers, qPrintable(e.pngs.join(", ")));
    QStringList attributes;
    for (const auto &u : e.omitted) {
        if (u.layerName == e.shapeName)
            attributes.append(u.attribute);
    }
    QCOMPARE(attributes, reported);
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
    QTest::addColumn<QByteArray>("from"); // in the vstk of shape/stroke_pattern_angle.psd
    QTest::addColumn<QByteArray>("to");
    QTest::addColumn<QString>("attribute");
    const QByteArray zero(8, '\0');
    const QByteArray seven("\x40\x1c\0\0\0\0\0\0", 8);
    QTest::newRow("pattern stroke in Screen") << "BlnM\0\0\0\6normal"_ba << "BlnM\0\0\0\6screen"_ba << "pattern stroke";
    QTest::newRow("pattern stroke moved") << "Hrzndoub"_ba + zero << "Hrzndoub"_ba + seven << "pattern stroke";
    QTest::newRow("pattern stroke without its tile") << "IdntTEXT\0\0\0\x25\0" "3"_ba << "IdntTEXT\0\0\0\x25\0" "9"_ba
                                                     << "pattern stroke";
}

// Shapes LVGL cannot draw in full keep their lv_obj; only the attribute is
// left out and reported
void tst_PsdExporterLvglShapes::unsupportedStaysNative()
{
    QFETCH(QByteArray, from);
    QFETCH(QByteArray, to);
    QFETCH(QString, attribute);
    QTemporaryDir tmp;
    const QString psd = changedPatternStroke(QDir(tmp.path()), from, to);
    QVERIFY(!psd.isEmpty());
    const ShapeExport e = exportShape(psd, QDir(tmp.path()));
    verifyKeptAndReported(e, attribute);
    QVERIFY2(!e.code.contains("style_bg_image_src("), qPrintable(e.code));
    if (attribute == "pattern stroke"_L1) {
        // No solid border stands in for the pattern
        QVERIFY2(!e.code.contains("lv_obj_set_style_border_color(obj_"), qPrintable(e.code));
    }
}

// A pattern fill is drawn by the tiled tile of the pattern (the only image
// written besides image layers), rotated and scaled by style transforms
void tst_PsdExporterLvglShapes::patternFillDrawn_data()
{
    QTest::addColumn<QString>("psd");
    QTest::newRow("pattern_fill_angle") << "shape/pattern_fill_angle.psd";
    QTest::newRow("fill_pattern") << "fill/pattern.psd";
    QTest::newRow("fill_pattern_angle_30") << "fill/pattern_angle_30.psd";
}

void tst_PsdExporterLvglShapes::patternFillDrawn()
{
    QFETCH(QString, psd);
    QTemporaryDir tmp;
    const ShapeExport e = exportShape(psd, QDir(tmp.path()));
    QVERIFY(!e.code.isEmpty());
    QCOMPARE(e.code.count("lv_image_create("), e.imageLayers);
    QVERIFY2(e.code.contains("lv_obj_set_style_bg_image_tiled("), qPrintable(e.code));
    QVERIFY2(e.code.contains("lv_obj_set_style_bg_image_src("), qPrintable(e.code));
    int tiles = 0;
    for (const QString &png : e.pngs) {
        if (png.startsWith("pattern_"_L1))
            ++tiles;
    }
    QCOMPARE(tiles, 1);
    QVERIFY2(e.pngs.size() <= e.imageLayers + tiles, qPrintable(e.pngs.join(", ")));
    QVERIFY2(!e.omitted.contains(QPsdExporterPlugin::UnsupportedAttribute { e.shapeName, u"pattern fill"_s }),
             qPrintable(e.shapeName));
}

QString tst_PsdExporterLvglShapes::changedPatternStroke(const QDir &dir, const QByteArray &from, const QByteArray &to) const
{
    QFile in(zoo("shape/stroke_pattern_angle.psd"));
    if (from.size() != to.size() || !in.open(QIODevice::ReadOnly))
        return {};
    QByteArray bytes = in.readAll();
    const qsizetype at = bytes.indexOf(from, bytes.indexOf("vstk"));
    if (at < 0)
        return {};
    bytes.replace(at, to.size(), to);
    QFile out(dir.filePath("changed.psd"));
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size())
        return {};
    return out.fileName();
}

// A pattern stroke is the tile of the pattern (the only image written besides
// image layers), laid out from the document's origin in an object that the
// generated code masks with the stroke's coverage, drawn at run time. The file
// has a centred 20 px stroke on a 140 px circle at 30, 30.
void tst_PsdExporterLvglShapes::patternStrokeDrawn_data()
{
    QTest::addColumn<int>("alignment");
    QTest::addColumn<int>("alpha");      // of the stroke
    QTest::addColumn<QRect>("ring");     // the masked object on the canvas
    QTest::addColumn<QString>("width");  // of the line drawn into the mask
    QTest::addColumn<QString>("cut");    // how the path's fill cuts it, empty for not at all
    const QRect circle(30, 30, 140, 140);
    QTest::newRow("centre") << int(QPsdShapeLayerItem::StrokeCenter) << 255 << circle.adjusted(-10, -10, 10, 10) << "20.0f"
                            << QString();
    QTest::newRow("inside") << int(QPsdShapeLayerItem::StrokeInside) << 255 << circle << "40.0f"
                            << "dst[x] = (uint8_t)(dst[x] * src[4 * x + 3] / 255);";
    QTest::newRow("outside") << int(QPsdShapeLayerItem::StrokeOutside) << 255 << circle.adjusted(-20, -20, 20, 20) << "40.0f"
                             << "dst[x] = (uint8_t)(dst[x] * (255 - src[4 * x + 3]) / 255);";
    QTest::newRow("half opacity") << int(QPsdShapeLayerItem::StrokeCenter) << 128 << circle.adjusted(-10, -10, 10, 10)
                                  << "20.0f" << QString();
}

void tst_PsdExporterLvglShapes::patternStrokeDrawn()
{
    QFETCH(int, alignment);
    QFETCH(int, alpha);
    QFETCH(QRect, ring);
    QFETCH(QString, width);
    QFETCH(QString, cut);
    QTemporaryDir tmp;
    const ShapeExport e = exportShape("shape/stroke_pattern_angle.psd", QDir(tmp.path()), [&](QPsdShapeLayerItem *shape) {
        shape->setStrokeAlignment(QPsdShapeLayerItem::StrokeAlignment(alignment));
        QPen pen = shape->pen();
        QColor color = pen.color();
        color.setAlpha(alpha);
        pen.setColor(color);
        shape->setPen(pen);
    });
    QVERIFY(!e.code.isEmpty());
    QVERIFY2(e.omitted.isEmpty(), qPrintable(e.omitted.value(0).attribute));
    QCOMPARE(e.code.count("lv_image_create("), e.imageLayers);
    QCOMPARE(e.pngs.filter("pattern_").size(), 1);
    QCOMPARE(e.pngs.size(), e.imageLayers + 1);

    // container > masked object > tiled child
    const auto match = [&](const QString &pattern) { return QRegularExpression(pattern).match(e.code); };
    const QString tile = match(uR"(style_bg_image_tiled\((\w+), true)"_s).captured(1);
    QVERIFY2(!tile.isEmpty(), qPrintable(e.code));
    const QString masked = match(uR"(\* %1 = lv_obj_create\((\w+)\))"_s.arg(tile)).captured(1);
    const QString container = match(uR"(\* %1 = lv_obj_create\((\w+)\))"_s.arg(masked)).captured(1);
    const auto rect = [&](const QString &var) {
        const auto p = match(uR"(lv_obj_set_pos\(%1, (-?\d+), (-?\d+)\))"_s.arg(var));
        const auto s = match(uR"(lv_obj_set_size\(%1, (\d+), (\d+)\))"_s.arg(var));
        return QRect(p.captured(1).toInt(), p.captured(2).toInt(), s.captured(1).toInt(), s.captured(2).toInt());
    };
    QCOMPARE(rect(masked).translated(rect(container).topLeft()), ring);
    // The tile turns about the document's origin
    const int pivotX = match(uR"(style_transform_pivot_x\(%1, (-?\d+),)"_s.arg(tile)).captured(1).toInt();
    const int pivotY = match(uR"(style_transform_pivot_y\(%1, (-?\d+),)"_s.arg(tile)).captured(1).toInt();
    QCOMPARE(ring.topLeft() + rect(tile).topLeft() + QPoint(pivotX, pivotY), QPoint(0, 0));
    QCOMPARE(e.code.contains(u"style_bg_image_opa(%1, %2,"_s.arg(tile).arg(alpha)), alpha < 255);

    // The mask, without which the object stays hidden
    QVERIFY2(e.code.contains(u"lv_draw_vector_dsc_set_stroke_width(dsc, %1);"_s.arg(width)), qPrintable(e.code));
    QCOMPARE(e.code.count("(uint8_t)(dst[x] *"), cut.isEmpty() ? 0 : 1);
    QVERIFY2(e.code.contains(cut), qPrintable(e.code));
    const qsizetype hidden = e.code.indexOf(u"lv_obj_add_flag(%1, LV_OBJ_FLAG_HIDDEN);"_s.arg(masked));
    const qsizetype mask = e.code.indexOf(u"lv_obj_set_style_bitmap_mask_src(%1, mask, 0);"_s.arg(masked));
    const qsizetype shown = e.code.indexOf(u"lv_obj_remove_flag(%1, LV_OBJ_FLAG_HIDDEN);"_s.arg(masked));
    QVERIFY2(hidden > 0 && hidden < mask && mask < shown, qPrintable(e.code));
}

QTEST_MAIN(tst_PsdExporterLvglShapes)
#include "tst_psdexporter_lvgl_shapes.moc"
