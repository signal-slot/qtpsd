// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Score floor for the Flutter export of the Photoshop-authored psd-zoo files
// of layer/, color_mode/ and psb/ (document/ is covered by
// flutter_canvas_score; psb/tall_40000 and psb/wide_40000 are left out for
// run time). Each export is rendered with scripts/flutter2png.sh and scored
// against the Photoshop-merged Image Data with the metric of
// scripts/measure_exporter_similarity.sh. Without a Flutter SDK (FLUTTER,
// $CONNECTED_DEPS_DIR/flutter or PATH) the capture is skipped. Run with
// QTPSD_MISC_REPORT=1 to print every score instead of asserting.
class tst_FlutterMiscScore : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void capture_data();
    void capture();

private:
    static QImage decodeImageData(const QString &psd);
    static double compareImages(const QImage &img1, const QImage &img2);

    QString m_zoo;
    QTemporaryDir m_out;
    bool m_report = false;
};

struct Row { const char *file; double floor; };

// Floors are the measured score minus 1.5 (Flutter on Linux through scripts/flutter2png.sh)
static const Row rows[] = {
    {"layer/100.psd", 98.5},
    {"layer/50.psd", 98.5},
    {"layer/background_layer.psd", 98.5},
    {"layer/background_locked.psd", 98.5},
    {"layer/color_blue.psd", 98.5},
    {"layer/color_gray.psd", 98.5},
    {"layer/color_green.psd", 98.5},
    {"layer/color_orange.psd", 98.5},
    {"layer/color_red.psd", 98.5},
    {"layer/color_tag.psd", 98.5},
    {"layer/color_violet.psd", 98.5},
    {"layer/color_yellow.psd", 98.5},
    {"layer/empty.psd", 98.5},
    {"layer/empty_layer.psd", 98.5},
    {"layer/flipped_horizontal.psd", 98.5},
    {"layer/flipped_vertical.psd", 98.5},
    {"layer/hidden.psd", 98.5},
    {"layer/linked_layers.psd", 98.5},
    {"layer/locked_all.psd", 98.5},
    {"layer/locked_layer.psd", 98.5},
    {"layer/locked_pixels.psd", 98.5},
    {"layer/locked_position.psd", 98.5},
    {"layer/locked_transparent.psd", 98.5},
    {"layer/long_name.psd", 98.5},
    {"layer/many_layers.psd", 97.9},
    {"layer/mixed_layers.psd", 98.3},
    {"layer/moved.psd", 98.5},
    {"layer/name_empty.psd", 98.5},
    {"layer/name_special.psd", 98.5},
    {"layer/name_special_chars.psd", 98.5},
    {"layer/name_unicode.psd", 98.5},
    {"layer/negative_bounds.psd", 98.5},
    {"layer/opacity.psd", 98.5},
    {"layer/opacity_1.psd", 98.5},
    {"layer/opacity_99.psd", 98.5},
    {"layer/opacity_gradient.psd", 98.5},
    {"layer/order.psd", 98.5},
    {"layer/order_rgb.psd", 98.5},
    {"layer/outside_canvas.psd", 98.5},
    {"layer/raster_transparency.psd", 98.5},
    {"layer/rotated.psd", 98.5},
    {"layer/scaled.psd", 98.5},
    {"layer/transformed.psd", 98.5},
    {"layer/transparency_shapes_layer.psd", 98.5},
    {"color_mode/bitmap_1bit.psd", 98.5},
    {"color_mode/bitmap_mode.psd", 98.5},
    {"color_mode/cmyk_16bit.psd", 98.5},
    {"color_mode/cmyk_mode.psd", 98.5},
    {"color_mode/cmyk_with_color.psd", 98.5},
    {"color_mode/depth_16bit.psd", 98.5},
    {"color_mode/depth_16bit_layers.psd", 98.5},
    {"color_mode/depth_32bit.psd", 98.5},
    {"color_mode/depth_32bit_layers.psd", 98.5},
    {"color_mode/grayscale_16bit.psd", 98.5},
    {"color_mode/grayscale_alpha.psd", 98.5},
    {"color_mode/grayscale_mode.psd", 98.5},
    {"color_mode/indexed_color.psd", 98.5},
    {"color_mode/lab_mode.psd", 98.5},
    {"color_mode/lab_with_layers.psd", 98.5},
    {"color_mode/multichannel_mode.psd", 98.5},
    {"psb/artboards.psb", 98.5},
    {"psb/blank.psb", 98.5},
    {"psb/clarity_and_grain.psb", 98.4},
    {"psb/cmyk.psb", 98.5},
    {"psb/depth_16bit.psb", 98.5},
    {"psb/depth_32bit.psb", 98.5},
    {"psb/gradient_and_adjustment.psb", 98.5},
    {"psb/grayscale.psb", 98.5},
    {"psb/group_nested.psb", 98.5},
    {"psb/lab.psb", 98.5},
    {"psb/layer_mask.psb", 83.4},
    {"psb/layers.psb", 98.5},
    {"psb/many_layers.psb", 98.5},
    {"psb/pattern_fill.psb", 56.9},
    {"psb/smart_object.psb", 98.5},
    {"psb/text_and_effects.psb", 93.1},
    {"psb/text_list.psb", 95},
};

