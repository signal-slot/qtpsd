// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QMutex>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's strokes and layer effects.
//
// Shape strokes are native: a one-colour stroke of a rectangle is a View
// border whose box follows the stroke alignment (inside/center/outside of
// the path rect), the stroke of a path an SVG stroke (an inside one clipped
// to the path, an outside one under the opaque fill or masked by the path).
// A linear, radial or pattern vector stroke is an SVG paint of that stroke
// (stroke="url(#stroke<id>)"), and so is the one stroke effect of a shape
// layer without a vector stroke: it follows the shape's outline. What React
// Native cannot draw is left out of the stroke only and reported as
// "layer '<name>': <attribute>".
//
// A Normal colour overlay at full opacity on a pixel layer is a native
// <Image> tintColor, and a one-colour stroke effect of a pixel layer a View
// border around the layer box, grown by the part of the stroke outside the
// pixels. Drop shadows, inner shadows and outer glows blending Normal (or
// Multiply in black) are boxShadow entries (inset for inner shadows) on the
// box of a filled shape View or of an opaque pixel layer (Views next to the
// Image, which draws no boxShadow), and textShadow* for one shadow of a
// text layer. Every other layer effect (other blend modes, bevel, satin,
// inner glow, gradient/pattern overlays, other strokes) is left out and
// reported, never rasterized from the composite (the owner's rule of
// 2026-12-23). Those files score lower than Photoshop, which is expected.
//
// Each file is exported, rendered with scripts/reactnative2png.sh and scored
// against the file's Photoshop Image Data (the only ground truth) with the
// metric of tst_psdexporter_similarity. structure() needs no toolchain;
// render() QSKIPs without the capture toolchain (tools/reactnative_capture,
// found via $CONNECTED_DEPS_DIR/reactnative_capture).
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting the floors.
class tst_ReactNativeEffects : public QObject
{
    Q_OBJECT
private slots:
    void structure_data() { addRows(); }
    void structure();
    void render_data() { addRows(); }
    void render();
    void componentShadow();

private:
    static void addRows();
};

