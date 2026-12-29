// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The LVGL exporter draws the inner shadow and the inner glow of a layer
// whose alpha is its box (an opaque image layer, a square-cornered shape with
// an opaque fill and no stroke) natively: strip lv_obj children around the
// box cast LVGL box shadows into it, and the effect is no longer reported.
// What LVGL cannot draw stays reported and nothing is drawn into an image.
//
// The image layers are the psd-zoo effect/ files. No psd-zoo file has a
// box-shaped shape layer with an inner effect, so the effects Photoshop
// stored in effect/inner_shadow.psd and effect/inner_glow.psd (their lfx2
// descriptors) are set on the shape layer of psd-zoo shape files. Only
// psd-zoo files are used.

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtMath>
#include <QtTest/QtTest>

#include <cmath>
#include <functional>

using namespace Qt::StringLiterals;

class tst_PsdExporterLvglInnerEffects : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void photoshopValues();
    void innerEffects_data();
    void innerEffects();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
    QVariant m_shadowFx; // lfx2 of the layer of effect/inner_shadow.psd
    QVariant m_glowFx;   // lfx2 of the layer of effect/inner_glow.psd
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

QVariant layerFx(const QString &file, const QString &layerName)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(file);
    const QModelIndex index = findLayer(model, [&](const QPsdAbstractLayerItem *item) {
        return item->name() == layerName;
    });
    if (!index.isValid())
        return {};
    return model.layerItem(index)->record().additionalLayerInformation().value("lfx2");
}

// The effect descriptor key of an lfx2 descriptor
Fx effectData(const QVariant &fx, const QByteArray &key)
{
    return fx.value<QPsdDescriptor>().data().value(key).value<QPsdDescriptor>().data();
}

// The lfx2 descriptor fx with the values of change set in its effect key
QVariant changedFx(const QVariant &fx, const QByteArray &key, const QVariantMap &change)
{
    QPsdDescriptor outer = fx.value<QPsdDescriptor>();
    Fx data = outer.data();
    QPsdDescriptor effect = data.value(key).value<QPsdDescriptor>();
    Fx e = effect.data();
    for (auto it = change.constBegin(); it != change.constEnd(); ++it) {
        const QByteArray k = it.key().toLatin1();
        if (k == "Md  ") {
            QPsdEnum mode = e.value(k).value<QPsdEnum>();
            mode.setValue(it.value().toByteArray());
            e.insert(k, QVariant::fromValue(mode));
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
            const QByteArray unit = (k == "blur" || k == "Dstn") ? "#Pxl"_ba : k == "lagl" ? "#Ang"_ba : "#Prc"_ba;
            e.insert(k, QVariant::fromValue(QPsdUnitFloat(unit, it.value().toDouble())));
        }
    }
    effect.setData(e);
    data.insert(key, QVariant::fromValue(effect));
    outer.setData(data);
    return QVariant::fromValue(outer);
}

struct Child {
    QRect rect;
    QHash<QString, QString> style; // lv_obj_set_style_<name> -> value
};

// The lv_obj children created on parentVar in main_screen.c, with their
// position, size and styles
QList<Child> childObjects(const QString &code, const QString &parentVar)
{
    QList<Child> ret;
    static const QRegularExpression create(u"lv_obj_t \\* (obj_\\d+) = lv_obj_create\\((\\w+)\\);"_s);
    auto it = create.globalMatch(code);
    while (it.hasNext()) {
        const auto m = it.next();
        if (m.captured(2) != parentVar)
            continue;
        const QString var = m.captured(1);
        const qsizetype start = m.capturedEnd();
        qsizetype end = code.indexOf(u"lv_obj_t * "_s, start);
        const qsizetype brace = code.indexOf(u'}', start);
        if (end < 0 || (brace >= 0 && brace < end))
            end = brace;
        const QString block = code.mid(start, end - start);
        Child child;
        const QRegularExpression pos(u"lv_obj_set_pos\\(%1, (-?\\d+), (-?\\d+)\\)"_s.arg(var));
        const QRegularExpression size(u"lv_obj_set_size\\(%1, (\\d+), (\\d+)\\)"_s.arg(var));
        const auto p = pos.match(block);
        const auto s = size.match(block);
        if (p.hasMatch() && s.hasMatch())
            child.rect = QRect(p.captured(1).toInt(), p.captured(2).toInt(), s.captured(1).toInt(), s.captured(2).toInt());
        const QRegularExpression style(u"lv_obj_set_style_(\\w+)\\(%1, (.+), 0\\);"_s.arg(var));
        auto si = style.globalMatch(block);
        while (si.hasNext()) {
            const auto sm = si.next();
            child.style.insert(sm.captured(1), sm.captured(2));
        }
        ret.append(child);
    }
    return ret;
}

} // namespace

