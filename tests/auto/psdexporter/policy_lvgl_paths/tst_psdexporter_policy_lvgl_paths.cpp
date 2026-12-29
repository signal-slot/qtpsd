// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// No-rasterization policy (owner, 2026-12-23) for the LVGL exporter's complex
// paths, gradient strokes, layer masks and soft (feathered) vector masks.
// LVGL draws no layer mask but a box and no exact soft vector mask, so the layer
// keeps its lv_obj / lv_image at its place, the attribute is reported (layer
// name + attribute) and nothing is drawn into an image to imitate it.
// A complex path is drawn natively at run time: the generated C draws it
// with lv_draw_vector on an lv_canvas (LV_USE_VECTOR_GRAPHIC). That is draw
// commands, not an image: no image file is written for it either, and its
// geometry is no longer reported. A linear or radial gradient stroke is
// drawn the same way, with a vector stroke gradient, and not reported.
//
// Inputs: the shape rows read psd-zoo PSDs (as the other LVGL tests do); they
// are only used to see what the exporter keeps, reports and writes, never as
// ground truth. The image layer with a feathered vector mask is written here
// with QPsdWriter (PolicyFixtures helpers).
//
// Not covered here (left to policy-lvgl-text / other items): text, layer
// effects, layer bake and the export hint.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtPsdCore/QPsdLayerMaskAdjustmentLayerData>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

#include <QtCore/QBuffer>
#include <QtCore/QDirIterator>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

namespace {

constexpr char MaskedImageName[] = "Policy Feathered Image";
const QRect MaskedImageRect(QPoint(50, 50), QPoint(149, 149));
const QColor MaskedImageColor(200, 40, 40);

struct LayerInfo {
    QString name;
    QRect rect;
    int imageLayers = 0; // image layers of the whole document
};

// The first layer of `type` (the background pixel layer is an Image), and the
// number of image layers
void scan(const QPsdExporterTreeItemModel &model, QPsdAbstractLayerItem::Type type,
          LayerInfo *info, const QModelIndex &parent = {})
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        const auto *item = model.layerItem(index);
        if (item) {
            if (item->type() == QPsdAbstractLayerItem::Image)
                ++info->imageLayers;
            if (item->type() == type && info->name.isEmpty()
                && !(type == QPsdAbstractLayerItem::Image && item->rect().width() >= PF::CanvasWidth)) {
                info->name = item->name();
                info->rect = item->rect();
            }
        }
        scan(model, type, info, index);
    }
}

LayerInfo inspect(const QString &psd, QPsdAbstractLayerItem::Type type)
{
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    LayerInfo info;
    scan(model, type, &info);
    return info;
}

// psd-zoo psb/layer_mask.psb, a shape layer with a circular layer mask in the
// rectangle 40,40 - 160,160, with the mask's default colour (outside that
// rectangle) changed from hidden to shown
QString writeHoleMask(const QString &source, const QString &dir, QString *error)
{
    QFile in(source);
    if (!in.open(QIODevice::ReadOnly)) {
        *error = in.errorString();
        return {};
    }
    QByteArray data = in.readAll();
    const QByteArray rect = QByteArray::fromHex("0000002800000028000000a0000000a0");
    // The layer record begins with the same rectangle; the mask's is next
    const qsizetype layer = data.indexOf(rect + '\0');
    const qsizetype at = layer < 0 ? -1 : data.indexOf(rect + '\0', layer + 1);
    if (at < 0) {
        *error = u"no layer mask record"_s;
        return {};
    }
    data[at + rect.size()] = char(0xff);
    const QString path = QDir(dir).filePath(u"hole.psb"_s);
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size()) {
        *error = out.errorString();
        return {};
    }
    return path;
}

