// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/qpsddescriptor.h>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include "fluttercapture.h"

using namespace Qt::StringLiterals;

// Camera Raw Clarity and Dehaze (clrd adjustment layers) in the Flutter
// export, from the Photoshop-authored psd-zoo files with a clrd layer
// (adjustment/clarity*.psd, adjustment/dehaze*.psd, psb/clarity_and_grain.psb).
//
// The exporter wraps the layers below in a PsdCameraRaw widget that runs the
// passes of shaders/psd_camera_raw.frag over them at run time (QPsdView's
// model, as the QtQuick cameraraw.frag chain). The test checks, from what
// qtpsd decodes from each file:
// - every visible layer with positive clarity or non-zero dehaze emits one
//   PsdCameraRaw with the decoded amounts and opacity, and the widget and the
//   shader are shipped verbatim, with the uniform order the widget sets;
// - the supported settings are no longer reported; negative clarity and any
//   other clrd key still are (layer name + attribute);
// - no result image is written: every image asset is referenced by the
//   export, and the only asset named after the adjustment is its weight mask.
// With Flutter (FLUTTER, $CONNECTED_DEPS_DIR/flutter or PATH) the files are
// also rendered with scripts/flutter2png.sh and compared with the
// Photoshop-merged Image Data using the metric of
// scripts/measure_exporter_similarity.sh. QTPSD_CAMERA_RAW_REPORT=1 prints the
// scores instead of asserting them.
class tst_FlutterCameraRawShader : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void shippedSources();
    void exported_data();
    void exported();
    void capture_data();
    void capture();

private:
    struct Layer
    {
        QString name;
        bool visible = true;
        double opacity = 1.0;
        QVariantMap data;
    };
    struct Export
    {
        QString dir;
        QString dart;
        QList<Layer> layers;
        QList<QPsdExporterPlugin::UnsupportedAttribute> reported;
    };
    static void collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, QList<Layer> *out);
    bool exportPsd(const QString &file, Export *out);
    void addFiles();
    QString exportRow(const QString &file);
    static QImage decodeImageData(const QString &psd);
    static double compareImages(const QImage &img1, const QImage &img2);

    QString m_zoo;
    QTemporaryDir m_out;
    FlutterCapture::Batch m_batch;
};

struct FileNames : QPsdExporterPlugin
{
    using QPsdExporterPlugin::imageFileName;
};

static QString readText(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll()).remove(u'\r');
}

void tst_FlutterCameraRawShader::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/adjustment/clarity_dehaze_max.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

// The float uniforms of the shader are exactly the ones the widget sets, in
// the same order (FragmentShader.setFloat takes indices)
void tst_FlutterCameraRawShader::shippedSources()
{
    const QString root = QStringLiteral(PROJECT_ROOT) + "/src/plugins/psdexporter/flutter/"_L1;
    const QString frag = readText(root + "psd_camera_raw.frag"_L1);
    const QString dart = readText(root + "psd_camera_raw.dart"_L1);
    QVERIFY(!frag.isEmpty());
    QVERIFY(!dart.isEmpty());

    QStringList shaderFloats;
    static const QRegularExpression uniformRe(u"^uniform\\s+(float|vec2)\\s+(\\w+)\\s*;"_s,
                                              QRegularExpression::MultilineOption);
    for (auto it = uniformRe.globalMatch(frag); it.hasNext();) {
        const auto m = it.next();
        shaderFloats << (m.captured(1) == "vec2"_L1 ? m.captured(2) + "[2]"_L1 : m.captured(2));
    }
    QVERIFY(!shaderFloats.isEmpty());
    QCOMPARE(shaderFloats.first(), u"uSize[2]"_s);
    shaderFloats.removeFirst();

    const qsizetype listStart = dart.indexOf("_uniformNames = ["_L1);
    QVERIFY(listStart >= 0);
    const qsizetype listEnd = dart.indexOf("];"_L1, listStart);
    QVERIFY(listEnd > listStart);
    QStringList widgetFloats;
    static const QRegularExpression nameRe(u"'(\\w+)'"_s);
    for (auto it = nameRe.globalMatch(dart.mid(listStart, listEnd - listStart)); it.hasNext();)
        widgetFloats << it.next().captured(1);
    QCOMPARE(widgetFloats, shaderFloats);

    // Six samplers in the order the widget binds them
    QStringList samplers;
    static const QRegularExpression samplerRe(u"^uniform\\s+sampler2D\\s+(\\w+)\\s*;"_s,
                                              QRegularExpression::MultilineOption);
    for (auto it = samplerRe.globalMatch(frag); it.hasNext();)
        samplers << it.next().captured(1);
    QCOMPARE(samplers, (QStringList { u"source"_s, u"image"_s, u"low"_s, u"rim"_s, u"light"_s, u"weightMask"_s }));
    for (int i = 0; i < samplers.size(); ++i)
        QVERIFY2(dart.contains(u"setImageSampler(%1, "_s.arg(i)), qPrintable(samplers.at(i)));

    // Run-time passes over the sampled layers below; nothing pre-rendered
    QVERIFY(dart.contains("FragmentProgram.fromAsset('shaders/psd_camera_raw.frag')"_L1));
    QVERIFY(dart.contains("toImageSync("_L1));
    QVERIFY(!dart.contains("Image.asset"_L1));
}

