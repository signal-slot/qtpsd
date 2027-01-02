// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The LVGL exporter draws Photoshop's stroke effect natively on box-shaped
// shape layers (rectangles, rounded rectangles, circles) and keeps the
// colour overlay where LVGL draws it (image recolor, text colour):
// - a solid stroke inside is the object's border, outside the outline with
//   outline_pad 0, centred the outline with outline_pad -size/2;
// - a linear gradient stroke outside is a container grown by the stroke
//   size with the gradient as its bg_grad and the shape on top of it, inside
//   a container of the shape's box with the shape shrunk by the stroke size;
// - a pattern stroke is the pattern's tile under a mask of the stroke the
//   generated code draws at run time, over the shape in a container;
// - a solid stroke on an image layer is the border of a container around it,
//   drawn over the image where it reaches into it; the image keeps its box;
// - what LVGL cannot draw stays reported (layer name + attribute): a moved or
//   missing pattern, strokes in another blend mode, a centred gradient, other
//   gradient placements, an inside stroke over the shape's own stroke, the
//   stroke of a vector path (a non-circular ellipse), a gradient stroke on an image layer
//   (an LVGL border is one solid colour).
// Nothing is drawn into an image. The score part renders the psd-zoo
// gradient stroke files with tools/lvgl_capture and compares them with the
// Photoshop-merged Image Data they store; it skips without a capture build.
//
// Only psd-zoo files are used. No psd-zoo file has a solid stroke effect on
// a shape layer, so the stroke Photoshop stored in effect/stroke_inside.psd
// (its FrFX descriptor) is set on the shape layer of psd-zoo shape files.

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <functional>

#include "lvglcapture.h"

using namespace Qt::StringLiterals;

class tst_PsdExporterLvglOverlayStroke : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void photoshopValues();
    void solidStroke_data();
    void solidStroke();
    void imageStroke_data();
    void imageStroke();
    void gradientStroke_data();
    void gradientStroke();
    void gradientStrokeOpacity();
    void patternStroke_data();
    void patternStroke();
    void unsupported_data();
    void unsupported();
    void score_data();
    void score();

private:
    QString zoo(const QString &rel) const { return QStringLiteral(PSD_ZOO_DIR) + u'/' + rel; }
    QVariant m_strokeFx; // the effects descriptor of the layer of effect/stroke_inside.psd
};

namespace {

using Fx = QHash<QByteArray, QVariant>;

QModelIndex findLayer(const QPsdExporterTreeItemModel &model, const std::function<bool(const QPsdAbstractLayerItem *)> &match,
                      const QModelIndex &parent = {})
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && match(item))
            return index;
        const QModelIndex child = findLayer(model, match, index);
        if (child.isValid())
            return child;
    }
    return {};
}

// The lmfx, else lfx2 descriptor of a layer
QVariant effectsOf(const QPsdAbstractLayerItem *item)
{
    const auto info = item->record().additionalLayerInformation();
    return info.contains("lmfx") ? info.value("lmfx") : info.value("lfx2");
}

// The stroke descriptor (FrFX, else the first frameFXMulti entry)
Fx strokeData(const QVariant &fx)
{
    const Fx data = fx.value<QPsdDescriptor>().data();
    if (data.contains("FrFX"))
        return data.value("FrFX").value<QPsdDescriptor>().data();
    return data.value("frameFXMulti").toList().value(0).value<QPsdDescriptor>().data();
}

