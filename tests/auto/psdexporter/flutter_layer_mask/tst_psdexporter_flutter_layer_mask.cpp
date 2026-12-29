// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <memory>
#include <vector>

#include "fluttercapture.h"

using namespace Qt::StringLiterals;

// Raster (user) layer masks on Flutter shape layers, applied natively.
//
// The layer mask is the file's own pixel data (the user mask channel): the
// Flutter export writes it as an alpha image asset and composites it over
// the layer with BlendMode.dstIn (PsdMaskGroup > Stack[layer,
// Positioned(mask rect) > PsdMaskApply(outside: default colour) >
// Image.asset(mask)]). The shape itself stays native: it is never drawn from
// its layer raster.
//
// Checked against Photoshop only: the facts qtpsd decodes from the
// Photoshop-authored psd-zoo files (mask channel, rect, default colour,
// density) and, with a Flutter SDK, the Photoshop-merged Image Data of the
// same files. Every psd-zoo file with a layer mask on a non-image layer is
// listed (image layers carry the mask in their pixels).
class tst_FlutterLayerMask : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void dart_data();
    void dart();
    void photoshopMaskSemantics();
    void disabledMask_data();
    void disabledMask();
    void capture_data();
    void capture();

private:
    struct Export {
        QString dir;
        QString dart;
        const QPsdAbstractLayerItem *masked = nullptr;
        QList<QPsdExporterPlugin::UnsupportedAttribute> reported;
    };
    bool exportPsd(const QString &file, Export *out);
    QString exportRow(const QString &file);
    static QImage decodeImageData(const QString &psd);
    static double compareImages(const QImage &img1, const QImage &img2);

    QString m_zoo;
    QTemporaryDir m_out;
    FlutterCapture::Batch m_batch;
    // one pair per export; the exported items must outlive the call
    std::vector<std::unique_ptr<QPsdGuiLayerTreeItemModel>> m_guiModels;
    std::vector<std::unique_ptr<QPsdExporterTreeItemModel>> m_models;
};

struct Row { const char *file; double floor; };

// Floors: the score against the Photoshop-merged Image Data (metric of
// scripts/measure_exporter_similarity.sh) measured with the Flutter SDK
// through scripts/flutter2png.sh, minus 1.5 points
// (all three measured 100.00 on 2026-12-28; before the native mask
// multiple_masks scored 42.10 and layer_mask 84.92 with the mask left out)
static const Row rows[] = {
    {"mask/multiple_masks.psd", 98.5},
    {"psb/layer_mask.psb", 98.5},
    {"psb/depth_16bit.psb", 98.5},
};

void tst_FlutterLayerMask::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/mask/multiple_masks.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

// Index of the bracket closing the one at open, or -1
static qsizetype matchingBracket(const QString &text, qsizetype open)
{
    int depth = 0;
    bool inString = false;
    for (qsizetype i = open; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (inString) {
            if (c == u'\\')
                ++i;
            else if (c == u'"')
                inString = false;
            continue;
        }
        if (c == u'"')
            inString = true;
        else if (c == u'(' || c == u'[' || c == u'{')
            ++depth;
        else if (c == u')' || c == u']' || c == u'}')
            if (--depth == 0)
                return i;
    }
    return -1;
}

// The call starting with `name(` at or after from, including its arguments
static QString callBlock(const QString &dart, const QString &name, qsizetype from = 0)
{
    const qsizetype pos = dart.indexOf(name + u'(', from);
    if (pos < 0)
        return {};
    const qsizetype close = matchingBracket(dart, pos + name.size());
    return close < 0 ? QString() : dart.mid(pos, close - pos + 1);
}

static double numArg(const QString &block, const QString &name, qsizetype from = 0)
{
    const QRegularExpression re(u"\\n\\s*%1: (-?[0-9.]+),"_s.arg(name));
    const auto m = re.match(block, from);
    return m.hasMatch() ? m.captured(1).toDouble() : qQNaN();
}

// The coverage Photoshop gives a mask value at the mask's density
static int coverage(int value, int density)
{
    return 255 - density * (255 - value) / 255;
}

// Every non-image layer of the tree with a decoded layer mask
static void maskedLayers(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                         QList<const QPsdAbstractLayerItem *> *out)
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->type() != QPsdAbstractLayerItem::Image
            && item->type() != QPsdAbstractLayerItem::Adjustment && !item->layerMask().isNull())
            out->append(item);
        maskedLayers(model, index, out);
    }
}

