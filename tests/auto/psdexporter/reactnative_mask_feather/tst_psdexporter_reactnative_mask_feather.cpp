// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "policyfixtures.h"

#include <QtPsdGui/QPsdAbstractLayerItem>

#include <QtCore/QDirIterator>
#include <functional>
#include <QtCore/QFile>
#include <QtCore/QMutex>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's mask feather, density, disabled masks
// and pixel + vector mask on one layer (src/plugins/psdexporter/reactnative/
// reactnative.cpp: outputLayerMask(), vectorMaskFill(), reportUnsupported()).
//
// Result of rn2-mask-feather: no fault found. Every psd-zoo file with a
// layer or vector mask (mask/*, psb/layer_mask.psb, psb/depth_16bit.psb;
// group/with_vector_mask.psd has no vector mask record despite its name)
// scored 100.00 against the Photoshop-merged Image Data, and no export of
// psd-zoo reports a "layer mask" or "vector mask" omission. What is drawn:
//  - a feathered layer mask: QPsdAbstractLayerItem blurs the mask data when
//    the file is read (featherUserMask()), so the feather is part of the mask
//    pixels; on an image layer saveLayerImage() applies them to the layer's own
//    pixels (the image layer is an allowed image), on a shape layer they are
//    the grey "<layer>_mask.png" of a react-native-svg Mask;
//  - layer mask density: a white Rect over the mask at (255 - density) / 255;
//  - a disabled layer or vector mask is not read: the layer is drawn whole;
//  - a feathered vector mask: a Mask whose path has a FeGaussianBlur filter
//    of the feather radius; below full density a white Rect at
//    (255 - density) / 255 under the path;
//  - pixel + vector mask on one shape: the vector mask is the shape's path,
//    the pixel mask a Mask around it;
//  - the vector mask of an image layer has no React Native element: the image
//    is kept whole and "layer '<name>': vector mask" is reported (a file
//    written with QPsdWriter, no ground truth; psd-zoo has no such layer).
// Nothing is rasterized from the composite and the masked layer is never
// written as a new image: the only image besides the layers' own is the mask
// data. Each psd-zoo file is exported, rendered with scripts/reactnative2png.sh
// and compared with its Photoshop Image Data (the only ground truth): the
// score of tst_psdexporter_similarity, and the largest per-pixel difference
// over white with the number of pixels off by more than 4, which a feather or
// density error moves while the tolerant score stays at 100.
//
// structure(), maskData() and imageVectorMask() need no toolchain; render()
// QSKIPs without the capture toolchain (tools/reactnative_capture, found via
// $CONNECTED_DEPS_DIR/reactnative_capture).
// QTPSD_REACTNATIVE_REPORT=1 prints the measurements instead of asserting.
class tst_ReactNativeMaskFeather : public QObject
{
    Q_OBJECT
private slots:
    void structure_data() { addRows(); }
    void structure();
    void render_data() { addRows(); }
    void render();
    void maskData_data();
    void maskData();
    void imageVectorMask();

private:
    static void addRows();
};

