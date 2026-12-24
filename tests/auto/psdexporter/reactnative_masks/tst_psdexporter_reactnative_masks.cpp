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

// Guard of the React Native exporter's layer masks and clipping
// (src/plugins/psdexporter/reactnative/reactnative.cpp):
//  - the layer mask of an image layer is in the layer's own pixels
//    (saveLayerImage());
//  - the layer mask of a shape layer is a react-native-svg Mask of the
//    shape: the mask's default colour over the Svg, the mask image (the
//    layer's mask channel, not a composite) at the mask rect and the density
//    as white over it at (255 - density) / 255;
//  - a layer clipped to an image or shape base is an Svg masked by the
//    base: the base's alpha (an image of its transparency channel) or its
//    path, in the clipped layer's coordinates; every layer of a chain gets
//    the same base;
//  - a vector mask feather is a FeGaussianBlur of the mask path (rn-shapes);
//  - what React Native cannot draw keeps the layer and leaves the attribute
//    out, reported as "<exporter> exporter: layer '<name>': <attribute>"
//    (a layer mask of a text layer or group, a clip to a text or group base,
//    a clipped text layer or group).
// Nothing is rasterized from the composite. Each file is exported, rendered
// with scripts/reactnative2png.sh and scored against the file's Photoshop
// Image Data (the only ground truth) with the metric of
// tst_psdexporter_similarity; a few strict pixel checks against the Image
// Data catch 1 px errors the metric does not see.
//
// structure() needs no toolchain. render() and pixels() QSKIP without the
// capture toolchain (tools/reactnative_capture, found via
// $CONNECTED_DEPS_DIR/reactnative_capture). QTPSD_REACTNATIVE_REPORT=1
// prints the scores instead of asserting the floors.
class tst_ReactNativeMasks : public QObject
{
    Q_OBJECT
private slots:
    void structure_data() { addRows(); }
    void structure();
    void render_data() { addRows(); }
    void render();
    void pixels_data();
    void pixels();

private:
    static void addRows();
};

