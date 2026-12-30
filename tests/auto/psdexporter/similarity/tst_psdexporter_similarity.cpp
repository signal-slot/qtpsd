// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QTextStream>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdParser>

#include <algorithm>
#include <cmath>
#include <tuple>

using namespace Qt::StringLiterals;

class tst_PsdExporterSimilarity : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void generateReport();

private:
    // Extra numbers of compareImages() for the detail TSV
    struct CompareStats {
        double strict = 0.0;         // the score without the 3x3 search
        double exact = 0.0;          // % of content pixels identical over white
        qint64 contentPixels = 0;    // pixels below 250 in either image
        bool compared = false;       // false: sizes differ or an image is null
    };

    struct Result {
        QString fileName;
        qint64 fileSize = 0;

        double similarityImageDataVsPsdView = 0.0;
        double similarityImageDataVsQtQuick = 0.0;
        double similarityImageDataVsSlint = 0.0;
        double similarityImageDataVsFlutter = 0.0;
        double similarityImageDataVsLvgl = 0.0;
        double similarityImageDataVsReactNative = 0.0;

        bool passedImageDataVsPsdView = false;
        bool passedImageDataVsQtQuick = false;
        bool passedImageDataVsSlint = false;
        bool passedImageDataVsFlutter = false;
        bool passedImageDataVsLvgl = false;
        bool passedImageDataVsReactNative = false;

        bool hasImageData = false;
        bool hasPsdView = false;
        bool hasQtQuick = false;
        bool hasSlint = false;
        bool hasFlutter = false;
        bool hasLvgl = false;
        bool hasReactNative = false;
        bool hasQtQuickSource = false;
        bool hasSlintSource = false;
        bool hasFlutterSource = false;
        bool hasLvglSource = false;
        bool hasReactNativeSource = false;

        // 0 = native elements, 1 = *_baked.* layer images (none expected),
        // 2 = whole document exported as the merged image
        int slintBakeState = 0;
        int flutterBakeState = 0;
        int lvglBakeState = 0;
        int reactNativeBakeState = 0;

        QString imageDataRel;
        QString psdViewRel;
        QString psdViewDiffRel;
        QString qtQuickRel;
        QString qtQuickDiffRel;
        QString slintRel;
        QString slintDiffRel;
        QString flutterRel;
        QString flutterDiffRel;
        QString lvglRel;
        QString lvglDiffRel;
        QString reactNativeRel;
        QString reactNativeDiffRel;
        // QPsdView details for QTPSD_SIMILARITY_DETAIL_TSV
        CompareStats psdViewStats;
        // Exporter scores without the 3x3 search, for QTPSD_SIMILARITY_STRICT_DIR
        CompareStats qtQuickStats;
        CompareStats slintStats;
        CompareStats flutterStats;
        CompareStats lvglStats;
        CompareStats reactNativeStats;
        int layerRecords = -1;     // -1 = not read
        bool noReference = false;  // the Image Data test left a <name>.noref marker
    };

    enum class Metric {
        ImageDataVsPsdView,
        ImageDataVsQtQuick,
        ImageDataVsSlint,
        ImageDataVsFlutter,
        ImageDataVsLvgl,
        // Opt-in (QTPSD_SIMILARITY_EXPORTERS=...,reactnative): its report column is
        // written only when requested, so the default report keeps its layout
        ImageDataVsReactNative,
    };

    QString findProjectRoot() const;
    QString sourcePathFor(const QString &sourceId) const;
    QString sourceRepositoryBaseUrl() const;
    QString findPsdExporterBin() const;
    QString findQmlCaptureScript() const;
    QString findSlintCaptureScript() const;
    QString findFlutterCaptureScript() const;
    QString findLvglCaptureScript() const;
    QString findReactNativeCaptureScript() const;

    QString formatFileSize(qint64 fileSize) const;
    double compareImages(const QImage &img1, const QImage &img2, CompareStats *stats = nullptr) const;
    void writeDetailTsv(const QList<Result> &results) const;
    void writeStrictTsvs(const QList<Result> &results) const;
    QImage createDiffImage(const QImage &img1, const QImage &img2) const;

    bool runProcess(const QString &program,
                    const QStringList &arguments,
                    const QString &workingDirectory,
                    int timeoutMs,
                    QString *errorMessage) const;

    bool exportPsd(const QString &psdPath,
                   const QString &type,
                   const QString &outDir,
                   QString *errorMessage) const;

    QImage renderQtQuick(const QString &qmlPath,
                         const QString &outPngPath,
                         QString *errorMessage) const;

    QImage renderSlint(const QString &slintPath,
                       const QString &outPngPath,
                       QString *errorMessage) const;
    QImage renderFlutter(const QString &dartPath,
                         const QString &outPngPath,
                         QString *errorMessage) const;
    QImage renderLvgl(const QString &lvglPath,
                      const QString &outPngPath,
                      QString *errorMessage) const;
    QImage renderReactNative(const QString &screenPath,
                             const QString &outPngPath,
                             QString *errorMessage) const;

    double metricSimilarity(const Result &result, Metric metric) const;
    bool metricPassed(const Result &result, Metric metric) const;
    QString metricTargetImage(const Result &result, Metric metric) const;
    QString metricDiffImage(const Result &result, Metric metric) const;
    QString metricStatus(const Result &result, Metric metric) const;
    bool metricSourceExists(const Result &result, Metric metric) const;
    bool metricOutputExists(const Result &result, Metric metric) const;

    void writeSection(QTextStream &stream,
                      const QList<Result> &results,
                      const QString &title,
                      Metric metric,
                      const QString &rightLabel) const;

    void writeReport(const QList<Result> &results) const;

    QString m_projectRoot;
    QString m_outputBaseDir;
    QString m_sourceId;
    QString m_psdRoot;
    QString m_reportPath;
    QString m_detailTsvPath;
    QString m_strictDir;

    QString m_psdExporterBin;
    QString m_qmlCaptureScript;
    QString m_slintCaptureScript;
    QString m_flutterCaptureScript;
    QString m_lvglCaptureScript;
    QString m_reactNativeCaptureScript;

    bool m_runExport = true;
    bool m_exportOnly = false;
    bool m_renderQtQuick = true;
    bool m_renderSlint = true;
    bool m_renderFlutter = true;
    bool m_renderLvgl = true;
    bool m_renderReactNative = false;
    int m_limit = 0;
};

QString tst_PsdExporterSimilarity::findProjectRoot() const
{
    QDir dir = QDir::current();
    while (!dir.exists("CMakeLists.txt") && dir.cdUp()) {
        // Keep going up.
    }
    return dir.absolutePath();
}

QString tst_PsdExporterSimilarity::sourcePathFor(const QString &sourceId) const
{
    if (sourceId == QStringLiteral("psd-zoo")) {
        return QFINDTESTDATA("../../3rdparty/psd-zoo/");
    }
    if (sourceId == QStringLiteral("ag-psd")) {
        return QFINDTESTDATA("../../3rdparty/ag-psd/test/");
    }
    if (sourceId == QStringLiteral("psd-tools")) {
        return QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/");
    }
    return QString();
}

QString tst_PsdExporterSimilarity::sourceRepositoryBaseUrl() const
{
    if (m_sourceId == QStringLiteral("psd-zoo")) {
        return QStringLiteral("https://github.com/signal-slot/psd-zoo/blob/master/");
    }
    QString fromEnv = qEnvironmentVariable("QTPSD_SIMILARITY_SOURCE_REPO");
    if (!fromEnv.isEmpty() && !fromEnv.endsWith('/')) {
        fromEnv += '/';
    }
    return fromEnv;
}

QString tst_PsdExporterSimilarity::findPsdExporterBin() const
{
    const QString fromEnv = qEnvironmentVariable("QTPSD_PSDEXPORTER_BIN");
    if (!fromEnv.isEmpty() && QFileInfo::exists(fromEnv)) {
        return fromEnv;
    }

    const QString fromPath = QStandardPaths::findExecutable("psdexporter");
    if (!fromPath.isEmpty()) {
        return fromPath;
    }

    const QStringList candidates = {
        m_projectRoot + "/build/Qt_6-Debug/bin/psdexporter",
        m_projectRoot + "/build/bin/psdexporter",
    };
    for (const auto &candidate : candidates) {
        if (QFileInfo::exists(candidate)) {
            return candidate;
        }
    }

    return QString();
}

