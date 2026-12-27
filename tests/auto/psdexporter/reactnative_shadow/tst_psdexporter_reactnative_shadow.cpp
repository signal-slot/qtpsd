// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"
#include "reactnativeguard.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's drop shadows and inner shadows on
// every psd-zoo file with an enabled one (effect/, text/, psb/, layer/,
// layer_comp/).
//
// The exporter draws them natively (outputShadows()):
//  - on the box of a filled shape View or of an opaque pixel layer as
//    boxShadow entries, inner shadows with inset: true;
//  - on the glyphs of a Text as textShadowColor/Offset/Radius (one shadow).
// The offset is the distance along the light angle, local or global
// (uglg), falling away from the light: (-cos a, sin a) * distance. Photoshop
// spreads the alpha by size x spread (Ckmt, spread for drop shadows and choke
// for inner shadows) and blurs it by the rest of the size, so
// spreadDistance = size * spread and blurRadius = size * (1 - spread). The
// opacity is the alpha of the colour; Multiply in black is Normal black. With
// "Layer Knocks Out Drop Shadow" on and "Transparency Shapes Layer" off
// Photoshop draws no drop shadow at all, so nothing is drawn or reported.
// What React Native cannot draw (noise, a non-linear contour, other blend
// modes, the spread of a text shadow, shadows of Svg paths) is left out and
// reported as "layer '<name>': <shadow> effect[ <attribute>]", never
// rasterized.
//
// structure() needs no toolchain: the export holds exactly the shadow styles
// of the row and reports exactly its shadow omissions. render() scores the
// capture of scripts/reactnative2png.sh against the file's Photoshop-merged
// Image Data (the only ground truth) with the metric of
// tst_psdexporter_similarity and QSKIPs without the toolchain of
// tools/reactnative_capture. Floor = measured score minus 1.5 (measured in
// the row comment). Measured 2026-12-27: no shadow attribute of psd-zoo is
// mis-drawn (no fault found); every file below 98 is lower for another
// effect or for text layout, named in its comment.
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting them.
class tst_ReactNativeShadow : public QObject
{
    Q_OBJECT
private slots:
    void structure_data() { addRows(); }
    void structure();
    void render_data() { addRows(); }
    void render();

private:
    static void addRows();
};

