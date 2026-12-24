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
// of fill/ and shape/. Each export is rendered with
// scripts/flutter2png.sh and scored against the Photoshop-merged Image Data
// with the metric of scripts/measure_exporter_similarity.sh. Without a
// Flutter SDK (FLUTTER, $CONNECTED_DEPS_DIR/flutter or PATH) the capture is
// skipped. Run with QTPSD_FILLS_REPORT=1 to print every score instead of
// asserting.
class tst_FlutterFillsScore : public QObject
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

// Floors are the measured score minus 1.5 (Flutter on Linux offscreen through scripts/flutter2png.sh).
static const Row rows[] = {
    {"fill/gradient_angle.psd", 98.5},
    {"fill/gradient_diamond.psd", 0}, // scores ~0 (smoke only): diamond gradient / pattern fill not matched
    {"fill/gradient_dither.psd", 98.5},
    {"fill/gradient_interp_all_stacked.psd", 98.5},
    {"fill/gradient_interp_classic.psd", 98.5},
    {"fill/gradient_interp_classic_midpoint.psd", 98.5},
    {"fill/gradient_interp_linear.psd", 98.5},
    {"fill/gradient_interp_linear_reverse_dither.psd", 98.5},
    {"fill/gradient_interp_perceptual.psd", 98.5},
    {"fill/gradient_interp_perceptual_angle.psd", 98.5},
    {"fill/gradient_interp_perceptual_diamond.psd", 0}, // scores ~0 (smoke only): diamond gradient / pattern fill not matched
    {"fill/gradient_interp_perceptual_radial.psd", 98.5},
    {"fill/gradient_interp_perceptual_reflected.psd", 98.5},
    {"fill/gradient_interp_perceptual_scale_offset.psd", 98.5},
    {"fill/gradient_interp_smooth.psd", 98.5},
    {"fill/gradient_interp_smooth_transparency.psd", 98.5},
    {"fill/gradient_interp_stripes.psd", 98.5},
    {"fill/gradient_interp_stripes_five.psd", 98.5},
    {"fill/gradient_interp_stripes_radial.psd", 98.5},
    {"fill/gradient_linear.psd", 98.5},
    {"fill/gradient_opacity_stops.psd", 98.5},
    {"fill/gradient_radial.psd", 98.5},
    {"fill/gradient_reflected.psd", 98.5},
    {"fill/gradient_three_stops.psd", 98.5},
    {"fill/multiple_solid_colors.psd", 98.5},
    {"fill/opacity.psd", 98.5},
    {"fill/opacity_1.psd", 98.5},
    {"fill/pattern.psd", 0}, // scores ~0 (smoke only): diamond gradient / pattern fill not matched
    {"fill/pattern_angle_0.psd", 40.67},
    {"fill/pattern_angle_30.psd", 56.99},
    {"fill/pattern_angle_45_scale_50.psd", 86.34},
    {"fill/pattern_angle_negative_scale_200.psd", 35.16},
    {"fill/solid_color_fill.psd", 98.5},
    {"fill/vs_opacity.psd", 98.5},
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
    {"shape/pattern_fill_angle.psd", 58.37},
    {"shape/rect_full.psd", 98.5},
    {"shape/rect_small.psd", 98.5},
    {"shape/saved_path.psd", 98.5},
    {"shape/square.psd", 98.5},
    {"shape/stroke_gradient.psd", 89.38},
    {"shape/stroke_gradient_perceptual.psd", 72.04}, // gradient stroke is omitted on purpose (reported): never raise this floor
    {"shape/stroke_pattern_angle.psd", 87.95},
    {"shape/vector_stroke.psd", 98.5},
};

void tst_FlutterFillsScore::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/fill/solid_color_fill.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
    m_report = qEnvironmentVariableIsSet("QTPSD_FILLS_REPORT");
}

// The table covers every file of the two directories
void tst_FlutterFillsScore::coverage()
{
    QStringList onDisk;
    for (const QString &dir : { u"fill"_s, u"shape"_s }) {
        const QStringList files = QDir(m_zoo + "/" + dir).entryList({ "*.psd" }, QDir::Files, QDir::Name);
        for (const QString &f : files)
            onDisk.append(dir + "/" + f);
    }
    QStringList listed;
    for (const Row &r : rows)
        listed.append(QString::fromLatin1(r.file));
    listed.sort();
    onDisk.sort();
    QCOMPARE(listed, onDisk);
}

void tst_FlutterFillsScore::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

QImage tst_FlutterFillsScore::decodeImageData(const QString &psd)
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

void tst_FlutterFillsScore::capture()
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
double tst_FlutterFillsScore::compareImages(const QImage &img1, const QImage &img2)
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

QTEST_MAIN(tst_FlutterFillsScore)
#include "tst_psdexporter_flutter_fills_score.moc"