QString tst_PsdExporterSimilarity::findQmlCaptureScript() const
{
    const QString fromEnv = qEnvironmentVariable("QTPSD_QML_CAPTURE_SCRIPT");
    if (!fromEnv.isEmpty() && QFileInfo::exists(fromEnv)) {
        return fromEnv;
    }

    const QString scriptPath = m_projectRoot + "/scripts/qml2png.sh";
    if (QFileInfo::exists(scriptPath)) {
        return scriptPath;
    }

    return QString();
}

QString tst_PsdExporterSimilarity::findSlintCaptureScript() const
{
    const QString fromEnv = qEnvironmentVariable("QTPSD_SLINT_CAPTURE_SCRIPT");
    if (!fromEnv.isEmpty() && QFileInfo::exists(fromEnv)) {
        return fromEnv;
    }

    const QString scriptPath = m_projectRoot + "/scripts/slint2png.sh";
    if (QFileInfo::exists(scriptPath)) {
        return scriptPath;
    }

    return QString();
}

QString tst_PsdExporterSimilarity::findFlutterCaptureScript() const
{
    const QString fromEnv = qEnvironmentVariable("QTPSD_FLUTTER_CAPTURE_SCRIPT");
    if (!fromEnv.isEmpty() && QFileInfo::exists(fromEnv)) {
        return fromEnv;
    }

    const QString scriptPath = m_projectRoot + "/scripts/flutter2png.sh";
    if (QFileInfo::exists(scriptPath)) {
        return scriptPath;
    }

    return QString();
}

QString tst_PsdExporterSimilarity::findLvglCaptureScript() const
{
    const QString fromEnv = qEnvironmentVariable("QTPSD_LVGL_CAPTURE_SCRIPT");
    if (!fromEnv.isEmpty() && QFileInfo::exists(fromEnv)) {
        return fromEnv;
    }

    const QString scriptPath = m_projectRoot + "/scripts/lvgl2png.sh";
    if (QFileInfo::exists(scriptPath)) {
        return scriptPath;
    }

    return QString();
}

QString tst_PsdExporterSimilarity::findReactNativeCaptureScript() const
{
    const QString fromEnv = qEnvironmentVariable("QTPSD_REACTNATIVE_CAPTURE_SCRIPT");
    if (!fromEnv.isEmpty() && QFileInfo::exists(fromEnv)) {
        return fromEnv;
    }

    const QString scriptPath = m_projectRoot + "/scripts/reactnative2png.sh";
    if (QFileInfo::exists(scriptPath)) {
        return scriptPath;
    }

    return QString();
}

QString tst_PsdExporterSimilarity::formatFileSize(qint64 fileSize) const
{
    if (fileSize < 1024) {
        return QString::number(fileSize) + QStringLiteral(" B");
    }
    if (fileSize < 1024 * 1024) {
        return QString::number(fileSize / 1024.0, 'f', 1) + QStringLiteral(" KB");
    }
    return QString::number(fileSize / (1024.0 * 1024.0), 'f', 1) + QStringLiteral(" MB");
}

double tst_PsdExporterSimilarity::compareImages(const QImage &img1, const QImage &img2, CompareStats *stats) const
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull()) {
        return 0.0;
    }

    QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    QImage b = img2.convertToFormat(QImage::Format_ARGB32);
    if (a.isNull() || b.isNull()) {
        return 0.0;
    }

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
            if (cmax == rf) {
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            } else if (cmax == gf) {
                h = 60.0 * ((bf - rf) / diff + 2.0);
            } else {
                h = 60.0 * ((rf - gf) / diff + 4.0);
            }
        }
        if (h < 0.0) {
            h += 360.0;
        }

        const double s = cmax > 0.0 ? (diff / cmax) : 0.0;
        const double v = cmax;
        return {h, s, v};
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
        if (hDiff > 180.0) {
            hDiff = 360.0 - hDiff;
        }
        hDiff /= 180.0;

        const double sDiff = qAbs(s1 - s2);
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

    // Distances below rampStart are invisible (anti-aliasing and hinting
    // noise); above rampFull the pixels read as entirely different colors.
    // In between, similarity degrades linearly instead of falling off a
    // hard threshold cliff, so slight tone shifts lose points gradually.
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
    double totalStrictDiff = 0.0; // without the 3x3 search
    qint64 exactPixels = 0;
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
            if (stats) {
                totalStrictDiff += ramp(d);
                if (cr1 == cr2 && cg1 == cg2 && cb1 == cb2)
                    ++exactPixels;
            }
            if (d > rampStart) {
                // Tolerate one-pixel misalignment (font hinting, rounding):
                // look for a better match in the 3x3 neighborhood, in both
                // directions so missing and extra content still count.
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

    if (stats) {
        stats->compared = true;
        stats->contentPixels = pixelsWithContent;
        stats->strict = pixelsWithContent == 0
            ? 100.0
            : 100.0 * (1.0 - totalStrictDiff / static_cast<double>(pixelsWithContent));
        stats->exact = pixelsWithContent == 0
            ? 100.0
            : 100.0 * static_cast<double>(exactPixels) / static_cast<double>(pixelsWithContent);
    }

    if (pixelsWithContent == 0) {
        return 100.0;
    }

    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

QImage tst_PsdExporterSimilarity::createDiffImage(const QImage &img1, const QImage &img2) const
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull()) {
        return QImage();
    }

    QImage diff(img1.size(), QImage::Format_ARGB32);
    diff.fill(Qt::transparent);

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        const int rr = (r * alpha + 255 * (255 - alpha)) / 255;
        const int gg = (g * alpha + 255 * (255 - alpha)) / 255;
        const int bb = (b * alpha + 255 * (255 - alpha)) / 255;
        return {rr, gg, bb};
    };

    for (int y = 0; y < diff.height(); ++y) {
        for (int x = 0; x < diff.width(); ++x) {
            const QRgb p1 = img1.pixel(x, y);
            const QRgb p2 = img2.pixel(x, y);

            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));

            const bool p1HasContent = (cr1 < 240 || cg1 < 240 || cb1 < 240);
            const bool p2HasContent = (cr2 < 240 || cg2 < 240 || cb2 < 240);

            if (p1HasContent && !p2HasContent) {
                diff.setPixel(x, y, qRgba(255, 0, 0, 255));
            } else if (!p1HasContent && p2HasContent) {
                diff.setPixel(x, y, qRgba(0, 0, 255, 255));
            } else if (p1HasContent && p2HasContent) {
                const int colorDiff = qAbs(cr1 - cr2) + qAbs(cg1 - cg2) + qAbs(cb1 - cb2);
                if (colorDiff > 30) {
                    diff.setPixel(x, y, qRgba(255, 255, 0, 255));
                } else {
                    diff.setPixel(x, y, qRgba(128, 128, 128, 255));
                }
            }
        }
    }

    return diff;
}

bool tst_PsdExporterSimilarity::runProcess(const QString &program,
                                           const QStringList &arguments,
                                           const QString &workingDirectory,
                                           int timeoutMs,
                                           QString *errorMessage) const
{
    QProcess process;
    process.setProgram(program);
    process.setArguments(arguments);
    if (!workingDirectory.isEmpty()) {
        process.setWorkingDirectory(workingDirectory);
    }

    process.start();
    if (!process.waitForStarted()) {
        if (errorMessage) {
            *errorMessage = QString("Failed to start process: %1").arg(program);
        }
        return false;
    }

    if (!process.waitForFinished(timeoutMs)) {
        process.kill();
        process.waitForFinished();
        if (errorMessage) {
            *errorMessage = QString("Process timeout: %1 %2")
                                .arg(program, arguments.join(' '));
        }
        return false;
    }

    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (errorMessage) {
            *errorMessage = QString("Command failed (%1):\nstdout:\n%2\nstderr:\n%3")
                                .arg(process.exitCode())
                                .arg(QString::fromUtf8(process.readAllStandardOutput()))
                                .arg(QString::fromUtf8(process.readAllStandardError()));
        }
        return false;
    }

    return true;
}

