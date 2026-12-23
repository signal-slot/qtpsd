// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's composite raster fallback: layers
// React Native cannot express (adjustment layers, non-Normal layer and group
// blend modes, clipping, layer effects) are exported as an <Image> of their
// region of the Photoshop-merged composite (assets/images/*_baked.png), and a
// document without layers as assets/images/merged.png. Each file is exported,
// rendered with scripts/reactnative2png.sh and scored against the file's
// Photoshop Image Data (the only ground truth) with the metric of
// tst_psdexporter_similarity.
//
// structure() needs no toolchain: it checks the export itself (the fallback
// raster is referenced, no invalid "< />" fragment, no empty require()).
// render() QSKIPs without the capture toolchain (tools/reactnative_capture,
// found via $CONNECTED_DEPS_DIR/reactnative_capture). QTPSD_REACTNATIVE_REPORT=1
// prints the scores instead of asserting the floors.
class tst_ReactNativeFallback : public QObject
{
    Q_OBJECT
private slots:
    void structure_data() { addRows(true); }
    void structure();
    void render_data() { addRows(false); }
    void render();

private:
    static void addRows(bool withLayerless);
};

void tst_ReactNativeFallback::addRows(bool withLayerless)
{
    QTest::addColumn<QString>("file");
    // Raster the export must reference: "baked" (a *_baked.png), "merged"
    // (merged.png) or "" (no fallback, only a valid export)
    QTest::addColumn<QString>("raster");
    QTest::addColumn<double>("floorScore");

    // Floors: measured scores (all 100.00) minus two points
    QTest::newRow("adjustment/brightness") << u"adjustment/brightness.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("adjustment/curves") << u"adjustment/curves.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("adjustment/hue_saturation") << u"adjustment/hue_saturation.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("psb/gradient_and_adjustment") << u"psb/gradient_and_adjustment.psb"_s << u"baked"_s << 98.0;
    QTest::newRow("blend_mode/screen") << u"blend_mode/screen.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("blend_mode/color") << u"blend_mode/color.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("group/blend_multiply") << u"group/blend_multiply.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("group/passthrough") << u"group/passthrough.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("mask/clipping_chain") << u"mask/clipping_chain.psd"_s << u"baked"_s << 98.0;
    // A Normal colour overlay at full opacity is native (reactnative_effects);
    // other blend modes are baked
    QTest::newRow("effect/color_overlay_blendmode") << u"effect/color_overlay_blendmode.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("effect/multiple_effects") << u"effect/multiple_effects.psd"_s << u"baked"_s << 98.0;
    QTest::newRow("text/with_effect") << u"text/with_effect.psd"_s << u"baked"_s << 98.0;
    // A document without layers: the whole merged.png. Not rendered here,
    // ReactNativeCapture::exportAndCapture() refuses models without rows
    // (scripts/measure_exporter_similarity.sh measures it: 100.00)
    if (withLayerless)
        QTest::newRow("document/flattened") << u"document/flattened.psd"_s << u"merged"_s << 98.0;
    // Formerly invalid exports: an empty layer gave require('../assets/images/')
    QTest::newRow("layer/empty") << u"layer/empty.psd"_s << QString() << 98.0;
    QTest::newRow("canvas/transparent") << u"canvas/transparent.psd"_s << QString() << 98.0;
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

void tst_ReactNativeFallback::structure()
{
    QFETCH(QString, file);
    QFETCH(QString, raster);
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
    QVERIFY2(!tsx.contains(u"require('../assets/images/')"_s), "empty image require() in the export");

    // Every referenced image exists
    static const QRegularExpression requireRe(u"require\\('\\.\\./assets/images/([^']+)'\\)"_s);
    auto it = requireRe.globalMatch(tsx);
    bool hasBaked = false;
    bool hasMerged = false;
    while (it.hasNext()) {
        const QString name = it.next().captured(1);
        QVERIFY2(QFileInfo::exists(out.filePath(u"assets/images/"_s + name)), qPrintable(name));
        hasBaked = hasBaked || name.endsWith(u"_baked.png"_s);
        hasMerged = hasMerged || name == u"merged.png"_s;
    }
    if (raster == u"baked"_s)
        QVERIFY2(hasBaked, "no *_baked.png raster fallback in the export");
    else if (raster == u"merged"_s)
        QVERIFY2(hasMerged, "no merged.png fallback in the export");
}

void tst_ReactNativeFallback::render()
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

QTEST_MAIN(tst_ReactNativeFallback)
#include "tst_psdexporter_reactnative_fallback.moc"