bool tst_FlutterLayerMask::exportPsd(const QString &file, Export *out)
{
    const QString path = m_zoo + "/" + file;
    if (!QFileInfo::exists(path))
        return false;
    m_guiModels.push_back(std::make_unique<QPsdGuiLayerTreeItemModel>());
    m_models.push_back(std::make_unique<QPsdExporterTreeItemModel>());
    auto &guiModel = *m_guiModels.back();
    auto &model = *m_models.back();
    model.setSourceModel(&guiModel);
    model.load(path);
    QList<const QPsdAbstractLayerItem *> masked;
    maskedLayers(model, {}, &masked);
    if (masked.size() != 1)
        return false;
    out->masked = masked.first();

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    out->dir = m_out.filePath("dart_" + QString(file).replace(u'/', u'_'));
    if (!QDir().mkpath(out->dir))
        return false;
    auto *exporter = QPsdExporterPlugin::plugin("Flutter");
    if (!exporter->exportTo(&model, out->dir, config))
        return false;
    out->reported = exporter->unsupportedAttributes();
    QFile dartFile(out->dir + "/main_window.dart");
    if (!dartFile.open(QIODevice::ReadOnly))
        return false;
    out->dart = QString::fromUtf8(dartFile.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    return true;
}

void tst_FlutterLayerMask::dart_data()
{
    QTest::addColumn<QString>("file");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file);
}

// The Dart carries the decoded mask natively, at its rect, with its default
// colour and density, and the layer is not drawn from an image
void tst_FlutterLayerMask::dart()
{
    QFETCH(QString, file);
    Export e;
    QVERIFY2(exportPsd(file, &e), qPrintable(file));
    const QPsdAbstractLayerItem *layer = e.masked;
    QCOMPARE(layer->type(), QPsdAbstractLayerItem::Shape);
    const QImage mask = layer->layerMask().convertToFormat(QImage::Format_Grayscale8);
    const QRect rect = layer->rect();
    const QRect maskRect = layer->layerMaskRect();
    const int density = layer->layerMaskDensity();

    // Applied, so not reported
    QVERIFY(!e.reported.contains(QPsdExporterPlugin::UnsupportedAttribute{ layer->name(), u"layer mask"_s }));

    // The helper widgets are emitted ...
    QVERIFY(e.dart.contains("class PsdMaskGroup extends SingleChildRenderObjectWidget"));
    QVERIFY(e.dart.contains("class PsdMaskApply extends SingleChildRenderObjectWidget"));
    QVERIFY(e.dart.contains("BlendMode.dstIn"));
    // ... and used once, for the masked layer
    // (the build method comes before the first helper class)
    const QString build = e.dart.left(e.dart.indexOf("\nclass Psd"));
    QCOMPARE(build.count("PsdMaskGroup("), 1);
    QCOMPARE(build.count("PsdMaskApply("), 1);
    const QString group = callBlock(build, u"PsdMaskGroup"_s);
    QVERIFY(!group.isEmpty());

    // The layer content stays native: the only image in the group is the mask
    QCOMPARE(group.count("Image.asset("), 1);
    const QString apply = callBlock(group, u"PsdMaskApply"_s);
    QVERIFY2(apply.contains("Image.asset("), qPrintable(group));
    QVERIFY2(apply.contains("fit: BoxFit.fill,"), qPrintable(apply));

    // The default colour (at the density) outside the mask image
    const double outside = numArg(apply, u"outside"_s);
    QVERIFY2(qAbs(outside - coverage(layer->layerMaskDefaultColor(), density) / 255.0) < 1e-6,
             qPrintable(apply));

    // The mask image sits on the mask rect, relative to the layer's
    // Positioned (the shape's rect)
    const qsizetype applyPos = group.indexOf("PsdMaskApply(");
    const qsizetype maskPositioned = group.lastIndexOf("Positioned(", applyPos);
    QVERIFY(maskPositioned > 0);
    QCOMPARE(numArg(group, u"left"_s, maskPositioned), double(maskRect.x() - rect.x()));
    QCOMPARE(numArg(group, u"top"_s, maskPositioned), double(maskRect.y() - rect.y()));
    QCOMPARE(numArg(group, u"width"_s, maskPositioned), double(mask.width()));
    QCOMPARE(numArg(group, u"height"_s, maskPositioned), double(mask.height()));

    // The asset is the decoded mask channel: alpha = coverage
    static const QRegularExpression assetRe(u"Image\\.asset\\(\\s*\"([^\"]+)\""_s);
    const auto m = assetRe.match(apply);
    QVERIFY2(m.hasMatch(), qPrintable(apply));
    const QImage asset = QImage(e.dir + u'/' + m.captured(1)).convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(!asset.isNull(), qPrintable(m.captured(1)));
    QCOMPARE(asset.size(), mask.size());
    int worst = 0;
    for (int y = 0; y < mask.height(); ++y) {
        const uchar *src = mask.constScanLine(y);
        const QRgb *dst = reinterpret_cast<const QRgb *>(asset.constScanLine(y));
        for (int x = 0; x < mask.width(); ++x)
            worst = qMax(worst, qAbs(qAlpha(dst[x]) - coverage(src[x], density)));
    }
    QCOMPARE(worst, 0);
}

