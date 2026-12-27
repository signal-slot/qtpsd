// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QMutex>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's fill opacity versus layer opacity.
//
// Result of the audit ("no fault found"): no psd-zoo file has a fill opacity
// below 100% on a layer with effects, so the split (the effects keep the layer
// opacity, the content carries the fill opacity as fill alpha / fillOpacity /
// text colour alpha; contentFillOpacity()) is not exercised by a Photoshop
// reference. The rows here pin the files that do combine fill opacity, layer
// opacity, blend, knockout and interior effects: the product of both opacities
// without effects, a knockout drop shadow (shadow and content keep the layer
// opacity), and 'blend interior effects as group'. Native cannot express
// knockout or inner glow; the omission is reported, not rasterized.
//
// Each file is rendered with scripts/reactnative2png.sh and scored against the
// file's Photoshop Image Data (the only ground truth) with the metric of
// tst_psdexporter_similarity. structure() needs no toolchain; render() QSKIPs
// without the capture toolchain. Floors are the measured scores minus 1.5.
class tst_ReactNativeFillOpacity : public QObject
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

void tst_ReactNativeFillOpacity::addRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QStringList>("contains");
    QTest::addColumn<QStringList>("absent");
    QTest::addColumn<double>("floorScore");
    // contains / absent: strings the export must / must not hold
    const auto row = [](const char *file, QStringList contains, QStringList absent, double floorScore) {
        QTest::newRow(file) << QString::fromLatin1(file) << contains << absent << floorScore;
    };
    // Fill 70% x layer opacity 50%, no effects: one style opacity (0.50196 * 0.70196)
    row("blend_mode/opacity_fill_blend_combined.psd", { u"opacity: 0.352357"_s }, { u"fillOpacity"_s }, 98.5); // 100.00
    // Fill opacity without effects joins the style opacity
    row("fill/vs_opacity.psd", { u"opacity: 0.241569"_s }, {}, 98.5);     // 100.00
    // Knockout drop shadow: shadow and content keep the layer opacity
    row("effect/drop_shadow_knockout.psd", { u"opacity: 0.501961"_s, u"boxShadow"_s }, {}, 98.5); // 100.00
    row("effect/knockout_deep.psd", {}, {}, 98.5);                        // 100.00
    row("effect/knockout_shallow.psd", {}, {}, 98.5);                     // 100.00
    // Blend interior effects as group (inner glow omitted, reported)
    row("blend_mode/blend_interior_effects.psd", {}, {}, 98.0);           // 99.98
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

void tst_ReactNativeFillOpacity::structure()
{
    QFETCH(QString, file);
    QFETCH(QStringList, contains);
    QFETCH(QStringList, absent);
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

    // Nothing is rasterized from the composite
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s) && name != u"merged.png"_s,
                 qPrintable(u"composite raster written: "_s + name));
    }

    for (const QString &s : contains)
        QVERIFY2(tsx.contains(s), qPrintable(u"missing in the export: "_s + s));
    for (const QString &s : absent)
        QVERIFY2(!tsx.contains(s), qPrintable(u"must not be in the export: "_s + s));
    // a layer with no effects has no fill opacity omission to report
    QVERIFY2(!reported.contains(u"fill opacity"_s), qPrintable(reported));
}

void tst_ReactNativeFillOpacity::render()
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

QTEST_MAIN(tst_ReactNativeFillOpacity)
#include "tst_psdexporter_reactnative_fill_opacity.moc"