void tst_ReactNativeShadow::addRows()
{
    QTest::addColumn<QString>("file");
    // Style text the components must contain, one per entry; empty: no
    // boxShadow and no textShadow at all
    QTest::addColumn<QStringList>("styles");
    // The shadow omissions reported (exactly; other omissions are ignored)
    QTest::addColumn<QStringList>("omissions");
    QTest::addColumn<double>("floorScore");

    const auto row = [](const char *file, const QStringList &styles, double floorScore,
                        const QStringList &omissions = {}) {
        QTest::newRow(file) << QString::fromLatin1(file) << styles << omissions << floorScore;
    };
    const auto box = [](const char *entry) {
        return u"boxShadow: [{ "_s + QString::fromLatin1(entry) + u" }]"_s;
    };

    // Drop shadows of pixel layers (Views next to the Image)
    row("effect/drop_shadow.psd",
        { box("offsetX: 0, offsetY: 5, blurRadius: 5, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)'") },
        98.5); // 100.00
    // "Layer Knocks Out Drop Shadow" off
    row("effect/drop_shadow_knockout.psd",
        { box("offsetX: 0, offsetY: 15, blurRadius: 15, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)'") },
        98.5); // 100.00
    // Spread 50%: half the size spreads, the rest blurs
    row("effect/drop_shadow_spread.psd",
        { box("offsetX: 0, offsetY: 10, blurRadius: 7.5, spreadDistance: 7.5, color: 'rgba(0, 0, 0, 0.75)'") },
        98.5); // 100.00
    row("effect/drop_shadow_noise.psd",
        { box("offsetX: 0, offsetY: 10, blurRadius: 10, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)'") },
        98.5, { u"layer 'Noise': drop shadow effect noise"_s }); // 100.00
    // Global light angle
    row("effect/global_light.psd",
        { box("offsetX: 0, offsetY: 10, blurRadius: 10, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)'") },
        98.5); // 100.00
    row("effect/scaled.psd",
        { box("offsetX: 0, offsetY: 5, blurRadius: 5, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)'") },
        98.5); // 100.00
    row("effect/multiple_styled_layers.psd",
        { box("offsetX: 0, offsetY: 3, blurRadius: 5, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)'") },
        98.5); // 100.00; three layers with the same shadow
    row("layer_comp/appearance.psd",
        { box("offsetX: 0, offsetY: 10, blurRadius: 10, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)'") },
        98.5); // 100.00

    // Inner shadows: inset boxShadow (the View above the Image)
    row("effect/inner_shadow.psd",
        { box("offsetX: 0, offsetY: 5, blurRadius: 5, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)', inset: true") },
        98.5); // 100.00
    // A drop and an inner shadow of one layer (its outer glow is a Screen
    // glow: not a shadow, left out by the glow code)
    row("effect/combined_3.psd",
        { box("offsetX: 0, offsetY: 5, blurRadius: 10, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)'"),
          box("offsetX: 0, offsetY: 3, blurRadius: 5, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.50)', inset: true") },
        96.2); // 97.70; the outer glow is omitted
    row("effect/multiple_effects.psd",
        { box("offsetX: 0, offsetY: 5, blurRadius: 5, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)'") },
        26.4); // 27.91; the colour overlay is omitted (the shadow matches)

    // Text shadows
    row("text/drop_shadow.psd",
        { u"textShadowColor: 'rgba(0, 0, 0, 0.90)'"_s, u"textShadowOffset: { width: 0, height: 4 }"_s,
          u"textShadowRadius: 8,"_s },
        98.4); // 99.94
    row("text/with_effect.psd",
        { u"textShadowColor: 'rgba(0, 0, 0, 0.75)'"_s, u"textShadowOffset: { width: 0, height: 5 }"_s,
          u"textShadowRadius: 5,"_s },
        98.4); // 99.99
    // Local angle 120: (-cos 120, sin 120) * 3
    row("text/list_bullet_with_effect.psd",
        { u"textShadowColor: 'rgba(0, 0, 0, 0.60)'"_s, u"textShadowOffset: { width: 1.5, height: 2.6 }"_s,
          u"textShadowRadius: 3,"_s },
        78.6); // 80.13; the list markers are omitted (the shadow matches)
    row("psb/text_and_effects.psb",
        { u"textShadowColor: 'rgba(0, 0, 0, 0.60)'"_s, u"textShadowOffset: { width: 2, height: 3.46 }"_s,
          u"textShadowRadius: 4,"_s },
        97.0); // 98.56; glyph placement, not the shadow

    // Knocked out with "Transparency Shapes Layer" off: Photoshop draws no
    // shadow, so neither a style nor an omission
    row("layer/transparency_shapes_layer.psd", {}, 98.5); // 100.00
}

static QString readComponents(const QString &exportDir)
{
    QString all;
    QDirIterator it(exportDir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
            all += QString::fromUtf8(f.readAll());
    }
    return all;
}

void tst_ReactNativeShadow::structure()
{
    QFETCH(QString, file);
    QFETCH(QStringList, styles);
    QFETCH(QStringList, omissions);

    // Export succeeds, report file matches the report, no composite raster
    ReactNativeGuard::structure(file);
    if (QTest::currentTestFailed())
        return;

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));

    const QString tsx = readComponents(out.path());
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    if (styles.isEmpty()) {
        QVERIFY2(!tsx.contains(u"boxShadow:"_s), "unexpected boxShadow");
        QVERIFY2(!tsx.contains(u"textShadow"_s), "unexpected textShadow");
    }
    for (const QString &style : std::as_const(styles))
        QVERIFY2(tsx.contains(style), qPrintable(u"missing: "_s + style));

    QStringList shadowOmissions;
    const QStringList reported = ReactNativeReport::reported(plugin).split(u'\n', Qt::SkipEmptyParts);
    for (const QString &line : reported) {
        if (line.contains(u"shadow effect"_s))
            shadowOmissions.append(line);
    }
    shadowOmissions.sort();
    QStringList expected = omissions;
    expected.sort();
    QCOMPARE(shadowOmissions, expected);
}

void tst_ReactNativeShadow::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    ReactNativeGuard::render(file, floorScore);
}

QTEST_MAIN(tst_ReactNativeShadow)
#include "tst_psdexporter_reactnative_shadow.moc"
