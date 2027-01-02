// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyfixtures.h"

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtQuick/QQuickView>
#include <QtQuick/QQuickWindow>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::Literals::StringLiterals;

// The QtQuick exporter draws a blended layer, and everything below it, in the
// two source items of a blend shader. This suite checks that the layer
// effects and masks of the layers in there are drawn, once.
//
// The documents are Photoshop-authored psd-zoo files, changed in memory in a
// way that leaves Photoshop's composite valid: Multiply over a white backdrop
// shows the layer as Normal does, and a white Multiply layer on top changes
// nothing. So the merged Image Data of the file is the ground truth of the
// changed document too.
//   Foreground: the blend mode of the Normal layers above the lowest one is
//               set to Multiply, which puts their effects in the foreground
//               source
//   Background: a white Multiply layer is added on top, which puts all layers
//               of the file in the background source
// The pixel checks need a scene graph that runs ShaderEffect, e.g. xvfb with
// QT_QPA_PLATFORM=xcb; the offscreen platform only runs the QML checks.

namespace {

enum Variant { Plain, Foreground, Background };
enum EffectMode { NoGPU, Qt5Effects, EffectMaker };

struct Export
{
    QString dir;
    QString qml;
    QStringList reported; // "layer: attribute"
    bool ok = false;
};

QString zoo(const QString &name) { return QStringLiteral(PSD_ZOO_DIR "/") + name + u".psd"_s; }

QImage truth(const QPsdParser &parser)
{
    return QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                      parser.colorModeData(), parser.iccProfile())
        .convertToFormat(QImage::Format_ARGB32);
}

using EditRecords = std::function<void(QList<QPsdLayerRecord> *, QList<QPsdChannelImageData> *)>;
using EditItem = std::function<void(QPsdAbstractLayerItem *)>;

Export exportEdited(QPsdParser parser, const QString &dir, int effectMode, const EditRecords &editRecords,
                    const EditItem &editItem = {})
{
    Export result;
    result.dir = dir;
    auto info = parser.layerAndMaskInformation();
    auto layers = info.layerInfo();
    auto records = layers.records();
    auto channels = layers.channelImageData();
    editRecords(&records, &channels);
    layers.setRecords(records);
    layers.setChannelImageData(channels);
    info.setLayerInfo(layers);
    parser.setLayerAndMaskInformation(info);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    guiModel.fromParser(parser);
    for (int row = 0; editItem && row < model.rowCount({}); ++row)
        editItem(const_cast<QPsdAbstractLayerItem *>(model.layerItem(model.index(row, 0, {}))));

    auto *exporter = QPsdExporterPlugin::plugin("QtQuick");
    if (!exporter || !exporter->setProperty("effectMode", effectMode))
        return result;
    QDir().mkpath(dir);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    result.ok = exporter->exportTo(&model, dir, config);
    for (const auto &u : exporter->unsupportedAttributes())
        result.reported.append(u.layerName + u": "_s + u.attribute);
    exporter->setProperty("effectMode", EffectMaker);
    QFile file(dir + "/MainWindow.ui.qml");
    if (file.open(QIODevice::ReadOnly | QIODevice::Text))
        result.qml = QString::fromUtf8(file.readAll());
    return result;
}

EditRecords edit(Variant variant, const QSize &canvas)
{
    return [variant, canvas](QList<QPsdLayerRecord> *records, QList<QPsdChannelImageData> *channels) {
        if (variant == Foreground) {
            for (qsizetype i = 1; i < records->size(); ++i) {
                auto &record = (*records)[i];
                if (record.blendMode() == QPsdBlend::Normal && !record.rect().isEmpty())
                    record.setBlendMode(QPsdBlend::Multiply);
            }
        } else if (variant == Background) {
            auto white = PolicyFixtures::detail::makeLayer("White", QRect(QPoint(0, 0), canvas), Qt::white,
                                                           {}, QPsdBlend::Multiply);
            white.channels.setWidth(canvas.width());
            white.channels.setHeight(canvas.height());
            records->append(white.record);
            channels->append(white.channels);
        }
    };
}

