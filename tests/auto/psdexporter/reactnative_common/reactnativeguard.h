// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#pragma once

// Shared body of the scored reactnative_guard_<category> suites (header-only).
// A suite lists one {file, floor} row per psd-zoo file of its directory and
// calls:
//   ReactNativeGuard::coverage(dir, rows)  - every file of the directory has a row
//   ReactNativeGuard::structure(file)      - the export succeeds, nothing but
//                                            allowed images is under assets/images,
//                                            the report file matches the report
//   ReactNativeGuard::render(file, floor)  - the capture scored against the
//                                            Photoshop-merged Image Data
// The including target defines PSD_ZOO_DIR, REACTNATIVE_CAPTURE_SCRIPT and
// REACTNATIVE_SOURCE_DIR and includes reactnativecapture.h and
// reactnativereport.h before this header.
// Floor = measured score minus 1.5; a measured 0 or a file without Image Data
// has the smoke-only floor 0 (the export and the capture must still work).
// QTPSD_REACTNATIVE_REPORT=1 prints "ROW <file> <score> <images> <omissions>"
// instead of asserting the floors.

#include <QtCore/QDirIterator>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

namespace ReactNativeGuard {

struct Row {
    const char *file;
    double floor;
};

template<size_t N>
void coverage(const char *dir, const Row (&rows)[N])
{
    const QString zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(zoo + QLatin1Char('/') + QLatin1String(dir)))
        QSKIP("psd-zoo submodule is not checked out");
    const QString prefix = QLatin1String(dir) + QLatin1Char('/');
    QStringList onDisk = QDir(zoo + QLatin1Char('/') + QLatin1String(dir))
                             .entryList({ QStringLiteral("*.psd"), QStringLiteral("*.psb") }, QDir::Files, QDir::Name);
    QStringList listed;
    for (const Row &r : rows) {
        QVERIFY2(QString::fromLatin1(r.file).startsWith(prefix), r.file);
        listed.append(QString::fromLatin1(r.file).mid(prefix.size()));
    }
    listed.sort();
    QCOMPARE(listed, onDisk);
}

// ReactNativeCapture::exportAndCapture() for every psd-zoo file: a document
// without layers (rowCount() == 0, exported as its merged image) is a valid
// input here, so the export is only checked by the plugin's result.
inline QImage exportAndCaptureAny(const QString &zooFile, const QString &workDir, QString *error, QString *exportDir)
{
    auto fail = [&](const QString &why) {
        *error = why;
        return QImage();
    };
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + QLatin1Char('/') + zooFile);
    if (model.size().isEmpty())
        return fail(QStringLiteral("cannot load ") + zooFile);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QString dir = workDir + QLatin1Char('/') + QString(zooFile).replace(QLatin1Char('/'), QLatin1Char('_')).remove(QStringLiteral(".psd"));
    if (!QDir().mkpath(dir))
        return fail(QStringLiteral("cannot create ") + dir);
    if (!QPsdExporterPlugin::plugin("ReactNative")->exportTo(&model, dir, config))
        return fail(QStringLiteral("ReactNative export failed for ") + zooFile);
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

inline void structure(const QString &file)
{
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + QLatin1Char('/') + file))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + QLatin1Char('/') + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY2(plugin->exportTo(&model, out.path(), config), qPrintable(file));

    // Every omission is reported (warning, unsupportedAttributes()) and
    // written to unsupported_attributes.txt, which exists only then
    const QString reported = ReactNativeReport::reported(plugin);
    const QString reportFile = ReactNativeReport::reportFile(out.path());
    QCOMPARE(reportFile.isNull(), reported.isEmpty());
    QCOMPARE(reportFile, reported);

    // Only allowed rasters: image layers, linked images, pattern fills and
    // the merged image of a PSD without layers; never a bake of the composite
    const bool layerless = model.rowCount({}) == 0;
    QCOMPARE(ReactNativeReport::compositeRasters(out.path(), layerless), QStringList());
    QDirIterator images(out.filePath(QStringLiteral("assets/images")), QDir::Files, QDirIterator::Subdirectories);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(QStringLiteral("_baked.")), qPrintable(name));
        QVERIFY2(layerless || name != QStringLiteral("merged.png"), qPrintable(name));
    }
}

inline void render(const QString &file, double floorScore)
{
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));

    const QString psd = QStringLiteral(PSD_ZOO_DIR) + QLatin1Char('/') + file;
    const QImage imageData = ReactNativeCapture::decodeImageData(psd);
    const bool hasTruth = !imageData.isNull();

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString error;
    QString exportDir;
    const QImage captured = exportAndCaptureAny(file, out.path(), &error, &exportDir);
    QVERIFY2(!captured.isNull(), qPrintable(error));

    double score = 0.0;
    if (hasTruth && captured.size() == imageData.size())
        score = ReactNativeCapture::compareImages(imageData, captured);

    if (ReactNativeCapture::reportOnly()) {
        int images = 0;
        QDirIterator it(exportDir + QStringLiteral("/assets/images"), QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            ++images;
        }
        QString omissions = ReactNativeReport::reportFile(exportDir).replace(QLatin1Char('\n'), QLatin1String("; "));
        qInfo("ROW %s %s %.2f images=%d omissions=[%s]", qPrintable(file),
              hasTruth ? "truth" : "no-image-data", score, images, qPrintable(omissions));
        return;
    }
    if (floorScore <= 0.0)
        return; // smoke only: the export and the capture worked
    QVERIFY2(hasTruth, "no Photoshop Image Data in the file");
    QCOMPARE(captured.size(), imageData.size());
    QVERIFY2(score >= floorScore,
             qPrintable(QStringLiteral("%1: %2% < floor %3%").arg(file).arg(score, 0, 'f', 2).arg(floorScore)));
}

} // namespace ReactNativeGuard
