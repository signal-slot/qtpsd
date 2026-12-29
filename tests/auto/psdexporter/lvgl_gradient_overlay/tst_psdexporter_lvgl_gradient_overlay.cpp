// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The LVGL exporter draws the gradient overlay of a box-shaped shape layer
// natively as the lv_obj's background gradient (style_bg_grad) when that is
// Photoshop's result: one enabled overlay in Normal mode at 100% opacity,
// aligned with the layer, with opaque stops, over an opaque fill and without
// a stroke. Then it is not reported. Otherwise the fill is drawn without the
// overlay and the overlay is reported. Nothing is drawn into an image.
//
// The expected gradients are those of the Photoshop composites of psd-zoo
// effect/gradient_overlay_linear.psd (blue at the top, red at the bottom)
// and gradient_overlay_perceptual_radial.psd (red in the center, blue at the
// edge). The cases Photoshop cannot be matched in change the GrFl
// descriptor Photoshop stored in those files. Only psd-zoo files are used.

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QTemporaryDir>
#include <QtGui/QPen>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::StringLiterals;

class tst_PsdExporterLvglGradientOverlay : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void gradientOverlay_data();
    void gradientOverlay();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
};

namespace {

QModelIndex findShape(const QPsdExporterTreeItemModel &model, const QModelIndex &parent = {})
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Shape)
            return index;
        const QModelIndex child = findShape(model, index);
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

QPsdEnum psdEnum(const QByteArray &type, const QByteArray &value)
{
    QPsdEnum e;
    e.setType(type);
    e.setValue(value);
    return e;
}

// Changes of the test cases
enum Change {
    None,
    HalfOpacity,   // Opct 50%
    Multiply,      // Md Mltp
    Diamond,       // Type Dmnd
    NotAligned,    // Algn off
    Stroke,        // a 2 px solid stroke under the overlay
    TranslucentFill, // a fill at half alpha under the overlay
};

// Applies change to the GrFl descriptor of the layer's lfx2 and lmfx
void changeOverlay(QPsdAbstractLayerItem *item, const std::function<void(QHash<QByteArray, QVariant> *)> &edit)
{
    QPsdLayerRecord record = item->record();
    auto info = record.additionalLayerInformation();
    for (const QByteArray key : { "lfx2"_ba, "lmfx"_ba }) {
        if (!info.value(key).canConvert<QPsdDescriptor>())
            continue;
        QPsdDescriptor fx = info.value(key).value<QPsdDescriptor>();
        auto fxData = fx.data();
        if (fxData.value("GrFl").canConvert<QPsdDescriptor>()) {
            QPsdDescriptor grfl = fxData.value("GrFl").value<QPsdDescriptor>();
            auto data = grfl.data();
            edit(&data);
            grfl.setData(data);
            fxData.insert("GrFl", QVariant::fromValue(grfl));
        }
        if (fxData.contains("gradientFillMulti")) {
            QVariantList list = fxData.value("gradientFillMulti").toList();
            for (QVariant &entry : list) {
                QPsdDescriptor grfl = entry.value<QPsdDescriptor>();
                auto data = grfl.data();
                edit(&data);
                grfl.setData(data);
                entry = QVariant::fromValue(grfl);
            }
            fxData.insert("gradientFillMulti", list);
        }
        fx.setData(fxData);
        info.insert(key, QVariant::fromValue(fx));
    }
    record.setAdditionalLayerInformation(info);
    item->setRecord(record);
}

} // namespace