// The effects descriptor fx with only its stroke, the values of change set
// in it (an lfx2 with one FrFX)
QVariant changedStroke(const QVariant &fx, const QVariantMap &change)
{
    QPsdDescriptor outer = fx.value<QPsdDescriptor>();
    Fx data = outer.data();
    QPsdDescriptor effect = data.contains("FrFX") ? data.value("FrFX").value<QPsdDescriptor>()
                                                  : data.value("frameFXMulti").toList().value(0).value<QPsdDescriptor>();
    Fx e = effect.data();
    for (auto it = change.constBegin(); it != change.constEnd(); ++it) {
        const QByteArray k = it.key().toLatin1();
        if (k == "Md  " || k == "Styl" || k == "Type") {
            QPsdEnum value = e.value(k).value<QPsdEnum>();
            value.setValue(it.value().toByteArray());
            e.insert(k, QVariant::fromValue(value));
        } else if (k == "Hrzn" || k == "Idnt") {
            // The offset, and the id of the pattern
            const QByteArray parent = k == "Hrzn" ? "phase"_ba : "Ptrn"_ba;
            QPsdDescriptor inner = e.value(parent).value<QPsdDescriptor>();
            Fx values = inner.data();
            values.insert(k, k == "Hrzn" ? QVariant::fromValue(QPsdUnitFloat("#Prc"_ba, it.value().toDouble())) : it.value());
            inner.setData(values);
            e.insert(parent, QVariant::fromValue(inner));
        } else if (k == "Clr ") {
            QPsdDescriptor color = e.value(k).value<QPsdDescriptor>();
            const QColor c(it.value().toString());
            Fx rgb = color.data();
            rgb.insert("Rd  ", double(c.red()));
            rgb.insert("Grn ", double(c.green()));
            rgb.insert("Bl  ", double(c.blue()));
            color.setData(rgb);
            e.insert(k, QVariant::fromValue(color));
        } else if (it.value().typeId() == QMetaType::Bool) {
            e.insert(k, it.value());
        } else {
            const QByteArray unit = k == "Sz  " ? "#Pxl"_ba : "#Prc"_ba;
            e.insert(k, QVariant::fromValue(QPsdUnitFloat(unit, it.value().toDouble())));
        }
    }
    effect.setData(e);
    data.remove("frameFXMulti");
    data.insert("FrFX", QVariant::fromValue(effect));
    outer.setData(data);
    return QVariant::fromValue(outer);
}

// Sets fx as the only effects descriptor (lfx2) of the layer at index
void setEffects(QPsdExporterTreeItemModel &model, const QModelIndex &index, const QVariant &fx)
{
    auto *item = const_cast<QPsdAbstractLayerItem *>(model.layerItem(index));
    QPsdLayerRecord record = item->record();
    auto info = record.additionalLayerInformation();
    info.remove("lmfx");
    info.insert("lfx2", fx);
    record.setAdditionalLayerInformation(info);
    item->setRecord(record);
}

struct Object {
    QString var;
    QString parent;
    QRect rect;
    QHash<QString, QString> style; // lv_obj_set_style_<name> -> value
};

// Every lv_obj and lv_image of main_screen.c with its parent, position,
// size and styles
QList<Object> objects(const QString &code)
{
    QList<Object> ret;
    static const QRegularExpression create(u"lv_obj_t \\* (obj_\\d+) = lv_(?:obj|image)_create\\((\\w+)\\);"_s);
    auto it = create.globalMatch(code);
    while (it.hasNext()) {
        const auto m = it.next();
        Object o;
        o.var = m.captured(1);
        o.parent = m.captured(2);
        const qsizetype start = m.capturedEnd();
        qsizetype end = code.indexOf(u"lv_obj_t * "_s, start);
        const qsizetype brace = code.indexOf(u'}', start);
        if (end < 0 || (brace >= 0 && brace < end))
            end = brace;
        const QString block = code.mid(start, end - start);
        const QRegularExpression pos(u"lv_obj_set_pos\\(%1, (-?\\d+), (-?\\d+)\\)"_s.arg(o.var));
        const QRegularExpression size(u"lv_obj_set_size\\(%1, (\\d+), (\\d+)\\)"_s.arg(o.var));
        const auto p = pos.match(block);
        const auto s = size.match(block);
        if (p.hasMatch() && s.hasMatch())
            o.rect = QRect(p.captured(1).toInt(), p.captured(2).toInt(), s.captured(1).toInt(), s.captured(2).toInt());
        const QRegularExpression style(u"lv_obj_set_style_(\\w+)\\(%1, (.+), 0\\);"_s.arg(o.var));
        auto si = style.globalMatch(block);
        while (si.hasNext()) {
            const auto sm = si.next();
            o.style.insert(sm.captured(1), sm.captured(2));
        }
        ret.append(o);
    }
    return ret;
}

struct Result {
    bool ok = false;
    QString code;
    QList<Object> objects;
    QStringList reported; // attributes reported for the layer, sorted
    QStringList images;
    int imageLayers = 0;
};

