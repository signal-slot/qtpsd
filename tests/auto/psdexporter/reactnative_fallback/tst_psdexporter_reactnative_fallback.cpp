// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard that the React Native exporter never rasterizes what it cannot
// express (the owner's rule of 2026-12-23): layers React Native cannot draw
// (adjustment layers, non-Normal layer and group blend modes, clipping, layer
// effects) keep their own native element, only the attribute is left out,
// and every omission is reported through QPsdExporterPlugin::reportUnsupported()
// (a warning, unsupportedAttributes() and unsupported_attributes.txt, read
// as "layer '<name>': <attribute>"). An adjustment layer has no element: one
// React Native's filter style redoes is a filter View around the layers it
// changes, others are react-native-svg filters over them
// (reactnative_adjustments), the rest are only reported. No *_baked.* raster of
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
    // Omissions the export must report, each "layer '<name>': <attribute>"
    QTest::addColumn<QStringList>("omissions");
    QTest::addColumn<double>("floorScore");

    // Floors: the native-only scores measured with this exporter minus about
    // two points (0 where the omission leaves nothing of Photoshop's look).
    // Before the fallback was removed every row scored 100.00.
    const auto row = [](const char *file, double floorScore, const QStringList &omissions) {
        QTest::newRow(file) << QString::fromLatin1(file) << false << omissions << floorScore;
    };
    // (these two are react-native-svg filters: reactnative_adjust_channel)
    row("adjustment/brightness.psd", 98.0,  // 100.00
        { u"layer 'Brightness/Contrast 1': adjustment layer Brightness/Contrast on iOS"_s });
    row("adjustment/curves.psd", 98.0,  // 100.00
        { u"layer 'Curves 1': adjustment layer Curves on iOS"_s });
    row("adjustment/hue_saturation.psd", 98.0,  // 100.00
        { u"layer 'Hue/Saturation 1': adjustment layer Hue/Saturation"_s });
    // The gradient is a native LinearGradient (reactnative_fills) inverted
    // by a View with filter: 'invert(1)' (reactnative_adjustments)
    row("psb/gradient_and_adjustment.psb", 98.0,  // 100.00
        {});
    // Screen and Color are native mixBlendMode (reactnative_blend); Linear
    // Burn has none and is reported
    row("blend_mode/screen.psd", 98.0,  // 100.00
        {});
    row("blend_mode/color.psd", 98.0,  // 100.00
        {});
    row("blend_mode/linearburn.psd", 98.0,  // 100.00
        { u"layer 'Linear Burn Layer': blend mode LinearBurn"_s });
    // A group's Multiply is a native mixBlendMode (reactnative_groups)
    row("group/blend_multiply.psd", 98.0,  // 100.00
        {});
    row("group/passthrough.psd", 98.0,  // 100.00
        {});
    // (mask/clipping_chain.psd is clipped natively now: reactnative_masks)
    // Colour overlays are native: tintColor at Normal and full opacity
    // (reactnative_effects), else an Svg above the image (reactnative_overlays)
    row("effect/color_overlay_blendmode.psd", 98.0,  // 100.00
        {});
    // Drop shadows are native boxShadow / textShadow (reactnative_effects)
    row("effect/multiple_effects.psd", 97.5,  // 99.30
        {});
    row("text/with_effect.psd", 97.5, {});    // 99.99
    // A document without layers: the whole merged.png. Not rendered here,
    // ReactNativeCapture::exportAndCapture() refuses models without rows
    // (scripts/measure_exporter_similarity.sh measures it: 100.00)
    if (withLayerless)
        QTest::newRow("document/flattened.psd") << u"document/flattened.psd"_s << true << QStringList() << 98.0;
    // Formerly invalid exports: an empty layer gave require('../assets/images/')
    row("layer/empty.psd", 98.0, {});         // 100.00
    row("canvas/transparent.psd", 98.0, {});  // 100.00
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