void tst_ReactNativeMasks::addRows()
{
    QTest::addColumn<QString>("file");
    // Words of omissions the export must report ("layer '<name>': <words>")
    QTest::addColumn<QStringList>("omissions");
    // Fragments the export must contain
    QTest::addColumn<QStringList>("expects");
    QTest::addColumn<double>("floorScore");

    const auto row = [](const char *file, double floorScore, const QStringList &expects, const QStringList &omissions = {}) {
        QTest::newRow(file) << QString::fromLatin1(file) << omissions << expects << floorScore;
    };

    // Floors: the scores measured against the Image Data with this exporter
    // minus about half a point (all of them measured 100.00; the score
    // before rn-masks is noted)
    const QString clipMask = u"style={{ maskType: 'alpha' }}"_s;
    const QString layerMask = u"<Mask id=\"layerMask"_s;

    // Image layers clipped to an image base: an Svg of the clipped image
    // masked by the base image's alpha; every layer of a chain has the base
    row("mask/clipping_mask.psd", 99.5, { clipMask, u"<G mask=\"url(#clip"_s,
                                          u"<SvgImage x={50} y={50} width={100} height={100} href={require('../assets/images/base_layer.png')} />"_s }); // 26.01
    row("mask/clipping_chain.psd", 99.5, { clipMask, u"<SvgImage x={40} y={40} width={120} height={120}"_s }); // 37.21
    row("mask/clipping_mask_chain.psd", 99.5, { clipMask, u"opacity: 0.50"_s }); // 50.41
    // Shape layers with a pixel layer mask: the mask image in a Mask of the
    // shape (with the vector mask as the shape itself)
    row("mask/multiple_masks.psd", 99.5, { layerMask, u"<G mask=\"url(#layerMask"_s,
                                           u"width={100} height={100} preserveAspectRatio=\"none\""_s }); // 43.13
    row("psb/layer_mask.psb", 99.5, { layerMask, u"<LinearGradient"_s });    // 84.92
    // White default colour: the mask's outside is shown
    row("psb/depth_16bit.psb", 99.5, { layerMask, u"<Rect fill=\"#FFFFFF\" x={0} y={0}"_s });
    // Vector mask density and feather of shapes (rn-shapes): kept as guards
    row("mask/vector_mask_density.psd", 99.5, { u"fillOpacity={0.498}"_s });
    row("mask/vector_mask_feather.psd", 99.5, { u"<FeGaussianBlur stdDeviation={15}"_s });
    // Layer masks of image layers are in the layer's pixels
    row("mask/density.psd", 99.5, {});
    row("mask/disabled.psd", 99.5, {});
    row("mask/feather.psd", 99.5, {});
    row("mask/mask.psd", 99.5, {});
    row("mask/mask_disabled.psd", 99.5, {});
    row("mask/mask_inverted.psd", 99.5, {});
    row("mask/multiple_layer_masks.psd", 99.5, {});
    // Vector masks
    row("mask/vector_mask_combined.psd", 99.5, {});
    row("mask/vector_mask_disabled.psd", 99.5, {});
    row("mask/vector_mask_ellipse.psd", 99.5, {});
    row("mask/vector_mask_rectangle.psd", 99.5, {});
    row("mask/vector_mask_triangle.psd", 99.5, {});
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

void tst_ReactNativeMasks::structure()
{
    QFETCH(QString, file);
    QFETCH(QStringList, omissions);
    QFETCH(QStringList, expects);
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u'/' + file))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QPsdExporterPlugin *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));
    const QString tsx = readComponents(out.path());
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    QVERIFY2(!tsx.contains(u"< />"_s), "invalid empty element in the export");
    const QString reported = ReactNativeReport::reported(plugin);

    // Nothing is rasterized from the composite
    const QStringList rasters = ReactNativeReport::compositeRasters(out.path());
    QVERIFY2(rasters.isEmpty(), qPrintable(u"composite raster written: "_s + rasters.join(u", "_s)));

    // Every SVG definition id is unique (ids are global in the DOM) and
    // every url(#id) refers to one
    static const QRegularExpression idRe(u" id=\"([^\"]+)\""_s);
    QSet<QString> ids;
    for (auto it = idRe.globalMatch(tsx); it.hasNext();) {
        const QString id = it.next().captured(1);
        QVERIFY2(!ids.contains(id), qPrintable(u"duplicate SVG id "_s + id));
        ids.insert(id);
    }
    static const QRegularExpression urlRe(u"url\\(#([^)]+)\\)"_s);
    for (auto it = urlRe.globalMatch(tsx); it.hasNext();) {
        const QString id = it.next().captured(1);
        QVERIFY2(ids.contains(id), qPrintable(u"url to a missing id "_s + id));
    }
    // Every react-native-svg element used is imported
    static const QRegularExpression importRe(u"import Svg, \\{([^}]*)\\} from 'react-native-svg'"_s);
    QStringList svgImports;
    for (auto it = importRe.globalMatch(tsx); it.hasNext();) {
        for (const QString &name : it.next().captured(1).split(u','))
            svgImports.append(name.trimmed());
    }
    for (const QString &type : { u"Mask"_s, u"Rect"_s, u"ClipPath"_s, u"G"_s, u"Path"_s, u"Defs"_s, u"SvgImage"_s }) {
        const QRegularExpression used(u"<"_s + type + u"[\\s/>]"_s);
        if (used.match(tsx).hasMatch()) {
            const QString import = type == u"SvgImage"_s ? u"Image as SvgImage"_s : type;
            QVERIFY2(svgImports.contains(import), qPrintable(u"not imported: "_s + type));
        }
    }

    // Every mask and clip of these files is drawn natively
    for (const QString &words : { u"clipping mask"_s, u"layer mask"_s, u"vector mask"_s })
        QVERIFY2(!reported.contains(words), qPrintable(u"reported: "_s + words + u"\n"_s + reported));
    for (const QString &words : omissions)
        QVERIFY2(reported.contains(words), qPrintable(u"not reported: "_s + words + u"\nreported:\n"_s + reported));
    for (const QString &expect : expects)
        QVERIFY2(tsx.contains(expect), qPrintable(u"missing in the export: "_s + expect));
}