bool tst_PsdExporterSimilarity::exportPsd(const QString &psdPath,
                                          const QString &type,
                                          const QString &outDir,
                                          QString *errorMessage) const
{
    if (m_psdExporterBin.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("psdexporter binary is not found");
        }
        return false;
    }

    QDir exportDir(outDir);
    if (exportDir.exists()) {
        exportDir.removeRecursively();
    }
    QDir().mkpath(outDir);

    const QStringList args = {
        QStringLiteral("--input"),
        psdPath,
        QStringLiteral("--type"),
        type,
        QStringLiteral("--outdir"),
        outDir,
        QStringLiteral("--resolution"),
        QStringLiteral("original"),
    };

    return runProcess(m_psdExporterBin, args, QString(), 120000, errorMessage);
}

QImage tst_PsdExporterSimilarity::renderQtQuick(const QString &qmlPath,
                                                const QString &outPngPath,
                                                QString *errorMessage) const
{
    if (m_qmlCaptureScript.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("qml capture script is not found");
        }
        return QImage();
    }

    QDir().mkpath(QFileInfo(outPngPath).absolutePath());
    QFile::remove(outPngPath);

    if (!runProcess(m_qmlCaptureScript, {qmlPath, outPngPath}, QString(), 120000, errorMessage)) {
        return QImage();
    }

    QImage image(outPngPath);
    if (image.isNull() && errorMessage) {
        *errorMessage = QString("Failed to load captured QtQuick image: %1").arg(outPngPath);
    }
    return image;
}

QImage tst_PsdExporterSimilarity::renderSlint(const QString &slintPath,
                                              const QString &outPngPath,
                                              QString *errorMessage) const
{
    if (m_slintCaptureScript.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("slint capture script is not found");
        }
        return QImage();
    }

    QDir().mkpath(QFileInfo(outPngPath).absolutePath());
    QFile::remove(outPngPath);

    if (!runProcess(m_slintCaptureScript, {slintPath, outPngPath}, QString(), 120000, errorMessage)) {
        return QImage();
    }

    QImage image(outPngPath);
    if (image.isNull() && errorMessage) {
        *errorMessage = QString("Failed to load captured Slint image: %1").arg(outPngPath);
    }
    return image;
}

QImage tst_PsdExporterSimilarity::renderFlutter(const QString &dartPath,
                                                const QString &outPngPath,
                                                QString *errorMessage) const
{
    if (m_flutterCaptureScript.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("flutter capture script is not found");
        }
        return QImage();
    }

    QDir().mkpath(QFileInfo(outPngPath).absolutePath());
    QFile::remove(outPngPath);

    if (!runProcess(m_flutterCaptureScript, {dartPath, outPngPath}, QString(), 300000, errorMessage)) {
        return QImage();
    }

    QImage image(outPngPath);
    if (image.isNull() && errorMessage) {
        *errorMessage = QString("Failed to load captured Flutter image: %1").arg(outPngPath);
    }
    return image;
}

QImage tst_PsdExporterSimilarity::renderLvgl(const QString &lvglPath,
                                             const QString &outPngPath,
                                             QString *errorMessage) const
{
    if (m_lvglCaptureScript.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("lvgl capture script is not found");
        }
        return QImage();
    }

    QDir().mkpath(QFileInfo(outPngPath).absolutePath());
    QFile::remove(outPngPath);

    if (!runProcess(m_lvglCaptureScript, {lvglPath, outPngPath}, QString(), 120000, errorMessage)) {
        return QImage();
    }

    QImage image(outPngPath);
    if (image.isNull() && errorMessage) {
        *errorMessage = QString("Failed to load captured LVGL image: %1").arg(outPngPath);
    }
    return image;
}

QImage tst_PsdExporterSimilarity::renderReactNative(const QString &screenPath,
                                                    const QString &outPngPath,
                                                    QString *errorMessage) const
{
    if (m_reactNativeCaptureScript.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("react native capture script is not found");
        }
        return QImage();
    }

    QDir().mkpath(QFileInfo(outPngPath).absolutePath());
    QFile::remove(outPngPath);
    if (!runProcess(m_reactNativeCaptureScript, {screenPath, outPngPath}, QString(), 300000, errorMessage)) {
        return QImage();
    }

    QImage image(outPngPath);
    if (image.isNull() && errorMessage) {
        *errorMessage = QString("Failed to load captured React Native image: %1").arg(outPngPath);
    }
    return image;
}

double tst_PsdExporterSimilarity::metricSimilarity(const Result &result, Metric metric) const
{
    switch (metric) {
    case Metric::ImageDataVsPsdView:
        return result.similarityImageDataVsPsdView;
    case Metric::ImageDataVsQtQuick:
        return result.similarityImageDataVsQtQuick;
    case Metric::ImageDataVsSlint:
        return result.similarityImageDataVsSlint;
    case Metric::ImageDataVsFlutter:
        return result.similarityImageDataVsFlutter;
    case Metric::ImageDataVsLvgl:
        return result.similarityImageDataVsLvgl;
    case Metric::ImageDataVsReactNative:
        return result.similarityImageDataVsReactNative;
    }
    return 0.0;
}

bool tst_PsdExporterSimilarity::metricPassed(const Result &result, Metric metric) const
{
    switch (metric) {
    case Metric::ImageDataVsPsdView:
        return result.passedImageDataVsPsdView;
    case Metric::ImageDataVsQtQuick:
        return result.passedImageDataVsQtQuick;
    case Metric::ImageDataVsSlint:
        return result.passedImageDataVsSlint;
    case Metric::ImageDataVsFlutter:
        return result.passedImageDataVsFlutter;
    case Metric::ImageDataVsLvgl:
        return result.passedImageDataVsLvgl;
    case Metric::ImageDataVsReactNative:
        return result.passedImageDataVsReactNative;
    }
    return false;
}

QString tst_PsdExporterSimilarity::metricTargetImage(const Result &result, Metric metric) const
{
    switch (metric) {
    case Metric::ImageDataVsPsdView:
        return result.psdViewRel;
    case Metric::ImageDataVsQtQuick:
        return result.qtQuickRel;
    case Metric::ImageDataVsSlint:
        return result.slintRel;
    case Metric::ImageDataVsFlutter:
        return result.flutterRel;
    case Metric::ImageDataVsLvgl:
        return result.lvglRel;
    case Metric::ImageDataVsReactNative:
        return result.reactNativeRel;
    }
    return QString();
}

QString tst_PsdExporterSimilarity::metricDiffImage(const Result &result, Metric metric) const
{
    switch (metric) {
    case Metric::ImageDataVsPsdView:
        return result.psdViewDiffRel;
    case Metric::ImageDataVsQtQuick:
        return result.qtQuickDiffRel;
    case Metric::ImageDataVsSlint:
        return result.slintDiffRel;
    case Metric::ImageDataVsFlutter:
        return result.flutterDiffRel;
    case Metric::ImageDataVsLvgl:
        return result.lvglDiffRel;
    case Metric::ImageDataVsReactNative:
        return result.reactNativeDiffRel;
    }
    return QString();
}

QString tst_PsdExporterSimilarity::metricStatus(const Result &result, Metric metric) const
{
    const double similarity = metricSimilarity(result, metric);
    const bool passed = metricPassed(result, metric);

    if (!result.hasImageData || !metricSourceExists(result, metric)) {
        return QStringLiteral("MISSING");
    }
    if (!metricOutputExists(result, metric)) {
        return QStringLiteral("FAILED");
    }

    if (!passed) {
        return QStringLiteral("FAILED");
    }
    if (similarity >= 99.0) {
        return QStringLiteral("PERFECT");
    }
    if (similarity >= 90.0) {
        return QStringLiteral("GOOD");
    }
    return QStringLiteral("LOW");
}

