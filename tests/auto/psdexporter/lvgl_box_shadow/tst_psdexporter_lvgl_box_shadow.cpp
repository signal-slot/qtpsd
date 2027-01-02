// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The LVGL exporter draws a drop shadow on a box-shaped shape layer (a
// rectangle, a rounded rectangle or a circle) and on an opaque pixel layer
// natively as LVGL's box shadow (style_shadow_*) and no longer reports it;
// what the box shadow cannot draw stays reported and nothing is drawn into an
// image. An outer glow in Screen mode without a drop shadow is a shadow-only
// object behind the layer that adds, where that is Screen on the backdrop.
//
// No psd-zoo file has a box-shaped shape layer with a drop shadow (the
// effect/ files put it on image layers, see pixelLayer()). The drop
// shadow Photoshop stored in psd-zoo effect/drop_shadow.psd, as qtpsd
// decodes it (QPsdAbstractLayerItem::dropShadow()), is therefore set on the
// shape layer of a psd-zoo shape file. Only psd-zoo files are used.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QCborMap>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtMath>
#include <QtTest/QtTest>

#include <cmath>
#include <functional>

using namespace Qt::StringLiterals;

class tst_PsdExporterLvglBoxShadow : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void photoshopShadowValues();
    void boxShadow_data();
    void boxShadow();
    void pixelLayer_data();
    void pixelLayer();
    void additiveGlow_data();
    void additiveGlow();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
    QCborMap m_shadow; // the drop shadow of effect/drop_shadow.psd
    qreal m_globalLight = 0; // the global light of effect/drop_shadow.psd
};

namespace {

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

// The statements of the object var in main_screen.c
QString objectBlock(const QString &code, const QString &var)
{
    const qsizetype start = code.indexOf(u"lv_obj_t * %1 = "_s.arg(var));
    if (start < 0)
        return {};
    const qsizetype end = code.indexOf(u'}', start);
    return code.mid(start, end - start);
}

} // namespace