void tst_ReactNativeMasks::render()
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

void tst_ReactNativeMasks::pixels_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QList<QPoint>>("points");
    // Edges of the base, the layer mask and the vector mask (outside and
    // inside), the half-opacity clipped layer and the 50 % density share
    QTest::newRow("clipping_mask") << u"mask/clipping_mask.psd"_s
                                   << QList<QPoint> { { 49, 100 }, { 50, 100 }, { 150, 100 }, { 100, 25 } };
    QTest::newRow("clipping_chain") << u"mask/clipping_chain.psd"_s
                                    << QList<QPoint> { { 39, 100 }, { 40, 100 }, { 160, 100 }, { 100, 75 } };
    QTest::newRow("clipping_mask_chain") << u"mask/clipping_mask_chain.psd"_s
                                         << QList<QPoint> { { 29, 100 }, { 30, 100 }, { 170, 100 }, { 100, 75 } };
    QTest::newRow("multiple_masks") << u"mask/multiple_masks.psd"_s
                                    << QList<QPoint> { { 49, 100 }, { 50, 100 }, { 150, 100 }, { 100, 25 } };
    QTest::newRow("layer_mask") << u"psb/layer_mask.psb"_s
                                << QList<QPoint> { { 39, 100 }, { 40, 100 }, { 160, 100 }, { 100, 100 } };
    QTest::newRow("vector_mask_rectangle") << u"mask/vector_mask_rectangle.psd"_s
                                           << QList<QPoint> { { 19, 100 }, { 29, 100 }, { 30, 100 }, { 170, 100 } };
    QTest::newRow("vector_mask_density") << u"mask/vector_mask_density.psd"_s
                                         << QList<QPoint> { { 19, 100 }, { 20, 100 } };
}

// Pixels the similarity metric forgives (1 px edges, a faint
// density share): the capture must match the Image Data there within a
// small tolerance per channel (composited over white)
void tst_ReactNativeMasks::pixels()
{
    QFETCH(QString, file);
    QFETCH(QList<QPoint>, points);
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));

    const QImage imageData = ReactNativeCapture::decodeImageData(QStringLiteral(PSD_ZOO_DIR) + u'/' + file)
                                 .convertToFormat(QImage::Format_ARGB32);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString error;
    const QImage captured = ReactNativeCapture::exportAndCapture(file, out.path(), &error).convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), imageData.size());

    const auto overWhite = [](QRgb p) {
        const int a = qAlpha(p);
        return QColor((qRed(p) * a + 255 * (255 - a)) / 255, (qGreen(p) * a + 255 * (255 - a)) / 255,
                      (qBlue(p) * a + 255 * (255 - a)) / 255);
    };
    constexpr int tolerance = 12;
    for (const QPoint &pixel : points) {
        const QColor expected = overWhite(imageData.pixel(pixel));
        const QColor actual = overWhite(captured.pixel(pixel));
        const bool close = qAbs(expected.red() - actual.red()) <= tolerance
            && qAbs(expected.green() - actual.green()) <= tolerance
            && qAbs(expected.blue() - actual.blue()) <= tolerance;
        QVERIFY2(close, qPrintable(u"%1 at (%2,%3): Image Data %4, capture %5"_s.arg(file).arg(pixel.x()).arg(pixel.y())
                                       .arg(expected.name(), actual.name())));
    }
}

QTEST_MAIN(tst_ReactNativeMasks)
#include "tst_psdexporter_reactnative_masks.moc"