void tst_PsdExporterLvglGradientOverlay::initTestCase()
{
    if (zoo("effect/gradient_overlay_linear.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
}

void tst_PsdExporterLvglGradientOverlay::gradientOverlay_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("change");
    // The gradient statements expected in main_screen.c; empty: no bg_grad
    QTest::addColumn<QStringList>("gradient");
    // Attributes reported for the shape layer, in any order
    QTest::addColumn<QStringList>("reported");

    const QStringList linear {
        u"static lv_grad_dsc_t grad_rectangle_1_0;"_s,
        u"stops_rectangle_1_0_colors[] = { LV_COLOR_MAKE(0x0, 0x0, 0xff), LV_COLOR_MAKE(0xff, 0x0, 0x0), };"_s,
        u"stops_rectangle_1_0_opa[] = { 255, 255, };"_s,
        u"stops_rectangle_1_0_fracs[] = { 0, 255, };"_s,
        u"lv_grad_linear_init(&grad_rectangle_1_0, 71, 0, 71, 142, LV_GRAD_EXTEND_PAD);"_s,
        u"lv_obj_set_style_bg_grad(obj_1, &grad_rectangle_1_0, 0);"_s,
        u"lv_obj_set_style_bg_opa(obj_1, 255, 0);"_s,
    };
    const QStringList radial {
        u"static lv_grad_dsc_t grad_ellipse_1_0;"_s,
        u"stops_ellipse_1_0_colors[] = { LV_COLOR_MAKE(0xff, 0x0, 0x0), LV_COLOR_MAKE(0x0, 0x0, 0xff), };"_s,
        u"stops_ellipse_1_0_opa[] = { 255, 255, };"_s,
        u"lv_grad_radial_init(&grad_ellipse_1_0, 71, 71, 142, 71, LV_GRAD_EXTEND_PAD);"_s,
        u"lv_obj_set_style_bg_grad(obj_1, &grad_ellipse_1_0, 0);"_s,
        u"lv_obj_set_style_radius(obj_1, 70, 0);"_s,
    };
    const QString linearFile = u"effect/gradient_overlay_linear.psd"_s;
    const QStringList omitted { u"gradient overlay effect"_s };

    QTest::newRow("linear") << linearFile << int(None) << linear << QStringList();
    QTest::newRow("classic") << u"effect/gradient_overlay_classic.psd"_s << int(None) << linear << QStringList();
    QTest::newRow("radial") << u"effect/gradient_overlay_perceptual_radial.psd"_s << int(None) << radial
                            << QStringList();
    QTest::newRow("half opacity") << linearFile << int(HalfOpacity) << QStringList() << omitted;
    QTest::newRow("multiply") << linearFile << int(Multiply) << QStringList() << omitted;
    QTest::newRow("diamond") << linearFile << int(Diamond) << QStringList()
                             << QStringList { u"diamond gradient overlay effect"_s };
    QTest::newRow("not aligned") << linearFile << int(NotAligned) << QStringList() << omitted;
    QTest::newRow("stroke") << linearFile << int(Stroke) << QStringList() << omitted;
    QTest::newRow("translucent fill") << linearFile << int(TranslucentFill) << QStringList() << omitted;
}

void tst_PsdExporterLvglGradientOverlay::gradientOverlay()
{
    QFETCH(QString, file);
    QFETCH(int, change);
    QFETCH(QStringList, gradient);
    QFETCH(QStringList, reported);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(file));
    const QModelIndex index = findShape(model);
    QVERIFY(index.isValid());
    auto *shape = const_cast<QPsdShapeLayerItem *>(static_cast<const QPsdShapeLayerItem *>(model.layerItem(index)));
    QVERIFY(shape->hasGradientOverlay());

    switch (Change(change)) {
    case None:
        break;
    case HalfOpacity:
        changeOverlay(shape, [](QHash<QByteArray, QVariant> *d) {
            d->insert("Opct", QVariant::fromValue(QPsdUnitFloat("#Prc", 50)));
        });
        break;
    case Multiply:
        changeOverlay(shape, [](QHash<QByteArray, QVariant> *d) {
            d->insert("Md  ", QVariant::fromValue(psdEnum("BlnM", "Mltp")));
        });
        break;
    case Diamond:
        changeOverlay(shape, [](QHash<QByteArray, QVariant> *d) {
            d->insert("Type", QVariant::fromValue(psdEnum("GrdT", "Dmnd")));
        });
        break;
    case NotAligned:
        changeOverlay(shape, [](QHash<QByteArray, QVariant> *d) {
            d->insert("Algn", false);
        });
        break;
    case Stroke:
        shape->setPen(QPen(QColor(Qt::black), 2));
        break;
    case TranslucentFill: {
        QColor c = shape->brush().color();
        c.setAlpha(128);
        shape->setBrush(c);
        break; }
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

    if (gradient.isEmpty()) {
        // The fill without the overlay
        QVERIFY2(!code.contains(u"lv_grad_dsc_t"_s), qPrintable(code));
        QVERIFY2(!block.contains(u"bg_grad"_s), qPrintable(block));
        QVERIFY2(block.contains(u"lv_obj_set_style_bg_color(obj_1, "_s), qPrintable(block));
        return;
    }
    for (const QString &line : std::as_const(gradient))
        QVERIFY2(code.contains(line), qPrintable(line + u"\n"_s + code));
}

QTEST_MAIN(tst_PsdExporterLvglGradientOverlay)
#include "tst_psdexporter_lvgl_gradient_overlay.moc"