bool tst_PsdExporterSimilarity::metricSourceExists(const Result &result, Metric metric) const
{
    switch (metric) {
    case Metric::ImageDataVsPsdView:
        return result.hasPsdView;
    case Metric::ImageDataVsQtQuick:
        return result.hasQtQuickSource;
    case Metric::ImageDataVsSlint:
        return result.hasSlintSource;
    case Metric::ImageDataVsFlutter:
        return result.hasFlutterSource;
    case Metric::ImageDataVsLvgl:
        return result.hasLvglSource;
    case Metric::ImageDataVsReactNative:
        return result.hasReactNativeSource;
    }
    return false;
}

bool tst_PsdExporterSimilarity::metricOutputExists(const Result &result, Metric metric) const
{
    switch (metric) {
    case Metric::ImageDataVsPsdView:
        return result.hasPsdView;
    case Metric::ImageDataVsQtQuick:
        return result.hasQtQuick;
    case Metric::ImageDataVsSlint:
        return result.hasSlint;
    case Metric::ImageDataVsFlutter:
        return result.hasFlutter;
    case Metric::ImageDataVsLvgl:
        return result.hasLvgl;
    case Metric::ImageDataVsReactNative:
        return result.hasReactNative;
    }
    return false;
}

void tst_PsdExporterSimilarity::writeSection(QTextStream &stream,
                                             const QList<Result> &results,
                                             const QString &title,
                                             Metric metric,
                                             const QString &rightLabel) const
{
    stream << "## " << title << "\n\n";
    stream << "| File | Size | Similarity | Status | Image Data | " << rightLabel << " | Difference |\n";
    stream << "|------|------|------------|--------|------------|" << QString("-").repeated(rightLabel.size() + 2) << "|------------|\n";

    auto encoded = [](QString path) {
        return path.replace(" ", "%20");
    };

    const QString sourceRepoBase = sourceRepositoryBaseUrl();

    for (const auto &result : results) {
        const QString relForLink = encoded(result.fileName);
        const QString sourceUrl =
            sourceRepoBase.isEmpty() ? QString() : sourceRepoBase + relForLink;
        const double similarity = metricSimilarity(result, metric);
        const QString status = metricStatus(result, metric);
        const QString targetRel = metricTargetImage(result, metric);
        const QString diffRel = metricDiffImage(result, metric);

        stream << "| ";
        if (sourceUrl.isEmpty()) {
            stream << result.fileName;
        } else {
            stream << "[" << result.fileName << "](" << sourceUrl << ")";
        }
        stream << " | " << formatFileSize(result.fileSize)
               << " | " << QString::number(similarity, 'f', 2) << "%"
               << " | " << status;

        if (!result.imageDataRel.isEmpty()) {
            const QString p = encoded(result.imageDataRel);
            stream << " | [<img src=\"" << p << "\" width=\"100\">](" << p << ")";
        } else {
            stream << " | ";
        }

        if (!targetRel.isEmpty()) {
            const QString p = encoded(targetRel);
            stream << " | [<img src=\"" << p << "\" width=\"100\">](" << p << ")";
        } else {
            stream << " | ";
        }

        if (!diffRel.isEmpty()) {
            const QString p = encoded(diffRel);
            stream << " | [<img src=\"" << p << "\" width=\"100\">](" << p << ")";
        } else {
            stream << " | ";
        }

        stream << " |\n";
    }

    stream << "\n";
}

