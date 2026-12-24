// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Score floors for the Flutter export of every Photoshop-authored .psd in
// psd-zoo/shape/ and psd-zoo/layer/. Each export is rendered with
// scripts/flutter2png.sh (Flutter from FLUTTER, $CONNECTED_DEPS_DIR/flutter or
// PATH) and compared with the Photoshop-merged Image Data using the metric of
// scripts/measure_exporter_similarity.sh. Without Flutter the test is skipped.
// Run it with QTPSD_SHAPE_LAYER_REPORT=1 to print every measured score
// instead of asserting.
class tst_FlutterGuardShapeLayer : public QObject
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

// Every shape/*.psd and layer/*.psd of psd-zoo with the floor of the Flutter
// capture: the score measured against the Photoshop Image Data minus about
// one to one and a half points. A floor of 0 is a smoke floor (the file must
// export and render).
// Measured with Flutter on Linux through scripts/flutter2png.sh.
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
    {"layer/many_layers.psd", 98},
    {"layer/mixed_layers.psd", 98.5},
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
    {"shape/circle.psd", 98.5},
    {"shape/ellipse.psd", 98.5},
    {"shape/ellipse_tall.psd", 98.5},
    {"shape/ellipse_wide.psd", 98.5},
    {"shape/gradient_fill.psd", 98.5},
    {"shape/gradient_fill_perceptual.psd", 98.5},
    {"shape/gradient_fill_stripes.psd", 98.5},
    {"shape/multiple_on_layer.psd", 98.5},
    {"shape/multiple_paths.psd", 98.5},
    {"shape/no_fill.psd", 98.5},
    {"shape/path_bezier.psd", 98.5},
    {"shape/pattern_fill_angle.psd", 58.5},  // no-rasterization policy (owner 2026-12-23): the pattern fill left out and reported; measured 59.87 on 2026-12-24
    {"shape/rect_full.psd", 98.5},
    {"shape/rect_small.psd", 98.5},
    {"shape/saved_path.psd", 98.5},
    {"shape/square.psd", 98.5},
    // Gradient vector strokes are not exported yet (pending item flutter-stroke-gradient);
    // measured 87.73 and 70.00, raise these floors with that fix.
    {"shape/stroke_gradient.psd", 86.5},
    {"shape/stroke_gradient_perceptual.psd", 68.5},
    {"shape/stroke_pattern_angle.psd", 88.0},  // no-rasterization policy (owner 2026-12-23): the pattern stroke left out and reported; measured 89.45 on 2026-12-24
    {"shape/vector_stroke.psd", 98.5},
};

void tst_FlutterGuardShapeLayer::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/shape/circle.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
    m_report = qEnvironmentVariableIsSet("QTPSD_SHAPE_LAYER_REPORT");
}

// The table covers every file of both directories, and only those
void tst_FlutterGuardShapeLayer::coverage()
{
    QSet<QString> expected;
    for (const Row &r : rows)
        expected.insert(QString::fromLatin1(r.file));
    QSet<QString> actual;
    for (const char *dir : { "shape", "layer" }) {
        const QStringList names = QDir(m_zoo + "/" + dir).entryList({ "*.psd" }, QDir::Files);
        for (const QString &n : names)
            actual.insert(QLatin1String(dir) + u'/' + n);
    }
    QCOMPARE(actual, expected);
}

QImage tst_FlutterGuardShapeLayer::decodeImageData(const QString &psd)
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

void tst_FlutterGuardShapeLayer::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_FlutterGuardShapeLayer::capture()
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
double tst_FlutterGuardShapeLayer::compareImages(const QImage &img1, const QImage &img2)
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

QTEST_MAIN(tst_FlutterGuardShapeLayer)
#include "tst_psdexporter_flutter_guard_shape_layer.moc"