void tst_ReactNativeMaskFeather::addRows()
{
    QTest::addColumn<QString>("file");
    // Fragments the export must contain / must not contain
    QTest::addColumn<QStringList>("expects");
    QTest::addColumn<QStringList>("absent");
    // Floors and bounds: what this exporter measured (all scores 100.00)
    // minus half a point; the per-pixel bounds the measured values plus a
    // margin (measured: max difference, pixels off by more than 4)
    QTest::addColumn<double>("floorScore");
    QTest::addColumn<int>("maxDiff");
    QTest::addColumn<int>("maxOff");

    const auto row = [](const char *file, const QStringList &expects, const QStringList &absent,
                        int maxDiff, int maxOff) {
        QTest::newRow(file) << QString::fromLatin1(file) << expects << absent << 99.5 << maxDiff << maxOff;
    };
    const QString svgMask = u"<Mask "_s;

    // Raster layer masks of image layers, applied to the layer's own pixels
    // feather 4 / 0: the blurred edge of the mask data
    row("mask/feather.psd", { u"feathered_mask.png"_s }, { svgMask, u"<Svg "_s }, 8, 200);
    // density 50 % (128): 0 / 0
    row("mask/density.psd", { u"density_mask.png"_s }, { svgMask, u"<Svg "_s }, 4, 50);
    // disabled masks are not applied: 0 / 0
    row("mask/disabled.psd", { u"mask_disabled.png"_s }, { svgMask, u"<Svg "_s }, 4, 50);
    row("mask/mask_disabled.psd", { u"masked_disabled.png"_s }, { svgMask, u"<Svg "_s }, 4, 50);
    row("mask/mask_inverted.psd", {}, { svgMask }, 4, 50);
    row("mask/multiple_layer_masks.psd", {}, { svgMask }, 4, 50);

    // Vector masks of shape layers
    // feather 15: 7 / 1812 (the edge of Chromium's blur against Photoshop's)
    row("mask/vector_mask_feather.psd",
        { u"<FeGaussianBlur stdDeviation={15} />"_s, u"filter=\"url(#vectorMaskFeather"_s,
          u"mask=\"url(#vectorMask"_s },
        {}, 12, 2500);
    // density 50 %: the fill outside the path at 0.498; 0 / 0
    row("mask/vector_mask_density.psd",
        { u"<Mask id=\"vectorMask"_s, u"fillOpacity={0.498}"_s, u"mask=\"url(#vectorMask"_s },
        { u"<FeGaussianBlur"_s }, 4, 50);
    // a disabled vector mask: the plain box; 0 / 0
    row("mask/vector_mask_disabled.psd", { u"backgroundColor: '#"_s }, { svgMask, u"<Svg "_s }, 4, 50);
    // two combined subpaths that make one rectangle: 0 / 0
    row("mask/vector_mask_combined.psd", { u"backgroundColor: '#"_s }, { svgMask }, 4, 50);

    // Pixel + vector mask on one shape layer: the path is the vector mask,
    // the layer mask a Mask of its data around it; 0 / 0
    row("mask/multiple_masks.psd",
        { u"<Mask id=\"layerMask"_s, u"<G mask=\"url(#layerMask"_s, u"dual_mask_mask.png"_s },
        { u"vectorMask"_s }, 4, 50);
    // a layer mask of a gradient fill layer, hidden outside its rect: 4 / 0
    row("psb/layer_mask.psb", { u"<Mask id=\"layerMask"_s, u"<G mask=\"url(#layerMask"_s }, {}, 8, 200);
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

// Exports the PSD at path; returns the components, the reports in *reported
static QString exportPath(const QString &path, const QString &dir, QStringList *reported, bool *ok)
{
    *ok = false;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(path);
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

void tst_ReactNativeMaskFeather::structure()
{
    QFETCH(QString, file);
    QFETCH(QStringList, expects);
    QFETCH(QStringList, absent);
    const QString path = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(path))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QStringList reported;
    bool exported = false;
    const QString tsx = exportPath(path, out.path(), &reported, &exported);
    QVERIFY(exported);
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    const QString allReports = reported.join(u'\n');

    // The masks of these files are drawn: none is reported as left out
    for (const QString &attribute : { u"layer mask"_s, u"vector mask"_s })
        QVERIFY2(!allReports.contains(attribute), qPrintable(allReports));

    // Nothing is rasterized from the composite, and every image written is
    // one the export refers to (a layer's own pixels or mask data)
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s) && name != u"merged.png"_s,
                 qPrintable(u"composite raster written: "_s + name));
        QVERIFY2(tsx.contains(u"require('../assets/images/"_s + name + u"')"_s), qPrintable(u"unused image "_s + name));
    }

    for (const QString &expect : expects)
        QVERIFY2(tsx.contains(expect), qPrintable(u"missing in the export: "_s + expect + u'\n' + tsx));
    for (const QString &fragment : absent)
        QVERIFY2(!tsx.contains(fragment), qPrintable(u"unexpected in the export: "_s + fragment + u'\n' + tsx));
}

void tst_ReactNativeMaskFeather::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    QFETCH(int, maxDiff);
    QFETCH(int, maxOff);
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

    // Per pixel, both over white (the screen's background)
    const QImage want = imageData.convertToFormat(QImage::Format_ARGB32);
    const QImage got = captured.convertToFormat(QImage::Format_ARGB32);
    const auto overWhite = [](QRgb c, int channel) {
        const int a = qAlpha(c);
        return (channel * a + 255 * (255 - a) + 127) / 255;
    };
    int worst = 0;
    int off = 0;
    QPoint worstAt;
    for (int y = 0; y < want.height(); ++y) {
        for (int x = 0; x < want.width(); ++x) {
            const QRgb a = want.pixel(x, y);
            const QRgb b = got.pixel(x, y);
            const int d = qMax(qAbs(overWhite(a, qRed(a)) - overWhite(b, qRed(b))),
                               qMax(qAbs(overWhite(a, qGreen(a)) - overWhite(b, qGreen(b))),
                                    qAbs(overWhite(a, qBlue(a)) - overWhite(b, qBlue(b)))));
            if (d > 4)
                ++off;
            if (d > worst) {
                worst = d;
                worstAt = QPoint(x, y);
            }
        }
    }
    const QString message = u"%1: score %2% (floor %3%), max difference %4 at (%5, %6) (bound %7), %8 pixels off by more than 4 (bound %9)"_s
                                .arg(file).arg(score, 0, 'f', 2).arg(floorScore)
                                .arg(worst).arg(worstAt.x()).arg(worstAt.y()).arg(maxDiff)
                                .arg(off).arg(maxOff);
    if (ReactNativeCapture::reportOnly()) {
        qInfo("%s", qPrintable(message));
        return;
    }
    QVERIFY2(score >= floorScore, qPrintable(message));
    QVERIFY2(worst <= maxDiff, qPrintable(message));
    QVERIFY2(off <= maxOff, qPrintable(message));
}