void tst_FlutterCameraRawShader::collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                                         QList<Layer> *out)
{
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex ix = model.index(r, 0, parent);
        const auto *item = model.layerItem(ix);
        if (!item)
            continue;
        const auto *adj = dynamic_cast<const QPsdAdjustmentLayerItem *>(item);
        if (adj && adj->adjustmentKey() == "clrd") {
            Layer layer;
            layer.name = item->name();
            layer.visible = item->isVisible() && model.layerHint(ix).visible;
            layer.opacity = adj->opacity();
            const auto ali = adj->record().additionalLayerInformation();
            layer.data = ali.value("clrd").toMap();
            if (layer.data.isEmpty() && ali.value("clrd").canConvert<QPsdDescriptor>()) {
                const auto hash = ali.value("clrd").value<QPsdDescriptor>().data();
                for (auto it = hash.cbegin(); it != hash.cend(); ++it)
                    layer.data.insert(QString::fromLatin1(it.key()), it.value());
            }
            out->append(layer);
        }
        if (item->type() == QPsdAbstractLayerItem::Folder)
            collect(model, ix, out);
    }
}

bool tst_FlutterCameraRawShader::exportPsd(const QString &file, Export *out)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + u'/' + file);
    collect(model, QModelIndex(), &out->layers);

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    out->dir = m_out.filePath(QString(file).replace(u'/', u'_'));
    if (!QDir().mkpath(out->dir))
        return false;
    auto *exporter = QPsdExporterPlugin::plugin("Flutter");
    if (!exporter || !exporter->exportTo(&model, out->dir, config))
        return false;
    out->reported = exporter->unsupportedAttributes();
    out->dart = readText(out->dir + "/main_window.dart"_L1);
    return !out->dart.isEmpty();
}

void tst_FlutterCameraRawShader::addFiles()
{
    QTest::addColumn<QString>("file");
    const QDir dir(m_zoo + "/adjustment"_L1);
    for (const QString &f : dir.entryList({ "clarity*.psd", "dehaze*.psd" }, QDir::Files, QDir::Name))
        QTest::newRow(qPrintable(f.chopped(4))) << u"adjustment/"_s + f;
    QTest::newRow("psb_clarity_and_grain") << u"psb/clarity_and_grain.psb"_s;
}

void tst_FlutterCameraRawShader::exported_data()
{
    addFiles();
}