void tst_PsdExporterLvglInnerEffects::initTestCase()
{
    if (zoo("effect/inner_shadow.psd").isEmpty() || zoo("shape/rect_small.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
    m_shadowFx = layerFx(zoo("effect/inner_shadow.psd"), u"Inner Shadow Layer"_s);
    m_glowFx = layerFx(zoo("effect/inner_glow.psd"), u"Inner Glow Layer"_s);
    QVERIFY(m_shadowFx.canConvert<QPsdDescriptor>());
    QVERIFY(m_glowFx.canConvert<QPsdDescriptor>());
}

// The Photoshop values the expectations below rest on
void tst_PsdExporterLvglInnerEffects::photoshopValues()
{
    const auto number = [](const Fx &d, const char *key) { return d.value(key).value<QPsdUnitFloat>().value(); };
    const Fx shadow = effectData(m_shadowFx, "IrSh");
    QVERIFY(shadow.value("enab").toBool());
    QCOMPARE(shadow.value("Md  ").value<QPsdEnum>().value(), "Mltp"_ba);
    QCOMPARE(number(shadow, "Opct"), 75.0);
    QCOMPARE(shadow.value("uglg").toBool(), true);
    QCOMPARE(number(shadow, "Dstn"), 5.0);
    QCOMPARE(number(shadow, "blur"), 5.0);
    QCOMPARE(number(shadow, "Ckmt"), 0.0);

    const Fx glow = effectData(m_glowFx, "IrGl");
    QVERIFY(glow.value("enab").toBool());
    QCOMPARE(glow.value("Md  ").value<QPsdEnum>().value(), "Scrn"_ba);
    QCOMPARE(number(glow, "Opct"), 75.0);
    QCOMPARE(number(glow, "blur"), 10.0);
    QCOMPARE(number(glow, "Ckmt"), 0.0);
    QCOMPARE(glow.value("glwS").value<QPsdEnum>().value(), "SrcE"_ba);
}

void tst_PsdExporterLvglInnerEffects::innerEffects_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");    // the layer of file; empty: its first shape layer
    QTest::addColumn<QString>("effect");   // the lfx2 set on the shape layer: shadow, glow or none
    QTest::addColumn<QVariantMap>("change"); // changes to that effect descriptor
    QTest::addColumn<QString>("drawn");    // shadow, glow or none
    QTest::addColumn<QStringList>("reported"); // attributes reported for the layer, in any order

    // Image layers, as Photoshop authored them
    QTest::newRow("image inner shadow") << u"effect/inner_shadow.psd"_s << u"Inner Shadow Layer"_s << u"none"_s
                                        << QVariantMap() << u"shadow"_s << QStringList();
    QTest::newRow("image inner glow") << u"effect/inner_glow.psd"_s << u"Inner Glow Layer"_s << u"none"_s
                                      << QVariantMap() << u"glow"_s << QStringList();
    // Screen in (255,255,200) is not Normal: the center glow stays reported
    QTest::newRow("image center glow") << u"effect/inner_glow_center.psd"_s << u"Inner Glow Center"_s << u"none"_s
                                       << QVariantMap() << u"none"_s << QStringList { u"inner glow effect"_s };
    // The drop shadow is the image's box shadow, which leaves none for the glow
    QTest::newRow("image combined") << u"effect/combined_3.psd"_s << u"Multi Effects"_s << u"none"_s << QVariantMap()
                                    << u"shadow"_s
                                    << QStringList { u"outer glow effect"_s };

    // Shape layers with Photoshop's effects
    QTest::newRow("rectangle inner shadow") << u"shape/rect_small.psd"_s << QString() << u"shadow"_s << QVariantMap()
                                            << u"shadow"_s << QStringList();
    QTest::newRow("rectangle inner glow") << u"shape/rect_small.psd"_s << QString() << u"glow"_s << QVariantMap()
                                          << u"glow"_s << QStringList();
    QTest::newRow("full rectangle inner shadow") << u"shape/rect_full.psd"_s << QString() << u"shadow"_s
                                                 << QVariantMap() << u"shadow"_s << QStringList();
    QTest::newRow("choke and angle")
        << u"shape/rect_small.psd"_s << QString() << u"shadow"_s
        << QVariantMap { { u"Ckmt"_s, 40.0 }, { u"blur"_s, 10.0 }, { u"Dstn"_s, 8.0 },
                         { u"uglg"_s, false }, { u"lagl"_s, 45.0 } } << u"shadow"_s
        << QStringList();
    QTest::newRow("noise") << u"shape/rect_small.psd"_s << QString() << u"shadow"_s
                           << QVariantMap { { u"Nose"_s, 20.0 } } << u"shadow"_s
                           << QStringList { u"inner shadow effect noise"_s };
    QTest::newRow("normal red shadow") << u"shape/rect_small.psd"_s << QString() << u"shadow"_s
                                       << QVariantMap { { u"Md  "_s, u"Nrml"_s }, { u"Clr "_s, u"#ff0000"_s } }
                                       << u"shadow"_s << QStringList();
    // Multiply in a color and Screen in a color are not Normal
    QTest::newRow("multiply red shadow") << u"shape/rect_small.psd"_s << QString() << u"shadow"_s
                                         << QVariantMap { { u"Clr "_s, u"#ff0000"_s } } << u"none"_s
                                         << QStringList { u"inner shadow effect"_s };
    QTest::newRow("screen yellow glow") << u"shape/rect_small.psd"_s << QString() << u"glow"_s
                                        << QVariantMap { { u"Clr "_s, u"#ffff00"_s } } << u"none"_s
                                        << QStringList { u"inner glow effect"_s };
    // The box is not the shape's alpha: a circle, a shape without fill
    QTest::newRow("circle") << u"shape/circle.psd"_s << QString() << u"shadow"_s << QVariantMap() << u"none"_s
                            << QStringList { u"inner shadow effect"_s };
    QTest::newRow("no fill") << u"shape/no_fill.psd"_s << QString() << u"glow"_s << QVariantMap() << u"none"_s
                             << QStringList { u"inner glow effect"_s };
    // Photoshop blends the layer and its inner effects with the layer's
    // blend mode, LVGL would blend only the layer with it; the Screen itself
    // is drawn (appendBlendRecipe)
    QTest::newRow("screen layer") << u"shape/rect_small.psd"_s << QString() << u"shadow"_s
                                  << QVariantMap { { u"layer blend"_s, u"scrn"_s } } << u"none"_s
                                  << QStringList { u"inner shadow effect"_s };
}

void tst_PsdExporterLvglInnerEffects::innerEffects()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(QString, effect);
    QFETCH(QVariantMap, change);
    QFETCH(QString, drawn);
    QFETCH(QStringList, reported);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(file));
    const QModelIndex index = findLayer(model, [&](const QPsdAbstractLayerItem *item) {
        return layer.isEmpty() ? item->type() == QPsdAbstractLayerItem::Shape : item->name() == layer;
    });
    QVERIFY(index.isValid());
    auto *item = const_cast<QPsdAbstractLayerItem *>(model.layerItem(index));
    const QString layerBlend = change.take(u"layer blend"_s).toString();
    if (effect != "none"_L1) {
        const QByteArray key = effect == "shadow"_L1 ? "IrSh"_ba : "IrGl"_ba;
        const QVariant fx = changedFx(effect == "shadow"_L1 ? m_shadowFx : m_glowFx, key, change);
        QPsdLayerRecord record = item->record();
        auto info = record.additionalLayerInformation();
        info.remove("lmfx");
        info.insert("lfx2", fx);
        record.setAdditionalLayerInformation(info);
        if (!layerBlend.isEmpty())
            record.setBlendMode(QPsdBlend::from(layerBlend.toLatin1()));
        item->setRecord(record);
    }
    // The effect descriptor drawn, as the exporter reads it
    const QVariant fx = item->record().additionalLayerInformation().value("lfx2");
    const Fx data = effectData(fx, drawn == "glow"_L1 ? "IrGl"_ba : "IrSh"_ba);
    const auto number = [&](const char *key) { return data.value(key).value<QPsdUnitFloat>().value(); };

    auto exporter = QPsdExporterPlugin::plugin("LVGL");
    QVERIFY(exporter);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, tmp.path(), config));
    QFile f(tmp.filePath(u"main_screen.c"_s));
    QVERIFY(f.open(QFile::ReadOnly));
    const QString code = QString::fromUtf8(f.readAll());

    // Nothing is drawn into an image: only the image layers' own pixels
    int imageLayers = 0;
    std::function<void(const QModelIndex &)> count = [&](const QModelIndex &parent) {
        for (int row = 0; row < model.rowCount(parent); ++row) {
            const QModelIndex i = model.index(row, 0, parent);
            if (model.layerItem(i)->type() == QPsdAbstractLayerItem::Image)
                ++imageLayers;
            count(i);
        }
    };
    count({});
    const QStringList images = QDir(tmp.filePath(u"images"_s)).entryList(QDir::Files);
    QVERIFY2(images.size() <= imageLayers, qPrintable(images.join(u", "_s)));

    QStringList attributes;
    for (const auto &u : exporter->unsupportedAttributes()) {
        if (u.layerName == item->name())
            attributes << u.attribute;
    }
    attributes.sort();
    reported.sort();
    QCOMPARE(attributes, reported);

    // No strips: no object is kept from scrolling to them
    if (drawn == "none"_L1) {
        QVERIFY2(!code.contains(u"LV_OBJ_FLAG_SCROLLABLE"_s), qPrintable(code));
        return;
    }

    // The layer's object: the one created at the layer's position
    const QRect rect = item->rect();
    const QRegularExpression layerObject(u"lv_obj_t \\* (obj_\\d+) = lv_(?:obj|image)_create\\(\\w+\\);\\s*"
                                         "lv_obj_set_pos\\(\\1, %1, %2\\);\\s*lv_obj_set_size\\(\\1, %3, %4\\);"_s
                                             .arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height()));
    const auto lm = layerObject.match(code);
    QVERIFY2(lm.hasMatch(), qPrintable(code));
    const QString var = lm.captured(1);
    const QList<Child> strips = childObjects(code, var);
    QCOMPARE(strips.size(), 4);
    // The box neither scrolls to the strips nor pads them
    QVERIFY(code.contains(u"lv_obj_remove_flag(%1, LV_OBJ_FLAG_SCROLLABLE);"_s.arg(var)));
    QVERIFY(code.contains(u"lv_obj_set_style_pad_all(%1, 0, 0);"_s.arg(var)));

    // Photoshop's color, opacity, size, choke, angle and distance
    const QColor color = [&] {
        const Fx c = data.value("Clr ").value<QPsdDescriptor>().data();
        return QColor(qRound(c.value("Rd  ").toDouble()), qRound(c.value("Grn ").toDouble()), qRound(c.value("Bl  ").toDouble()));
    }();
    const QString hex = u"0x%1"_s.arg(color.rgb() & 0xFFFFFF, 6, 16, QChar('0'));
    const QString opa = QString::number(qRound(number("Opct") / 100 * 255));
    const qreal size = number("blur");
    const qreal choke = number("Ckmt") / 100;
    const int chokePx = qRound(size * choke);
    const qreal blur = size * (1 - choke);
    int dx = 0, dy = 0;
    if (drawn == "shadow"_L1) {
        const qreal angle = data.value("uglg").toBool() ? model.guiLayerTreeItemModel()->globalLightAngle()
                                                        : number("lagl");
        dx = qRound(-std::cos(qDegreesToRadians(angle)) * number("Dstn"));
        dy = qRound(std::sin(qDegreesToRadians(angle)) * number("Dstn"));
    }
    const int width = qRound(2 * blur);
    const int spread = drawn == "glow"_L1 ? qRound(blur / 2) : 0;

    QRect bounds;
    QRegion region;
    for (const Child &s : strips) {
        QCOMPARE(s.style.value(u"bg_color"_s), u"lv_color_hex(%1)"_s.arg(hex));
        QCOMPARE(s.style.value(u"shadow_color"_s), u"lv_color_hex(%1)"_s.arg(hex));
        QCOMPARE(s.style.value(u"bg_opa"_s), opa);
        QCOMPARE(s.style.value(u"shadow_opa"_s), opa);
        QCOMPARE(s.style.value(u"shadow_width"_s), QString::number(width));
        QCOMPARE(s.style.value(u"shadow_spread"_s, u"0"_s), QString::number(spread));
        QCOMPARE(s.style.value(u"radius"_s), u"0"_s);
        QCOMPARE(s.style.value(u"border_width"_s), u"0"_s);
        QVERIFY(!s.style.contains(u"shadow_offset_x"_s) && !s.style.contains(u"shadow_offset_y"_s));
        QVERIFY(!s.rect.isEmpty());
        // The strips do not overlap
        QVERIFY(!region.intersects(s.rect));
        region += s.rect;
        bounds |= s.rect;
    }
    // They cover exactly what lies outside the moved and choked box, far
    // enough out for their shadows to reach it
    const QRect hole(dx + chokePx, dy + chokePx, rect.width() - 2 * chokePx, rect.height() - 2 * chokePx);
    const QRect box(0, 0, rect.width(), rect.height());
    QVERIFY(bounds.contains(box.adjusted(-width - spread, -width - spread, width + spread, width + spread)));
    QCOMPARE(QRegion(bounds) - region, QRegion(hole));
}

QTEST_MAIN(tst_PsdExporterLvglInnerEffects)
#include "tst_psdexporter_lvgl_inner_effects.moc"
