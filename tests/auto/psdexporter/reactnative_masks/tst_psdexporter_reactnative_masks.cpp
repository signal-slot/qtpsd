// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "policyfixtures.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QMutex>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's masks and clipping
// (outputLayerMask / outputChildren / vectorMaskFill in
// src/plugins/psdexporter/reactnative/reactnative.cpp):
//  - the raster layer mask of an image layer is applied to the layer's own
//    pixels by saveLayerImage() (an allowed raster: the image layer itself);
//  - the raster layer mask of a shape layer is a react-native-svg Mask around
//    the shape's Svg: the mask's own pixels as a grey image (layer data,
//    "<layer>_mask.png"), white behind it where the default colour shows the
//    layer, white over it at the share a mask density below 100 % lets through;
//  - a clipping group whose base covers its box (a rectangle or rounded
//    rectangle shape, an image layer of opaque pixels) is one View at the
//    base's box with overflow: 'hidden' that holds the base and the layers
//    clipped to it and carries the base's opacity, visibility and blend mode;
//  - any other clipping base has no native clip: the clipped layers are drawn
//    unclipped and reported as "<exporter> exporter: layer '<name>': clipping
//    mask ..."; so are the layer mask of a text layer or a group and the
//    vector mask of a layer that is not a shape;
//  - a vector mask below full density or feathered is an SVG Mask with a
//    FeGaussianBlur (rn-shapes; guarded here by score).
// Nothing is rasterized from the composite. Each file is exported, rendered
// with scripts/reactnative2png.sh and scored against the file's Photoshop
// Image Data (the only ground truth) with the metric of
// tst_psdexporter_similarity; pixels() also compares single pixels with the
// Image Data, which the tolerant metric cannot see.
//
// structure(), scaled(), clippedAdjustment() and clippingBases() need no
// toolchain. render()
// and pixels() QSKIP without the capture toolchain
// (tools/reactnative_capture, found via $CONNECTED_DEPS_DIR/reactnative_capture).
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting the floors.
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
    void scaled();
    void clippedAdjustment();
    void clippingBases_data();
    void clippingBases();

private:
    static void addRows();
};

void tst_ReactNativeMasks::addRows()
{
    QTest::addColumn<QString>("file");
    // Words of omissions the export must report for a layer
    // ("layer '<name>': ...<words>..."), empty when no row is required
    QTest::addColumn<QStringList>("omissions");
    // Fragments the export must contain
    QTest::addColumn<QStringList>("expects");
    QTest::addColumn<double>("floorScore");

    const auto row = [](const char *file, double floorScore, const QStringList &expects, const QStringList &omissions = {}) {
        QTest::newRow(file) << QString::fromLatin1(file) << omissions << expects << floorScore;
    };
    const QString layerMask = u"<Mask id=\"layerMask"_s;
    const QString maskGroup = u"<G mask=\"url(#layerMask"_s;
    const QString clip = u"overflow: 'hidden',"_s;
    // Floors: the scores measured with this exporter minus half a point
    // (every one of these measured 100.00)

    // Clipping groups on an image base of opaque pixels: one clipping View
    // at the base's box, the clipped layers inside it, moved by its origin
    // (37.21, 26.01 and 50.41 before, the clipped layers drawn unclipped)
    row("mask/clipping_chain.psd", 99.5, { clip, u"left: 40,"_s, u"left: -40,"_s, u"top: -40,"_s });
    row("mask/clipping_mask.psd", 99.5, { clip, u"left: 50,"_s, u"left: -50,"_s });
    // the second clipped layer keeps its own 50 % opacity
    row("mask/clipping_mask_chain.psd", 99.5, { clip, u"left: 30,"_s, u"left: -30,"_s, u"opacity: 0.50"_s });

    // Raster layer masks of image layers (applied to the layer's pixels)
    row("mask/mask.psd", 99.5, {});
    row("mask/mask_inverted.psd", 99.5, {});
    row("mask/mask_disabled.psd", 99.5, {});
    row("mask/disabled.psd", 99.5, {});
    row("mask/density.psd", 99.5, {});
    row("mask/feather.psd", 99.5, {});
    row("mask/multiple_layer_masks.psd", 99.5, {});

    // Raster layer masks of shape layers: an SVG Mask of the mask's pixels
    // at the mask rect, in the Svg's coordinates (43.13 and 84.92 before,
    // the mask left out; a Mask without x/y cuts the layer: 92.13)
    row("mask/multiple_masks.psd", 99.5, { layerMask, maskGroup, u"dual_mask_mask.png"_s,
                                           u"<SvgImage x={31} y={31} width={100} height={100}"_s });
    row("psb/layer_mask.psb", 99.5, { layerMask, maskGroup, u"x={0} y={0} width={120} height={120}>"_s });
    // a mask that hides nothing, white outside its rect (100.00 before too)
    row("psb/depth_16bit.psb", 99.5, { layerMask, maskGroup, u"fill=\"white\""_s });

    // Vector mask density and feather (rn-shapes): the native blur filter
    row("mask/vector_mask_density.psd", 99.5, { u"<Mask id=\"vectorMask"_s });
    row("mask/vector_mask_feather.psd", 99.5, { u"<FeGaussianBlur stdDeviation={15}"_s });
}