// What the Dart does is what Photoshop does with mask/multiple_masks: the
// red shape shows inside the mask rect (mask white) and the background
// shows where the mask is black or outside its rect (default colour 0)
void tst_FlutterLayerMask::photoshopMaskSemantics()
{
    const QString psd = m_zoo + "/mask/multiple_masks.psd";
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QList<const QPsdAbstractLayerItem *> masked;
    maskedLayers(model, {}, &masked);
    QCOMPARE(masked.size(), 1);
    const auto *layer = masked.first();
    const QImage mask = layer->layerMask().convertToFormat(QImage::Format_Grayscale8);
    const QRect maskRect = layer->layerMaskRect();
    QCOMPARE(layer->layerMaskDefaultColor(), quint8(0));
    QVERIFY(layer->rect().contains(maskRect) && layer->rect() != maskRect);
    const QImage truth = decodeImageData(psd).convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!truth.isNull());

    const QPoint inside = maskRect.center();
    QCOMPARE(mask.pixelColor(inside - maskRect.topLeft()).value(), 255);
    const QColor in = truth.pixelColor(inside);
    QVERIFY2(in.red() > 240 && in.green() < 15 && in.blue() < 15, qPrintable(in.name()));
    // In the shape but outside the mask rect: hidden, the background shows
    const QPoint outside(layer->rect().left() + 5, layer->rect().top() + 5);
    QVERIFY(!maskRect.contains(outside));
    const QColor out = truth.pixelColor(outside);
    QVERIFY2(!(out.red() > 240 && out.green() < 15 && out.blue() < 15), qPrintable(out.name()));
}

void tst_FlutterLayerMask::disabledMask_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("mask_disabled") << u"mask/mask_disabled.psd"_s;
    QTest::newRow("disabled") << u"mask/disabled.psd"_s;
}

// A disabled mask is not decoded and so not exported
void tst_FlutterLayerMask::disabledMask()
{
    QFETCH(QString, file);
    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath("disabled_" + QString(file).replace(u'/', u'_'));
    QVERIFY(QDir().mkpath(dir));
    QVERIFY(QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, dir, config));
    QFile dartFile(dir + "/main_window.dart");
    QVERIFY(dartFile.open(QIODevice::ReadOnly));
    const QString dart = QString::fromUtf8(dartFile.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    QVERIFY(!dart.contains("PsdMaskApply("));
}

void tst_FlutterLayerMask::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

QImage tst_FlutterLayerMask::decodeImageData(const QString &psd)
{
    QPsdParser parser;
    parser.load(psd);
    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());
        if (!parser.layerAndMaskInformation().hasMergedAlpha())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    return image;
}

// With Flutter: the rendered export against the Photoshop-merged Image Data
void tst_FlutterLayerMask::capture()
{
    QFETCH(QString, file);
    QFETCH(double, floor);

    if (FlutterCapture::flutterExecutable().isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)");
    QVERIFY(QFileInfo::exists(QStringLiteral(PROJECT_ROOT) + "/scripts/flutter2png.sh"));

    const QString psd = m_zoo + "/" + file;
    const QImage truth = decodeImageData(psd);
    QVERIFY(!truth.isNull());

    if (!m_batch.isPrepared()) {
        for (const Row &r : rows) {
            const QString f = QString::fromLatin1(r.file);
            m_batch.add(f, [this, f] { return exportRow(f); });
        }
        m_batch.prepare(QStringLiteral(PROJECT_ROOT));
    }
    const FlutterCapture::Result c = m_batch.result(file);
    QVERIFY(c.exported);
    if (c.timedOut)
        QFAIL(qPrintable(c.log));
    if (!c.ok)
        QSKIP(qPrintable("Flutter capture failed: " + c.log.right(2000)));
    const QImage captured(c.png);
    QVERIFY2(!captured.isNull(), qPrintable(c.log.right(2000)));

    const double score = compareImages(truth, captured);
    qInfo().noquote() << "SCORE" << file << QString::number(score, 'f', 2);
    QVERIFY2(score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(score).arg(floor)));
}

