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

// Guard that the React Native exporter never rasterizes what it cannot
// express (the owner's rule of 2026-12-23): layers React Native cannot draw
// (adjustment layers, non-Normal layer and group blend modes, clipping, layer
// effects) keep their own native element, only the attribute is left out,
// and every omission is reported as a warning
// "reactnative exporter: layer '<name>': <attribute>". No *_baked.* raster of
// the Photoshop-merged composite is written for a document with layers; only
// a document without layers is its merged image (assets/images/merged.png).
// Each file is exported, rendered with scripts/reactnative2png.sh and scored
// against the file's Photoshop Image Data (the only ground truth) with the
// metric of tst_psdexporter_similarity. The floors are the native-only
// scores, lower than Photoshop where an attribute is omitted; that is
// expected.
//
// structure() needs no toolchain: it checks the export itself (no composite
// raster, the omissions reported, no invalid "< />" fragment, no empty
// require()). render() QSKIPs without the capture toolchain
// (tools/reactnative_capture, found via $CONNECTED_DEPS_DIR/reactnative_capture).
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting the floors.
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
    // true: a document without layers, exported as merged.png
    QTest::addColumn<bool>("layerless");
    // Warnings the export must print, each "layer '<name>': <attribute>"
    QTest::addColumn<QStringList>("omissions");
    QTest::addColumn<double>("floorScore");

    // Floors: the native-only scores measured with this exporter minus about
    // two points (0 where the omission leaves nothing of Photoshop's look).
    // Before the fallback was removed every row scored 100.00.
    const auto row = [](const char *file, double floorScore, const QStringList &omissions) {
        QTest::newRow(file) << QString::fromLatin1(file) << false << omissions << floorScore;
    };
    row("adjustment/brightness.psd", 47.0,  // 49.02
        { u"layer 'Brightness/Contrast 1': adjustment layer unsupported"_s });
    row("adjustment/curves.psd", 98.0,  // 100.00
        { u"layer 'Curves 1': adjustment layer unsupported"_s });
    row("adjustment/hue_saturation.psd", 98.0,  // 100.00
        { u"layer 'Hue/Saturation 1': adjustment layer unsupported"_s });
    // The gradient is a native LinearGradient (reactnative_fills); the
    // omitted Invert leaves it uninverted, Photoshop's composite is inverted
    row("psb/gradient_and_adjustment.psb", 0.0,  // 0.01
        { u"layer 'Invert 1': adjustment layer unsupported"_s });
    row("blend_mode/screen.psd", 0.0,  // 0.00
        { u"layer 'Screen Layer': blend mode Screen unsupported"_s });
    row("blend_mode/color.psd", 0.0,  // 0.00
        { u"layer 'Color Layer': blend mode Color unsupported"_s });
    // A group's Multiply is a native mixBlendMode (reactnative_groups)
    row("group/blend_multiply.psd", 98.0,  // 100.00
        {});
    row("group/passthrough.psd", 49.0,  // 51.00
        { u"layer 'Content': blend mode Multiply unsupported"_s });
    row("mask/clipping_chain.psd", 35.0,  // 37.21
        { u"layer 'Clipped 1': clipping mask unsupported"_s,
          u"layer 'Clipped 2': clipping mask unsupported"_s });
    // A Normal colour overlay at full opacity is native (reactnative_effects)
    row("effect/color_overlay_blendmode.psd", 53.0,  // 55.44
        { u"layer 'ColorOverlayBlend': effect color overlay unsupported"_s });
    row("effect/multiple_effects.psd", 19.5,  // 21.62
        { u"layer 'MultiEffect': effect color overlay unsupported"_s,
          u"layer 'MultiEffect': effect drop shadow unsupported"_s });
    row("text/with_effect.psd", 77.5,  // 79.57
        { u"layer 'STYLED': effect drop shadow unsupported"_s });
    // A document without layers: the whole merged.png. Not rendered here,
    // ReactNativeCapture::exportAndCapture() refuses models without rows
    // (scripts/measure_exporter_similarity.sh measures it: 100.00)
    if (withLayerless)
        QTest::newRow("document/flattened.psd") << u"document/flattened.psd"_s << true << QStringList() << 98.0;
    // Formerly invalid exports: an empty layer gave require('../assets/images/')
    row("layer/empty.psd", 98.0, {});         // 100.00
    row("canvas/transparent.psd", 98.0, {});  // 100.00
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
    QFETCH(bool, layerless);
    QFETCH(QStringList, omissions);
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u'/' + file))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QCOMPARE(model.rowCount() == 0, layerless);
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
    QVERIFY2(!tsx.contains(u"require('../assets/images/')"_s), "empty image require() in the export");

    // Every referenced image exists
    static const QRegularExpression requireRe(u"require\\('\\.\\./assets/images/([^']+)'\\)"_s);
    auto it = requireRe.globalMatch(tsx);
    bool referencesMerged = false;
    while (it.hasNext()) {
        const QString name = it.next().captured(1);
        QVERIFY2(QFileInfo::exists(out.filePath(u"assets/images/"_s + name)), qPrintable(name));
        referencesMerged = referencesMerged || name == u"merged.png"_s;
    }

    // No raster of the composite is written, besides the merged image of a
    // document without layers
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files, QDirIterator::Subdirectories);
    bool wroteMerged = false;
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s), qPrintable(u"composite raster written: "_s + name));
        wroteMerged = wroteMerged || name == u"merged.png"_s;
    }
    QCOMPARE(wroteMerged, layerless);
    QCOMPARE(referencesMerged, layerless);

    for (const QString &omission : omissions) {
        QVERIFY2(reported.contains(u"reactnative exporter: "_s + omission),
                 qPrintable(u"not reported: "_s + omission + u"\nreported:\n"_s + reported));
    }
    if (omissions.isEmpty())
        QVERIFY2(reported.isEmpty(), qPrintable(reported));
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