Result exportModel(QPsdExporterTreeItemModel &model, const QString &layerName)
{
    Result r;
    auto exporter = QPsdExporterPlugin::plugin("LVGL");
    if (!exporter)
        return r;
    QTemporaryDir tmp;
    if (!tmp.isValid())
        return r;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!exporter->exportTo(&model, tmp.path(), config))
        return r;
    QFile f(tmp.filePath(u"main_screen.c"_s));
    if (!f.open(QFile::ReadOnly))
        return r;
    r.code = QString::fromUtf8(f.readAll());
    r.objects = objects(r.code);
    for (const auto &u : exporter->unsupportedAttributes()) {
        if (u.layerName == layerName)
            r.reported << u.attribute;
    }
    r.reported.sort();
    r.images = QDir(tmp.filePath(u"images"_s)).entryList(QDir::Files);
    std::function<void(const QModelIndex &)> count = [&](const QModelIndex &parent) {
        for (int row = 0; row < model.rowCount(parent); ++row) {
            const QModelIndex i = model.index(row, 0, parent);
            if (model.layerItem(i)->type() == QPsdAbstractLayerItem::Image)
                ++r.imageLayers;
            count(i);
        }
    };
    count({});
    r.ok = true;
    return r;
}

} // namespace

void tst_PsdExporterLvglOverlayStroke::initTestCase()
{
    if (!QFileInfo::exists(zoo(u"effect/stroke_inside.psd"_s)) || !QFileInfo::exists(zoo(u"shape/rect_small.psd"_s)))
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(u"effect/stroke_inside.psd"_s));
    const QModelIndex index = findLayer(model, [](const QPsdAbstractLayerItem *item) {
        return item->name() == "Stroke Inside"_L1;
    });
    QVERIFY(index.isValid());
    m_strokeFx = effectsOf(model.layerItem(index));
    QVERIFY(m_strokeFx.canConvert<QPsdDescriptor>());
}

// The Photoshop values the expectations below rest on
void tst_PsdExporterLvglOverlayStroke::photoshopValues()
{
    const Fx stroke = strokeData(m_strokeFx);
    QVERIFY(stroke.value("enab").toBool());
    QCOMPARE(stroke.value("Sz  ").value<QPsdUnitFloat>().value(), 5.0);
    QCOMPARE(stroke.value("Styl").value<QPsdEnum>().value(), "InsF"_ba);
    QCOMPARE(stroke.value("Md  ").value<QPsdEnum>().value(), "Nrml"_ba);
    QCOMPARE(stroke.value("Opct").value<QPsdUnitFloat>().value(), 100.0);
    QCOMPARE(stroke.value("PntT").value<QPsdEnum>().value(), "SClr"_ba);
    const Fx color = stroke.value("Clr ").value<QPsdDescriptor>().data();
    QCOMPARE(color.value("Rd  ").toDouble(), 255.0);
    QCOMPARE(color.value("Grn ").toDouble(), 0.0);
    QCOMPARE(color.value("Bl  ").toDouble(), 0.0);
}

void tst_PsdExporterLvglOverlayStroke::solidStroke_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QVariantMap>("change"); // changes to the FrFX of effect/stroke_inside.psd
    QTest::addColumn<QString>("drawn");      // border, outline or none
    QTest::addColumn<int>("pad");            // outline_pad
    QTest::addColumn<int>("opa");            // border / outline opacity

    QTest::newRow("inside") << u"shape/rect_small.psd"_s << QVariantMap() << u"border"_s << 0 << 255;
    QTest::newRow("outside") << u"shape/rect_small.psd"_s << QVariantMap { { u"Styl"_s, u"OutF"_s } }
                             << u"outline"_s << 0 << 255;
    QTest::newRow("center") << u"shape/rect_small.psd"_s << QVariantMap { { u"Styl"_s, u"CtrF"_s } }
                            << u"outline"_s << -2 << 255;
    QTest::newRow("outside half opacity")
        << u"shape/rect_small.psd"_s << QVariantMap { { u"Styl"_s, u"OutF"_s }, { u"Opct"_s, 50.0 } }
        << u"outline"_s << 0 << 128;
    QTest::newRow("inside full rectangle") << u"shape/rect_full.psd"_s << QVariantMap() << u"border"_s << 0 << 255;
    QTest::newRow("circle outside") << u"shape/circle.psd"_s << QVariantMap { { u"Styl"_s, u"OutF"_s } }
                                    << u"outline"_s << 0 << 255;
    QTest::newRow("circle inside") << u"shape/circle.psd"_s << QVariantMap() << u"border"_s << 0 << 255;
    // A shape with its own stroke: the outline lies outside its border
    QTest::newRow("vector stroke outside") << u"shape/vector_stroke.psd"_s << QVariantMap { { u"Styl"_s, u"OutF"_s } }
                                           << u"outline"_s << 0 << 255;
}