// Foreground with the blended layers at half opacity
EditRecords halfOpacity(const QSize &canvas)
{
    return [canvas](QList<QPsdLayerRecord> *records, QList<QPsdChannelImageData> *channels) {
        edit(Foreground, canvas)(records, channels);
        for (auto &record : *records) {
            if (record.blendMode() == QPsdBlend::Multiply)
                record.setOpacity(128);
        }
    };
}

// The effects of the export: the type of each layer.effect with the shader it
// runs or the MultiEffect / GraphicalEffects feature it is used for
QStringList effectsIn(const QString &qml)
{
    static const QRegularExpression start(u"layer\\.effect: ([\\w.]+) \\{([^{}]*)"_s);
    static const QRegularExpression what(u"(?:fragmentShader: \"([^\"]+)\"|(\\w+Enabled): true)"_s);
    QStringList found;
    for (auto it = start.globalMatch(qml); it.hasNext();) {
        const auto match = it.next();
        const auto detail = what.match(match.captured(2));
        found.append(match.captured(1) + u' ' + detail.captured(1) + detail.captured(2));
    }
    found.sort();
    return found;
}

// The export as the scene graph shows it; null with `reason` when this
// environment cannot show it
QImage render(const Export &e, const QSize &size, QString *reason)
{
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(e.dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready) {
        *reason = u"QML cannot be loaded in this environment"_s;
        return {};
    }
    view.setColor(Qt::white);
    view.resize(size);
    view.show();
    if (!QTest::qWaitForWindowExposed(&view)) {
        *reason = u"the window is not exposed"_s;
        return {};
    }
    if (view.rendererInterface()->graphicsApi() == QSGRendererInterface::Software) {
        *reason = u"the software scene graph runs no ShaderEffect"_s;
        return {};
    }
    const QImage image = view.grabWindow().convertToFormat(QImage::Format_ARGB32);
    if (image.isNull())
        *reason = u"cannot grab the window"_s;
    return image;
}

struct Difference
{
    int worst = 0; // levels
    int off = 0;   // pixels more than 8 levels off
};

Difference difference(const QImage &a, const QImage &b)
{
    Difference d;
    for (int y = 0; y < a.height(); ++y) {
        for (int x = 0; x < a.width(); ++x) {
            const QRgb p = a.pixel(x, y);
            const QRgb q = b.pixel(x, y);
            const int level = qMax(qMax(qAbs(qRed(p) - qRed(q)), qAbs(qGreen(p) - qGreen(q))), qAbs(qBlue(p) - qBlue(q)));
            d.worst = qMax(d.worst, level);
            d.off += level > 8;
        }
    }
    return d;
}

} // namespace

class tst_QtQuickBlendSourceEffects : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void kept_data();
    void kept();
    void layerMaskKept_data();
    void layerMaskKept();
    void opacityComposited_data();
    void opacityComposited();
    void pixels_data();
    void pixels();
    void innerShadowMap_data();
    void innerShadowMap();
    void innerShadowMapReported();
    void innerShadowMapBoundColor();
    void innerShadowMapDirection();

private:
    Export exportInnerShadowMap(const QString &name, int effectMode, Variant variant, QImage *expected,
                                const QString &binding = {}, double turn = 0);
    QTemporaryDir m_out;
};

void tst_QtQuickBlendSourceEffects::initTestCase()
{
    if (!QFileInfo::exists(zoo(u"effect/satin"_s)))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    QVERIFY(m_out.isValid());
}