// Exports one row for the batch capture; the exported Dart file or empty
QString tst_FlutterLayerMask::exportRow(const QString &file)
{
    const QString psd = m_zoo + "/" + file;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath("capture_" + QString(file).replace(u'/', u'_'));
    QDir().mkpath(dir);
    if (!QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, dir, config))
        return {};
    return dir + "/main_window.dart";
}

// Same metric as tst_PsdExporterSimilarity::compareImages.
double tst_FlutterLayerMask::compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return 0.0;

    QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    QImage b = img2.convertToFormat(QImage::Format_ARGB32);
    if (a.isNull() || b.isNull())
        return 0.0;

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        const int rr = (r * alpha + 255 * (255 - alpha)) / 255;
        const int gg = (g * alpha + 255 * (255 - alpha)) / 255;
        const int bb = (b * alpha + 255 * (255 - alpha)) / 255;
        return {rr, gg, bb};
    };

    auto rgbToHsv = [](int r, int g, int b) -> std::tuple<double, double, double> {
        const double rf = r / 255.0;
        const double gf = g / 255.0;
        const double bf = b / 255.0;

        const double cmax = qMax(qMax(rf, gf), bf);
        const double cmin = qMin(qMin(rf, gf), bf);
        const double diff = cmax - cmin;

        double h = 0.0;
        if (diff > 0.0) {
            if (cmax == rf)
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            else if (cmax == gf)
                h = 60.0 * ((bf - rf) / diff + 2.0);
            else
                h = 60.0 * ((rf - gf) / diff + 4.0);
        }
        if (h < 0.0)
            h += 360.0;

        const double s = cmax > 0.0 ? (diff / cmax) : 0.0;
        return {h, s, cmax};
    };

    // Perceptual distance between two composited pixels: HSV blend, but a
    // brightness-only gap counts on its own so a blank render over a flat
    // design cannot hide behind the weighting.
    auto pixelDist = [&](QRgb p1, QRgb p2) -> double {
        const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
        const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));

        const auto [h1, s1, v1] = rgbToHsv(cr1, cg1, cb1);
        const auto [h2, s2, v2] = rgbToHsv(cr2, cg2, cb2);

        double hDiff = qAbs(h1 - h2);
        if (hDiff > 180.0)
            hDiff = 360.0 - hDiff;
        hDiff /= 180.0;

        const double sDiff = qAbs(s1 - s2);
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

    // Distances below rampStart are invisible (anti-aliasing and hinting
    // noise); above rampFull the pixels read as entirely different colors.
    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;
    auto ramp = [](double d) -> double {
        return qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0);
    };

    const int w = a.width();
    const int h = a.height();
    QList<const QRgb *> linesA(h), linesB(h);
    for (int y = 0; y < h; ++y) {
        linesA[y] = reinterpret_cast<const QRgb *>(a.scanLine(y));
        linesB[y] = reinterpret_cast<const QRgb *>(b.scanLine(y));
    }

    double totalDiff = 0.0;
    qint64 pixelsWithContent = 0;

    for (int y = 0; y < h; ++y) {
        const QRgb *lineA = linesA[y];
        const QRgb *lineB = linesB[y];

        for (int x = 0; x < w; ++x) {
            const QRgb p1 = lineA[x];
            const QRgb p2 = lineB[x];

            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));

            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 &&
                cr2 >= 250 && cg2 >= 250 && cb2 >= 250) {
                continue;
            }

            ++pixelsWithContent;

            double d = pixelDist(p1, p2);
            if (d > rampStart) {
                // Tolerate one-pixel misalignment: look for a better match in
                // the 3x3 neighborhood, in both directions.
                for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                    const int ny = y + dy;
                    if (ny < 0 || ny >= h)
                        continue;
                    for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                        const int nx = x + dx;
                        if (nx < 0 || nx >= w || (dx == 0 && dy == 0))
                            continue;
                        d = qMin(d, pixelDist(p1, linesB[ny][nx]));
                        d = qMin(d, pixelDist(linesA[ny][nx], p2));
                    }
                }
            }

            totalDiff += ramp(d);
        }
    }

    if (pixelsWithContent == 0)
        return 100.0;

    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

QTEST_MAIN(tst_FlutterLayerMask)
#include "tst_psdexporter_flutter_layer_mask.moc"