void tst_PsdExporterLvglOverlayStroke::solidStroke()
{
    QFETCH(QString, file);
    QFETCH(QVariantMap, change);
    QFETCH(QString, drawn);
    QFETCH(int, pad);
    QFETCH(int, opa);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(file));
    const QModelIndex index = findLayer(model, [](const QPsdAbstractLayerItem *item) {
        return item->type() == QPsdAbstractLayerItem::Shape;
    });
    QVERIFY(index.isValid());
    setEffects(model, index, changedStroke(m_strokeFx, change));
    const auto *item = model.layerItem(index);
    const Result r = exportModel(model, item->name());
    QVERIFY(r.ok);
    QVERIFY2(r.images.size() <= r.imageLayers, qPrintable(r.images.join(u", "_s)));
    QCOMPARE(r.reported, QStringList());

    const QString red = u"lv_color_hex(0xff0000)"_s;
    QList<Object> stroked;
    for (const Object &o : r.objects) {
        if (o.style.value(u"outline_color"_s) == red || o.style.value(u"border_color"_s) == red)
            stroked.append(o);
    }
    QCOMPARE(stroked.size(), 1);
    const Object &o = stroked.first();
    // The stroke sits on the shape's own object, nothing is wrapped around it
    QCOMPARE(o.parent, u"root"_s);
    if (drawn == "border"_L1) {
        QCOMPARE(o.style.value(u"border_width"_s), u"5"_s);
        QCOMPARE(o.style.value(u"border_opa"_s), QString::number(opa));
        QVERIFY(!o.style.contains(u"outline_width"_s));
        // The border lies inside the shape's box
        QCOMPARE(o.rect, item->rect());
    } else {
        QCOMPARE(o.style.value(u"outline_width"_s), u"5"_s);
        QCOMPARE(o.style.value(u"outline_pad"_s), QString::number(pad));
        QCOMPARE(o.style.value(u"outline_opa"_s), QString::number(opa));
        QCOMPARE(o.style.value(u"outline_color"_s), red);
    }
}

void tst_PsdExporterLvglOverlayStroke::imageStroke_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("position");
    QTest::addColumn<int>("outside"); // how far the container reaches outside the image
    QTest::addColumn<int>("width");
    QTest::addColumn<double>("opacity"); // of the layer

    for (const double opacity : { 1.0, 0.5 }) {
        const auto row = [&](const char *name, const QString &file, QPsdBorder::Position position, int outside, int width) {
            QTest::addRow("%s, opacity %g", name, opacity) << file << int(position) << outside << width << opacity;
        };
        row("outside", u"effect/stroke_outside.psd"_s, QPsdBorder::Outer, 4, 4);
        row("inside", u"effect/stroke_inside.psd"_s, QPsdBorder::Inner, 0, 5);
        row("centred", u"effect/stroke_center.psd"_s, QPsdBorder::Center, 2, 5);
    }
}

// The stroke of an image layer, as Photoshop authored it: the image is neither
// moved nor cropped by it
void tst_PsdExporterLvglOverlayStroke::imageStroke()
{
    QFETCH(QString, file);
    QFETCH(int, position);
    QFETCH(int, outside);
    QFETCH(int, width);
    QFETCH(double, opacity);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(file));
    const QModelIndex index = findLayer(model, [](const QPsdAbstractLayerItem *item) {
        return item->type() == QPsdAbstractLayerItem::Image && item->border() && item->border()->isEnable();
    });
    QVERIFY(index.isValid());
    auto *item = const_cast<QPsdAbstractLayerItem *>(model.layerItem(index));
    QCOMPARE(int(item->border()->position()), position);
    QCOMPARE(int(item->border()->size()), width);
    item->setOpacity(opacity);
    const Result r = exportModel(model, item->name());
    QVERIFY(r.ok);
    QCOMPARE(r.reported, QStringList());

    const auto container = std::find_if(r.objects.cbegin(), r.objects.cend(), [&](const Object &o) {
        return o.style.value(u"border_width"_s) == QString::number(width);
    });
    QVERIFY2(container != r.objects.cend(), qPrintable(r.code));
    QCOMPARE(container->parent, u"root"_s);
    const QRect rect = item->rect();
    QCOMPARE(container->rect.topLeft(), rect.topLeft() - QPoint(outside, outside));
    const int grow = position == QPsdBorder::Outer ? 2 * width : position == QPsdBorder::Center ? width : 0;
    QCOMPARE(container->rect.size(), rect.size() + QSize(grow, grow));

    const auto child = std::find_if(r.objects.cbegin(), r.objects.cend(), [&](const Object &o) {
        return o.parent == container->var;
    });
    QVERIFY2(child != r.objects.cend(), qPrintable(r.code));
    // LVGL places a child from the inside of its parent's border
    QCOMPARE(child->rect.translated(container->rect.topLeft() + QPoint(width, width)), rect);

    // Drawn over the image it reaches into, and faded with it as a whole
    const bool over = position != QPsdBorder::Outer;
    QCOMPARE(container->style.value(u"border_post"_s), over ? u"true"_s : QString());
    QCOMPARE(r.code.contains(u"lv_obj_remove_flag(%1, LV_OBJ_FLAG_SCROLLABLE);"_s.arg(container->var)), over);
    const QString opa = opacity < 1 ? u"128"_s : QString();
    QCOMPARE(container->style.value(u"opa_layered"_s), over ? opa : QString());
    QCOMPARE(container->style.value(u"opa"_s), over ? QString() : opa);
}