void tst_QtQuickBlendSourceEffects::kept_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<int>("variant");
    QTest::addColumn<int>("effectMode");
    const char *const both[] = {
        "effect/inner_glow", "effect/inner_glow_center", "effect/satin", "effect/color_overlay",
        "effect/drop_shadow", "effect/drop_shadow_knockout", "effect/inner_shadow", "bevel/emboss",
        "effect/multiple_effects", "effect/multiple_styled_layers", "effect/combined_3",
        "effect/gradient_overlay", "mask/clipping_mask", "text_warp/arc",
    };
    for (const int mode : { int(Qt5Effects), int(EffectMaker) }) {
        const char *const suffix = mode == Qt5Effects ? "Qt5Effects" : "EffectMaker";
        for (const char *name : both) {
            QTest::addRow("%s foreground %s", name, suffix) << QString::fromLatin1(name) << int(Foreground) << mode;
            QTest::addRow("%s background %s", name, suffix) << QString::fromLatin1(name) << int(Background) << mode;
        }
        // (no layer with an effect there is Normal, for the foreground)
        QTest::addRow("adjustment/invert background %s", suffix) << u"adjustment/invert"_s << int(Background) << mode;
        QTest::addRow("blend_mode/dissolve background %s", suffix) << u"blend_mode/dissolve"_s << int(Background) << mode;
    }
    QTest::newRow("effect/color_overlay_blendmode foreground") << u"effect/color_overlay_blendmode"_s << int(Foreground) << int(EffectMaker);
    QTest::newRow("effect/color_overlay_blendmode background") << u"effect/color_overlay_blendmode"_s << int(Background) << int(EffectMaker);
    QTest::newRow("mask/vector_mask_feather foreground") << u"mask/vector_mask_feather"_s << int(Foreground) << int(EffectMaker);
    QTest::newRow("mask/vector_mask_feather background") << u"mask/vector_mask_feather"_s << int(Background) << int(EffectMaker);
}

// A blend source has every layer.effect the unblended export has, once, and
// what is reported does not change
void tst_QtQuickBlendSourceEffects::kept()
{
    QFETCH(QString, name);
    QFETCH(int, variant);
    QFETCH(int, effectMode);
    QPsdParser parser;
    parser.load(zoo(name));
    const QSize size = parser.fileHeader().size();
    const Export plain = exportEdited(parser, m_out.filePath(u"kept_plain"_s), effectMode, edit(Plain, size));
    const Export blended = exportEdited(parser, m_out.filePath(u"kept_blended"_s), effectMode, edit(Variant(variant), size));
    QVERIFY(plain.ok && blended.ok);
    QVERIFY(!plain.qml.contains(u"id: _blend_fg_0"_s));
    QVERIFY2(blended.qml.contains(u"id: _blend_fg_0"_s), qPrintable(blended.qml));
    QVERIFY2(!effectsIn(plain.qml).isEmpty(), qPrintable(plain.qml));
    QCOMPARE(effectsIn(blended.qml), effectsIn(plain.qml));
    QCOMPARE(blended.reported, plain.reported);
}

void tst_QtQuickBlendSourceEffects::layerMaskKept_data()
{
    QTest::addColumn<int>("effectMode");
    QTest::newRow("Qt5Effects") << int(Qt5Effects);
    QTest::newRow("EffectMaker") << int(EffectMaker);
}

// The raster mask of a blended layer is a layer.effect (that of an unblended
// one may be a clip)
void tst_QtQuickBlendSourceEffects::layerMaskKept()
{
    QFETCH(int, effectMode);
    QPsdParser parser;
    parser.load(zoo(u"mask/multiple_masks"_s));
    const Export e = exportEdited(parser, m_out.filePath(u"layermask"_s), effectMode,
                                  edit(Foreground, parser.fileHeader().size()));
    QVERIFY(e.ok);
    QVERIFY2(e.qml.contains(u"id: _blend_fg_0"_s), qPrintable(e.qml));
    QVERIFY2(effectsIn(e.qml).contains(u"ShaderEffect layermask.frag.qsb"_s), qPrintable(e.qml));
    QCOMPARE(e.reported, QStringList());
}