// Layers the export must keep as their own element: every layer except an
// adjustment layer (React Native has no element for one) and an image layer
// without pixels
static int keptLayers(const QPsdExporterTreeItemModel &model, const QModelIndex &parent = {})
{
    int ret = 0;
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item || item->type() == QPsdAbstractLayerItem::Adjustment)
            continue;
        if (item->type() == QPsdAbstractLayerItem::Image && (item->rect().isEmpty() || item->image().isNull()))
            continue;
        ++ret;
        if (item->type() == QPsdAbstractLayerItem::Folder)
            ret += keptLayers(model, index);
    }
    return ret;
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
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));
    // Each omission is reported once (warning, unsupportedAttributes()) and
    // written to unsupported_attributes.txt, which exists only when
    // something was left out
    const QString reported = ReactNativeReport::reported(plugin);
    const QString reportFile = ReactNativeReport::reportFile(out.path());
    QCOMPARE(reportFile.isNull(), reported.isEmpty());
    QCOMPARE(reportFile, reported);
    // Nothing is rasterized from the Photoshop-merged composite
    QCOMPARE(ReactNativeReport::compositeRasters(out.path(), layerless), QStringList());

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

    // A layer with an omitted attribute keeps its element: one element per
    // kept layer besides the root View and the boxShadow Views next to an
    // image layer (self-closing Views whose style has a boxShadow and no
    // backgroundColor; an Image draws no boxShadow) and the filter Views of
    // adjustment layers (a style with a filter)
    if (!layerless) {
        static const QRegularExpression elementRe(u"<(View|Image|Text|Svg|TouchableOpacity)\\b"_s);
        int elements = -1;
        for (auto m = elementRe.globalMatch(tsx); m.hasNext(); m.next())
            ++elements;
        static const QRegularExpression styleRe(u"^  (\\w+): \\{\\n(.*?)^  \\},$"_s,
                                                QRegularExpression::MultilineOption
                                                    | QRegularExpression::DotMatchesEverythingOption);
        QStringList shadowStyles;
        QStringList filterStyles;
        for (auto m = styleRe.globalMatch(tsx); m.hasNext();) {
            const auto match = m.next();
            if (match.captured(2).contains(u"boxShadow:"_s) && !match.captured(2).contains(u"backgroundColor:"_s))
                shadowStyles.append(match.captured(1));
            if (match.captured(2).contains(u"filter:"_s))
                filterStyles.append(match.captured(1));
        }
        static const QRegularExpression filterViewRe(u"<View style=\\{styles\\.(\\w+)\\}>"_s);
        for (auto m = filterViewRe.globalMatch(tsx); m.hasNext();) {
            if (filterStyles.contains(m.next().captured(1)))
                --elements;
        }
        static const QRegularExpression shadowViewRe(u"<View style=\\{styles\\.(\\w+)\\} />"_s);
        for (auto m = shadowViewRe.globalMatch(tsx); m.hasNext();) {
            if (shadowStyles.contains(m.next().captured(1)))
                --elements;
        }
        // nor the overlay effect Svgs right above a layer (pointerEvents none)
        static const QRegularExpression overlaySvgRe(u"<Svg [^>]*pointerEvents=\"none\""_s);
        for (auto m = overlaySvgRe.globalMatch(tsx); m.hasNext(); m.next())
            --elements;
        // The Svg an adjustment layer filters holds the layers below it, here
        // image layers, as SvgImages
        if (tsx.contains(u"'url(#adjustment"_s))
            elements += tsx.count(u"<SvgImage "_s) - 1;
        // The plain pass-through group of group/passthrough.psd, which holds a
        // multiply layer, has no element: its child goes to the parent so it
        // blends with what lies below the group (reactnative_blend)
        const int flattenedGroups = file == u"group/passthrough.psd"_s ? 1 : 0;
        QCOMPARE(elements, keptLayers(model) - flattenedGroups);
    }

    for (const QString &omission : omissions) {
        QVERIFY2(reported.split(u'\n').contains(omission),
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