void tst_ReactNativeEffects::addRows()
{
    QTest::addColumn<QString>("file");
    // What the export must contain:
    //  "stroke"   a native shape stroke (View border or SVG stroke),
    //             nothing reported
    //  "svgstroke" an SVG gradient or pattern paint as the shape's stroke
    //  "boxshadow" a native boxShadow (with omission: also reported)
    //  "inset"    a native inset boxShadow
    //  "textshadow" a native textShadow
    //  "tint"     an <Image> tintColor for the colour overlay
    //  "border"   a View border for the stroke effect of a pixel layer,
    //             nothing reported
    //  "effect"   the layer effect left out and reported
    //  ""         nothing reported
    // No row may write a raster of the composite (*_baked.*, merged.png)
    QTest::addColumn<QString>("expect");
    // The omission that must be reported ("layer '<name>': <attribute>")
    QTest::addColumn<QString>("omission");
    QTest::addColumn<double>("floorScore");

    // Floors: the native-only scores measured with this exporter against the
    // files' Photoshop Image Data minus about two points (the measured score
    // in the comment; before native shadows and SVG stroke paints in
    // parentheses).
    const auto row = [](const char *file, const char *expect, double floorScore, const char *omission = "") {
        QTest::newRow(file) << QString::fromLatin1(file) << QString::fromLatin1(expect)
                            << QString::fromLatin1(omission) << floorScore;
    };
    row("shape/no_fill.psd", "stroke", 98.0);                 // 100.00
    row("shape/vector_stroke.psd", "stroke", 98.0);           // 100.00
    row("shape/stroke_gradient.psd", "svgstroke", 98.0);              // 100.00 (90.88)
    row("shape/stroke_gradient_perceptual.psd", "svgstroke", 98.0);   // 100.00 (73.54)
    row("shape/stroke_pattern_angle.psd", "svgstroke", 98.0);         // 99.95 (89.45)
    // Stroke effects of shape layers: an SVG stroke of the shape outline
    row("effect/stroke_gradient_smooth.psd", "svgstroke", 98.0);      // 100.00 (76.26)
    row("effect/stroke_gradient_stripes.psd", "svgstroke", 98.0);     // 100.00 (60.87)
    row("effect/stroke_pattern_angle.psd", "svgstroke", 98.0);        // 99.97 (91.42)

    row("effect/color_overlay.psd", "tint", 98.0);            // 100.00

    row("effect/stroke_inside.psd", "border", 98.0);          // 100.00
    row("effect/stroke_center.psd", "border", 98.0);          // 100.00
    row("effect/stroke_outside.psd", "border", 98.0);         // 100.00

    // Shadows and glows
    row("effect/drop_shadow.psd", "boxshadow", 98.0);                 // 100.00 (94.76)
    row("effect/drop_shadow_spread.psd", "boxshadow", 98.0);          // 100.00
    row("effect/drop_shadow_knockout.psd", "boxshadow", 98.0);        // 100.00 (91.62)
    row("effect/scaled.psd", "boxshadow", 98.0);                      // 100.00 (94.76)
    row("effect/global_light.psd", "boxshadow", 98.0);                // 100.00
    row("effect/multiple_styled_layers.psd", "boxshadow", 98.0);      // 100.00 (96.87)
    row("effect/drop_shadow_noise.psd", "boxshadow", 98.0, "layer 'Noise': effect drop shadow noise unsupported, ignored"); // 100.00
    row("effect/inner_shadow.psd", "inset", 98.0);                    // 100.00 (94.73)
    row("effect/combined_3.psd", "inset", 95.5, "layer 'Multi Effects': effect outer glow blend mode Screen unsupported"); // 97.70 (94.11)
    row("text/with_effect.psd", "textshadow", 97.5);                  // 99.99 (79.57)
    // A knocked-out drop shadow with "Transparency Shapes Layer" off is not
    // drawn by Photoshop: no shadow and nothing reported
    row("layer/transparency_shapes_layer.psd", "", 98.0);             // 100.00
    // A Screen glow is not Normal: left out (drawing it Normal scores lower)
    row("effect/outer_glow.psd", "effect", 98.0, "layer 'Outer Glow Layer': effect outer glow blend mode Screen unsupported"); // 100.00
    row("effect/outer_glow_spread.psd", "effect", 98.0, "layer 'GlowSpread': effect outer glow blend mode Screen unsupported"); // 100.00

    row("effect/color_overlay_blendmode.psd", "effect", 53.0, "layer 'ColorOverlayBlend': effect color overlay unsupported"); // 55.44
    row("effect/multiple_effects.psd", "boxshadow", 26.0, "layer 'MultiEffect': effect color overlay unsupported");          // 27.91 (21.62)
    row("effect/stroke_gradient.psd", "effect", 98.0, "layer 'GradStroke': effect stroke unsupported");                     // 100.00
    row("effect/inner_glow.psd", "effect", 98.0, "layer 'Inner Glow Layer': effect inner glow unsupported");                // 100.00
    row("effect/satin.psd", "effect", 98.0, "layer 'Satin': effect satin unsupported");                                     // 99.95
    row("effect/gradient_overlay_linear.psd", "effect", 33.5, "layer 'Rectangle 1': effect gradient overlay unsupported, drawn in one colour"); // 35.76
    row("effect/pattern_overlay_angle.psd", "effect", 0.5, "layer 'Rectangle 1': effect pattern overlay unsupported");      // 2.80
    row("bevel/emboss.psd", "effect", 94.0, "layer 'Bevel Layer': effect bevel and emboss unsupported");                    // 95.93
    row("bevel/stroke_emboss.psd", "effect", 98.0, "layer 'StrokeEmboss': effect bevel and emboss unsupported");            // 100.00
    // Disabled effects are not drawn, so nothing is reported
    row("effect/disabled.psd", "", 98.0);                     // 100.00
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

// The omissions the exporter reports while exporting
static QMutex reportsMutex;
static QStringList reports;
static QtMessageHandler previousHandler = nullptr;
static void collectReports(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (type == QtWarningMsg && message.startsWith(u"reactnative exporter: layer '"_s)) {
        QMutexLocker locker(&reportsMutex);
        reports.append(message);
    }
    if (previousHandler)
        previousHandler(type, context, message);
}

void tst_ReactNativeEffects::structure()
{
    QFETCH(QString, file);
    QFETCH(QString, expect);
    QFETCH(QString, omission);
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u'/' + file))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    {
        QMutexLocker locker(&reportsMutex);
        reports.clear();
    }
    previousHandler = qInstallMessageHandler(collectReports);
    const bool exported = QPsdExporterPlugin::plugin("ReactNative")->exportTo(&model, out.path(), config);
    qInstallMessageHandler(previousHandler);
    previousHandler = nullptr;
    QVERIFY(exported);
    const QString reported = reports.join(u'\n');

    const QString tsx = readComponents(out.path());
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    QVERIFY2(!tsx.contains(u"< />"_s), "invalid empty element in the export");

    static const QRegularExpression requireRe(u"require\\('\\.\\./assets/images/([^']+)'\\)"_s);
    auto it = requireRe.globalMatch(tsx);
    int layerImages = 0;
    while (it.hasNext()) {
        const QString name = it.next().captured(1);
        QVERIFY2(QFileInfo::exists(out.filePath(u"assets/images/"_s + name)), qPrintable(name));
        // The tile of a pattern paint is not a layer raster
        if (name != u"background.png"_s && !name.startsWith(u"pattern_"_s))
            ++layerImages;
    }
    // Nothing is rasterized from the composite
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s) && name != u"merged.png"_s,
                 qPrintable(u"composite raster written: "_s + name));
    }

    const bool hasStroke = tsx.contains(u"borderWidth:"_s) || tsx.contains(u"stroke=\""_s);
    if (expect == u"stroke"_s) {
        QVERIFY2(hasStroke, "no native stroke for the shape");
        QCOMPARE(layerImages, 0);
        QVERIFY2(reported.isEmpty(), qPrintable(reported));
    } else if (expect == u"svgstroke"_s) {
        QVERIFY2(tsx.contains(u"stroke=\"url(#stroke"_s), "no SVG paint for the stroke");
        QCOMPARE(layerImages, 0);
        QVERIFY2(reported.isEmpty(), qPrintable(reported));
    } else if (expect == u"boxshadow"_s || expect == u"inset"_s || expect == u"textshadow"_s) {
        const QString style = expect == u"textshadow"_s ? u"textShadowColor:"_s : u"boxShadow: [{"_s;
        QVERIFY2(tsx.contains(style), qPrintable(u"no native "_s + style));
        if (expect == u"inset"_s)
            QVERIFY2(tsx.contains(u"inset: true"_s), "no inset boxShadow");
        if (omission.isEmpty())
            QVERIFY2(reported.isEmpty(), qPrintable(reported));
        else
            QVERIFY2(reported.contains(omission), qPrintable(u"not reported: "_s + omission + u"\nreported:\n"_s + reported));
    } else if (expect == u"tint"_s) {
        QVERIFY2(tsx.contains(u"tintColor:"_s), "no native tintColor for the colour overlay");
        QVERIFY2(reported.isEmpty(), qPrintable(reported));
    } else if (expect == u"border"_s) {
        QVERIFY2(tsx.contains(u"borderWidth:"_s), "no native border for the stroke effect");
        QVERIFY2(reported.isEmpty(), qPrintable(reported));
    } else if (expect == u"effect"_s) {
        QVERIFY2(reported.contains(omission), qPrintable(u"not reported: "_s + omission + u"\nreported:\n"_s + reported));
    } else {
        QVERIFY2(reported.isEmpty(), qPrintable(reported));
    }
}

