// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's adjustment layers.
//
// An adjustment layer whose colour change React Native's filter style redoes
// exactly is a View carrying the filter around the layers it changes: Invert
// as invert(opacity), legacy Brightness/Contrast at 100 % opacity as a
// contrast()/brightness() list (applyAdjustmentFilter()). Levels, Curves,
// Exposure, Threshold, Posterize, Gradient Map, Black & White and modern
// Brightness/Contrast, masked ones included, are react-native-svg filters over
// the layers below (outputAdjustmentPrimitives()), reported as "adjustment
// layer <kind> on iOS" (a Black & White tint is not drawn and is reported too).
// An adjustment that is not drawn (Hue/Saturation, clarity, grain, ...) has no
// element and is reported as "adjustment layer <kind>". Nothing is baked.
//
// Each file is exported, rendered with scripts/reactnative2png.sh and scored
// against the file's Photoshop Image Data (the only ground truth) with the
// metric of tst_psdexporter_similarity. structure() needs no toolchain;
// render() QSKIPs without the capture toolchain (found via
// $CONNECTED_DEPS_DIR/reactnative_capture). The floors are the measured
// scores minus about 1.5 points (rounded down to a half point).
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting.
class tst_ReactNativeAdjustments : public QObject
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

void tst_ReactNativeAdjustments::addRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("filter");
    QTest::addColumn<QString>("omission");
    QTest::addColumn<double>("floorScore");
    // filter: the filter style the export must hold (empty: none may be);
    // omission: the adjustment layer that must be reported (empty: none may be)
    const auto row = [](const char *file, const char *filter, const char *omission, double floorScore) {
        QTest::newRow(file) << QString::fromLatin1(file) << QString::fromLatin1(filter) << QString::fromLatin1(omission) << floorScore;
    };
    row("adjustment/black_white.psd", "", "adjustment layer Black & White", 98.5); // 100.00
    row("adjustment/brightness.psd", "", "adjustment layer Brightness/Contrast", 98.5); // 100.00
    row("adjustment/brightness_legacy.psd", "contrast(0.7183) brightness(1.3922) contrast(2)", "", 98.5); // 100.00
    row("adjustment/clarity_clipped.psd", "", "adjustment layer Clarity and Dehaze", 98.5); // 100.00
    row("adjustment/clarity_dehaze.psd", "", "adjustment layer Clarity and Dehaze", 98.5); // 100.00
    row("adjustment/clarity_dehaze_both.psd", "", "adjustment layer Clarity and Dehaze", 96.0); // 97.56
    row("adjustment/clarity_dehaze_max.psd", "", "adjustment layer Clarity and Dehaze", 38.5); // 40.33
    row("adjustment/clarity_grain_stacked.psd", "invert(1)", "adjustment layer Clarity and Dehaze", 97.5); // 99.05
    row("adjustment/clarity_negative.psd", "", "adjustment layer Clarity and Dehaze", 98.5); // 100.00
    row("adjustment/clarity_positive.psd", "", "adjustment layer Clarity and Dehaze", 98.5); // 100.00
    row("adjustment/clipped.psd", "contrast(0.7183) brightness(1.3922) contrast(1.25)", "", 98.5); // 100.00
    row("adjustment/color_balance.psd", "", "adjustment layer Color Balance", 98.5); // 100.00
    row("adjustment/color_lookup.psd", "", "adjustment layer Color Lookup", 98.5); // 100.00
    row("adjustment/curves.psd", "", "adjustment layer Curves", 98.5); // 100.00
    row("adjustment/curves_perchannel.psd", "", "adjustment layer Curves", 98.5); // 100.00
    row("adjustment/dehaze_negative.psd", "", "adjustment layer Clarity and Dehaze", 98.0); // 99.56
    row("adjustment/dehaze_positive.psd", "", "adjustment layer Clarity and Dehaze", 89.0); // 90.60
    row("adjustment/disabled.psd", "", "adjustment layer Brightness/Contrast", 98.5); // 100.00
    row("adjustment/exposure.psd", "", "adjustment layer Exposure", 98.5); // 100.00
    row("adjustment/gradient_map.psd", "", "adjustment layer Gradient Map", 98.5); // 100.00
    row("adjustment/gradient_map_custom.psd", "", "adjustment layer Gradient Map", 98.5); // 100.00
    row("adjustment/gradient_map_perceptual.psd", "", "adjustment layer Gradient Map", 98.5); // 100.00
    row("adjustment/grain.psd", "", "adjustment layer Grain", 98.5); // 100.00
    row("adjustment/grain_blend_overlay.psd", "", "adjustment layer Grain", 98.5); // 100.00
    row("adjustment/grain_clipped.psd", "", "adjustment layer Grain", 98.0); // 99.98
    row("adjustment/grain_coarse.psd", "", "adjustment layer Grain", 98.0); // 99.94
    row("adjustment/grain_fine.psd", "", "adjustment layer Grain", 98.0); // 99.99
    row("adjustment/grain_hidden.psd", "", "adjustment layer Grain", 98.5); // 100.00
    row("adjustment/grain_max.psd", "", "adjustment layer Grain", 98.0); // 99.61
    row("adjustment/grain_smooth_large.psd", "", "adjustment layer Grain", 98.0); // 99.67
    row("adjustment/hue_saturation.psd", "", "adjustment layer Hue/Saturation", 98.5); // 100.00
    row("adjustment/invert.psd", "invert(1)", "", 98.5); // 100.00
    row("adjustment/levels.psd", "", "adjustment layer Levels", 98.5); // 100.00
    row("adjustment/levels_perchannel.psd", "", "adjustment layer Levels", 98.5); // 100.00
    row("adjustment/photo_filter.psd", "", "adjustment layer Photo Filter", 98.5); // 100.00
    row("adjustment/posterize.psd", "", "adjustment layer Posterize", 98.5); // 100.00
    row("adjustment/selective_color.psd", "", "adjustment layer Selective Color", 98.5); // 100.00
    row("adjustment/selective_perchannel.psd", "", "adjustment layer Selective Color", 98.5); // 100.00
    row("adjustment/threshold.psd", "", "adjustment layer Threshold", 98.5); // 100.00
    row("adjustment/vibrance.psd", "", "adjustment layer Vibrance", 98.5); // 100.00
    row("adjustment/with_mask.psd", "", "adjustment layer Brightness/Contrast", 98.5); // 100.00
    row("document/artboard_with_text_and_adjustment.psd", "", "adjustment layer Grain", 98.5); // 100.00
    row("psb/clarity_and_grain.psb", "", "adjustment layer Clarity and Dehaze", 98.0); // 99.91
    row("psb/gradient_and_adjustment.psb", "invert(1)", "", 98.5); // 100.00
}