// Image layer with its own pixels and a vector mask (a rectangle) whose
// feather is set in the mask parameters, as Photoshop's Properties panel does
QString writeFeatheredImage(const QString &dir, QString *error)
{
    using namespace PF::detail;
    QByteArray payload;
    const auto putRect = [&](const QRect &r) {
        payload += u32(quint32(r.top())) + u32(quint32(r.left()))
            + u32(quint32(r.bottom() + 1)) + u32(quint32(r.right() + 1));
    };
    putRect(QRect());                 // no user mask
    payload.append(char(0xff));       // default colour: the layer is fully visible
    payload.append(char(0x10));       // flags: parameters present
    payload.append(char(0x08));       // parameters: vector mask feather
    const double feather = 8.0;
    quint64 bits;
    memcpy(&bits, &feather, sizeof(bits));
    const quint64 be = qToBigEndian(bits);
    payload.append(reinterpret_cast<const char *>(&be), 8);
    QByteArray section = u32(quint32(payload.size())) + payload;
    QBuffer buffer(&section);
    buffer.open(QIODevice::ReadOnly);

    Layer layer = makeLayer(MaskedImageName, MaskedImageRect, MaskedImageColor, {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "vmsk", rectangleVectorMask(MaskedImageRect) },
    });
    layer.record.setLayerMaskAdjustmentLayerData(QPsdLayerMaskAdjustmentLayerData(&buffer));
    return write(dir, u"policy_feathered_image.psd"_s, { pixelLayer(), layer }, mergedImage(), error);
}

// Shape layer with a curved path of two subpaths (a four-knot blob with
// Bezier handles and a small triangle), solid fill
QString writeCurvedShape(const QString &dir, QString *error)
{
    using namespace PF::detail;
    const auto record = [](quint16 type, const QByteArray &body) {
        QByteArray b = u16(type) + body;
        b.append(QByteArray(26 - b.size(), '\0'));
        return b;
    };
    const auto pt = [](double x, double y) {
        return pathNumber(y / PF::CanvasHeight) + pathNumber(x / PF::CanvasWidth);
    };
    QByteArray out = u32(3) + u32(0);
    out += record(6, {});
    out += record(8, u16(0));
    // Blob: knots at the four sides, handles bulging out (curved segments)
    out += record(0, u16(4) + u16(0xffff) + u16(0));
    const QPointF anchors[4] = { { 100, 40 }, { 160, 100 }, { 100, 160 }, { 40, 100 } };
    const QPointF handles[4] = { { 30, 0 }, { 0, 30 }, { -30, 0 }, { 0, -30 } };
    for (int i = 0; i < 4; ++i) {
        const QPointF a = anchors[i];
        const QPointF h = handles[i];
        // linked knot: preceding control, anchor, leaving control
        out += record(1, pt(a.x() - h.x(), a.y() - h.y()) + pt(a.x(), a.y()) + pt(a.x() + h.x(), a.y() + h.y()));
    }
    // Second subpath: a triangle
    out += record(0, u16(3) + u16(0xffff) + u16(0));
    for (const QPointF &a : { QPointF(20, 20), QPointF(50, 20), QPointF(35, 50) })
        out += record(1, pt(a.x(), a.y()) + pt(a.x(), a.y()) + pt(a.x(), a.y()));

    const QRect rect(QPoint(20, 20), QPoint(179, 189));
    const QVariant soco = var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } }));
    const Layer shape = makeLayer("Policy Curved Shape", rect, QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "SoCo", soco },
        { "vmsk", out },
    });
    return write(dir, u"policy_curved_shape.psd"_s, { pixelLayer(), shape }, mergedImage(), error);
}

} // namespace

class tst_PsdExporterPolicyLvglPaths : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void shapeKeepsElement_data();
    void shapeKeepsElement();
    void featheredImageKeepsOwnPixels();

private:
    QString zoo(const QString &file) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file); }
    QTemporaryDir m_psdDir;
};

void tst_PsdExporterPolicyLvglPaths::initTestCase()
{
    QVERIFY(m_psdDir.isValid());
    if (zoo(u"shape/stroke_gradient.psd"_s).isEmpty())
        QSKIP("psd-zoo submodule is not checked out");
}