void tst_PsdExporterLvglBoxShadow::initTestCase()
{
    if (zoo("effect/drop_shadow.psd").isEmpty() || zoo("shape/rect_small.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo("effect/drop_shadow.psd"));
    const QModelIndex index = findLayer(model, [](const QPsdAbstractLayerItem *item) {
        return item->name() == "Drop Shadow Layer"_L1;
    });
    QVERIFY(index.isValid());
    m_shadow = model.layerItem(index)->dropShadow();
    QVERIFY(!m_shadow.isEmpty());
    m_globalLight = model.guiLayerTreeItemModel()->globalLightAngle();
}

// The decoded values the expectations below are computed from
void tst_PsdExporterLvglBoxShadow::photoshopShadowValues()
{
    QCOMPARE(m_shadow.value("mode"_L1).toString(), u"Mltp"_s);
    QCOMPARE(m_shadow.value("color"_L1).toString(), u"#000000"_s);
    QCOMPARE(m_shadow.value("opacity"_L1).toDouble(), 0.75);
    // The shadow uses the global light (90 degrees), not its own angle
    QCOMPARE(m_shadow.value("angle"_L1).toDouble(), 120.0);
    QCOMPARE(m_shadow.value("useGlobalLight"_L1).toBool(), true);
    QCOMPARE(m_globalLight, 90.0);
    QCOMPARE(m_shadow.value("distance"_L1).toDouble(), 5.0);
    QCOMPARE(m_shadow.value("size"_L1).toDouble(), 5.0);
    QCOMPARE(m_shadow.value("spread"_L1).toDouble(), 0.0);
    QCOMPARE(m_shadow.value("noise"_L1).toDouble(), 0.0);
}

void tst_PsdExporterLvglBoxShadow::boxShadow_data()
{
    QTest::addColumn<QString>("file");
    // Changes to the Photoshop drop shadow
    QTest::addColumn<QVariantMap>("change");
    QTest::addColumn<bool>("drawn");
    // Attributes reported for the shape layer, in any order
    QTest::addColumn<QStringList>("reported");

    QTest::newRow("rectangle") << u"shape/rect_small.psd"_s << QVariantMap() << true << QStringList();
    QTest::newRow("square") << u"shape/square.psd"_s << QVariantMap() << true << QStringList();
    QTest::newRow("circle") << u"shape/circle.psd"_s << QVariantMap() << true << QStringList();
    QTest::newRow("spread and angle")
        << u"shape/rect_small.psd"_s
        << QVariantMap { { u"spread"_s, 0.4 }, { u"size"_s, 10.0 }, { u"angle"_s, 135.0 },
                         { u"useGlobalLight"_s, false }, { u"distance"_s, 8.0 } }
        << true << QStringList();
    QTest::newRow("noise") << u"shape/rect_small.psd"_s << QVariantMap { { u"noise"_s, 0.2 } } << true
                           << QStringList { u"drop shadow effect noise"_s };
    // Multiply in a color is not Normal: the shadow stays reported
    QTest::newRow("multiply red") << u"shape/rect_small.psd"_s << QVariantMap { { u"color"_s, u"#ff0000"_s } } << false
                                  << QStringList { u"drop shadow effect"_s };
    QTest::newRow("screen") << u"shape/rect_small.psd"_s << QVariantMap { { u"mode"_s, u"Scrn"_s } } << false
                            << QStringList { u"drop shadow effect"_s };
    QTest::newRow("normal red") << u"shape/rect_small.psd"_s
                                << QVariantMap { { u"mode"_s, u"Nrml"_s }, { u"color"_s, u"#ff0000"_s } } << true
                                << QStringList();
    // A wide ellipse is a vector-drawn path, not a box: its shadow stays reported
    QTest::newRow("wide ellipse") << u"shape/ellipse_wide.psd"_s << QVariantMap() << false
                                  << QStringList { u"drop shadow effect"_s };
    // A shape without fill: the box is not the shape's alpha
    QTest::newRow("no fill") << u"shape/no_fill.psd"_s << QVariantMap() << false
                             << QStringList { u"drop shadow effect"_s };
}

void tst_PsdExporterLvglBoxShadow::boxShadow()
{
    QFETCH(QString, file);
    QFETCH(QVariantMap, change);
    QFETCH(bool, drawn);
    QFETCH(QStringList, reported);

    QCborMap shadow = m_shadow;
    for (auto it = change.constBegin(); it != change.constEnd(); ++it)
        shadow.insert(it.key(), QCborValue::fromVariant(it.value()));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(file));
    const QModelIndex index = findLayer(model, [](const QPsdAbstractLayerItem *item) {
        return item->type() == QPsdAbstractLayerItem::Shape;
    });
    QVERIFY(index.isValid());
    auto *shape = const_cast<QPsdAbstractLayerItem *>(model.layerItem(index));
    shape->setDropShadow(shadow);

    auto exporter = QPsdExporterPlugin::plugin("LVGL");
    QVERIFY(exporter);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, tmp.path(), config));
    QFile f(tmp.filePath(u"main_screen.c"_s));
    QVERIFY(f.open(QFile::ReadOnly));
    const QString code = QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));

    // The shape is the lv_obj after the background image
    const QString block = objectBlock(code, u"obj_1"_s);
    QVERIFY2(block.contains(u"lv_obj_create(root)"_s), qPrintable(code));

    // Nothing is drawn into an image: only the background image layer's
    const QStringList images = QDir(tmp.filePath(u"images"_s)).entryList(QDir::Files);
    QVERIFY2(images.size() <= 1, qPrintable(images.join(u", "_s)));

    QStringList attributes;
    for (const auto &u : exporter->unsupportedAttributes()) {
        if (u.layerName == shape->name())
            attributes << u.attribute;
    }
    attributes.sort();
    reported.sort();
    QCOMPARE(attributes, reported);

    static const QRegularExpression anyShadow(u"lv_obj_set_style_shadow_\\w+\\("_s);
    if (!drawn) {
        QVERIFY2(!block.contains(anyShadow), qPrintable(block));
        return;
    }

    // Photoshop's size, spread, angle, distance, color and opacity
    const qreal size = shadow.value("size"_L1).toDouble();
    const qreal spread = shadow.value("spread"_L1).toDouble();
    const qreal angle = qDegreesToRadians(shadow.value("useGlobalLight"_L1).toBool()
                                              ? model.guiLayerTreeItemModel()->globalLightAngle()
                                              : shadow.value("angle"_L1).toDouble());
    const qreal distance = shadow.value("distance"_L1).toDouble();
    const int width = qMax(1, qRound(2.0 * size * (1 - spread)));
    const int grow = qRound(size * spread);
    const int dx = qRound(-std::cos(angle) * distance);
    const int dy = qRound(std::sin(angle) * distance);
    const QString color = QColor(shadow.value("color"_L1).toString()).name().mid(1);
    const int opa = qRound(shadow.value("opacity"_L1).toDouble() * 255);

    const auto expect = [&](const QString &style, const QString &value) {
        const QString line = u"lv_obj_set_style_shadow_%1(obj_1, %2, 0);"_s.arg(style, value);
        QVERIFY2(block.contains(line), qPrintable(line + u"\n"_s + block));
    };
    expect(u"width"_s, QString::number(width));
    expect(u"color"_s, u"lv_color_hex(0x%1)"_s.arg(color));
    expect(u"opa"_s, QString::number(opa));
    if (grow != 0)
        expect(u"spread"_s, QString::number(grow));
    else
        QVERIFY(!block.contains(u"shadow_spread"_s));
    if (dx != 0)
        expect(u"offset_x"_s, QString::number(dx));
    else
        QVERIFY(!block.contains(u"shadow_offset_x"_s));
    if (dy != 0)
        expect(u"offset_y"_s, QString::number(dy));
    else
        QVERIFY(!block.contains(u"shadow_offset_y"_s));

    // The values of the unchanged Photoshop shadow, written out
    if (change.isEmpty()) {
        expect(u"width"_s, u"10"_s);
        expect(u"offset_y"_s, u"5"_s);
        expect(u"opa"_s, u"191"_s);
        expect(u"color"_s, u"lv_color_hex(0x000000)"_s);
    }
}