void tst_PsdExporterLvglOverlayStroke::gradientStroke_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QRect>("container"); // on the canvas
    QTest::addColumn<QRect>("shape");     // in the container
    QTest::addColumn<int>("radiusGrow");  // container radius - shape radius
    QTest::addColumn<QString>("line");    // lv_grad_linear_init points, in the container

    // Outside, 12 px, 0 degrees, over the 122 px circle: the container is
    // grown by 12 px and rounded by 12 px more, the gradient runs across the
    // circle's box
    QTest::newRow("outside smooth") << u"effect/stroke_gradient_smooth.psd"_s << u"Ellipse 1"_s
                                    << QRect(27, 27, 146, 146) << QRect(12, 12, 122, 122) << 12
                                    << u"12, 73, 134, 73"_s;
    // Inside, 16 px, 45 degrees stripes, over the 122 px square: the square
    // shrinks by 16 px, the gradient runs corner to corner of its box
    QTest::newRow("inside stripes") << u"effect/stroke_gradient_stripes.psd"_s << u"Rectangle 1"_s
                                    << QRect(39, 39, 122, 122) << QRect(16, 16, 90, 90) << 0
                                    << u"0, 122, 122, 0"_s;
}

void tst_PsdExporterLvglOverlayStroke::gradientStroke()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(QRect, container);
    QFETCH(QRect, shape);
    QFETCH(int, radiusGrow);
    QFETCH(QString, line);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(file));
    const QModelIndex index = findLayer(model, [&](const QPsdAbstractLayerItem *item) { return item->name() == layer; });
    QVERIFY(index.isValid());
    const Result r = exportModel(model, layer);
    QVERIFY(r.ok);
    // Only the background image layer's pixels are written
    QVERIFY2(r.images.size() <= r.imageLayers, qPrintable(r.images.join(u", "_s)));
    QCOMPARE(r.reported, QStringList());

    const auto wrapper = std::find_if(r.objects.cbegin(), r.objects.cend(), [&](const Object &o) { return o.rect == container; });
    QVERIFY2(wrapper != r.objects.cend(), qPrintable(r.code));
    QCOMPARE(wrapper->parent, u"root"_s);
    QCOMPARE(wrapper->style.value(u"bg_opa"_s), u"255"_s);
    QCOMPARE(wrapper->style.value(u"border_width"_s), u"0"_s);
    QCOMPARE(wrapper->style.value(u"pad_all"_s), u"0"_s);
    const QString grad = wrapper->style.value(u"bg_grad"_s);
    QVERIFY2(grad.startsWith(u"&grad_"_s), qPrintable(r.code));
    QVERIFY2(r.code.contains(u"lv_grad_linear_init(%1, %2, LV_GRAD_EXTEND_PAD);"_s.arg(grad, line)), qPrintable(r.code));
    // Red to blue
    QVERIFY(r.code.contains(u"_colors[] = { LV_COLOR_MAKE(0xff, 0x0, 0x0),"_s));

    // The shape on top of the gradient, with its own fill
    const auto child = std::find_if(r.objects.cbegin(), r.objects.cend(), [&](const Object &o) { return o.parent == wrapper->var; });
    QVERIFY2(child != r.objects.cend(), qPrintable(r.code));
    QCOMPARE(child->rect, shape);
    QCOMPARE(child->style.value(u"bg_opa"_s), u"255"_s);
    QVERIFY(child->style.contains(u"bg_color"_s));
    QCOMPARE(wrapper->style.value(u"radius"_s).toInt() - child->style.value(u"radius"_s, u"0"_s).toInt(), radiusGrow);
}

