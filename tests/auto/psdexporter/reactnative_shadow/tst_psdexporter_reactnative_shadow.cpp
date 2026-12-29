// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"
#include "reactnativeguard.h"

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdUnitFloat>

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::StringLiterals;

// Drop and inner shadows of the React Native exporter.
//
// A drop shadow is a boxShadow on the box of a filled shape View or of an
// opaque image layer (a View next to the Image, which draws no boxShadow),
// an inner shadow an inset boxShadow, the drop shadow of a text layer a
// textShadow. The light angle (local or global) and the distance give the
// offset, the size and the spread (choke) the blurRadius and spreadDistance
// (size × spread spreads, the rest blurs). A shadow blending Normal, or
// Multiply in black (the same), is drawn by the element itself; a drop or
// inner shadow of a View blending with another mode React Native has is a
// View of the same box with only that boxShadow and the mixBlendMode, below
// the layer (drop) or above it (inner). What React Native cannot draw is
// left out and reported as "layer '<name>': <attribute>": noise, contour,
// the spread of a text shadow, a blend mode React Native lacks, any blended
// text shadow, "knockout off" (a boxShadow is always knocked out under its
// box) and "knockout" (a textShadow never is under its glyphs) under a fill
// below full opacity. Nothing is rasterized (the owner's rule of 2026-12-23).
//
// structure(): the psd-zoo files with shadows, their native styles and
// shadow omissions. render(): their capture (scripts/reactnative2png.sh)
// scored against the file's Photoshop Image Data, the only ground truth,
// with the metric of tst_psdexporter_similarity; QSKIPs without the
// toolchain of tools/reactnative_capture. Floor = measured score minus 1.5.
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting them.
//
// blended(): no psd-zoo file has a shadow blending other than Multiply in
// black, with "Layer Knocks Out Drop Shadow" off, or under a fill below full
// opacity, so the shadow descriptors Photoshop stored in psd-zoo files are
// changed in memory (mode, colour, knockout, fill opacity) and the export is
// checked for the native elements and the omissions. These have no
// Photoshop render, so they are not scored.
class tst_ReactNativeShadow : public QObject
{
    Q_OBJECT
private slots:
    void structure_data() { addRows(); }
    void structure();
    void render_data() { addRows(); }
    void render();
    void blended_data();
    void blended();

private:
    static void addRows();
};