void tst_PsdExporterSimilarity::writeReport(const QList<Result> &results) const
{
    QFile reportFile(m_reportPath);
    QVERIFY2(reportFile.open(QIODevice::WriteOnly | QIODevice::Text), qPrintable("Failed to open report file: " + m_reportPath));

    QTextStream stream(&reportFile);
    stream << "# QtPsd Similarity Test Results (" << m_sourceId << ")\n\n";

    auto accumulate = [&](Metric metric) {
        int total = 0;
        int passed = 0;
        double sum = 0.0;

        for (const auto &r : results) {
            if (!r.hasImageData || !metricSourceExists(r, metric)) {
                continue;
            }

            const bool hasOutput = metricOutputExists(r, metric);
            const double value = hasOutput ? metricSimilarity(r, metric) : 0.0;
            ++total;
            if (hasOutput && metricPassed(r, metric)) {
                ++passed;
            }
            sum += value;
        }

        const double avg = total > 0 ? sum / total : 0.0;
        return std::tuple<int, int, double>(total, passed, avg);
    };

    const auto [pvTotal, pvPassed, pvAvg] = accumulate(Metric::ImageDataVsPsdView);
    const auto [qtTotal, qtPassed, qtAvg] = accumulate(Metric::ImageDataVsQtQuick);
    const auto [slTotal, slPassed, slAvg] = accumulate(Metric::ImageDataVsSlint);
    const auto [flTotal, flPassed, flAvg] = accumulate(Metric::ImageDataVsFlutter);
    const auto [lvTotal, lvPassed, lvAvg] = accumulate(Metric::ImageDataVsLvgl);
    const auto [rnTotal, rnPassed, rnAvg] = accumulate(Metric::ImageDataVsReactNative);
    // The React Native column only exists when it was requested
    const bool rn = m_renderReactNative;
    auto rnCell = [&](const QString &cell) { return rn ? cell + QStringLiteral(" |") : QString(); };

    stream << "## Summary Statistics\n\n";
    stream << "| Metric | Image Data vs QPsdView | Image Data vs QtQuick Export | Image Data vs Slint Export | Image Data vs Flutter Export | Image Data vs LVGL Export |"
           << rnCell(QStringLiteral(" Image Data vs React Native Export")) << "\n";
    stream << "|--------|------------------------|------------------------------|----------------------------|------------------------------|---------------------------|"
           << (rn ? "-----------------------------------|" : "") << "\n";
    stream << "| Total Tests | " << pvTotal << " | " << qtTotal << " | " << slTotal << " | " << flTotal << " | " << lvTotal << " |"
           << rnCell(u' ' + QString::number(rnTotal)) << "\n";
    stream << "| Passed Tests (>50%) | " << pvPassed << " ("
           << QString::number(pvTotal > 0 ? 100.0 * pvPassed / pvTotal : 0.0, 'f', 1)
           << "%) | " << qtPassed << " ("
           << QString::number(qtTotal > 0 ? 100.0 * qtPassed / qtTotal : 0.0, 'f', 1)
           << "%) | " << slPassed << " ("
           << QString::number(slTotal > 0 ? 100.0 * slPassed / slTotal : 0.0, 'f', 1)
           << "%) | " << flPassed << " ("
           << QString::number(flTotal > 0 ? 100.0 * flPassed / flTotal : 0.0, 'f', 1)
           << "%) | " << lvPassed << " ("
           << QString::number(lvTotal > 0 ? 100.0 * lvPassed / lvTotal : 0.0, 'f', 1)
           << "%) |"
           << rnCell(QStringLiteral(" %1 (%2%)").arg(rnPassed).arg(QString::number(rnTotal > 0 ? 100.0 * rnPassed / rnTotal : 0.0, 'f', 1)))
           << "\n";
    stream << "| Average Similarity | "
           << QString::number(pvAvg, 'f', 2) << "% | "
           << QString::number(qtAvg, 'f', 2) << "% | "
           << QString::number(slAvg, 'f', 2) << "% | "
           << QString::number(flAvg, 'f', 2) << "% | "
           << QString::number(lvAvg, 'f', 2) << "% |"
           << rnCell(u' ' + QString::number(rnAvg, 'f', 2) + u'%') << "\n";

    // Transparency: how many documents hold merged-image or *_baked.* files
    int slPartial = 0, slBaked = 0, flPartial = 0, flBaked = 0, lvPartial = 0, lvBaked = 0, rnPartial = 0, rnBaked = 0;
    for (const auto &result : results) {
        slPartial += result.slintBakeState == 1;
        slBaked += result.slintBakeState == 2;
        flPartial += result.flutterBakeState == 1;
        flBaked += result.flutterBakeState == 2;
        lvPartial += result.lvglBakeState == 1;
        lvBaked += result.lvglBakeState == 2;
        rnPartial += result.reactNativeBakeState == 1;
        rnBaked += result.reactNativeBakeState == 2;
    }
    stream << "| Partially baked docs | - | - | " << slPartial << " | " << flPartial << " | " << lvPartial << " |"
           << rnCell(u' ' + QString::number(rnPartial)) << "\n";
    stream << "| Fully baked docs | - | - | " << slBaked << " | " << flBaked << " | " << lvBaked << " |"
           << rnCell(u' ' + QString::number(rnBaked)) << "\n\n";
    stream << "Exporters do not rasterize (bake to an image) what a target cannot express "
              "natively: the element is kept, and the unsupported attribute is left out and "
              "reported in `unsupported_attributes.txt` (see the [export policy](export_policy.md)). "
              "Scores are therefore lower than in reports made before this policy, "
              "and that is correct.\n\n";
    stream << "*baked* cells hold Photoshop's merged image as the whole document "
              "(`merged.png`). That is the allowed exception for a PSD without layers; "
              "the Slint, Flutter and LVGL exporters also write it when no layer produced "
              "an element. Their similarity does not measure native feature support. "
              "*partial* cells hold a `*_baked.*` image of single layers: no exporter should "
              "write one, so a non-zero count reveals a leftover fallback. "
              "QPsdView renders documents with adjustment layers or CMYK color from the "
              "merged composite by design.\n\n";

    auto encoded = [](QString path) {
        return path.replace(" ", "%20");
    };

    auto exportDirForMetric = [&](const Result &r, Metric metric) -> QString {
        const int dotPos = r.fileName.lastIndexOf('.');
        const QString relNoExt = dotPos >= 0 ? r.fileName.left(dotPos) : r.fileName;
        switch (metric) {
        case Metric::ImageDataVsQtQuick:
            return QString("exports/%1/%2/QtQuick").arg(m_sourceId, relNoExt);
        case Metric::ImageDataVsSlint:
            return QString("exports/%1/%2/Slint").arg(m_sourceId, relNoExt);
        case Metric::ImageDataVsFlutter:
            return QString("exports/%1/%2/Flutter").arg(m_sourceId, relNoExt);
        case Metric::ImageDataVsLvgl:
            return QString("exports/%1/%2/LVGL").arg(m_sourceId, relNoExt);
        case Metric::ImageDataVsReactNative:
            return QString("exports/%1/%2/ReactNative").arg(m_sourceId, relNoExt);
        case Metric::ImageDataVsPsdView:
            break;
        }
        return QString();
    };

    auto similarityCell = [&](const Result &r, Metric metric) {
        if (!r.hasImageData || !metricSourceExists(r, metric)) {
            return QStringLiteral("MISSING");
        }
        const QString exportDir = exportDirForMetric(r, metric);
        if (!metricOutputExists(r, metric)) {
            if (exportDir.isEmpty()) {
                return QStringLiteral("FAILED");
            }
            const QString path = encoded(exportDir);
            return QStringLiteral("[FAILED](%1/)").arg(path);
        }
        const QString value = QString::number(metricSimilarity(r, metric), 'f', 2) + QStringLiteral("%");
        int bake = 0;
        switch (metric) {
        case Metric::ImageDataVsSlint: bake = r.slintBakeState; break;
        case Metric::ImageDataVsFlutter: bake = r.flutterBakeState; break;
        case Metric::ImageDataVsLvgl: bake = r.lvglBakeState; break;
        case Metric::ImageDataVsReactNative: bake = r.reactNativeBakeState; break;
        default: break;
        }
        const QString suffix = bake == 2 ? QStringLiteral(" *baked*")
                             : bake == 1 ? QStringLiteral(" *partial*")
                                         : QString();
        if (exportDir.isEmpty()) {
            return value + suffix;
        }
        const QString path = encoded(exportDir);
        return QStringLiteral("[%1](%2/)%3").arg(value, path, suffix);
    };

    auto imageCell = [&](const QString &relPath, bool available) {
        if (!available || relPath.isEmpty()) {
            return QStringLiteral("-");
        }
        const QString path = encoded(relPath);
        return QStringLiteral("[<img src=\"%1\" width=\"140\">](%1)").arg(path);
    };

    const QString sourceRepoBase = sourceRepositoryBaseUrl();
    const QString tableHeader = rn
        ? QStringLiteral("| Image Data | QPsdView | QtQuick | Slint | Flutter | LVGL | React Native |\n"
                         "|---:|---:|---:|---:|---:|---:|---:|\n")
        : QStringLiteral("| Image Data | QPsdView | QtQuick | Slint | Flutter | LVGL |\n"
                         "|---:|---:|---:|---:|---:|---:|\n");

    QString currentCategory;
    bool firstCategory = true;

    for (const auto &result : results) {
        const int slashPos = result.fileName.indexOf('/');
        const QString category = slashPos >= 0 ? result.fileName.left(slashPos) : QStringLiteral("uncategorized");
        const QString displayName = slashPos >= 0 ? result.fileName.mid(slashPos + 1) : result.fileName;
        const QString relForLink = encoded(result.fileName);
        const QString sourceUrl =
            sourceRepoBase.isEmpty() ? QString() : sourceRepoBase + relForLink;

        if (category != currentCategory) {
            if (!firstCategory) {
                stream << "\n";
            }
            stream << "## " << category << "\n\n";
            stream << tableHeader;
            currentCategory = category;
            firstCategory = false;
        }

        stream << "| ";
        if (sourceUrl.isEmpty()) {
            stream << displayName;
        } else {
            stream << "[" << displayName << "](" << sourceUrl << ")";
        }
        stream << " | "
               << similarityCell(result, Metric::ImageDataVsPsdView) << " | "
               << similarityCell(result, Metric::ImageDataVsQtQuick) << " | "
               << similarityCell(result, Metric::ImageDataVsSlint) << " | "
               << similarityCell(result, Metric::ImageDataVsFlutter) << " | "
               << similarityCell(result, Metric::ImageDataVsLvgl) << " |"
               << rnCell(u' ' + similarityCell(result, Metric::ImageDataVsReactNative)) << "\n";
        stream << "| "
               << imageCell(result.imageDataRel, result.hasImageData) << " | "
               << imageCell(result.psdViewRel, result.hasPsdView) << " | "
               << imageCell(result.qtQuickRel, result.hasQtQuick) << " | "
               << imageCell(result.slintRel, result.hasSlint) << " | "
               << imageCell(result.flutterRel, result.hasFlutter) << " | "
               << imageCell(result.lvglRel, result.hasLvgl) << " |"
               << rnCell(u' ' + imageCell(result.reactNativeRel, result.hasReactNative)) << "\n";
    }
    stream << "\n";
}