// The layer opacity applies to the shape and its stroke as a whole: the
// container composes them in a layer (style_opa_layered), so the gradient
// under the shape does not show through it
void tst_PsdExporterLvglOverlayStroke::gradientStrokeOpacity()
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(u"effect/stroke_gradient_smooth.psd"_s));
    const QModelIndex index = findLayer(model, [](const QPsdAbstractLayerItem *item) { return item->name() == "Ellipse 1"_L1; });
    QVERIFY(index.isValid());
    auto *item = const_cast<QPsdAbstractLayerItem *>(model.layerItem(index));
    item->setOpacity(0.5);
    const Result r = exportModel(model, item->name());
    QVERIFY(r.ok);
    QCOMPARE(r.reported, QStringList());
    const auto wrapper = std::find_if(r.objects.cbegin(), r.objects.cend(), [](const Object &o) { return o.style.contains(u"bg_grad"_s); });
    QVERIFY2(wrapper != r.objects.cend(), qPrintable(r.code));
    QVERIFY2(r.code.contains(u"lv_obj_set_style_opa_layered(%1, 128, 0);"_s.arg(wrapper->var)), qPrintable(r.code));
    QVERIFY2(!r.code.contains(u"lv_obj_set_style_opa("_s), qPrintable(r.code));
}

void tst_PsdExporterLvglOverlayStroke::patternStroke_data()
{
    QTest::addColumn<QVariantMap>("change"); // of the stroke: outside, 16 px, 100%
    QTest::addColumn<int>("grow");           // how far the stroke reaches outside the circle
    QTest::addColumn<QString>("width");      // of the line drawn into the mask
    QTest::addColumn<QString>("cut");        // how the circle cuts it, empty for not at all
    QTest::addColumn<QString>("opa");        // of the tile, empty for opaque
    const QString outside = u"dst[x] = (uint8_t)(dst[x] * (255 - src[4 * x + 3]) / 255);"_s;
    const QString inside = u"dst[x] = (uint8_t)(dst[x] * src[4 * x + 3] / 255);"_s;
    QTest::newRow("outside") << QVariantMap() << 16 << u"32.0f"_s << outside << QString();
    QTest::newRow("outside half opacity") << QVariantMap { { u"Opct"_s, 50.0 } } << 16 << u"32.0f"_s << outside << u"128"_s;
    QTest::newRow("inside") << QVariantMap { { u"Styl"_s, u"InsF"_s } } << 0 << u"32.0f"_s << inside << QString();
    QTest::newRow("centred") << QVariantMap { { u"Styl"_s, u"CtrF"_s } } << 8 << u"16.0f"_s << QString() << QString();
    // As with the outline, the odd pixel lies outside
    QTest::newRow("centred odd size") << QVariantMap { { u"Styl"_s, u"CtrF"_s }, { u"Sz  "_s, 5.0 } } << 3 << u"5.0f"_s
                                      << QString() << QString();
}

