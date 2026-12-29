// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The LVGL exporter draws a drop shadow on a box-shaped shape layer (a
// rectangle, a rounded rectangle or a circle) natively as LVGL's box shadow
// (style_shadow_*) and no longer reports it; what the box shadow cannot draw
// stays reported and nothing is drawn into an image.
//
// No psd-zoo file has a box-shaped shape layer with a drop shadow (the
// effect/ files put it on image layers, which stay reported). The drop
// shadow Photoshop stored in psd-zoo effect/drop_shadow.psd, as qtpsd
// decodes it (QPsdAbstractLayerItem::dropShadow()), is therefore set on the
// shape layer of a psd-zoo shape file. Only psd-zoo files are used.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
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

QTEST_MAIN(tst_PsdExporterLvglBoxShadow)
#include "tst_psdexporter_lvgl_box_shadow.moc"