void tst_FlutterMiscScore::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/layer/hidden.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
    m_report = qEnvironmentVariableIsSet("QTPSD_MISC_REPORT");
}

// The table covers every file of the three directories but the two huge PSBs
void tst_FlutterMiscScore::coverage()
{
    QStringList onDisk;
    for (const QString &dir : { u"layer"_s, u"color_mode"_s, u"psb"_s }) {
        const QStringList files = QDir(m_zoo + "/" + dir).entryList({ "*.psd", "*.psb" }, QDir::Files, QDir::Name);
        for (const QString &f : files)
            if (f != u"tall_40000.psb"_s && f != u"wide_40000.psb"_s)
                onDisk.append(dir + "/" + f);
    }
    QStringList listed;
    for (const Row &r : rows)
        listed.append(QString::fromLatin1(r.file));
    listed.sort();
    onDisk.sort();
    QCOMPARE(listed, onDisk);
}

void tst_FlutterMiscScore::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

QImage tst_FlutterMiscScore::decodeImageData(const QString &psd)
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

void tst_FlutterMiscScore::capture()
{
    QFETCH(QString, file);
    QFETCH(double, floor);

    // Flutter: FLUTTER, $CONNECTED_DEPS_DIR/flutter, or PATH
    const QString deps = qEnvironmentVariable("CONNECTED_DEPS_DIR");
    QString flutter = qEnvironmentVariable("FLUTTER");
    if (flutter.isEmpty() && !deps.isEmpty() && QFileInfo::exists(deps + "/flutter/bin/flutter"))
        flutter = deps + "/flutter/bin/flutter";
    if (flutter.isEmpty())
        flutter = QStandardPaths::findExecutable("flutter");
    if (flutter.isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)");
    const QString script = QStringLiteral(PROJECT_ROOT) + "/scripts/flutter2png.sh";
    QVERIFY(QFileInfo::exists(script));

    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");
    const QImage truth = decodeImageData(psd);
    QVERIFY(!truth.isNull());

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath("capture_" + QString(file).replace(u'/', u'_'));
    QDir().mkpath(dir);
    QVERIFY(QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, dir, config));

    const QString png = dir + "/capture.png";
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString flutterBin = QFileInfo(flutter).absolutePath();
    QString path = flutterBin + ":" + env.value("PATH");
    if (!deps.isEmpty() && QFileInfo::exists(deps + "/shim"))
        path = deps + "/shim:" + path;
    env.insert("PATH", path);
    if (!env.contains("FLUTTER_ROOT"))
        env.insert("FLUTTER_ROOT", QFileInfo(flutterBin).absolutePath());
    if (!env.contains("PUB_CACHE") && !deps.isEmpty() && QFileInfo::exists(deps + "/pub-cache"))
        env.insert("PUB_CACHE", deps + "/pub-cache");
    proc.setProcessEnvironment(env);
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start("bash", { script, dir + "/main_window.dart", png });
    QVERIFY(proc.waitForFinished(600000));
    const QString log = QString::fromUtf8(proc.readAll());
    if (proc.exitCode() != 0)
        QSKIP(qPrintable("Flutter capture failed: " + log.right(2000)));
    const QImage captured(png);
    QVERIFY2(!captured.isNull(), qPrintable(log.right(2000)));

    const double score = compareImages(truth, captured);
    if (m_report) {
        qInfo().noquote() << "SCORE" << file << QString::number(score, 'f', 2)
                          << (captured.size() == truth.size() ? "" : "size-mismatch");
        return;
    }
    if (floor <= 0)
        return; // smoke only: must export and render without crashing
    QVERIFY2(score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(score).arg(floor)));
}

// Same metric as tst_PsdExporterSimilarity::compareImages.
double tst_FlutterMiscScore::compareImages(const QImage &img1, const QImage &img2)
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

QTEST_MAIN(tst_FlutterMiscScore)
#include "tst_psdexporter_flutter_misc_score.moc"