void tst_PsdExporterLvglOverlayStroke::patternStroke()
{
    QFETCH(QVariantMap, change);
    QFETCH(int, grow);
    QFETCH(QString, width);
    QFETCH(QString, cut);
    QFETCH(QString, opa);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(u"effect/stroke_pattern_angle.psd"_s));
    const QModelIndex index = findLayer(model, [](const QPsdAbstractLayerItem *item) { return item->name() == "Ellipse 1"_L1; });
    QVERIFY(index.isValid());
    auto *item = const_cast<QPsdAbstractLayerItem *>(model.layerItem(index));
    setEffects(model, index, changedStroke(effectsOf(item), change));
    item->setOpacity(0.5);
    const Result r = exportModel(model, item->name());
    QVERIFY(r.ok);
    QCOMPARE(r.reported, QStringList());
    // The tile of the pattern is the only image besides the image layers'
    QCOMPARE(r.images.filter(u"pattern_"_s).size(), 1);
    QCOMPARE(r.images.size(), r.imageLayers + 1);

    const auto object = [&](const QString &var) {
        for (const Object &o : r.objects) {
            if (o.var == var)
                return o;
        }
        return Object();
    };
    const auto tile = std::find_if(r.objects.cbegin(), r.objects.cend(),
                                   [](const Object &o) { return o.style.contains(u"bg_image_tiled"_s); });
    QVERIFY2(tile != r.objects.cend(), qPrintable(r.code));
    const Object masked = object(tile->parent);
    const Object wrapper = object(masked.parent);
    QCOMPARE(wrapper.parent, u"root"_s);
    // The layer's opacity applies to the shape and its stroke as a whole
    QCOMPARE(wrapper.style.value(u"opa_layered"_s), u"128"_s);
    QCOMPARE(tile->style.value(u"bg_image_opa"_s), opa);

    // The shape keeps its place under the stroke
    const auto shape = std::find_if(r.objects.cbegin(), r.objects.cend(),
                                    [&](const Object &o) { return o.parent == wrapper.var && o.var != masked.var; });
    QVERIFY2(shape != r.objects.cend() && shape->var < masked.var, qPrintable(r.code));
    const QRect box = item->rect();
    QCOMPARE(shape->rect.translated(wrapper.rect.topLeft()), box);
    const QRect ring = masked.rect.translated(wrapper.rect.topLeft());
    QCOMPARE(ring, box.adjusted(-grow, -grow, grow, grow));
    // The tile turns about the document's origin
    QCOMPARE(ring.topLeft() + tile->rect.topLeft()
                     + QPoint(tile->style.value(u"transform_pivot_x"_s).toInt(), tile->style.value(u"transform_pivot_y"_s).toInt()),
             QPoint(0, 0));

    QVERIFY2(r.code.contains(u"lv_draw_vector_dsc_set_stroke_width(dsc, %1);"_s.arg(width)), qPrintable(r.code));
    QCOMPARE(r.code.count(u"(uint8_t)(dst[x] *"_s), cut.isEmpty() ? 0 : 1);
    QVERIFY2(r.code.contains(cut), qPrintable(r.code));
    QVERIFY2(r.code.contains(u"lv_obj_set_style_bitmap_mask_src(%1, mask, 0);"_s.arg(masked.var)), qPrintable(r.code));
}

void tst_PsdExporterLvglOverlayStroke::unsupported_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");      // empty: the first shape layer
    QTest::addColumn<QString>("effects");    // stroke: the FrFX of effect/stroke_inside.psd; empty: as authored
    QTest::addColumn<QVariantMap>("change"); // changes to the layer's stroke descriptor
    QTest::addColumn<QStringList>("reported");

    const QStringList stroke { u"stroke effect"_s };
    // LVGL has no blend mode for a border or an outline
    QTest::newRow("multiply") << u"shape/rect_small.psd"_s << QString() << u"stroke"_s
                              << QVariantMap { { u"Md  "_s, u"Mltp"_s } } << stroke;
    // A border on top of the shape's own stroke would move its content
    QTest::newRow("inside over vector stroke") << u"shape/vector_stroke.psd"_s << QString() << u"stroke"_s
                                               << QVariantMap() << stroke;
    // A non-circular ellipse is an lv_canvas vector path: neither its border
    // nor its outline is the ellipse's outline
    QTest::newRow("ellipse") << u"shape/ellipse_wide.psd"_s << QString() << u"stroke"_s
                             << QVariantMap { { u"Styl"_s, u"OutF"_s } } << stroke;
    // A pattern stroke needs its tile, in place and in Normal mode
    const auto pattern = [&](const char *name, const QVariantMap &change) {
        QTest::newRow(name) << u"effect/stroke_pattern_angle.psd"_s << u"Ellipse 1"_s << QString() << change << stroke;
    };
    pattern("moved pattern", { { u"Hrzn"_s, 7.0 } });
    pattern("missing pattern", { { u"Idnt"_s, u"no-such-pattern"_s } });
    pattern("pattern in multiply", { { u"Md  "_s, u"Mltp"_s } });
    // Gradients LVGL draws differently from Photoshop
    QTest::newRow("centred gradient") << u"effect/stroke_gradient_smooth.psd"_s << u"Ellipse 1"_s << QString()
                                      << QVariantMap { { u"Styl"_s, u"CtrF"_s } } << stroke;
    QTest::newRow("radial gradient") << u"effect/stroke_gradient_smooth.psd"_s << u"Ellipse 1"_s << QString()
                                     << QVariantMap { { u"Type"_s, u"Rdl "_s } } << stroke;
    QTest::newRow("unaligned gradient") << u"effect/stroke_gradient_smooth.psd"_s << u"Ellipse 1"_s << QString()
                                        << QVariantMap { { u"Algn"_s, false } } << stroke;
    // The inside of a translucent stroke shows the fill under it, which the
    // shrunk shape no longer covers
    QTest::newRow("translucent inside gradient") << u"effect/stroke_gradient_stripes.psd"_s << u"Rectangle 1"_s
                                                 << QString() << QVariantMap { { u"Opct"_s, 50.0 } } << stroke;
    // An LVGL border is one solid colour: the image's gradient stroke is not
    // drawn in its fallback colour
    QTest::newRow("image gradient") << u"effect/stroke_gradient.psd"_s << u"GradStroke"_s << QString() << QVariantMap()
                                    << stroke;
}