static QString readComponents(const QString &exportDir)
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

void tst_ReactNativeAdjustments::structure()
{
    QFETCH(QString, file);
    QFETCH(QString, filter);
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

    // Nothing is rasterized from the composite or an adjusted result
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s) && name != u"merged.png"_s,
                 qPrintable(u"composite raster written: "_s + name));
    }

    if (filter.isEmpty())
        QVERIFY2(!tsx.contains(u"filter:"_s), "a filter must not be in the export");
    else
        QVERIFY2(tsx.contains(u"filter: '%1'"_s.arg(filter)), qPrintable(u"missing filter: "_s + filter));
    if (omission.isEmpty())
        QVERIFY2(!reported.contains(u"adjustment layer"_s), qPrintable(reported));
    else
        QVERIFY2(reported.contains(omission), qPrintable(u"not reported: "_s + omission + u"\nreported:\n"_s + reported));
    // An omitted adjustment layer is always reported with its kind
    for (const QString &line : reported.split(u'\n')) {
        if (line.contains(u"adjustment layer"_s))
            QVERIFY2(!line.endsWith(u"adjustment layer"_s), qPrintable(u"no kind: "_s + line));
    }
}

void tst_ReactNativeAdjustments::render()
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

QTEST_MAIN(tst_ReactNativeAdjustments)
#include "tst_psdexporter_reactnative_adjustments.moc"