// The omissions the exporter reports while exporting
static QMutex reportsMutex;
static QStringList reports;
static QtMessageHandler previousHandler = nullptr;
static void collectReports(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (type == QtWarningMsg && message.contains(u" exporter: layer '"_s)) {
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
            all += QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    }
    return all;
}

// Exports file with the given target size (the document size when empty);
// returns the components, the reports in *reported
static QString exportFile(const QString &file, const QString &dir, QSize targetSize, QStringList *reported, bool *ok)
{
    *ok = false;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = targetSize.isEmpty() ? model.size() : targetSize;
    {
        QMutexLocker locker(&reportsMutex);
        reports.clear();
    }
    previousHandler = qInstallMessageHandler(collectReports);
    *ok = QPsdExporterPlugin::plugin("ReactNative")->exportTo(&model, dir, config);
    qInstallMessageHandler(previousHandler);
    previousHandler = nullptr;
    *reported = reports;
    return readComponents(dir);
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
    QStringList reported;
    bool exported = false;
    const QString tsx = exportFile(file, out.path(), {}, &reported, &exported);
    QVERIFY(exported);
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    QVERIFY2(!tsx.contains(u"< />"_s), "invalid empty element in the export");
    const QString allReports = reported.join(u'\n');

    // Nothing is rasterized from the composite; the only image besides the
    // image layers is the pixel data of a layer mask the export refers to
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s) && name != u"merged.png"_s,
                 qPrintable(u"composite raster written: "_s + name));
        // every image written is one the export shows or masks with
        QVERIFY2(tsx.contains(u"require('../assets/images/"_s + name + u"')"_s), qPrintable(u"unused image "_s + name));
    }
    // Masks and clipping are native in these files: nothing of them is
    // left out, unless the row says so
    for (const QString &attribute : { u"clipping mask"_s, u"layer mask"_s, u"vector mask"_s }) {
        if (!omissions.contains(attribute))
            QVERIFY2(!allReports.contains(attribute), qPrintable(allReports));
    }
    // One clipping View per clipping group besides the screen's own clip
    if (file.contains(u"clipping_"_s))
        QCOMPARE(tsx.count(u"overflow: 'hidden',"_s), 2);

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
    for (const QString &type : { u"Mask"_s, u"Rect"_s, u"Filter"_s, u"FeGaussianBlur"_s, u"Path"_s, u"Defs"_s, u"G"_s }) {
        static const QRegularExpression tagEnd(u"[\\s/>]"_s);
        const QRegularExpression used(u"<"_s + type + tagEnd.pattern());
        if (used.match(tsx).hasMatch())
            QVERIFY2(svgImports.contains(type), qPrintable(u"not imported: "_s + type));
    }

    if (tsx.contains(u"<SvgImage "_s))
        QVERIFY2(svgImports.contains(u"Image as SvgImage"_s), "not imported: SvgImage");

    for (const QString &words : omissions) {
        bool found = false;
        for (const QString &r : reported)
            found = found || r.contains(words);
        QVERIFY2(found, qPrintable(u"not reported: "_s + words + u"\nreported:\n"_s + allReports));
    }
    for (const QString &expect : expects)
        QVERIFY2(tsx.contains(expect), qPrintable(u"missing in the export: "_s + expect));
}