void tst_ReactNativeShadow::addRows()
{
    QTest::addColumn<QString>("file");
    // Substrings the components must contain
    QTest::addColumn<QStringList>("expect");
    // Substrings they must not contain
    QTest::addColumn<QStringList>("absent");
    // The reported shadow omissions ("layer '<name>': <attribute>" lines
    // with "shadow"), exactly
    QTest::addColumn<QStringList>("omissions");
    QTest::addColumn<double>("floorScore");

    const auto row = [](const char *file, const QStringList &expect, const QStringList &absent,
                        const QStringList &omissions, double floorScore) {
        QTest::newRow(file) << QString::fromLatin1(file) << expect << absent << omissions << floorScore;
    };
    const QStringList none;
    // Floors: measured score minus 1.5 (the measured score in the comment)
    row("effect/drop_shadow.psd",
        { u"boxShadow: [{ offsetX: 0, offsetY: 5, blurRadius: 5, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)' }]"_s },
        { u"mixBlendMode"_s }, none, 98.5); // 100.00
    // Size 15, spread 50%: 7.5 spread, 7.5 blur
    row("effect/drop_shadow_spread.psd",
        { u"boxShadow: [{ offsetX: 0, offsetY: 10, blurRadius: 7.5, spreadDistance: 7.5, color: 'rgba(0, 0, 0, 0.75)' }]"_s },
        none, none, 98.5); // 100.00
    // The global light angle (90°)
    row("effect/global_light.psd",
        { u"boxShadow: [{ offsetX: 0, offsetY: 10, blurRadius: 10, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)' }]"_s },
        none, none, 98.5); // 100.00
    // Knocked out under the half-opaque layer, as a boxShadow is
    row("effect/drop_shadow_knockout.psd",
        { u"boxShadow: [{ offsetX: 0, offsetY: 15, blurRadius: 15, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)' }]"_s },
        none, none, 98.5); // 100.00
    row("effect/drop_shadow_noise.psd",
        { u"boxShadow: [{ offsetX: 0, offsetY: 10, blurRadius: 10, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)' }]"_s }, none,
        { u"layer 'Noise': drop shadow effect noise"_s }, 98.5); // 100.00
    row("effect/scaled.psd",
        { u"boxShadow: [{ offsetX: 0, offsetY: 5, blurRadius: 5, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)' }]"_s },
        none, none, 98.5); // 100.00
    // Three layers with the same shadow
    row("effect/multiple_styled_layers.psd",
        { u"boxShadow: [{ offsetX: 0, offsetY: 3, blurRadius: 5, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)' }]"_s },
        none, none, 98.5); // 100.00
    row("effect/inner_shadow.psd",
        { u"boxShadow: [{ offsetX: 0, offsetY: 5, blurRadius: 5, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)', inset: true }]"_s },
        none, none, 98.5); // 100.00
    // Drop and inner shadow (the outer glow is not a shadow)
    row("effect/combined_3.psd",
        { u"boxShadow: [{ offsetX: 0, offsetY: 5, blurRadius: 10, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)' }]"_s,
          u"boxShadow: [{ offsetX: 0, offsetY: 3, blurRadius: 5, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.50)', inset: true }]"_s },
        none, none, 96.2); // 97.70; the outer glow is omitted
    // The colour overlay is omitted (the shadow matches)
    row("effect/multiple_effects.psd",
        { u"boxShadow: [{ offsetX: 0, offsetY: 5, blurRadius: 5, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)' }]"_s },
        none, none, 26.4); // 27.91
    row("text/drop_shadow.psd",
        { u"textShadowColor: 'rgba(0, 0, 0, 0.90)'"_s, u"textShadowOffset: { width: 0, height: 4 }"_s,
          u"textShadowRadius: 8"_s },
        { u"boxShadow"_s }, none, 98.4); // 99.94
    row("text/with_effect.psd",
        { u"textShadowColor: 'rgba(0, 0, 0, 0.75)'"_s, u"textShadowOffset: { width: 0, height: 5 }"_s,
          u"textShadowRadius: 5,"_s },
        none, none, 98.4); // 99.99
    // A local light angle of 120°
    row("psb/text_and_effects.psb",
        { u"textShadowColor: 'rgba(0, 0, 0, 0.60)'"_s, u"textShadowOffset: { width: 2, height: 3.46 }"_s,
          u"textShadowRadius: 4,"_s },
        none, none, 97.0); // 98.56; glyph placement, not the shadow
    // (the list marker, not a shadow, is what it lacks)
    row("text/list_bullet_with_effect.psd",
        { u"textShadowColor: 'rgba(0, 0, 0, 0.60)'"_s, u"textShadowOffset: { width: 1.5, height: 2.6 }"_s,
          u"textShadowRadius: 3,"_s },
        none, none, 78.6); // 80.13
    // "Transparency Shapes Layer" off: the knocked-out shadow is not drawn
    row("layer/transparency_shapes_layer.psd", none, { u"boxShadow:"_s, u"textShadow"_s }, none, 98.5); // 100.00
    row("layer_comp/appearance.psd",
        { u"boxShadow: [{ offsetX: 0, offsetY: 10, blurRadius: 10, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)' }]"_s },
        none, none, 98.5); // 100.00
}

namespace {

QString readComponents(const QString &exportDir)
{
    QString all;
    QDirIterator it(exportDir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
            all += QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    }
    return all;
}

QStringList shadowOmissions(const QString &reported)
{
    QStringList ret;
    for (const QString &line : reported.split(u'\n', Qt::SkipEmptyParts)) {
        if (line.contains(u"shadow"_s))
            ret.append(line);
    }
    ret.sort();
    return ret;
}

QModelIndex findLayer(const QPsdExporterTreeItemModel &model, const QString &name, const QModelIndex &parent = {})
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && (name.isEmpty() ? item->type() == QPsdAbstractLayerItem::Shape : item->name() == name))
            return index;
        if (const QModelIndex child = findLayer(model, name, index); child.isValid())
            return child;
    }
    return {};
}

QString zoo(const QString &file)
{
    return QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
}

// The lfx2 descriptor of the layer of a psd-zoo file
QVariant layerFx(const QString &file, const QString &layer)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(file));
    const QModelIndex index = findLayer(model, layer);
    if (!index.isValid())
        return {};
    return model.layerItem(index)->record().additionalLayerInformation().value("lfx2");
}

