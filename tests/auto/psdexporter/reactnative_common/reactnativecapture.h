// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#pragma once

// Shared capture and scoring helper of the reactnative_* guard suites
// (header-only; this directory has no CMakeLists.txt on purpose).
//
//   toolchainAvailable(&reason)  - QSKIP reason when the render toolchain is missing
//   exportAndCapture(...)        - export a psd-zoo file with the ReactNative plugin
//                                  and render it with scripts/reactnative2png.sh
//   decodeImageData(psd)         - the Photoshop-merged Image Data (ground truth)
//   compareImages(a, b)          - the metric of tst_psdexporter_similarity
//   reportOnly()                 - QTPSD_REACTNATIVE_REPORT=1: print scores, do not fail
//
// The including target defines PSD_ZOO_DIR and REACTNATIVE_CAPTURE_SCRIPT.
// The toolchain is looked up like scripts/reactnative2png.sh does:
// $REACTNATIVE_CAPTURE_HOME, else $CONNECTED_DEPS_DIR/reactnative_capture,
// else <repo>/build/reactnative_capture, each with an env.sh.

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QProcessEnvironment>
#include <QtCore/QStandardPaths>
#include <QtGui/QImage>

#include <cmath>
#include <tuple>

namespace ReactNativeCapture {

inline bool reportOnly()
{
    return qEnvironmentVariableIntValue("QTPSD_REACTNATIVE_REPORT") != 0;
}

inline QString toolchainHome()
{
    const QString home = qEnvironmentVariable("REACTNATIVE_CAPTURE_HOME");
    if (!home.isEmpty())
        return home;
    const QString deps = qEnvironmentVariable("CONNECTED_DEPS_DIR");
    if (!deps.isEmpty())
        return deps + QStringLiteral("/reactnative_capture");
    return QStringLiteral(REACTNATIVE_SOURCE_DIR "/build/reactnative_capture");
}

// True when a capture can run; otherwise *reason says what is missing.
inline bool toolchainAvailable(QString *reason = nullptr)
{
    auto fail = [&](const QString &why) {
        if (reason)
            *reason = why;
        return false;
    };
    if (QStandardPaths::findExecutable(QStringLiteral("bash")).isEmpty())
        return fail(QStringLiteral("bash is not available to run scripts/reactnative2png.sh"));
    const QString script = qEnvironmentVariable("QTPSD_REACTNATIVE_CAPTURE_SCRIPT");
    if (script.isEmpty() && !QFileInfo::exists(QStringLiteral(REACTNATIVE_CAPTURE_SCRIPT)))
        return fail(QStringLiteral("scripts/reactnative2png.sh is missing"));
    if (script.isEmpty() && !QFileInfo::exists(toolchainHome() + QStringLiteral("/env.sh")))
        return fail(QStringLiteral("React Native capture toolchain is not installed (run tools/reactnative_capture/prepare.sh; looked for %1/env.sh)").arg(toolchainHome()));
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR "/fill/solid_color_fill.psd")))
        return fail(QStringLiteral("psd-zoo submodule is not checked out"));
    return true;
}

// The Photoshop-merged composite stored in the file (ground truth).
inline QImage decodeImageData(const QString &psd)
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

