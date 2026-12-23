// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's strokes and layer effects.
//
// Shape strokes: a one-colour stroke of a rectangle is a native View border
// whose box follows the stroke alignment (inside/center/outside of the path
// rect); a stroke painted with a gradient or a pattern is the layer raster
// Photoshop stored (a View border is one colour). Layer effects (shadows,
// glows, bevel, satin, overlays, the stroke effect) are drawn from the
// Photoshop-merged composite (*_baked.png): React Native has no faithful
// equivalent.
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
    // What the export must contain: "border" (a native View border, no
    // raster), "layer" (the layer raster instead of a one-colour border),
    // "baked" (a *_baked.png of the composite) or "" (only a valid export)
    QTest::addColumn<QString>("expect");
    QTest::addColumn<double>("floorScore");

    // Floors: measured scores minus about two points (all measured 100.00;
    // before this guard the shape strokes scored 81.69, 93.90, 82.46,
    // 59.79 and 32.29)
    QTest::newRow("shape/no_fill") << u"shape/no_fill.psd"_s << u"border"_s << 98.0;
    QTest::newRow("shape/vector_stroke") << u"shape/vector_stroke.psd"_s << u"border"_s << 98.0;
    QTest::newRow("shape/stroke_gradient") << u"shape/stroke_gradient.psd"_s << u"layer"_s << 98.0;
    QTest::newRow("shape/stroke_gradient_perceptual") << u"shape/stroke_gradient_perceptual.psd"_s << u"layer"_s << 98.0;
    QTest::newRow("shape/stroke_pattern_angle") << u"shape/stroke_pattern_angle.psd"_s << u"layer"_s << 98.0;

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
    QTest::newRow("effect/color_overlay_blendmode") << u"effect/color_overlay_blendmode.psd"_s << u"baked"_s << 98.0;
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
    QVERIFY(QPsdExporterPlugin::plugin("ReactNative")->exportTo(&model, out.path(), config));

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
    const bool hasBorder = tsx.contains(u"borderWidth:"_s);
    if (expect == u"border"_s) {
        QVERIFY2(hasBorder, "no native border for the shape stroke");
        QCOMPARE(baked, 0);
        QCOMPARE(layerImages, 0);
    } else if (expect == u"layer"_s) {
        // A gradient/pattern stroke must not become a one-colour border
        QVERIFY2(!hasBorder, "gradient or pattern stroke exported as a one-colour border");
        QCOMPARE(baked, 0);
        QVERIFY2(layerImages > 0, "no layer raster for the gradient or pattern stroke");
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