// fx with the values of change set in its effect key: "Md  " a blend mode
// key, "Clr " a colour name, booleans as they are
QVariant changedFx(const QVariant &fx, const QByteArray &key, const QVariantMap &change)
{
    QPsdDescriptor outer = fx.value<QPsdDescriptor>();
    auto data = outer.data();
    QPsdDescriptor effect = data.value(key).value<QPsdDescriptor>();
    auto e = effect.data();
    for (auto it = change.constBegin(); it != change.constEnd(); ++it) {
        const QByteArray k = it.key().toLatin1();
        if (k == "Md  ") {
            QPsdEnum mode = e.value(k).value<QPsdEnum>();
            mode.setValue(it.value().toByteArray());
            e.insert(k, QVariant::fromValue(mode));
        } else if (k == "Clr ") {
            QPsdDescriptor color = e.value(k).value<QPsdDescriptor>();
            const QColor c(it.value().toString());
            auto rgb = color.data();
            rgb.insert("Rd  ", double(c.red()));
            rgb.insert("Grn ", double(c.green()));
            rgb.insert("Bl  ", double(c.blue()));
            color.setData(rgb);
            e.insert(k, QVariant::fromValue(color));
        } else {
            e.insert(k, it.value());
        }
    }
    effect.setData(e);
    data.insert(key, QVariant::fromValue(effect));
    outer.setData(data);
    return QVariant::fromValue(outer);
}

} // namespace

void tst_ReactNativeShadow::structure()
{
    QFETCH(QString, file);
    QFETCH(QStringList, expect);
    QFETCH(QStringList, absent);
    QFETCH(QStringList, omissions);

    if (!QFileInfo::exists(zoo(file)))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");
    // Export succeeds, every omission is reported, no composite raster
    ReactNativeGuard::structure(file);
    if (QTest::currentTestFailed())
        return;

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(file));
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));
    const QString tsx = readComponents(out.path());
    for (const QString &s : expect)
        QVERIFY2(tsx.contains(s), qPrintable(u"missing: "_s + s));
    for (const QString &s : absent)
        QVERIFY2(!tsx.contains(s), qPrintable(u"unexpected: "_s + s));
    omissions.sort();
    QCOMPARE(shadowOmissions(ReactNativeReport::reported(plugin)), omissions);
}

void tst_ReactNativeShadow::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    ReactNativeGuard::render(file, floorScore);
}

void tst_ReactNativeShadow::blended_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");          // empty: the first shape layer
    QTest::addColumn<QString>("fxFile");         // whose layer's lfx2 is set on it (empty: its own)
    QTest::addColumn<QString>("fxLayer");
    QTest::addColumn<QString>("effect");         // DrSh or IrSh
    QTest::addColumn<QVariantMap>("change");     // descriptor values set
    QTest::addColumn<double>("fillOpacity");
    QTest::addColumn<QStringList>("expect");     // substrings of the components
    QTest::addColumn<QStringList>("absent");
    QTest::addColumn<QStringList>("omissions");  // shadow omissions, exactly

    const QString dropFile = u"effect/drop_shadow.psd"_s;
    const QString dropLayer = u"Drop Shadow Layer"_s;
    const QString innerFile = u"effect/inner_shadow.psd"_s;
    const QString innerLayer = u"Inner Shadow Layer"_s;
    const QStringList none;
    const auto mode = [](const char *key, const char *color) {
        return QVariantMap { { u"Md  "_s, QByteArray(key) }, { u"Clr "_s, QString::fromLatin1(color) } };
    };

    // Image layers: the shadow Views next to the Image
    QTest::newRow("image drop screen red") << dropFile << dropLayer << QString() << QString() << u"DrSh"_s
        << mode("Scrn", "#ff0000") << 1.0
        << QStringList { u"boxShadow: [{ offsetX: 0, offsetY: 5, blurRadius: 5, spreadDistance: 0, color: 'rgba(255, 0, 0, 0.75)' }],\n    mixBlendMode: 'screen'"_s }
        << none << none;
    // Multiply in a colour is not Normal: blended
    QTest::newRow("image drop multiply blue") << dropFile << dropLayer << QString() << QString() << u"DrSh"_s
        << mode("Mltp", "#0000ff") << 1.0
        << QStringList { u"color: 'rgba(0, 0, 255, 0.75)' }],\n    mixBlendMode: 'multiply'"_s }
        << none << none;
    QTest::newRow("image inner overlay") << innerFile << innerLayer << QString() << QString() << u"IrSh"_s
        << mode("Ovrl", "#00ff00") << 1.0
        << QStringList { u"color: 'rgba(0, 255, 0, 0.75)', inset: true }],\n    mixBlendMode: 'overlay'"_s }
        << none << none;
    // Linear Burn has no mixBlendMode: left out and reported
    QTest::newRow("image drop linear burn") << dropFile << dropLayer << QString() << QString() << u"DrSh"_s
        << mode("linearBurn", "#ff0000") << 1.0 << none << QStringList { u"boxShadow"_s }
        << QStringList { u"layer 'Drop Shadow Layer': drop shadow effect"_s };

    // A filled rectangle View: a Normal shadow is its own boxShadow, a
    // blended one a View of the same box
    QTest::newRow("shape drop normal") << u"shape/rect_small.psd"_s << QString() << dropFile << dropLayer
        << u"DrSh"_s << mode("Nrml", "#ff0000") << 1.0
        << QStringList { u"color: 'rgba(255, 0, 0, 0.75)' }],\n  },"_s }
        << QStringList { u"mixBlendMode"_s } << none;
    QTest::newRow("shape drop color burn") << u"shape/rect_small.psd"_s << QString() << dropFile << dropLayer
        << u"DrSh"_s << mode("CBrn", "#ff0000") << 1.0
        << QStringList { u"color: 'rgba(255, 0, 0, 0.75)' }],\n    mixBlendMode: 'color-burn'"_s }
        << none << none;
    QTest::newRow("shape inner hue") << u"shape/rect_small.psd"_s << QString() << innerFile << innerLayer
        << u"IrSh"_s << mode("H   ", "#ff0000") << 1.0
        << QStringList { u"inset: true }],\n    mixBlendMode: 'hue'"_s }
        << none << none;

    // "Layer Knocks Out Drop Shadow" off shows the shadow under a fill below
    // full opacity; a boxShadow is knocked out under its box: reported
    QVariantMap knockoutOff = mode("Mltp", "#000000");
    knockoutOff.insert(u"layerConceals"_s, false);
    QTest::newRow("shape knockout off, half fill") << u"shape/rect_small.psd"_s << QString() << dropFile << dropLayer
        << u"DrSh"_s << knockoutOff << 0.5 << QStringList { u"boxShadow: [{"_s } << none
        << QStringList { u"layer 'Small Rect': drop shadow effect knockout off"_s };
    // Under an opaque fill nothing shows through: nothing to report
    QTest::newRow("shape knockout off, opaque fill") << u"shape/rect_small.psd"_s << QString() << dropFile << dropLayer
        << u"DrSh"_s << knockoutOff << 1.0 << QStringList { u"boxShadow: [{"_s } << none << none;

    // Text: one textShadow blending Normal; a textShadow shows under
    // translucent glyphs, which the default knockout hides
    QTest::newRow("text drop screen") << u"text/with_effect.psd"_s << u"STYLED"_s << QString() << QString()
        << u"DrSh"_s << mode("Scrn", "#ff0000") << 1.0 << none
        << QStringList { u"textShadow"_s, u"mixBlendMode"_s }
        << QStringList { u"layer 'STYLED': drop shadow effect"_s };
    QTest::newRow("text knockout, half fill") << u"text/with_effect.psd"_s << u"STYLED"_s << QString() << QString()
        << u"DrSh"_s << QVariantMap() << 0.5 << QStringList { u"textShadowColor"_s } << none
        << QStringList { u"layer 'STYLED': drop shadow effect knockout"_s };
}