void tst_QtQuickBlendSourceEffects::opacityComposited_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<int>("effectMode");
    QTest::addColumn<bool>("onWhite");
    for (const int mode : { int(Qt5Effects), int(EffectMaker) }) {
        const char *const suffix = mode == Qt5Effects ? "Qt5Effects" : "EffectMaker";
        // A stroke over the fill of the same layer, one layer over white
        for (const char *name : { "shape/vector_stroke", "shape/stroke_gradient", "effect/stroke_inside" })
            QTest::addRow("%s %s", name, suffix) << QString::fromLatin1(name) << mode << true;
        // Drawn outside the element's box
        for (const char *name : { "mask/vector_mask_feather", "mask/vector_mask_density" })
            QTest::addRow("%s %s", name, suffix) << QString::fromLatin1(name) << mode << true;
        // The element the glow follows is in an Item that has the opacity
        QTest::addRow("effect/outer_glow %s", suffix) << u"effect/outer_glow"_s << mode << false;
    }
}

// The opacity of a blended layer applies to the composite of its parts, which
// do not show through each other, and all of the layer is in that composite.
// Over white, Photoshop's composite of the layer at full opacity mixed with
// white is the layer at half opacity.
void tst_QtQuickBlendSourceEffects::opacityComposited()
{
    QFETCH(QString, name);
    QFETCH(int, effectMode);
    QFETCH(bool, onWhite);
    QPsdParser parser;
    parser.load(zoo(name));
    const QImage full = truth(parser);
    const Export opaque = exportEdited(parser, m_out.filePath(u"opacity_full"_s), effectMode, edit(Foreground, full.size()));
    const Export half = exportEdited(parser, m_out.filePath(u"opacity_half"_s), effectMode, halfOpacity(full.size()));
    QVERIFY(opaque.ok && half.ok);
    QVERIFY2(half.qml.contains(u"id: _blend_fg_0"_s), qPrintable(half.qml));

    // Every element at half opacity has a layer
    static const QRegularExpression faded(u"\\{([^{}]*\\n\\s*opacity: 0\\.50[^{}]*)"_s);
    int found = 0;
    for (auto it = faded.globalMatch(half.qml); it.hasNext(); ++found)
        QVERIFY2(it.next().captured(1).contains(u"layer.enabled: true"_s), qPrintable(half.qml));
    QVERIFY2(found > 0, qPrintable(half.qml));
    if (!onWhite)
        return;

    QString reason;
    const QImage opaqueImage = render(opaque, full.size(), &reason);
    const QImage halfImage = opaqueImage.isNull() ? QImage() : render(half, full.size(), &reason);
    if (halfImage.isNull())
        QSKIP(qPrintable(reason));
    const auto mixed = [](QImage image) {
        const auto mix = [](int level) { return qRound(255 + (level - 255) * 128 / 255.0); };
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const QRgb p = image.pixel(x, y);
                image.setPixel(x, y, qRgb(mix(qRed(p)), mix(qGreen(p)), mix(qBlue(p))));
            }
        }
        return image;
    };
    const Difference toOpaque = difference(halfImage, mixed(opaqueImage));
    const Difference opaqueOff = difference(mixed(opaqueImage), mixed(full));
    const Difference halfOff = difference(halfImage, mixed(full));
    qInfo() << name << "to the mixed export at full opacity:" << toOpaque.worst << "levels; pixels off the mixed composite:"
            << opaqueOff.off << "at full opacity" << halfOff.off << "at half";
    QVERIFY2(toOpaque.worst <= 2, qPrintable(u"%1 levels, %2 pixels"_s.arg(toOpaque.worst).arg(toOpaque.off)));
    QVERIFY2(halfOff.off <= opaqueOff.off + 20, qPrintable(QString::number(halfOff.off)));
}

void tst_QtQuickBlendSourceEffects::pixels_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<int>("variant");
    const char *const both[] = {
        "effect/inner_glow", "effect/inner_glow_center", "effect/satin", "effect/color_overlay",
        "effect/color_overlay_blendmode", "effect/drop_shadow", "effect/drop_shadow_knockout",
        "effect/inner_shadow", "bevel/emboss", "effect/multiple_effects", "effect/multiple_styled_layers",
        "effect/combined_3", "effect/gradient_overlay", "fill/gradient_diamond", "mask/clipping_mask",
        "mask/multiple_masks", "mask/vector_mask_feather", "mask/vector_mask_density", "text_warp/arc",
    };
    for (const char *name : both) {
        QTest::addRow("%s foreground", name) << QString::fromLatin1(name) << int(Foreground);
        QTest::addRow("%s background", name) << QString::fromLatin1(name) << int(Background);
    }
    QTest::newRow("adjustment/invert background") << u"adjustment/invert"_s << int(Background);
    QTest::newRow("blend_mode/dissolve background") << u"blend_mode/dissolve"_s << int(Background);
}