// The geometry follows the export scale
void tst_ReactNativeMasks::scaled()
{
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u"/mask/multiple_masks.psd"_s))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QStringList reported;
    bool exported = false;
    // the mask rect in the Svg's scaled coordinates; the mask pixels are stretched
    QString tsx = exportFile(u"mask/multiple_masks.psd"_s, out.filePath(u"mask"_s), QSize(400, 400), &reported, &exported);
    QVERIFY(exported);
    for (const QString &expect : { u"<SvgImage x={62} y={62} width={200} height={200} preserveAspectRatio=\"none\""_s,
                                   u"x={0} y={0} width={324} height={324}>"_s })
        QVERIFY2(tsx.contains(expect), qPrintable(expect + u'\n' + tsx.left(2000)));

    // the clipping View at the scaled base box, the clipped layers moved by it
    tsx = exportFile(u"mask/clipping_mask_chain.psd"_s, out.filePath(u"clip"_s), QSize(400, 400), &reported, &exported);
    QVERIFY(exported);
    for (const QString &expect : { u"left: 60,"_s, u"width: 280,"_s, u"left: -60,"_s, u"top: -60,"_s })
        QVERIFY2(tsx.contains(expect), qPrintable(expect + u'\n' + tsx.right(1500)));
    QVERIFY2(!reported.join(u'\n').contains(u"clipping mask"_s), qPrintable(reported.join(u'\n')));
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

// Single pixels against the Image Data: the metric of render() is tolerant
// (a clip or mask off by a pixel or two still scores 100.00)
void tst_ReactNativeMasks::pixels_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QList<QPoint>>("points");

    const auto row = [](const char *file, const QList<QPoint> &points) {
        QTest::newRow(file) << QString::fromLatin1(file) << points;
    };
    // just outside and just inside the clipping base (40..159), the centre
    row("mask/clipping_chain.psd", { { 38, 100 }, { 41, 100 }, { 100, 38 }, { 100, 41 }, { 158, 100 }, { 161, 100 },
                                     { 100, 158 }, { 100, 161 }, { 100, 70 }, { 100, 130 } });
    // base at 50..149
    row("mask/clipping_mask.psd", { { 48, 100 }, { 51, 100 }, { 148, 100 }, { 151, 100 }, { 100, 48 }, { 100, 151 },
                                    { 100, 100 } });
    // base at 30..169, the upper half under the 50 % layer
    row("mask/clipping_mask_chain.psd", { { 28, 100 }, { 31, 100 }, { 168, 100 }, { 171, 100 }, { 100, 28 },
                                          { 100, 60 }, { 100, 140 }, { 100, 171 } });
    // the raster mask at 50..149 inside the vector mask at 20..179
    row("mask/multiple_masks.psd", { { 25, 100 }, { 48, 100 }, { 51, 100 }, { 100, 100 }, { 148, 100 }, { 151, 100 },
                                     { 100, 48 }, { 100, 151 }, { 175, 175 } });
    // the ellipse mask over the gradient at 40..159: its far right and
    // bottom (a Mask without x/y would cut them), the corners outside it
    row("psb/layer_mask.psb", { { 100, 100 }, { 45, 100 }, { 155, 100 }, { 100, 45 }, { 100, 155 }, { 45, 45 },
                                { 155, 155 }, { 30, 100 } });
    // (the corners: the mask hides nothing; the gradient itself is rn-fills')
    row("psb/depth_16bit.psb", { { 5, 5 }, { 195, 195 }, { 195, 5 }, { 5, 195 } });
    // outside the path the fill shows at the density share
    row("mask/vector_mask_density.psd", { { 5, 5 }, { 100, 100 }, { 195, 100 } });
}