void tst_PsdExporterLvglOverlayStroke::unsupported()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(QString, effects);
    QFETCH(QVariantMap, change);
    QFETCH(QStringList, reported);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(file));
    const QModelIndex index = findLayer(model, [&](const QPsdAbstractLayerItem *item) {
        return layer.isEmpty() ? item->type() == QPsdAbstractLayerItem::Shape : item->name() == layer;
    });
    QVERIFY(index.isValid());
    const auto *item = model.layerItem(index);
    if (effects == "stroke"_L1)
        setEffects(model, index, changedStroke(m_strokeFx, change));
    else if (!change.isEmpty())
        setEffects(model, index, changedStroke(effectsOf(item), change));
    const Result r = exportModel(model, item->name());
    QVERIFY(r.ok);
    QVERIFY2(r.images.size() <= r.imageLayers, qPrintable(r.images.join(u", "_s)));
    for (const QString &attribute : std::as_const(reported))
        QVERIFY2(r.reported.contains(attribute), qPrintable(r.reported.join(u", "_s)));
    // Nothing of the stroke is drawn: no outline, no gradient container and
    // no border of the stroke's size in its colour or its fallback colour
    const Fx data = strokeData(effectsOf(item));
    const QString size = QString::number(qRound(data.value("Sz  ").value<QPsdUnitFloat>().value()));
    const Fx rgb = data.value("Clr ").value<QPsdDescriptor>().data();
    const QString color = u"lv_color_hex(0x%1)"_s.arg(QColor(qRound(rgb.value("Rd  ").toDouble()), qRound(rgb.value("Grn ").toDouble()),
                                                              qRound(rgb.value("Bl  ").toDouble())).rgb() & 0xFFFFFF, 6, 16, QChar('0'));
    for (const Object &o : r.objects) {
        QVERIFY2(!o.style.contains(u"outline_width"_s), qPrintable(r.code));
        QVERIFY2(o.style.value(u"border_width"_s) != size || o.style.value(u"border_color"_s) != color, qPrintable(r.code));
        QVERIFY2(!o.style.contains(u"bg_grad"_s), qPrintable(r.code));
        QVERIFY2(!o.style.contains(u"bg_image_src"_s), qPrintable(r.code));
    }
}

void tst_PsdExporterLvglOverlayStroke::score_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor"); // measured score minus 1.5 (Linux offscreen, LVGL v9.4.0)

    QTest::newRow("stroke_gradient_smooth") << u"effect/stroke_gradient_smooth.psd"_s << 98.50; // measured 100.00 (was 76.25)
    QTest::newRow("stroke_gradient_stripes") << u"effect/stroke_gradient_stripes.psd"_s << 98.50; // measured 100.00 (was 60.87)
    QTest::newRow("stroke_pattern_angle") << u"effect/stroke_pattern_angle.psd"_s << 99.00; // measured 100.00 (was 91.41)
}

void tst_PsdExporterLvglOverlayStroke::score()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    const QString skip = LvglCapture::skipReason(root);
    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));
    QTemporaryDir work;
    QVERIFY(work.isValid());
    const LvglCapture::Score s = LvglCapture::score(zoo(file), work.path(), root);
    QVERIFY2(s.rendered, qPrintable(s.log));
    QVERIFY2(s.report.isEmpty(), qPrintable(s.report.join(u"; "_s)));
    qInfo().noquote() << "SCORE" << file << QString::number(s.score, 'f', 2);
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < floor %3"_s.arg(file).arg(s.score, 0, 'f', 2).arg(floor, 0, 'f', 2)));
}

QTEST_MAIN(tst_PsdExporterLvglOverlayStroke)
#include "tst_psdexporter_lvgl_overlay_stroke.moc"
