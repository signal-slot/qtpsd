// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's per-layer blend modes.
//
// A layer takes mixBlendMode (React Native 0.82+, New Architecture) on its
// outer View or Svg where React Native has the mode: multiply, screen,
// overlay, darken, lighten, color-dodge, color-burn, hard-light, soft-light,
// difference, exclusion, hue, saturation, color and luminosity. Normal and
// pass-through emit nothing. Linear burn/dodge, vivid/linear/pin light, hard
// mix, darker/lighter color, subtract, divide and dissolve have no native
// equivalent: the layer is kept, drawn Normal, and reported as
// "layer '<name>': blend mode <mode>". Nothing is baked.
//
// Each file is exported, rendered with scripts/reactnative2png.sh and scored
// against the file's Photoshop Image Data (the only ground truth) with the
// metric of tst_psdexporter_similarity. structure() needs no toolchain;
// render() QSKIPs without the capture toolchain (found via
// $CONNECTED_DEPS_DIR/reactnative_capture). The floors are the measured
// scores minus about two points; omitted modes have the lower floor.
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting.
class tst_ReactNativeBlend : public QObject
{
    Q_OBJECT
private slots:
    void structure_data() { addRows(); }
    void structure();
    void render_data() { addRows(); }
    void render();
    void textLayer();

private:
    static void addRows();
};

void tst_ReactNativeBlend::addRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("mix");
    QTest::addColumn<QString>("omission");
    QTest::addColumn<double>("floorScore");
    // mix: the mixBlendMode value the export must hold (empty: none may be);
    // omission: the blend mode warning that must be reported (empty: none)
    const auto row = [](const char *file, const char *mix, const char *omission, double floorScore) {
        QTest::newRow(file) << QString::fromLatin1(file) << QString::fromLatin1(mix) << QString::fromLatin1(omission) << floorScore;
    };
    // Modes React Native has: native mixBlendMode, nothing reported
    row("blend_mode/color.psd", "color", "", 98.0); // 100.00
    row("blend_mode/colorburn.psd", "color-burn", "", 98.0); // 100.00
    row("blend_mode/colordodge.psd", "color-dodge", "", 98.0); // 100.00
    row("blend_mode/darken.psd", "darken", "", 98.0); // 100.00
    row("blend_mode/difference.psd", "difference", "", 98.0); // 100.00
    row("blend_mode/exclusion.psd", "exclusion", "", 98.0); // 100.00
    row("blend_mode/hardlight.psd", "hard-light", "", 98.0); // 100.00
    row("blend_mode/hue.psd", "hue", "", 98.0); // 100.00
    row("blend_mode/lighten.psd", "lighten", "", 98.0); // 100.00
    row("blend_mode/luminosity.psd", "luminosity", "", 98.0); // 100.00
    row("blend_mode/multiply.psd", "multiply", "", 98.0); // 100.00
    row("blend_mode/overlay.psd", "overlay", "", 98.0); // 100.00
    row("blend_mode/saturation.psd", "saturation", "", 98.0); // 100.00
    row("blend_mode/screen.psd", "screen", "", 98.0); // 100.00
    row("blend_mode/softlight.psd", "soft-light", "", 98.0); // 100.00
    // Modes React Native lacks: the layer is kept drawn Normal and reported
    row("blend_mode/darkercolor.psd", "", "blend mode DarkerColor", 98.0); // 100.00
    row("blend_mode/dissolve.psd", "", "blend mode Dissolve", 67.0); // 68.86
    row("blend_mode/divide.psd", "", "blend mode Divide", 36.0); // 38.32
    row("blend_mode/hardmix.psd", "", "blend mode HardMix", 0.0); // 0.00
    row("blend_mode/lightercolor.psd", "", "blend mode LighterColor", 13.0); // 15.15
    row("blend_mode/linearburn.psd", "", "blend mode LinearBurn", 98.0); // 100.00
    row("blend_mode/lineardodge.psd", "", "blend mode LinearDodge", 0.0); // 0.00
    row("blend_mode/linearlight.psd", "", "blend mode LinearLight", 36.0); // 38.32
    row("blend_mode/pinlight.psd", "", "blend mode PinLight", 36.0); // 38.32
    row("blend_mode/subtract.psd", "", "blend mode Subtract", 0.0); // 0.00
    row("blend_mode/vividlight.psd", "", "blend mode VividLight", 27.0); // 28.97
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

void tst_ReactNativeBlend::structure()
{
    QFETCH(QString, file);
    QFETCH(QString, mix);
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
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));
    // The same omissions in unsupportedAttributes() and the report file
    const QString reported = ReactNativeReport::reported(plugin);
    const QString reportFile = ReactNativeReport::reportFile(out.path());
    QCOMPARE(reportFile.isNull(), reported.isEmpty());
    if (!reported.isEmpty())
        QCOMPARE(reportFile, reported);

    const QString tsx = readComponents(out.path());
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    QVERIFY2(!tsx.contains(u"< />"_s), "invalid empty element in the export");

    // Nothing is rasterized from the composite
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s) && name != u"merged.png"_s,
                 qPrintable(u"composite raster written: "_s + name));
    }

    if (mix.isEmpty())
        QVERIFY2(!tsx.contains(u"mixBlendMode"_s), "mixBlendMode must not be in the export");
    else
        QVERIFY2(tsx.contains(u"mixBlendMode: '%1'"_s.arg(mix)), qPrintable(u"missing mixBlendMode: "_s + mix));
    if (omission.isEmpty())
        QVERIFY2(!reported.contains(u"blend mode"_s), qPrintable(reported));
    else
        QVERIFY2(reported.contains(omission), qPrintable(u"not reported: "_s + omission + u"\nreported:\n"_s + reported));
}

void tst_ReactNativeBlend::render()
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

// outputText() does not go through outputBase(): a text layer must get its
// own mixBlendMode. psd-zoo has no text layer with a blend mode, so the
// blend key of the layers of text/single_text_layer.psd is rewritten to
// Multiply in a copy; the copy only serves this structure check.
void tst_ReactNativeBlend::textLayer()
{
    const QString source = QStringLiteral(PSD_ZOO_DIR) + u"/text/single_text_layer.psd"_s;
    if (!QFileInfo::exists(source))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");
    QFile in(source);
    QVERIFY(in.open(QIODevice::ReadOnly));
    QByteArray data = in.readAll();
    in.close();
    int patched = 0;
    for (qsizetype i = data.indexOf("8BIMnorm"); i >= 0; i = data.indexOf("8BIMnorm", i + 8)) {
        data.replace(i + 4, 4, "mul ");
        ++patched;
    }
    QVERIFY(patched > 0);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString psd = dir.filePath(u"text_multiply.psd"_s);
    QFile outFile(psd);
    QVERIFY(outFile.open(QIODevice::WriteOnly));
    outFile.write(data);
    outFile.close();

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));
    const QString tsx = readComponents(out.path());
    // One per layer, the text layer's included
    QCOMPARE(tsx.count(u"mixBlendMode: 'multiply'"_s), patched);
    QVERIFY2(!ReactNativeReport::reported(plugin).contains(u"blend mode"_s), "Multiply is native");
}

QTEST_MAIN(tst_ReactNativeBlend)
#include "tst_psdexporter_reactnative_blend.moc"