void tst_ReactNativeEffects::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));

    const QImage imageData = ReactNativeCapture::decodeImageData(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString error;
    const QImage captured = ReactNativeCapture::exportAndCapture(file, out.path(), &error);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), imageData.size());

    const double score = ReactNativeCapture::compareImages(imageData, captured);
    if (ReactNativeCapture::reportOnly()) {
        qInfo("%s: %.2f", qPrintable(file), score);
        return;
    }
    QVERIFY2(score >= floorScore, qPrintable(u"%1: %2% < floor %3%"_s.arg(file).arg(score, 0, 'f', 2).arg(floorScore)));
}

// An image layer exported as its own component keeps the View that draws
// its drop shadow (the Image draws no boxShadow): the component's root
// holds both
void tst_ReactNativeEffects::componentShadow()
{
    const QString file = u"effect/drop_shadow.psd"_s;
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u'/' + file))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    bool hinted = false;
    for (int i = 0; i < model.rowCount({}); ++i) {
        const QModelIndex index = model.index(i, 0, {});
        const auto *item = model.layerItem(index);
        if (item && item->name() == u"Drop Shadow Layer"_s) {
            auto hint = model.layerHint(index);
            hint.type = QPsdExporterTreeItemModel::ExportHint::Component;
            hint.componentName = u"ShadowComponent"_s;
            model.setLayerHint(index, hint);
            hinted = true;
        }
    }
    QVERIFY(hinted);

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(QPsdExporterPlugin::plugin("ReactNative")->exportTo(&model, out.path(), config));
    QFile component(out.filePath(u"components/ShadowComponent.tsx"_s));
    QVERIFY2(component.open(QIODevice::ReadOnly | QIODevice::Text), "no component written");
    const QString tsx = QString::fromUtf8(component.readAll());
    QVERIFY2(tsx.contains(u"boxShadow: [{"_s), "the component lost the drop shadow");
    QVERIFY2(tsx.contains(u"<Image"_s), "the component lost the image");
}

QTEST_MAIN(tst_ReactNativeEffects)
#include "tst_psdexporter_reactnative_effects.moc"