void tst_PsdExporterSimilarity::initTestCase()
{
    m_projectRoot = findProjectRoot();
    m_sourceId = qEnvironmentVariable("QTPSD_SIMILARITY_SOURCE", "psd-zoo");
    m_psdRoot = sourcePathFor(m_sourceId);

    QVERIFY2(!m_psdRoot.isEmpty(), qPrintable("Unsupported source id: " + m_sourceId));
    QVERIFY2(QDir(m_psdRoot).exists(), qPrintable("Source path does not exist: " + m_psdRoot));

    QString outputPath = qEnvironmentVariable("QTPSD_SIMILARITY_OUTPUT_PATH");
    if (outputPath.isEmpty()) {
        // Default to the build tree; scripts/update_similarity_report.sh sets
        // QTPSD_SIMILARITY_OUTPUT_PATH to docs/ to refresh the committed report.
        outputPath = QDir::currentPath();
    }
    if (QDir::isRelativePath(outputPath)) {
        m_outputBaseDir = QDir(m_projectRoot).absoluteFilePath(outputPath);
    } else {
        m_outputBaseDir = outputPath;
    }

    m_reportPath = m_outputBaseDir + QString("/similarity_report_%1.md").arg(m_sourceId);

    // Per-file QPsdView details (strict score, exact matches, labels) for
    // scripts/measure_qpsdview_similarity.sh; written only when set
    m_detailTsvPath = qEnvironmentVariable("QTPSD_SIMILARITY_DETAIL_TSV");

    // Strict exporter scores for scripts/measure_exporter_similarity.sh; they
    // never appear in the Markdown report. Written only when set
    m_strictDir = qEnvironmentVariable("QTPSD_SIMILARITY_STRICT_DIR");

    m_runExport = qEnvironmentVariableIntValue("QTPSD_SIMILARITY_RUN_EXPORT") != 0;
    m_exportOnly = qEnvironmentVariableIntValue("QTPSD_SIMILARITY_EXPORT_ONLY") != 0;
    if (m_exportOnly) {
        m_runExport = true;
    }

    const QString exporterList = qEnvironmentVariable("QTPSD_SIMILARITY_EXPORTERS", "qtquick,slint,flutter,lvgl").toLower();
    m_renderQtQuick = exporterList.contains("qtquick");
    m_renderSlint = exporterList.contains("slint");
    m_renderFlutter = exporterList.contains("flutter");
    m_renderLvgl = exporterList.contains("lvgl");
    m_renderReactNative = exporterList.contains("reactnative");

    bool limitOk = false;
    const int limit = qEnvironmentVariable("QTPSD_SIMILARITY_LIMIT").toInt(&limitOk);
    m_limit = (limitOk && limit > 0) ? limit : 0;

    m_psdExporterBin = findPsdExporterBin();
    if ((m_renderQtQuick || m_renderSlint || m_renderFlutter || m_renderLvgl || m_renderReactNative) && m_runExport) {
        QVERIFY2(!m_psdExporterBin.isEmpty(), "psdexporter binary not found. Set QTPSD_PSDEXPORTER_BIN or add it to PATH.");
    }

    m_qmlCaptureScript = findQmlCaptureScript();
    if (m_renderQtQuick) {
        QVERIFY2(!m_qmlCaptureScript.isEmpty(),
                 "QML capture script not found. Expected scripts/qml2png.sh or set QTPSD_QML_CAPTURE_SCRIPT.");
    }

    m_slintCaptureScript = findSlintCaptureScript();
    if (m_renderSlint) {
        QVERIFY2(!m_slintCaptureScript.isEmpty(), "Slint capture script not found. Expected scripts/slint2png.sh or set QTPSD_SLINT_CAPTURE_SCRIPT.");
    }

    m_flutterCaptureScript = findFlutterCaptureScript();
    if (m_renderFlutter) {
        QVERIFY2(!m_flutterCaptureScript.isEmpty(), "Flutter capture script not found. Expected scripts/flutter2png.sh or set QTPSD_FLUTTER_CAPTURE_SCRIPT.");
    }

    m_lvglCaptureScript = findLvglCaptureScript();
    if (m_renderLvgl) {
        QVERIFY2(!m_lvglCaptureScript.isEmpty(), "LVGL capture script not found. Expected scripts/lvgl2png.sh or set QTPSD_LVGL_CAPTURE_SCRIPT.");
    }

    m_reactNativeCaptureScript = findReactNativeCaptureScript();
    if (m_renderReactNative) {
        QVERIFY2(!m_reactNativeCaptureScript.isEmpty(), "React Native capture script not found. Expected scripts/reactnative2png.sh or set QTPSD_REACTNATIVE_CAPTURE_SCRIPT.");
        QDir().mkpath(m_outputBaseDir + "/images/reactnative/" + m_sourceId);
    }

    QDir().mkpath(m_outputBaseDir + "/images/qtquick/" + m_sourceId);
    QDir().mkpath(m_outputBaseDir + "/images/slint/" + m_sourceId);
    QDir().mkpath(m_outputBaseDir + "/images/flutter/" + m_sourceId);
    QDir().mkpath(m_outputBaseDir + "/images/lvgl/" + m_sourceId);
    QDir().mkpath(m_outputBaseDir + "/exports/" + m_sourceId);

    qInfo() << "Source:" << m_sourceId;
    qInfo() << "PSD root:" << m_psdRoot;
    qInfo() << "Output directory:" << m_outputBaseDir;
    qInfo() << "Run export:" << m_runExport << "QtQuick:" << m_renderQtQuick << "Slint:" << m_renderSlint << "Flutter:" << m_renderFlutter
            << "LVGL:" << m_renderLvgl << "React Native:" << m_renderReactNative
            << "Export-only:" << m_exportOnly;
}