void tst_PsdExporterLvglBoxShadow::pixelLayer_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    // Changes to the layer: opacity, fillOpacity, blend, hole, mask, and to
    // its export hint: id, interactive
    QTest::addColumn<QVariantMap>("change");
    QTest::addColumn<bool>("drawn");

    const QString file = u"effect/drop_shadow.psd"_s;
    const QString layer = u"Drop Shadow Layer"_s;
    QTest::newRow("opaque") << file << layer << QVariantMap() << true;
    QTest::newRow("opacity") << file << layer << QVariantMap { { u"opacity"_s, 0.5 } } << true;
    // The box shadow would show through the faded pixels
    QTest::newRow("fill opacity") << file << layer << QVariantMap { { u"fillOpacity"_s, 0.5 } } << false;
    // LVGL would blend the shadow with the layer's mode
    QTest::newRow("multiply layer") << file << layer << QVariantMap { { u"blend"_s, u"mul "_s } } << false;
    // The layer's alpha is not its box
    QTest::newRow("transparent pixel") << file << layer << QVariantMap { { u"hole"_s, true } } << false;
    QTest::newRow("mask") << file << layer << QVariantMap { { u"mask"_s, true } } << false;
    // The stroke's container casts the shadow, its spread less by the stroke:
    // Photoshop's is cast by the layer without it
    QTest::newRow("stroke") << u"effect/multiple_effects.psd"_s << QString() << QVariantMap() << true;
    QTest::newRow("stroke and opacity") << u"effect/multiple_effects.psd"_s << QString()
                                        << QVariantMap { { u"opacity"_s, 0.5 } } << true;
    // The lv_button of an interactive layer is its box and would clip the
    // shadow; without an id there is no button
    const QVariantMap button { { u"id"_s, u"probe"_s }, { u"interactive"_s, true } };
    QTest::newRow("interactive") << file << layer << button << false;
    QTest::newRow("interactive stroke") << u"effect/multiple_effects.psd"_s << QString() << button << false;
    QTest::newRow("interactive without id") << file << layer << QVariantMap { { u"interactive"_s, true } } << true;
    QTest::newRow("id") << file << layer << QVariantMap { { u"id"_s, u"probe"_s } } << true;
}