void tst_ReactNativeMasks::pixels()
{
    QFETCH(QString, file);
    QFETCH(QList<QPoint>, points);
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));

    const QImage imageData = ReactNativeCapture::decodeImageData(QStringLiteral(PSD_ZOO_DIR) + u'/' + file)
                                 .convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString error;
    const QImage captured = ReactNativeCapture::exportAndCapture(file, out.path(), &error).convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), imageData.size());

    // Both over white (the screen's background)
    const auto overWhite = [](QRgb c) {
        const int a = qAlpha(c);
        const auto channel = [a](int v) { return (v * a + 255 * (255 - a) + 127) / 255; };
        return QColor(channel(qRed(c)), channel(qGreen(c)), channel(qBlue(c)));
    };
    const int tolerance = 4;
    for (const QPoint &p : points) {
        const QColor want = overWhite(imageData.pixel(p));
        const QColor got = overWhite(captured.pixel(p));
        const int diff = qMax(qAbs(want.red() - got.red()), qMax(qAbs(want.green() - got.green()), qAbs(want.blue() - got.blue())));
        const QString message = u"%1 at (%2, %3): Image Data %4, capture %5"_s
            .arg(file).arg(p.x()).arg(p.y()).arg(want.name(), got.name());
        if (ReactNativeCapture::reportOnly()) {
            qInfo("%s", qPrintable(message));
            continue;
        }
        QVERIFY2(diff <= tolerance, qPrintable(message));
    }
}

// A clipped adjustment layer has no element: its base is not wrapped in a
// clipping View for it. Legacy Brightness/Contrast is a View with a filter
// around its base alone (reactnative_adjustments), so nothing is reported
void tst_ReactNativeMasks::clippedAdjustment()
{
    const QString file = u"adjustment/clipped.psd"_s;
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u'/' + file))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QStringList reported;
    bool exported = false;
    const QString tsx = exportFile(file, out.path(), {}, &reported, &exported);
    QVERIFY(exported);
    QCOMPARE(tsx.count(u"overflow: 'hidden',"_s), 1);
    QVERIFY2(!reported.join(u'\n').contains(u"adjustment layer"_s), qPrintable(reported.join(u'\n')));
    // The filter View holds the base ("Top Content") and not the layers below
    static const QRegularExpression filterStyleRe(u"^  (\\w+): \\{\\n[^}]*filter: '[^']+'"_s,
                                                  QRegularExpression::MultilineOption);
    const auto match = filterStyleRe.match(tsx);
    QVERIFY2(match.hasMatch(), qPrintable(tsx));
    QCOMPARE(tsx.count(u"filter:"_s), 1);
    const qsizetype wrapper = tsx.indexOf(u"<View style={styles.%1}>"_s.arg(match.captured(1)));
    QVERIFY(wrapper > 0);
    QVERIFY(tsx.indexOf(u"base.png"_s) < wrapper);
    QVERIFY(tsx.indexOf(u"top_content.png"_s) > wrapper);
}

// Clipping groups Photoshop's sample files do not have, on files written
// with QPsdWriter (PolicyFixtures: no ground truth, their pixels are never
// compared): what the export keeps and what it reports.
static QString exportFixture(const QString &psd, const QString &dir, QStringList *reported, bool *ok)
{
    *ok = false;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    {
        QMutexLocker locker(&reportsMutex);
        reports.clear();
    }
    previousHandler = qInstallMessageHandler(collectReports);
    *ok = QPsdExporterPlugin::plugin("ReactNative")->exportTo(&model, dir, config);
    qInstallMessageHandler(previousHandler);
    previousHandler = nullptr;
    *reported = reports;
    return readComponents(dir);
}