void tst_PsdExporterPolicyLvglPaths::shapeKeepsElement_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("attribute");

    // Complex paths: two subpaths on one layer, and a curved (bezier) path.
    // They are vector-drawn by the generated code: "path geometry" must not
    // be reported, and no image may be written
    QTest::newRow("multi-subpath path") << u"shape/multiple_on_layer.psd"_s << u"path geometry"_s;
    // (psd-zoo shape/path_bezier.psd holds only a saved path, no shape layer)
    QTest::newRow("curved path") << u"local:curved"_s << u"path geometry"_s;
    // Gradient stroke: LVGL borders have one colour, so the shape is
    // vector-drawn with a stroke gradient and the stroke is not reported
    QTest::newRow("gradient stroke") << u"shape/stroke_gradient.psd"_s << u"gradient stroke"_s;
    // Shape with a layer mask that is a hole: LVGL clips only to a box, a
    // rounded box or a circle
    QTest::newRow("layer mask") << u"local:hole"_s << u"layer mask"_s;
    // Shape with a feathered vector mask: the feather is left out
    QTest::newRow("feathered vector mask") << u"mask/vector_mask_feather.psd"_s
                                           << u"vector mask feather"_s;
}

void tst_PsdExporterPolicyLvglPaths::shapeKeepsElement()
{
    QFETCH(QString, file);
    QFETCH(QString, attribute);

    QString error;
    const QString psd = file == "local:curved"_L1 ? writeCurvedShape(m_psdDir.path(), &error)
        : file == "local:hole"_L1 ? writeHoleMask(zoo(u"psb/layer_mask.psb"_s), m_psdDir.path(), &error)
                                  : zoo(file);
    QVERIFY2(!psd.isEmpty(), qPrintable(file + error));
    const LayerInfo layer = inspect(psd, QPsdAbstractLayerItem::Shape);
    QVERIFY2(!layer.name.isEmpty(), "no shape layer");

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::LVGL, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    // 1. the element is kept: an lv_obj at the layer's place in main_screen.c;
    // a feathered box takes in the 37 px its blur (15 px) reaches around the
    // mask, which is 1 px inside the layer's rectangle
    const QPoint place = attribute == "vector mask feather"_L1 ? layer.rect.topLeft() - QPoint(36, 36)
                                                               : layer.rect.topLeft();
    const QRegularExpression at(u"lv_obj_set_pos\\(\\w+, %1, %2\\);"_s.arg(place.x()).arg(place.y()));
    QVERIFY2(at.match(r.code).hasMatch(), qPrintable(r.code));
    if (attribute == "path geometry"_L1 || attribute == "gradient stroke"_L1) {
        // 2. the path is drawn by the generated code (one canvas, one
        // lv_draw_vector), so its geometry is not reported
        QVERIFY2(!PA::isReported(r.unsupported, layer.name, attribute),
                 qPrintable(layer.name + u": "_s + attribute));
        QCOMPARE(r.code.count(u"lv_canvas_create("_s), 1);
        QCOMPARE(r.code.count(u"lv_draw_vector(dsc);"_s), 1);
        QVERIFY2(r.code.contains(u"lv_vector_path_move_to(path, "_s), qPrintable(r.code));
        // ... and the canvas shows no image file
        QCOMPARE(r.code.count(u"lv_image_set_src("_s), layer.imageLayers);
        QVERIFY2(!r.code.contains(u"lv_canvas_set_buffer("_s), qPrintable(r.code));
        if (attribute == "gradient stroke"_L1) {
            QVERIFY2(r.code.contains(u"lv_draw_vector_dsc_set_stroke_gradient_color_stops(dsc, "_s),
                     qPrintable(r.code));
        }
        if (file == "local:curved"_L1) {
            // Both subpaths, closed. The curves keep their shape: as cubic
            // segments, or as the many short lines QPainterPath makes of
            // them when it combines the subpaths of a layer
            QCOMPARE(r.code.count(u"lv_vector_path_move_to(path, "_s), 2);
            QCOMPARE(r.code.count(u"lv_vector_path_close(path);"_s), 2);
            const qsizetype cubics = r.code.count(u"lv_vector_path_cubic_to(path, "_s);
            const qsizetype lines = r.code.count(u"lv_vector_path_line_to(path, "_s);
            QVERIFY2(cubics == 4 || lines > 32, qPrintable(r.code));
        }
    } else {
        // 2. the omission is reported with layer name and attribute
        QVERIFY2(PA::isReported(r.unsupported, layer.name, attribute),
                 qPrintable(layer.name + u": "_s + attribute));
        QCOMPARE(r.code.count(u"lv_canvas_create("_s), 0);
    }
    // 3. no image stands in for the shape: only the image layers have one,
    // and the export writes nothing but the C sources and those images
    QVERIFY2(r.images.size() <= layer.imageLayers, qPrintable(r.images.join(u", "_s)));
    {
        QStringList files;
        QDirIterator it(r.dir, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString rel = QDir(r.dir).relativeFilePath(it.next());
            if (rel != "main_screen.c"_L1 && rel != "main_screen.h"_L1 && !r.images.contains(rel)
                && rel != QPsdExporterPlugin::unsupportedReportFileName())
                files.append(rel);
        }
        QVERIFY2(files.isEmpty(), qPrintable(files.join(u", "_s)));
    }
    for (const QString &image : r.images)
        QVERIFY2(!PA::codeMentionsLayer(QFileInfo(image).fileName(), layer.name), qPrintable(image));
    QCOMPARE(r.code.count(u"lv_image_create("_s), layer.imageLayers);
}

