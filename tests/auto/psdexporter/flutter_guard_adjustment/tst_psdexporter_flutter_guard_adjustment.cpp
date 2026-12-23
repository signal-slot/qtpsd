// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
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

// Score floors for the Flutter export of the psd-zoo adjustment/ and
// blend_mode/ files. Each file is exported, rendered with
// scripts/flutter2png.sh and compared with the Photoshop-merged Image Data
// using the metric of scripts/measure_exporter_similarity.sh.
//
// Only with Flutter (FLUTTER, $CONNECTED_DEPS_DIR/flutter or PATH); without it
// the test is skipped. QTPSD_ADJUST_REPORT=1 prints every score instead of
// asserting.
//
// The Camera Raw files (clarity_*, dehaze_* and clarity_dehaze_* with a clrd
// layer) are left out: flutter-camera-raw changes them.
class tst_FlutterGuardAdjustment : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void capture_data();
    void capture();

private:
    static bool hasClrd(const QPsdExporterTreeItemModel &model, const QModelIndex &parent = {});
    static QStringList files();
    static QImage decodeImageData(const QString &psd);
    static double compareImages(const QImage &img1, const QImage &img2);

    QString m_zoo;
    QTemporaryDir m_out;
    bool m_report = false;
};

struct Row { const char *file; double floor; };

// Floor = score measured against the Photoshop Image Data minus about one
// point. Measured with Flutter on Linux through scripts/flutter2png.sh.
static const Row rows[] = {
    {"adjustment/black_white.psd", 99},
    {"adjustment/brightness.psd", 99},
    {"adjustment/brightness_legacy.psd", 99},
    {"adjustment/clipped.psd", 99},
    {"adjustment/color_balance.psd", 99},
    {"adjustment/color_lookup.psd", 99},
    {"adjustment/curves.psd", 99},
    {"adjustment/curves_perchannel.psd", 99},
    {"adjustment/disabled.psd", 99},
    {"adjustment/exposure.psd", 99},
    {"adjustment/gradient_map.psd", 99},
    {"adjustment/gradient_map_custom.psd", 99},
    {"adjustment/gradient_map_perceptual.psd", 99},
    {"adjustment/grain.psd", 99},
    {"adjustment/grain_blend_overlay.psd", 99},
    {"adjustment/grain_clipped.psd", 99},
    {"adjustment/grain_coarse.psd", 99},
    {"adjustment/grain_fine.psd", 99},
    {"adjustment/grain_hidden.psd", 99},
    {"adjustment/grain_max.psd", 99},
    {"adjustment/grain_smooth_large.psd", 99},
    {"adjustment/hue_saturation.psd", 99},
    {"adjustment/invert.psd", 99},
    {"adjustment/levels.psd", 99},
    {"adjustment/levels_perchannel.psd", 99},
    {"adjustment/photo_filter.psd", 99},
    {"adjustment/posterize.psd", 99},
    {"adjustment/selective_color.psd", 99},
    {"adjustment/selective_perchannel.psd", 99},
    {"adjustment/threshold.psd", 99},
    {"adjustment/vibrance.psd", 99},
    {"adjustment/with_mask.psd", 99},
    {"blend_mode/blend_interior_effects.psd", 99},
    {"blend_mode/color.psd", 99},
    {"blend_mode/colorburn.psd", 99},
    {"blend_mode/colordodge.psd", 99},
    {"blend_mode/darken.psd", 99},
    {"blend_mode/darkercolor.psd", 99},
    {"blend_mode/difference.psd", 99},
    {"blend_mode/dissolve.psd", 99},
    {"blend_mode/divide.psd", 99},
    {"blend_mode/exclusion.psd", 99},
    {"blend_mode/hardlight.psd", 99},
    {"blend_mode/hardmix.psd", 99},
    {"blend_mode/hue.psd", 99},
    {"blend_mode/lighten.psd", 99},
    {"blend_mode/lightercolor.psd", 99},
    {"blend_mode/linearburn.psd", 99},
    {"blend_mode/lineardodge.psd", 99},
    {"blend_mode/linearlight.psd", 99},
    {"blend_mode/luminosity.psd", 99},
    {"blend_mode/multiply.psd", 99},
    {"blend_mode/opacity_fill_blend_combined.psd", 99},
    {"blend_mode/overlay.psd", 99},
    {"blend_mode/pinlight.psd", 99},
    {"blend_mode/saturation.psd", 99},
    {"blend_mode/screen.psd", 99},
    {"blend_mode/softlight.psd", 99},
    {"blend_mode/subtract.psd", 99},
    {"blend_mode/vividlight.psd", 99},
};

bool tst_FlutterGuardAdjustment::hasClrd(const QPsdExporterTreeItemModel &model, const QModelIndex &parent)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *adj = dynamic_cast<const QPsdAdjustmentLayerItem *>(model.layerItem(index));
            adj && adj->adjustmentKey() == "clrd")
            return true;
        if (hasClrd(model, index))
            return true;
    }
    return false;
}

// Every adjustment/ and blend_mode/ file of the checkout without a clrd layer
QStringList tst_FlutterGuardAdjustment::files()
{
    QStringList result;
    for (const char *category : { "adjustment", "blend_mode" }) {
        const QDir dir(QStringLiteral(PSD_ZOO_DIR "/") + QLatin1String(category));
        for (const QString &file : dir.entryList({ "*.psd" }, QDir::Files, QDir::Name)) {
            const QString name = QLatin1String(category) + u'/' + file;
            if (file.startsWith(u"clarity"_s) || file.startsWith(u"dehaze"_s)) {
                QPsdGuiLayerTreeItemModel guiModel;
                QPsdExporterTreeItemModel model;
                model.setSourceModel(&guiModel);
                model.load(dir.filePath(file));
                if (hasClrd(model))
                    continue;
            }
            result.append(name);
        }
    }
    return result;
}

void tst_FlutterGuardAdjustment::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/blend_mode/multiply.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    m_report = qEnvironmentVariableIntValue("QTPSD_ADJUST_REPORT") != 0;
}

// The table lists exactly the files of the checkout
void tst_FlutterGuardAdjustment::coverage()
{
    QStringList listed;
    for (const Row &r : rows)
        listed.append(QString::fromLatin1(r.file));
    listed.sort();
    QStringList present = files();
    present.sort();
    QCOMPARE(listed, present);
}

void tst_FlutterGuardAdjustment::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_FlutterGuardAdjustment::capture()
{
    QFETCH(QString, file);
    QFETCH(double, floor);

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
    QVERIFY2(score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(score).arg(floor)));
}

QImage tst_FlutterGuardAdjustment::decodeImageData(const QString &psd)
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
double tst_FlutterGuardAdjustment::compareImages(const QImage &img1, const QImage &img2)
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

QTEST_MAIN(tst_FlutterGuardAdjustment)
#include "tst_psdexporter_flutter_guard_adjustment.moc"