void tst_PsdExporterSimilarity::generateReport()
{
    QStringList psdFiles;
    QDirIterator it(m_psdRoot, QStringList() << "*.psd" << "*.psb", QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        psdFiles << it.next();
    }
    std::sort(psdFiles.begin(), psdFiles.end());

    if (m_limit > 0 && psdFiles.size() > m_limit) {
        psdFiles = psdFiles.mid(0, m_limit);
    }

    QList<Result> results;
    results.reserve(psdFiles.size());

    for (const auto &psdPath : psdFiles) {
        const QFileInfo psdInfo(psdPath);
        const QString relPsdPath = QDir(m_psdRoot).relativeFilePath(psdInfo.absoluteFilePath());
        const QString relNoExt = relPsdPath.left(relPsdPath.lastIndexOf('.'));

        Result result;
        result.fileName = relPsdPath;
        result.fileSize = psdInfo.size();

        const QString imageDataRel = "images/imagedata/" + m_sourceId + "/" + relNoExt + ".png";
        const QString psdViewRel = "images/psdview/" + m_sourceId + "/" + relNoExt + ".png";
        const QString psdViewDiffRel = "images/psdview/" + m_sourceId + "/" + relNoExt + "_diff.png";
        const QString qtQuickRel = "images/qtquick/" + m_sourceId + "/" + relNoExt + ".png";
        const QString qtQuickDiffRel = "images/qtquick/" + m_sourceId + "/" + relNoExt + "_diff.png";
        const QString slintRel = "images/slint/" + m_sourceId + "/" + relNoExt + ".png";
        const QString slintDiffRel = "images/slint/" + m_sourceId + "/" + relNoExt + "_diff.png";
        const QString flutterRel = "images/flutter/" + m_sourceId + "/" + relNoExt + ".png";
        const QString flutterDiffRel = "images/flutter/" + m_sourceId + "/" + relNoExt + "_diff.png";
        const QString lvglRel = "images/lvgl/" + m_sourceId + "/" + relNoExt + ".png";
        const QString lvglDiffRel = "images/lvgl/" + m_sourceId + "/" + relNoExt + "_diff.png";
        const QString reactNativeRel = "images/reactnative/" + m_sourceId + "/" + relNoExt + ".png";
        const QString reactNativeDiffRel = "images/reactnative/" + m_sourceId + "/" + relNoExt + "_diff.png";

        result.imageDataRel = imageDataRel;
        result.psdViewRel = psdViewRel;
        result.psdViewDiffRel = psdViewDiffRel;
        result.qtQuickRel = qtQuickRel;
        result.qtQuickDiffRel = qtQuickDiffRel;
        result.slintRel = slintRel;
        result.slintDiffRel = slintDiffRel;
        result.flutterRel = flutterRel;
        result.flutterDiffRel = flutterDiffRel;
        result.lvglRel = lvglRel;
        result.lvglDiffRel = lvglDiffRel;
        result.reactNativeRel = reactNativeRel;
        result.reactNativeDiffRel = reactNativeDiffRel;

        const QString imageDataAbs = m_outputBaseDir + "/" + imageDataRel;
        const QString psdViewAbs = m_outputBaseDir + "/" + psdViewRel;
        const QString psdViewDiffAbs = m_outputBaseDir + "/" + psdViewDiffRel;
        const QString qtQuickAbs = m_outputBaseDir + "/" + qtQuickRel;
        const QString qtQuickDiffAbs = m_outputBaseDir + "/" + qtQuickDiffRel;
        const QString slintAbs = m_outputBaseDir + "/" + slintRel;
        const QString slintDiffAbs = m_outputBaseDir + "/" + slintDiffRel;
        const QString flutterAbs = m_outputBaseDir + "/" + flutterRel;
        const QString flutterDiffAbs = m_outputBaseDir + "/" + flutterDiffRel;
        const QString lvglAbs = m_outputBaseDir + "/" + lvglRel;
        const QString lvglDiffAbs = m_outputBaseDir + "/" + lvglDiffRel;
        const QString reactNativeAbs = m_outputBaseDir + "/" + reactNativeRel;
        const QString reactNativeDiffAbs = m_outputBaseDir + "/" + reactNativeDiffRel;
        const QString qtQuickSourceAbs = m_outputBaseDir + "/exports/" + m_sourceId + "/" + relNoExt + "/QtQuick/MainWindow.ui.qml";
        const QString slintSourceAbs = m_outputBaseDir + "/exports/" + m_sourceId + "/" + relNoExt + "/Slint/MainWindow.slint";
        const QString flutterSourceAbs = m_outputBaseDir + "/exports/" + m_sourceId + "/" + relNoExt + "/Flutter/main_window.dart";
        const QString lvglSourceAbs = m_outputBaseDir + "/exports/" + m_sourceId + "/" + relNoExt + "/LVGL/main_screen.c";
        const QString reactNativeSourceAbs = m_outputBaseDir + "/exports/" + m_sourceId + "/" + relNoExt + "/ReactNative/components/MainScreen.tsx";

        result.hasQtQuickSource = QFileInfo::exists(qtQuickSourceAbs);
        result.hasSlintSource = QFileInfo::exists(slintSourceAbs);
        result.hasFlutterSource = QFileInfo::exists(flutterSourceAbs);
        result.hasLvglSource = QFileInfo::exists(lvglSourceAbs);
        result.hasReactNativeSource = QFileInfo::exists(reactNativeSourceAbs);

        // Classify whether the export holds merged-image or *_baked.* files
        auto bakeState = [&](const QString &exporterDir, const QString &imagesSub) -> int {
            const QString imagesDir = m_outputBaseDir + "/exports/" + m_sourceId + "/"
                + relNoExt + "/" + exporterDir + "/" + imagesSub;
            if (QFileInfo::exists(imagesDir + "/merged.png"))
                return 2;
            if (!QDir(imagesDir).entryList({QStringLiteral("*_baked.*")}, QDir::Files).isEmpty())
                return 1;
            return 0;
        };
        result.slintBakeState = bakeState(QStringLiteral("Slint"), QStringLiteral("images"));
        result.flutterBakeState = bakeState(QStringLiteral("Flutter"), QStringLiteral("assets/images"));
        result.lvglBakeState = bakeState(QStringLiteral("LVGL"), QStringLiteral("images"));
        result.reactNativeBakeState = bakeState(QStringLiteral("ReactNative"), QStringLiteral("assets/images"));

        QImage imageDataImage(imageDataAbs);
        QImage psdViewImage(psdViewAbs);
        if (!m_exportOnly) {
            result.hasImageData = !imageDataImage.isNull();
            result.hasPsdView = !psdViewImage.isNull();

            if (!m_detailTsvPath.isEmpty()) {
                result.noReference = QFileInfo::exists(m_outputBaseDir + "/images/imagedata/" + m_sourceId + "/" + relNoExt + ".noref");
                QPsdParser parser;
                parser.load(psdPath);
                result.layerRecords = parser.layerAndMaskInformation().layerInfo().records().size();
            }
            if (result.hasImageData && result.hasPsdView && imageDataImage.size() == psdViewImage.size()) {
                result.similarityImageDataVsPsdView = compareImages(imageDataImage, psdViewImage,
                                                                    m_detailTsvPath.isEmpty() ? nullptr : &result.psdViewStats);
                result.passedImageDataVsPsdView = result.similarityImageDataVsPsdView > 50.0;
                QDir().mkpath(QFileInfo(psdViewDiffAbs).absolutePath());
                createDiffImage(imageDataImage, psdViewImage).save(psdViewDiffAbs);
            }
        }

        if (m_renderQtQuick) {
            QImage qtQuickImage;

            if (m_runExport) {
                const QString exportDir = m_outputBaseDir + "/exports/" + m_sourceId + "/" + relNoExt + "/QtQuick";
                QString errorMessage;
                if (!exportPsd(psdPath, QStringLiteral("QtQuick"), exportDir, &errorMessage)) {
                    qWarning().noquote() << "QtQuick export failed:" << relPsdPath << "\n" << errorMessage;
                } else {
                    const QString qmlPath = exportDir + "/MainWindow.ui.qml";
                    result.hasQtQuickSource = QFileInfo::exists(qmlPath);
                    if (QFileInfo::exists(qmlPath)) {
                        qtQuickImage = renderQtQuick(qmlPath, qtQuickAbs, &errorMessage);
                        if (qtQuickImage.isNull()) {
                            qWarning().noquote() << "QtQuick render failed:" << relPsdPath << "\n" << errorMessage;
                        }
                    } else {
                        qWarning() << "QtQuick output is missing MainWindow.ui.qml:" << relPsdPath;
                    }
                }

                if (!qtQuickImage.isNull()) {
                    // renderQtQuick already writes the file; keep this for local copy consistency.
                    qtQuickImage.save(qtQuickAbs);
                }
            } else {
                qtQuickImage.load(qtQuickAbs);
            }

            if (qtQuickImage.isNull()) {
                qtQuickImage.load(qtQuickAbs);
            }

            result.hasQtQuick = !qtQuickImage.isNull();
            if (!m_exportOnly && result.hasImageData && result.hasQtQuick && imageDataImage.size() == qtQuickImage.size()) {
                result.similarityImageDataVsQtQuick = compareImages(imageDataImage, qtQuickImage, &result.qtQuickStats);
                result.passedImageDataVsQtQuick = result.similarityImageDataVsQtQuick > 50.0;
                QDir().mkpath(QFileInfo(qtQuickDiffAbs).absolutePath());
                createDiffImage(imageDataImage, qtQuickImage).save(qtQuickDiffAbs);
            }
        }

        if (m_renderSlint) {
            QImage slintImage;

            if (m_runExport) {
                const QString exportDir = m_outputBaseDir + "/exports/" + m_sourceId + "/" + relNoExt + "/Slint";
                QString errorMessage;
                if (!exportPsd(psdPath, QStringLiteral("Slint"), exportDir, &errorMessage)) {
                    qWarning().noquote() << "Slint export failed:" << relPsdPath << "\n" << errorMessage;
                } else {
                    const QString slintPath = exportDir + "/MainWindow.slint";
                    result.hasSlintSource = QFileInfo::exists(slintPath);
                    if (QFileInfo::exists(slintPath)) {
                        slintImage = renderSlint(slintPath, slintAbs, &errorMessage);
                        if (slintImage.isNull()) {
                            qWarning().noquote() << "Slint render failed:" << relPsdPath << "\n" << errorMessage;
                        }
                    } else {
                        qWarning() << "Slint output is missing MainWindow.slint:" << relPsdPath;
                    }
                }
            } else {
                slintImage.load(slintAbs);
            }

            if (slintImage.isNull()) {
                slintImage.load(slintAbs);
            }

            result.hasSlint = !slintImage.isNull();
            if (!m_exportOnly && result.hasImageData && result.hasSlint && imageDataImage.size() == slintImage.size()) {
                result.similarityImageDataVsSlint = compareImages(imageDataImage, slintImage, &result.slintStats);
                result.passedImageDataVsSlint = result.similarityImageDataVsSlint > 50.0;
                QDir().mkpath(QFileInfo(slintDiffAbs).absolutePath());
                createDiffImage(imageDataImage, slintImage).save(slintDiffAbs);
            }
        }

        if (m_renderFlutter) {
            QImage flutterImage;

            if (m_runExport) {
                const QString exportDir = m_outputBaseDir + "/exports/" + m_sourceId + "/" + relNoExt + "/Flutter";
                QString errorMessage;
                if (!exportPsd(psdPath, QStringLiteral("Flutter"), exportDir, &errorMessage)) {
                    qWarning().noquote() << "Flutter export failed:" << relPsdPath << "\n" << errorMessage;
                } else {
                    const QString dartPath = exportDir + "/main_window.dart";
                    result.hasFlutterSource = QFileInfo::exists(dartPath);
                    if (QFileInfo::exists(dartPath)) {
                        flutterImage = renderFlutter(dartPath, flutterAbs, &errorMessage);
                        if (flutterImage.isNull()) {
                            qWarning().noquote() << "Flutter render failed:" << relPsdPath << "\n" << errorMessage;
                        }
                    } else {
                        qWarning() << "Flutter output is missing main_window.dart:" << relPsdPath;
                    }
                }
            } else {
                flutterImage.load(flutterAbs);
            }

            if (flutterImage.isNull()) {
                flutterImage.load(flutterAbs);
            }

            result.hasFlutter = !flutterImage.isNull();
            if (!m_exportOnly && result.hasImageData && result.hasFlutter && imageDataImage.size() == flutterImage.size()) {
                result.similarityImageDataVsFlutter = compareImages(imageDataImage, flutterImage, &result.flutterStats);
                result.passedImageDataVsFlutter = result.similarityImageDataVsFlutter > 50.0;
                QDir().mkpath(QFileInfo(flutterDiffAbs).absolutePath());
                createDiffImage(imageDataImage, flutterImage).save(flutterDiffAbs);
            }
        }

        if (m_renderLvgl) {
            QImage lvglImage;

            if (m_runExport) {
                const QString exportDir = m_outputBaseDir + "/exports/" + m_sourceId + "/" + relNoExt + "/LVGL";
                QString errorMessage;
                if (!exportPsd(psdPath, QStringLiteral("LVGL"), exportDir, &errorMessage)) {
                    qWarning().noquote() << "LVGL export failed:" << relPsdPath << "\n" << errorMessage;
                } else {
                    const QString lvglPath = exportDir + "/main_screen.c";
                    result.hasLvglSource = QFileInfo::exists(lvglPath);
                    if (QFileInfo::exists(lvglPath)) {
                        lvglImage = renderLvgl(lvglPath, lvglAbs, &errorMessage);
                        if (lvglImage.isNull()) {
                            qWarning().noquote() << "LVGL render failed:" << relPsdPath << "\n" << errorMessage;
                        }
                    } else {
                        qWarning() << "LVGL output is missing main_screen.c:" << relPsdPath;
                    }
                }
            } else {
                lvglImage.load(lvglAbs);
            }

            if (lvglImage.isNull()) {
                lvglImage.load(lvglAbs);
            }

            result.hasLvgl = !lvglImage.isNull();
            if (!m_exportOnly && result.hasImageData && result.hasLvgl && imageDataImage.size() == lvglImage.size()) {
                result.similarityImageDataVsLvgl = compareImages(imageDataImage, lvglImage, &result.lvglStats);
                result.passedImageDataVsLvgl = result.similarityImageDataVsLvgl > 50.0;
                QDir().mkpath(QFileInfo(lvglDiffAbs).absolutePath());
                createDiffImage(imageDataImage, lvglImage).save(lvglDiffAbs);
            }
        }

        if (m_renderReactNative) {
            QImage reactNativeImage;

            if (m_runExport) {
                const QString exportDir = m_outputBaseDir + "/exports/" + m_sourceId + "/" + relNoExt + "/ReactNative";
                QString errorMessage;
                if (!exportPsd(psdPath, QStringLiteral("ReactNative"), exportDir, &errorMessage)) {
                    qWarning().noquote() << "React Native export failed:" << relPsdPath << "\n" << errorMessage;
                } else {
                    const QString screenPath = exportDir + "/components/MainScreen.tsx";
                    result.hasReactNativeSource = QFileInfo::exists(screenPath);
                    if (result.hasReactNativeSource) {
                        reactNativeImage = renderReactNative(screenPath, reactNativeAbs, &errorMessage);
                        if (reactNativeImage.isNull()) {
                            qWarning().noquote() << "React Native render failed:" << relPsdPath << "\n" << errorMessage;
                        }
                    } else {
                        qWarning() << "React Native output is missing components/MainScreen.tsx:" << relPsdPath;
                    }
                }
            }

            if (reactNativeImage.isNull()) {
                reactNativeImage.load(reactNativeAbs);
            }

            result.hasReactNative = !reactNativeImage.isNull();
            if (!m_exportOnly && result.hasImageData && result.hasReactNative && imageDataImage.size() == reactNativeImage.size()) {
                result.similarityImageDataVsReactNative = compareImages(imageDataImage, reactNativeImage, &result.reactNativeStats);
                result.passedImageDataVsReactNative = result.similarityImageDataVsReactNative > 50.0;
                QDir().mkpath(QFileInfo(reactNativeDiffAbs).absolutePath());
                createDiffImage(imageDataImage, reactNativeImage).save(reactNativeDiffAbs);
            }
        }

        results.append(result);
    }

    if (m_exportOnly) {
        qInfo() << "Export-only mode finished. Captures were updated in" << (m_outputBaseDir + "/images");
        return;
    }

    writeReport(results);
    qInfo() << "Similarity report written to" << m_reportPath;
    if (!m_strictDir.isEmpty()) {
        writeStrictTsvs(results);
    }
    if (!m_detailTsvPath.isEmpty()) {
        writeDetailTsv(results);
        qInfo() << "QPsdView details written to" << m_detailTsvPath;
    }
}