void tst_ReactNativeMasks::clippingBases_data()
{
    QTest::addColumn<QString>("base");
    QTest::addColumn<bool>("native");
    // a rectangle shape at 50 % opacity: the clip, with the base's opacity
    QTest::newRow("rectangle shape") << u"shape"_s << true;
    // text and a shape with a stroke effect have no box to clip to
    QTest::newRow("text") << u"text"_s << false;
    QTest::newRow("shape with effects") << u"effects"_s << false;
}

void tst_ReactNativeMasks::clippingBases()
{
    QFETCH(QString, base);
    QFETCH(bool, native);
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");
    namespace PF = PolicyFixtures;
    using namespace PF::detail;

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QVariant soco = var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } }));
    Layer baseLayer;
    if (base == u"shape"_s) {
        baseLayer = makeLayer("Clip Base", PF::FeatureRect, QColor(), {
            { "lyid", layerId(PF::FeatureLayerId) }, { "SoCo", soco }, { "vmsk", rectangleVectorMask(PF::FeatureRect) },
        }, QPsdBlend::Normal, 128);
    } else if (base == u"effects"_s) {
        baseLayer = makeLayer("Clip Base", PF::FeatureRect, QColor(), {
            { "lyid", layerId(PF::FeatureLayerId) }, { "SoCo", soco }, { "vmsk", rectangleVectorMask(PF::FeatureRect) },
            { "lfx2", effects({ { "FrFX", stroke(Qt::red, 4.0) } }) },
        });
    } else {
        const QPointF origin(40, 100);
        const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
        baseLayer = makeLayer("Clip Base", bounds.translated(origin).toAlignedRect(), QColor(), {
            { "lyid", layerId(PF::FeatureLayerId) }, { "TySh", typeTool(u"Policy"_s, origin, bounds) },
        });
    }
    Layer clipped = makeLayer("Clipped Pixels", QRect(0, 0, PF::CanvasWidth, PF::CanvasHeight), PF::MultiplyColor,
                              { { "lyid", layerId(3) } }, QPsdBlend::Multiply);
    clipped.record.setClipping(QPsdLayerRecord::NonBase);
    QString error;
    const QString psd = write(out.filePath(u"psd"_s), u"clip_%1.psd"_s.arg(base), { pixelLayer(), baseLayer, clipped },
                              mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QStringList reported;
    bool exported = false;
    const QString tsx = exportFixture(psd, out.filePath(u"export"_s), &reported, &exported);
    QVERIFY(exported);
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    const QString allReports = reported.join(u'\n');
    // the clipped layer keeps its own element either way
    QVERIFY2(tsx.contains(u"clipped_pixels.png"_s), qPrintable(tsx));
    QVERIFY2(tsx.contains(u"mixBlendMode: 'multiply',"_s), qPrintable(tsx));

    if (native) {
        // the clipping View at the base's box carries the base's opacity
        // once and isolates the blend of the clipped layer; the clipped
        // layer is moved by the box origin
        QCOMPARE(tsx.count(u"overflow: 'hidden',"_s), 2);
        QCOMPARE(tsx.count(u"opacity: 0.50"_s), 1);
        QCOMPARE(tsx.count(u"isolation: 'isolate',"_s), 2);
        for (const QString &expect : { u"left: 50,"_s, u"left: -50,"_s, u"top: -50,"_s, u"width: 100,"_s })
            QVERIFY2(tsx.contains(expect), qPrintable(expect + u'\n' + tsx));
        QVERIFY2(!allReports.contains(u"clipping mask"_s), qPrintable(allReports));
    } else {
        // drawn unclipped and reported with the layer's name
        QCOMPARE(tsx.count(u"overflow: 'hidden',"_s), 1);
        QVERIFY2(allReports.contains(u"layer 'Clipped Pixels': clipping mask"_s), qPrintable(allReports));
    }
}

QTEST_MAIN(tst_ReactNativeMasks)
#include "tst_psdexporter_reactnative_masks.moc"