void tst_ReactNativeShadow::blended()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(QString, fxFile);
    QFETCH(QString, fxLayer);
    QFETCH(QString, effect);
    QFETCH(QVariantMap, change);
    QFETCH(double, fillOpacity);
    QFETCH(QStringList, expect);
    QFETCH(QStringList, absent);
    QFETCH(QStringList, omissions);
    if (!QFileInfo::exists(zoo(file)) || (!fxFile.isEmpty() && !QFileInfo::exists(zoo(fxFile))))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(file));
    const QModelIndex index = findLayer(model, layer);
    QVERIFY(index.isValid());
    auto *item = const_cast<QPsdAbstractLayerItem *>(model.layerItem(index));
    const QVariant fx = fxFile.isEmpty() ? item->record().additionalLayerInformation().value("lfx2")
                                         : layerFx(fxFile, fxLayer);
    QVERIFY(fx.canConvert<QPsdDescriptor>());
    QPsdLayerRecord record = item->record();
    auto info = record.additionalLayerInformation();
    info.remove("lmfx");
    info.insert("lfx2", changedFx(fx, effect.toLatin1(), change));
    record.setAdditionalLayerInformation(info);
    item->setRecord(record);
    item->setFillOpacity(fillOpacity);

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));
    const QString tsx = readComponents(out.path());
    for (const QString &s : expect)
        QVERIFY2(tsx.contains(s), qPrintable(u"missing: "_s + s + u"\n"_s + tsx));
    for (const QString &s : absent)
        QVERIFY2(!tsx.contains(s), qPrintable(u"unexpected: "_s + s + u"\n"_s + tsx));
    omissions.sort();
    QCOMPARE(shadowOmissions(ReactNativeReport::reported(plugin)), omissions);
    // Nothing is drawn into an image
    QCOMPARE(ReactNativeReport::compositeRasters(out.path()), QStringList());
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s) && name != u"merged.png"_s, qPrintable(name));
    }
}

QTEST_MAIN(tst_ReactNativeShadow)
#include "tst_psdexporter_reactnative_shadow.moc"