// <exporter>_strict_report.tsv per rendered exporter, one line per file:
// relative path, score of compareImages() without the 3x3 neighborhood search
// in percent. FAIL wherever the Markdown report has no percentage.
void tst_PsdExporterSimilarity::writeStrictTsvs(const QList<Result> &results) const
{
    const std::tuple<bool, const char *, Metric, CompareStats Result::*> exporters[] = {
        {m_renderQtQuick, "qtquick", Metric::ImageDataVsQtQuick, &Result::qtQuickStats},
        {m_renderSlint, "slint", Metric::ImageDataVsSlint, &Result::slintStats},
        {m_renderFlutter, "flutter", Metric::ImageDataVsFlutter, &Result::flutterStats},
        {m_renderLvgl, "lvgl", Metric::ImageDataVsLvgl, &Result::lvglStats},
        {m_renderReactNative, "reactnative", Metric::ImageDataVsReactNative, &Result::reactNativeStats},
    };
    for (const auto &[enabled, name, metric, stats] : exporters) {
        if (!enabled)
            continue;
        QFile file(m_strictDir + u'/' + QLatin1StringView(name) + "_strict_report.tsv"_L1);
        QVERIFY2(file.open(QIODevice::WriteOnly | QIODevice::Text), qPrintable(file.fileName()));
        QTextStream out(&file);
        for (const auto &r : results) {
            const bool scored = r.hasImageData && metricSourceExists(r, metric)
                && metricOutputExists(r, metric);
            // A size mismatch leaves compared unset; the official score is 0 then
            const QString score = scored
                ? QString::number((r.*stats).strict, 'f', 2)
                : QStringLiteral("FAIL");
            out << r.fileName << '\t' << score << '\n';
        }
    }
}

// One line per file: relative path, strict score, exact-match percentage,
// label. The strict score is the score without the 3x3 neighborhood search;
// the exact-match percentage counts the content pixels (the pixels the score
// covers) whose colors over white are identical. Labels:
//   "no reference"    the file has no Photoshop composite to compare with
//   "composite only"  the file has no layer records, only the composite
//   "n/a"             neither image has content (every pixel 250 or more)
// "-" stands for a number that was not measured.
void tst_PsdExporterSimilarity::writeDetailTsv(const QList<Result> &results) const
{
    QFile file(m_detailTsvPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        qWarning() << "Cannot write" << m_detailTsvPath;
        return;
    }
    QTextStream out(&file);
    for (const auto &r : results) {
        const CompareStats &st = r.psdViewStats;
        QString label;
        if (r.noReference)
            label = QStringLiteral("no reference");
        else if (r.layerRecords == 0)
            label = QStringLiteral("composite only");
        else if (st.compared && st.contentPixels == 0)
            label = QStringLiteral("n/a");
        const QString strict = st.compared ? QString::number(st.strict, 'f', 2) : QStringLiteral("-");
        const QString exact = st.compared ? QString::number(st.exact, 'f', 2) : QStringLiteral("-");
        out << r.fileName << '\t' << strict << '\t' << exact << '\t' << label << '\n';
    }
}

QTEST_MAIN(tst_PsdExporterSimilarity)

#include "tst_psdexporter_similarity.moc"