// Exports a psd-zoo file (relative path, e.g. "fill/solid_color_fill.psd") with
// the ReactNative plugin into workDir and captures it to workDir/capture.png.
// Returns the capture; on failure a null image and *error set.
inline QImage exportAndCapture(const QString &zooFile, const QString &workDir, QString *error = nullptr,
                               QString *exportDir = nullptr)
{
    auto fail = [&](const QString &why) {
        if (error)
            *error = why;
        return QImage();
    };
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        return fail(QStringLiteral("ReactNative exporter plugin is not available"));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + zooFile);
    if (model.rowCount() <= 0)
        return fail(QStringLiteral("cannot load ") + zooFile);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QString dir = workDir + u'/' + QString(zooFile).replace(u'/', u'_').remove(QStringLiteral(".psd"));
    if (!QDir().mkpath(dir))
        return fail(QStringLiteral("cannot create ") + dir);
    if (!QPsdExporterPlugin::plugin("ReactNative")->exportTo(&model, dir, config))
        return fail(QStringLiteral("ReactNative export failed for ") + zooFile);
    if (exportDir)
        *exportDir = dir;

    const QString png = dir + QStringLiteral("/capture.png");
    QString script = qEnvironmentVariable("QTPSD_REACTNATIVE_CAPTURE_SCRIPT");
    if (script.isEmpty())
        script = QStringLiteral(REACTNATIVE_CAPTURE_SCRIPT);
    QProcess process;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    if (!env.contains(QStringLiteral("TMPDIR")))
        env.insert(QStringLiteral("TMPDIR"), workDir);
    process.setProcessEnvironment(env);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(QStandardPaths::findExecutable(QStringLiteral("bash")), { script, dir, png });
    if (!process.waitForStarted())
        return fail(QStringLiteral("cannot start reactnative2png.sh"));
    // the first run may install the toolchain and build the fontconfig cache
    if (!process.waitForFinished(600000)) {
        process.kill();
        return fail(QStringLiteral("reactnative2png.sh timed out"));
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        return fail(QStringLiteral("reactnative2png.sh failed:\n") + QString::fromUtf8(process.readAll().right(4000)));
    const QImage captured(png);
    if (captured.isNull())
        return fail(QStringLiteral("no capture"));
    return captured;
}

// Same metric as tst_psdexporter_similarity::compareImages
inline double compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return 0.0;
    const QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    const QImage b = img2.convertToFormat(QImage::Format_ARGB32);

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        return { (r * alpha + 255 * (255 - alpha)) / 255,
                 (g * alpha + 255 * (255 - alpha)) / 255,
                 (b * alpha + 255 * (255 - alpha)) / 255 };
    };
    auto rgbToHsv = [](int r, int g, int b) -> std::tuple<double, double, double> {
        const double rf = r / 255.0, gf = g / 255.0, bf = b / 255.0;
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
        return { h, cmax > 0.0 ? diff / cmax : 0.0, cmax };
    };
    auto pixelDist = [&](QRgb p1, QRgb p2) -> double {
        const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
        const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
        const auto [h1, s1, v1] = rgbToHsv(cr1, cg1, cb1);
        const auto [h2, s2, v2] = rgbToHsv(cr2, cg2, cb2);
        double hDiff = qAbs(h1 - h2);
        if (hDiff > 180.0)
            hDiff = 360.0 - hDiff;
        hDiff /= 180.0;
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + qAbs(s1 - s2) * 0.3 + vDiff * 0.4, vDiff);
    };
    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;
    auto ramp = [](double d) { return qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0); };

    const int w = a.width();
    const int h = a.height();
    double totalDiff = 0.0;
    qint64 pixelsWithContent = 0;
    for (int y = 0; y < h; ++y) {
        const QRgb *lineA = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *lineB = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb p1 = lineA[x];
            const QRgb p2 = lineB[x];
            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 && cr2 >= 250 && cg2 >= 250 && cb2 >= 250)
                continue;
            ++pixelsWithContent;
            double d = pixelDist(p1, p2);
            for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                const int ny = y + dy;
                if (ny < 0 || ny >= h)
                    continue;
                const QRgb *nA = reinterpret_cast<const QRgb *>(a.constScanLine(ny));
                const QRgb *nB = reinterpret_cast<const QRgb *>(b.constScanLine(ny));
                for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                    const int nx = x + dx;
                    if (nx < 0 || nx >= w || (dx == 0 && dy == 0))
                        continue;
                    d = qMin(d, pixelDist(p1, nB[nx]));
                    d = qMin(d, pixelDist(nA[nx], p2));
                }
            }
            totalDiff += ramp(d);
        }
    }
    if (pixelsWithContent == 0)
        return 100.0;
    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

} // namespace ReactNativeCapture