// In a blend source the layers look as they do outside one (an effect drawn
// twice, or not at all, would not), as close to Photoshop's composite
void tst_QtQuickBlendSourceEffects::pixels()
{
    QFETCH(QString, name);
    QFETCH(int, variant);
    QPsdParser parser;
    parser.load(zoo(name));
    const QImage expected = truth(parser);
    QVERIFY(!expected.isNull());
    QImage images[2];
    const Variant variants[2] = { Plain, Variant(variant) };
    for (int i = 0; i < 2; ++i) {
        const Export e = exportEdited(parser, m_out.filePath(u"pixels_%1"_s.arg(i)), EffectMaker,
                                      edit(variants[i], expected.size()));
        QVERIFY(e.ok);
        QString reason;
        images[i] = render(e, expected.size(), &reason);
        if (images[i].isNull())
            QSKIP(qPrintable(reason));
        QCOMPARE(images[i].size(), expected.size());
    }
    const Difference toPlain = difference(images[1], images[0]);
    const Difference plainOff = difference(images[0], expected);
    const Difference blendedOff = difference(images[1], expected);
    qInfo() << name << "to the unblended export:" << toPlain.worst << "levels; pixels off the composite:"
            << plainOff.off << "unblended" << blendedOff.off << "blended";
    QVERIFY2(toPlain.worst <= 2, qPrintable(u"%1 levels, %2 pixels"_s.arg(toPlain.worst).arg(toPlain.off)));
    QVERIFY2(blendedOff.off <= plainOff.off + 20, qPrintable(QString::number(blendedOff.off)));
}

// effect/inner_shadow.psd with the inner shadow of its descriptor moved to
// setInnerShadow(), as the Figma importer sets one: same colour, opacity,
// distance and size. The map's angle is the direction the shadow moves in,
// clockwise; the descriptor's is that of the light, counter-clockwise. The
// map's shadow is Normal, the same as the file's Multiply as it is black.
// `turn` is added to the map's angle
Export tst_QtQuickBlendSourceEffects::exportInnerShadowMap(const QString &name, int effectMode, Variant variant,
                                                           QImage *expected, const QString &binding, double turn)
{
    QPsdParser parser;
    parser.load(zoo(u"effect/inner_shadow"_s));
    *expected = truth(parser);
    QPsdGuiLayerTreeItemModel original;
    original.fromParser(parser);
    const double globalLight = original.globalLightAngle();
    QCborMap shadow;
    QByteArray shadowed;
    const auto change = edit(variant, expected->size());
    const auto records = [&](QList<QPsdLayerRecord> *list, QList<QPsdChannelImageData> *channels) {
        for (auto &record : *list) {
            auto info = record.additionalLayerInformation();
            const auto fx = info.value("lfx2").value<QPsdDescriptor>().data();
            const auto data = fx.value("IrSh").value<QPsdDescriptor>().data();
            if (data.isEmpty())
                continue;
            const auto unit = [&](const char *key) { return data.value(key).value<QPsdUnitFloat>().value(); };
            const auto color = data.value("Clr ").value<QPsdDescriptor>().data();
            shadow.insert("color"_L1, QColor(qRound(color.value("Rd  ").toDouble()), qRound(color.value("Grn ").toDouble()),
                                             qRound(color.value("Bl  ").toDouble())).name());
            shadow.insert("opacity"_L1, unit("Opct") / 100.0);
            shadow.insert("angle"_L1, 180.0 - (data.value("uglg").toBool() ? globalLight : unit("lagl")) + turn);
            shadow.insert("distance"_L1, unit("Dstn"));
            shadow.insert("size"_L1, unit("blur"));
            info.remove("lfx2");
            info.remove("lrFX");
            record.setAdditionalLayerInformation(info);
            shadowed = record.name();
        }
        change(list, channels);
    };
    const auto items = [&](QPsdAbstractLayerItem *item) {
        if (shadow.isEmpty() || item->record().name() != shadowed)
            return;
        item->setInnerShadow(shadow);
        if (!binding.isEmpty())
            item->setVariableBinding(u"innerShadow.color"_s, binding);
    };
    return exportEdited(parser, m_out.filePath(name), effectMode, records, items);
}