// The drop shadow of a pixel layer, as Photoshop authored it
void tst_PsdExporterLvglBoxShadow::pixelLayer()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(QVariantMap, change);
    QFETCH(bool, drawn);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(file));
    const QModelIndex index = findLayer(model, [&](const QPsdAbstractLayerItem *item) {
        return layer.isEmpty() ? !item->dropShadow().isEmpty() : item->name() == layer;
    });
    QVERIFY(index.isValid());
    auto *item = const_cast<QPsdAbstractLayerItem *>(model.layerItem(index));
    QCOMPARE(item->type(), QPsdAbstractLayerItem::Image);
    if (change.contains(u"opacity"_s))
        item->setOpacity(change.value(u"opacity"_s).toDouble());
    if (change.contains(u"fillOpacity"_s))
        item->setFillOpacity(change.value(u"fillOpacity"_s).toDouble());
    if (change.contains(u"blend"_s)) {
        QPsdLayerRecord record = item->record();
        record.setBlendMode(QPsdBlend::from(change.value(u"blend"_s).toString().toLatin1()));
        item->setRecord(record);
    }
    if (change.contains(u"hole"_s)) {
        QImage image = item->image().convertToFormat(QImage::Format_ARGB32);
        image.setPixelColor(image.width() / 2, image.height() / 2, Qt::transparent);
        item->setImage(image);
    }
    if (change.contains(u"mask"_s)) {
        QPsdAbstractLayerItem::PathInfo mask;
        mask.type = QPsdAbstractLayerItem::PathInfo::Rectangle;
        mask.rect = QRectF(0, 0, item->rect().width() / 2, item->rect().height());
        item->setVectorMask(mask);
    }
    if (change.contains(u"id"_s) || change.contains(u"interactive"_s)) {
        auto hint = model.layerHint(index);
        hint.id = change.value(u"id"_s).toString();
        hint.interactive = change.value(u"interactive"_s).toBool();
        model.setLayerHint(index, hint);
    }

    auto exporter = QPsdExporterPlugin::plugin("LVGL");
    QVERIFY(exporter);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, tmp.path(), config));
    QFile f(tmp.filePath(u"main_screen.c"_s));
    QVERIFY(f.open(QFile::ReadOnly));
    const QString code = QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));

    // Drawn or reported, never both and never neither
    bool reported = false;
    for (const auto &u : exporter->unsupportedAttributes())
        reported |= u.layerName == item->name() && u.attribute == "drop shadow effect"_L1;
    QCOMPARE(reported, !drawn);
    // A touch area sets the width 0, which is no shadow
    static const QRegularExpression width(u"lv_obj_set_style_shadow_width\\((\\w+), [1-9]"_s);
    const auto match = width.match(code);
    QCOMPARE(match.hasMatch(), drawn);
    if (!drawn)
        return;

    // The shadow is on the box of the layer, or of the stroke around it
    const QString var = match.captured(1);
    const bool stroke = item->border() && item->border()->isEnable();
    const QString block = objectBlock(code, var);
    QVERIFY2(block.contains(stroke ? u"lv_obj_create(root)"_s : u"lv_image_create(root)"_s), qPrintable(block));
    QCOMPARE(block.contains(u"lv_obj_set_style_border_width(%1, "_s.arg(var)), stroke);
    if (stroke) {
        // 2 px outside, no spread
        QCOMPARE(item->border()->position(), QPsdBorder::Outer);
        QCOMPARE(int(item->border()->size()), 2);
        QVERIFY2(block.contains(u"lv_obj_set_style_shadow_spread(%1, -2, 0);"_s.arg(var)), qPrintable(block));
    } else {
        QVERIFY2(!block.contains(u"_shadow_spread("_s), qPrintable(block));
    }
    // The layer opacity fades the layer and its shadow as a whole
    QCOMPARE(code.contains(u"lv_obj_set_style_opa_layered(%1, 128, 0);"_s.arg(var)), change.contains(u"opacity"_s));
    QVERIFY2(!code.contains(u"lv_obj_set_style_opa("_s), qPrintable(code));
}

void tst_PsdExporterLvglBoxShadow::additiveGlow_data()
{
    // The glow color, invalid: the authored yellow
    QTest::addColumn<QColor>("glow");
    // The color the background layer is filled with, invalid: as authored
    QTest::addColumn<QColor>("backdrop");
    // Changes to the glow layer: opacity, interactive
    QTest::addColumn<QVariantMap>("change");
    QTest::addColumn<bool>("drawn");

    const QColor authored;
    const QColor grey(128, 128, 128);
    const QColor paleYellow(255, 255, 190);
    QTest::newRow("authored") << authored << authored << QVariantMap() << true;
    // 0 and 255 add as they screen, on any backdrop
    QTest::newRow("saturated glow") << authored << grey << QVariantMap() << true;
    QTest::newRow("black backdrop") << grey << QColor(Qt::black) << QVariantMap() << true;
    QTest::newRow("white backdrop") << grey << QColor(Qt::white) << QVariantMap() << true;
    // 0.75 * (128 - 128 * 253 / 255) is below 2 levels
    QTest::newRow("dark backdrop") << grey << QColor(2, 2, 2) << QVariantMap() << true;
    QTest::newRow("grey on grey") << grey << grey << QVariantMap() << false;
    QTest::newRow("pale yellow on grey") << paleYellow << grey << QVariantMap() << false;
    // Nothing known beneath the glow
    QTest::newRow("transparent backdrop") << authored << QColor(Qt::transparent) << QVariantMap() << false;
    // The translucent container would not have the backdrop to add to
    QTest::newRow("opacity") << authored << authored << QVariantMap { { u"opacity"_s, 0.5 } } << false;
    // The lv_button of an interactive layer would clip the glow
    QTest::newRow("interactive") << authored << authored << QVariantMap { { u"interactive"_s, true } } << false;
}