void tst_PsdExporterPolicyLvglPaths::featheredImageKeepsOwnPixels()
{
    QString error;
    const QString psd = writeFeatheredImage(m_psdDir.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    const QString name = QString::fromLatin1(MaskedImageName);

    // The fixture is read back with a feathered vector mask on an image layer
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    const QPsdAbstractLayerItem *item = nullptr;
    for (int i = 0; i < model.rowCount(); ++i) {
        if (const auto *l = model.layerItem(model.index(i, 0)); l && l->name() == name)
            item = l;
    }
    QVERIFY(item);
    QCOMPARE(item->type(), QPsdAbstractLayerItem::Image);
    QVERIFY2(item->vectorMaskFeather() > 0, "fixture has no vector mask feather");

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::LVGL, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    // 1. the element is kept: an lv_image at the layer's place
    const QRegularExpression at(u"lv_obj_set_pos\\(\\w+, %1, %2\\);"_s
                                    .arg(MaskedImageRect.x()).arg(MaskedImageRect.y()));
    QVERIFY2(at.match(r.code).hasMatch(), qPrintable(r.code));
    QCOMPARE(r.code.count(u"lv_image_create("_s), 2);
    // 2. the vector mask is reported
    QVERIFY2(PA::isReported(r.unsupported, name, u"vector mask"_s), qPrintable(name));
    // 3. the layer's own pixels stay an image, with no mask baked in: the
    // pixels are the opaque solid colour of the layer, not feathered
    QCOMPARE(r.images.size(), 2);
    int own = 0;
    for (const QString &image : r.images) {
        if (!PA::codeMentionsLayer(QFileInfo(image).fileName(), name))
            continue;
        ++own;
        const QImage png(QDir(r.dir).filePath(image));
        QVERIFY2(!png.isNull(), qPrintable(image));
        QCOMPARE(png.size(), MaskedImageRect.size());
        const QImage argb = png.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < argb.height(); ++y) {
            for (int x = 0; x < argb.width(); ++x) {
                if (argb.pixelColor(x, y) != MaskedImageColor)
                    QFAIL(qPrintable(u"pixel %1,%2 differs (%4): mask baked into %3"_s.arg(x).arg(y).arg(image, argb.pixelColor(x, y).name(QColor::HexArgb))));
            }
        }
    }
    QCOMPARE(own, 1);
}

QTEST_MAIN(tst_PsdExporterPolicyLvglPaths)
#include "tst_psdexporter_policy_lvgl_paths.moc"