// A layer mask drawn as a react-native-svg Mask is the mask's own data: the
// grey PNG holds exactly the pixels the reader gives for the layer mask (the
// feather already in them), nothing rendered
void tst_ReactNativeMaskFeather::maskData_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("image");
    QTest::newRow("multiple_masks") << u"mask/multiple_masks.psd"_s << u"Dual Mask"_s << u"dual_mask_mask.png"_s;
    QTest::newRow("layer_mask.psb") << u"psb/layer_mask.psb"_s << u"Gradient Fill 1"_s << u"gradient_fill_1_mask.png"_s;
}

void tst_ReactNativeMaskFeather::maskData()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(QString, image);
    const QString path = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(path))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QStringList reported;
    bool exported = false;
    const QString tsx = exportPath(path, out.path(), &reported, &exported);
    QVERIFY(exported);
    QVERIFY2(tsx.contains(u"href={require('../assets/images/"_s + image + u"')}"_s), qPrintable(tsx));

    QPsdGuiLayerTreeItemModel model;
    model.load(path);
    QImage expected;
    const std::function<void(const QModelIndex &)> find = [&](const QModelIndex &parent) {
        for (int r = 0; r < model.rowCount(parent); ++r) {
            const QModelIndex index = model.index(r, 0, parent);
            if (const auto *item = model.layerItem(index); item && item->name() == layer)
                expected = item->layerMask();
            find(index);
        }
    };
    find({});
    QVERIFY2(!expected.isNull(), qPrintable(u"no layer mask on "_s + layer));

    const QImage written(out.filePath(u"assets/images/"_s + image));
    QVERIFY2(!written.isNull(), qPrintable(image));
    QCOMPARE(written.size(), expected.size());
    QVERIFY(written.allGray());
    QCOMPARE(written.convertToFormat(QImage::Format_Grayscale8), expected.convertToFormat(QImage::Format_Grayscale8));
    // the layer itself is not written as an image (it is a vector shape)
    QCOMPARE(QDir(out.filePath(u"assets/images"_s)).entryList({ u"*mask*.png"_s }, QDir::Files), QStringList { image });
}

// The vector mask of an image layer (psd-zoo has none; a file written with
// QPsdWriter, its pixels are never compared): the image is kept as the
// layer's own pixels, not masked into a new image, and the vector mask is
// reported with the layer's name
void tst_ReactNativeMaskFeather::imageVectorMask()
{
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");
    namespace PF = PolicyFixtures;
    using namespace PF::detail;

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const Layer masked = makeLayer("Vector Masked Pixels", QRect(20, 20, 160, 160), PF::MultiplyColor, {
        { "lyid", layerId(PF::FeatureLayerId) }, { "vmsk", rectangleVectorMask(PF::FeatureRect) },
    });
    QString error;
    const QString psd = write(out.filePath(u"psd"_s), u"image_vector_mask.psd"_s, { pixelLayer(), masked },
                              mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QPsdGuiLayerTreeItemModel guiModel;
    guiModel.load(psd);
    const QModelIndex top = guiModel.index(0, 0);
    const auto *item = guiModel.layerItem(top);
    QVERIFY(item);
    QCOMPARE(item->name(), u"Vector Masked Pixels"_s);
    QCOMPARE(item->type(), QPsdAbstractLayerItem::Image);
    QVERIFY(item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None);

    QStringList reported;
    bool exported = false;
    const QString tsx = exportPath(psd, out.filePath(u"export"_s), &reported, &exported);
    QVERIFY(exported);
    QVERIFY2(tsx.contains(u"require('../assets/images/vector_masked_pixels.png')"_s), qPrintable(tsx));
    QVERIFY2(!tsx.contains(u"<Mask "_s), qPrintable(tsx));
    const QString allReports = reported.join(u'\n');
    QVERIFY2(allReports.contains(u"layer 'Vector Masked Pixels': vector mask"_s), qPrintable(allReports));

    // the image is the layer's own pixels, whole (160 x 160, opaque)
    const QImage written(out.filePath(u"export/assets/images/vector_masked_pixels.png"_s));
    QCOMPARE(written.size(), QSize(160, 160));
    QCOMPARE(qAlpha(written.pixel(0, 0)), 255);
    QCOMPARE(qAlpha(written.pixel(159, 159)), 255);
}

QTEST_MAIN(tst_ReactNativeMaskFeather)
#include "tst_psdexporter_reactnative_mask_feather.moc"