void tst_QtQuickBlendSourceEffects::innerShadowMap_data()
{
    QTest::addColumn<int>("variant");
    QTest::newRow("unblended") << int(Plain);
    QTest::newRow("foreground") << int(Foreground);
    QTest::newRow("background") << int(Background);
}

// A shadow set with setInnerShadow() is drawn as Photoshop drew it
void tst_QtQuickBlendSourceEffects::innerShadowMap()
{
    QFETCH(int, variant);
    QImage expected;
    const Export e = exportInnerShadowMap(u"map"_s, EffectMaker, Variant(variant), &expected);
    QVERIFY(e.ok);
    QCOMPARE(effectsIn(e.qml), QStringList(u"ShaderEffect innershadow.frag.qsb"_s));
    QVERIFY(QFileInfo::exists(e.dir + "/innershadow.frag.qsb"));
    QVERIFY2(e.qml.contains(u"property color shadowColor: \"#000000\"\n"_s), qPrintable(e.qml));
    QCOMPARE(e.reported, QStringList());

    QString reason;
    const QImage image = render(e, expected.size(), &reason);
    if (image.isNull())
        QSKIP(qPrintable(reason));
    const Difference d = difference(image, expected);
    QVERIFY2(d.worst <= 2, qPrintable(u"%1 levels, %2 pixels"_s.arg(d.worst).arg(d.off)));
}

void tst_QtQuickBlendSourceEffects::innerShadowMapReported()
{
    QImage expected;
    const Export e = exportInnerShadowMap(u"map_nogpu"_s, NoGPU, Plain, &expected);
    QVERIFY(e.ok);
    QVERIFY(!e.qml.contains(u"innershadow"_s));
    QCOMPARE(e.reported.size(), 1);
    QVERIFY2(e.reported.first().endsWith(u": inner shadow effect"_s), qPrintable(e.reported.first()));
}

// A Figma variable bound to the shadow colour
void tst_QtQuickBlendSourceEffects::innerShadowMapBoundColor()
{
    QImage expected;
    const Export e = exportInnerShadowMap(u"map_bound"_s, EffectMaker, Plain, &expected, u"shade"_s);
    QVERIFY(e.ok);
    QVERIFY2(e.qml.contains(u"property color shadowColor: Theme.shade\n"_s), qPrintable(e.qml));
    QVERIFY2(e.qml.contains(u"import \".\"\n"_s), qPrintable(e.qml));
}

// The offset turns with the map's angle, clockwise on the screen
void tst_QtQuickBlendSourceEffects::innerShadowMapDirection()
{
    static const QRegularExpression offset(u"property vector2d offset: Qt\\.vector2d\\((-?\\d+), (-?\\d+)\\)"_s);
    QPoint offsets[2];
    for (int i = 0; i < 2; ++i) {
        QImage expected;
        const Export e = exportInnerShadowMap(u"map_turn_%1"_s.arg(i), EffectMaker, Plain, &expected, {}, i * 90.0);
        const auto match = offset.match(e.qml);
        QVERIFY2(match.hasMatch(), qPrintable(e.qml));
        offsets[i] = QPoint(match.captured(1).toInt(), match.captured(2).toInt());
    }
    QVERIFY(!offsets[0].isNull());
    QCOMPARE(offsets[1], QPoint(-offsets[0].y(), offsets[0].x()));
}

QTEST_MAIN(tst_QtQuickBlendSourceEffects)

#include "tst_psdexporter_qtquick_blend_source_effects.moc"