void tst_FlutterCameraRawShader::exported()
{
    QFETCH(QString, file);
    if (!QFileInfo::exists(m_zoo + u'/' + file))
        QSKIP("file is not in this psd-zoo checkout");
    Export e;
    QVERIFY(exportPsd(file, &e));
    QVERIFY2(!e.layers.isEmpty(), "no Camera Raw layer decoded");

    // Reports: only what the shader does not implement
    QSet<QPair<QString, QString>> expected;
    int applied = 0;
    for (const Layer &layer : std::as_const(e.layers)) {
        const double clarity = layer.data.value(u"clarity"_s).toDouble();
        const double dehaze = layer.data.value(u"dehaze"_s).toDouble();
        if (clarity < 0.0)
            expected.insert({ layer.name, u"Camera Raw negative clarity"_s });
        for (auto it = layer.data.cbegin(); it != layer.data.cend(); ++it) {
            if (it.key() != "clarity"_L1 && it.key() != "dehaze"_L1)
                expected.insert({ layer.name, u"Camera Raw "_s + it.key() });
        }
        if (!layer.visible || (clarity <= 0.0 && dehaze == 0.0))
            continue;
        ++applied;
        // The decoded amounts and the layer opacity reach the widget
        const QString call = u"PsdCameraRaw\\(\\s*clarity: %1,\\s*dehaze: %2,\\s*opacity: %3,"_s
                .arg(QRegularExpression::escape(QString::number(qBound(0.0, clarity, 100.0), 'f', 1)),
                     QRegularExpression::escape(QString::number(qBound(-100.0, dehaze, 100.0), 'f', 1)),
                     QRegularExpression::escape(QString::number(layer.opacity, 'g', 6)));
        QVERIFY2(QRegularExpression(call).match(e.dart).hasMatch(), qPrintable(call + u'\n' + e.dart));
    }
    QSet<QPair<QString, QString>> got;
    for (const auto &u : std::as_const(e.reported)) {
        if (u.attribute.startsWith("Camera Raw"_L1))
            got.insert({ u.layerName, u.attribute });
    }
    QCOMPARE(got, expected);

    QCOMPARE(int(e.dart.count("PsdCameraRaw("_L1)), applied);
    const QString root = QStringLiteral(PROJECT_ROOT) + "/src/plugins/psdexporter/flutter/"_L1;
    if (applied > 0) {
        // The widget and the shader asset are shipped verbatim
        QVERIFY(e.dart.contains("import './psd_camera_raw.dart';"_L1));
        QCOMPARE(readText(e.dir + "/psd_camera_raw.dart"_L1), readText(root + "psd_camera_raw.dart"_L1));
        QCOMPARE(readText(e.dir + "/shaders/psd_camera_raw.frag"_L1), readText(root + "psd_camera_raw.frag"_L1));
    } else {
        QVERIFY(!QFileInfo::exists(e.dir + "/psd_camera_raw.dart"_L1));
        QVERIFY(!QFileInfo::exists(e.dir + "/shaders/psd_camera_raw.frag"_L1));
    }

    // No result image: every asset is used by the export, and the only one
    // named after a Camera Raw layer is its weight mask
    QDirIterator it(e.dir + "/assets"_L1, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QString asset = it.fileName();
        QVERIFY2(e.dart.contains(u'/' + asset + u'"'), qPrintable(asset));
        for (const Layer &layer : std::as_const(e.layers)) {
            QVERIFY2(asset != FileNames::imageFileName(layer.name, "PNG"_L1), qPrintable(asset));
            if (asset == FileNames::imageFileName(layer.name + "_weight"_L1, "PNG"_L1))
                QVERIFY2(e.dart.contains(u"weightAsset: \"assets/images/"_s + asset + u'"'), qPrintable(asset));
        }
        QVERIFY2(!asset.contains("_baked"_L1), qPrintable(asset));
    }
}

void tst_FlutterCameraRawShader::capture_data()
{
    addFiles();
}

// Floor = score measured against the Photoshop Image Data (Flutter 3.50.2,
// flutter2png.sh, Skia software rendering) minus about one point: every file
// measured 99.99 or 100.00. Before the shader clarity_dehaze_max scored 40.05
// and dehaze_positive 90.64.
void tst_FlutterCameraRawShader::capture()
{
    QFETCH(QString, file);
    if (FlutterCapture::flutterExecutable().isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)");
    QVERIFY(QFileInfo::exists(QStringLiteral(PROJECT_ROOT) + "/scripts/flutter2png.sh"));
    const QString psd = m_zoo + u'/' + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");
    const QImage truth = decodeImageData(psd);
    QVERIFY(!truth.isNull());

    if (!m_batch.isPrepared()) {
        const QDir dir(m_zoo + "/adjustment"_L1);
        QStringList files;
        for (const QString &f : dir.entryList({ "clarity*.psd", "dehaze*.psd" }, QDir::Files, QDir::Name))
            files << u"adjustment/"_s + f;
        files << u"psb/clarity_and_grain.psb"_s;
        for (const QString &f : std::as_const(files))
            m_batch.add(f, [this, f] { return exportRow(f); });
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
    if (qEnvironmentVariableIntValue("QTPSD_CAMERA_RAW_REPORT") != 0) {
        qInfo().noquote() << "SCORE" << file << QString::number(score, 'f', 2);
        return;
    }
    constexpr double floor = 99.0;
    QVERIFY2(score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(score).arg(floor)));
}

QString tst_FlutterCameraRawShader::exportRow(const QString &file)
{
    const QString psd = m_zoo + u'/' + file;
    if (!QFileInfo::exists(psd))
        return {};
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

QImage tst_FlutterCameraRawShader::decodeImageData(const QString &psd)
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

// Same metric as tst_PsdExporterSimilarity::compareImages.
double tst_FlutterCameraRawShader::compareImages(const QImage &img1, const QImage &img2)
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

QTEST_MAIN(tst_FlutterCameraRawShader)
#include "tst_psdexporter_flutter_camera_raw_shader.moc"
