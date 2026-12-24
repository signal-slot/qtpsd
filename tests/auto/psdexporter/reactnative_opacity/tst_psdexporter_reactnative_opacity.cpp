// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QMutex>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's opacity.
//
// The layer opacity is applied once, as the style opacity of the element (the
// use site of a component, the TouchableOpacity of an interactive layer). A
// hidden layer is display: 'none'. The fill opacity of a layer with no effects
// is multiplied into that style opacity; of a layer with effects it stays out
// of it (the effects keep the layer opacity) and goes onto the content: the
// alpha of a View's fill or a Text's colour, an Svg path's fillOpacity. An
// Image has no such split: its fill opacity is reported ("fill opacity
// unsupported with effects, layer opacity only") and left out.
//
// Each file is exported, rendered with scripts/reactnative2png.sh and scored
// against the file's Photoshop Image Data (the only ground truth) with the
// metric of tst_psdexporter_similarity. structure() needs no toolchain;
// render() QSKIPs without the capture toolchain (tools/reactnative_capture,
// found via $CONNECTED_DEPS_DIR/reactnative_capture). The floors are the
// measured scores minus about two points. QTPSD_REACTNATIVE_REPORT=1 prints
// the scores instead of asserting the floors.
class tst_ReactNativeOpacity : public QObject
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

void tst_ReactNativeOpacity::addRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QStringList>("contains");
    QTest::addColumn<QStringList>("absent");
    QTest::addColumn<double>("floorScore");
    // contains / absent: strings the export must / must not hold
    const auto row = [](const char *file, QStringList contains, QStringList absent, double floorScore) {
        QTest::newRow(file) << QString::fromLatin1(file) << contains << absent << floorScore;
    };
    // Hidden: display: 'none'
    row("layer/hidden.psd", { u"display: 'none'"_s }, {}, 98.0);                       // 100.00
    // Layer opacity: one style opacity (the layers' alpha / 255), once
    row("layer/opacity.psd", { u"opacity: 0.501961"_s }, { u"fillOpacity"_s }, 98.0);  // 100.00
    row("layer/opacity_1.psd", { u"opacity: 0.0117647"_s }, {}, 98.0);                 // 100.00
    row("layer/opacity_99.psd", { u"opacity: 0.988235"_s }, {}, 98.0);                 // 100.00
    row("layer/opacity_gradient.psd", { u"opacity: 0.74902"_s, u"opacity: 0.101961"_s }, {}, 98.0); // 100.00
    // Fill opacity of layers with no effects joins the style opacity
    row("fill/opacity.psd", { u"opacity: 0.501961"_s }, { u"fillOpacity"_s }, 98.0);   // 100.00
    row("fill/opacity_1.psd", { u"opacity: 0.0117647"_s }, {}, 98.0);                  // 100.00
    row("fill/vs_opacity.psd", { u"opacity: 0.241569"_s }, {}, 98.0);                  // 100.00
    row("fill/gradient_opacity_stops.psd", {}, {}, 98.0);                              // 100.00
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

void tst_ReactNativeOpacity::structure()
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

void tst_ReactNativeOpacity::render()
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

QTEST_MAIN(tst_ReactNativeOpacity)
#include "tst_psdexporter_reactnative_opacity.moc"