void tst_PsdExporterLvglBoxShadow::additiveGlow()
{
    QFETCH(QColor, glow);
    QFETCH(QColor, backdrop);
    QFETCH(QVariantMap, change);
    QFETCH(bool, drawn);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo("effect/outer_glow.psd"));
    const auto hasGlow = [](const QPsdAbstractLayerItem *item) {
        return item->record().additionalLayerInformation().value("lfx2").value<QPsdDescriptor>().data().contains("OrGl");
    };
    const QModelIndex index = findLayer(model, hasGlow);
    QVERIFY(index.isValid());
    auto *item = const_cast<QPsdAbstractLayerItem *>(model.layerItem(index));
    if (glow.isValid()) {
        QPsdLayerRecord record = item->record();
        auto info = record.additionalLayerInformation();
        QPsdDescriptor fx = info.value("lfx2").value<QPsdDescriptor>();
        auto data = fx.data();
        QPsdDescriptor outer = data.value("OrGl").value<QPsdDescriptor>();
        auto values = outer.data();
        QPsdDescriptor color = values.value("Clr ").value<QPsdDescriptor>();
        color.setData({ { "Rd  ", double(glow.red()) }, { "Grn ", double(glow.green()) },
                        { "Bl  ", double(glow.blue()) } });
        values.insert("Clr ", QVariant::fromValue(color));
        outer.setData(values);
        data.insert("OrGl", QVariant::fromValue(outer));
        fx.setData(data);
        info.remove("lmfx");
        info.insert("lfx2", QVariant::fromValue(fx));
        record.setAdditionalLayerInformation(info);
        item->setRecord(record);
    }
    if (backdrop.isValid()) {
        const QModelIndex below = findLayer(model, [&](const QPsdAbstractLayerItem *other) {
            return other != item && other->type() == QPsdAbstractLayerItem::Image;
        });
        QVERIFY(below.isValid());
        auto *background = const_cast<QPsdAbstractLayerItem *>(model.layerItem(below));
        QImage image(background->rect().size(), QImage::Format_ARGB32);
        image.fill(backdrop);
        background->setImage(image);
    }
    if (change.contains(u"opacity"_s))
        item->setOpacity(change.value(u"opacity"_s).toDouble());
    if (change.contains(u"interactive"_s)) {
        auto hint = model.layerHint(index);
        hint.id = u"probe"_s;
        hint.interactive = true;
        model.setLayerHint(index, hint);
    }

    auto exporter = QPsdExporterPlugin::plugin("LVGL");
    QVERIFY(exporter);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, tmp.path(), config));
    QFile f(tmp.filePath(u"main_screen.c"_s));
    QVERIFY(f.open(QFile::ReadOnly));
    const QString code = QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));

    QStringList attributes;
    for (const auto &u : exporter->unsupportedAttributes()) {
        if (u.layerName == item->name())
            attributes << u.attribute;
    }
    QCOMPARE(attributes, drawn ? QStringList() : QStringList { u"outer glow effect"_s });

    static const QRegularExpression additive(u"lv_obj_set_style_blend_mode\\((\\w+), LV_BLEND_MODE_ADDITIVE, 0\\)"_s);
    const auto match = additive.match(code);
    QCOMPARE(match.hasMatch(), drawn);
    if (!drawn) {
        QVERIFY2(!code.contains(u"lv_obj_set_style_shadow_opa("_s), qPrintable(code));
        return;
    }

    // An object of the layer's box that is nothing but the glow, behind it
    const QString var = match.captured(1);
    const QString block = objectBlock(code, var);
    const auto expect = [&](const QString &style, const QString &value) {
        const QString line = u"lv_obj_set_style_%1(%2, %3, 0);"_s.arg(style, var, value);
        QVERIFY2(block.contains(line), qPrintable(line + u"\n"_s + block));
    };
    expect(u"bg_opa"_s, u"0"_s);
    expect(u"shadow_width"_s, u"20"_s);
    expect(u"shadow_opa"_s, u"191"_s);
    const QColor expected = glow.isValid() ? glow : QColor(255, 255, 0);
    expect(u"shadow_color"_s, u"lv_color_hex(0x%1)"_s.arg(expected.name().mid(1)));
    QVERIFY(code.indexOf(var + u" = "_s) < code.indexOf(u"outer_glow_layer.png"_s));
    QCOMPARE(code.count(u"lv_obj_set_style_shadow_opa("_s), 1);
}

QTEST_MAIN(tst_PsdExporterLvglBoxShadow)
#include "tst_psdexporter_lvgl_box_shadow.moc"
