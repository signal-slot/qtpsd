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
// Shape strokes are always native: a one-colour stroke of a rectangle is a
// View border whose box follows the stroke alignment (inside/center/outside
// of the path rect), the stroke of a path an SVG stroke (an inside one
// clipped to the path, an outside one under the opaque fill or masked by
// the path). What React Native cannot draw is left out of the stroke only
// and reported as "layer '<name>': <attribute>": a gradient stroke is drawn
// in its average colour, a pattern stroke is omitted; the shape and its fill
// stay native, nothing is rasterized. Those files score lower than
// Photoshop, which is expected.
//
// A Normal colour overlay at full opacity on a pixel layer is a native
// <Image> tintColor. The other layer effects (shadows, glows, bevel, satin,
// gradient/pattern overlays, the stroke effect) still come from the
// composite raster fallback of rn-fallback (*_baked.png); these rows only
// guard that it keeps working.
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

private:
    static void addRows();
};

void tst_ReactNativeEffects::addRows()
{
    QTest::addColumn<QString>("file");
    // What the export must contain:
    //  "stroke"   a native stroke (View border or SVG stroke), no raster
    //             besides the document background, nothing reported
    //  "approx"   a native one-colour stroke, no raster, and the gradient
    //             stroke reported as unsupported
    //  "omitted"  no stroke, no raster, and the pattern stroke reported
    //  "tint"     an <Image> tintColor for the colour overlay, no bake
    //  "baked"    a *_baked.png of the composite (rn-fallback)
    //  ""         only a valid export without a bake
    QTest::addColumn<QString>("expect");
    QTest::addColumn<double>("floorScore");

    // Floors: the scores measured with this exporter minus about two
    // points. Before this change the shape strokes scored 81.69 (no_fill),
    // 93.90 (vector_stroke), 82.46 (stroke_gradient), 59.79
    // (stroke_gradient_perceptual) and 32.29 (stroke_pattern_angle).
    QTest::newRow("shape/no_fill") << u"shape/no_fill.psd"_s << u"stroke"_s << 98.0;              // 100.00
    QTest::newRow("shape/vector_stroke") << u"shape/vector_stroke.psd"_s << u"stroke"_s << 98.0;  // 100.00
    QTest::newRow("shape/stroke_gradient") << u"shape/stroke_gradient.psd"_s << u"approx"_s << 87.5; // 89.62
    QTest::newRow("shape/stroke_gradient_perceptual") << u"shape/stroke_gradient_perceptual.psd"_s << u"approx"_s << 72.5; // 74.46
    QTest::newRow("shape/stroke_pattern_angle") << u"shape/stroke_pattern_angle.psd"_s << u"omitted"_s << 87.5; // 89.45

    QTest::newRow("effect/color_overlay") << u"effect/color_overlay.psd"_s << u"tint"_s << 98.0; // 100.00

    // Composite raster fallback (all measured 100.00)
    QTest::newRow("effect/color_overlay_blendmode") << u"effect/color_overlay_blendmode.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("effect/multiple_effects") << u"effect/multiple_effects.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("effect/stroke_inside") << u"effect/stroke_inside.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("effect/stroke_center") << u"effect/stroke_center.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("effect/stroke_outside") << u"effect/stroke_outside.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("effect/stroke_gradient") << u"effect/stroke_gradient.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("effect/stroke_pattern_angle") << u"effect/stroke_pattern_angle.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("effect/drop_shadow") << u"effect/drop_shadow.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("effect/drop_shadow_spread") << u"effect/drop_shadow_spread.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("effect/inner_shadow") << u"effect/inner_shadow.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("effect/outer_glow") << u"effect/outer_glow.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("effect/inner_glow") << u"effect/inner_glow.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("effect/satin") << u"effect/satin.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("effect/gradient_overlay_linear") << u"effect/gradient_overlay_linear.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("effect/pattern_overlay_angle") << u"effect/pattern_overlay_angle.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("effect/combined_3") << u"effect/combined_3.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("bevel/emboss") << u"bevel/emboss.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("bevel/stroke_emboss") << u"bevel/stroke_emboss.psd"_s << u"baked"_s << 98.0;
    // Disabled effects are not drawn, so nothing is baked
    QTest::newRow("effect/disabled") << u"effect/disabled.psd"_s << QString() << 98.0;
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
    int baked = 0;
    int layerImages = 0;
    while (it.hasNext()) {
        const QString name = it.next().captured(1);
        QVERIFY2(QFileInfo::exists(out.filePath(u"assets/images/"_s + name)), qPrintable(name));
        if (name.endsWith(u"_baked.png"_s))
            ++baked;
        else if (name != u"background.png"_s)
            ++layerImages;
    }
    const bool hasStroke = tsx.contains(u"borderWidth:"_s) || tsx.contains(u"stroke=\""_s);
    if (expect == u"stroke"_s) {
        QVERIFY2(hasStroke, "no native stroke for the shape");
        QCOMPARE(baked, 0);
        QCOMPARE(layerImages, 0);
        QVERIFY2(reported.isEmpty(), qPrintable(reported));
    } else if (expect == u"approx"_s) {
        // The shape, its fill and a one-colour stroke stay native; only the
        // gradient is left out, and that is reported
        QVERIFY2(hasStroke, "the gradient stroke was dropped instead of drawn in one colour");
        QVERIFY2(tsx.contains(u"backgroundColor:"_s) || tsx.contains(u"fill=\"#"_s), "the shape's fill was dropped");
        QCOMPARE(baked, 0);
        QCOMPARE(layerImages, 0);
        QVERIFY2(reported.contains(u"gradient stroke unsupported"_s), qPrintable(u"not reported: "_s + reported));
    } else if (expect == u"omitted"_s) {
        QVERIFY2(!hasStroke, "pattern stroke exported as a one-colour stroke");
        QCOMPARE(baked, 0);
        QCOMPARE(layerImages, 0);
        QVERIFY2(reported.contains(u"pattern stroke unsupported"_s), qPrintable(u"not reported: "_s + reported));
    } else if (expect == u"tint"_s) {
        QVERIFY2(tsx.contains(u"tintColor:"_s), "no native tintColor for the colour overlay");
        QCOMPARE(baked, 0);
    } else if (expect == u"baked"_s) {
        QVERIFY2(baked > 0, "no *_baked.png raster fallback for the effect");
    } else {
        QCOMPARE(baked, 0);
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

QTEST_MAIN(tst_ReactNativeEffects)
#include "tst_psdexporter_reactnative_effects.moc"
