// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QHash>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtCore/QThread>
#include <QtTest/QtTest>

#include <memory>
#include <unordered_map>

using namespace Qt::StringLiterals;

namespace {

// Every PSD/PSB below base, sorted
QStringList psdFiles(const QString &base)
{
    QStringList files;
    QDirIterator it(base, { u"*.psd"_s, u"*.psb"_s }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        files.append(it.next());
    files.sort();
    return files;
}

// Exports psdPath to outDir; empty on success, else what went wrong
QString exportSlint(const QString &psdPath, const QString &outDir)
{
    QDir().mkpath(outDir);
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psdPath);
    if (model.size().isEmpty())
        return u"PSD could not be loaded"_s;
    auto *exporter = QPsdExporterPlugin::plugin("Slint");
    if (!exporter)
        return u"Slint exporter plugin not found"_s;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!exporter->exportTo(&model, outDir, config))
        return u"exportTo failed"_s;
    if (!QFileInfo::exists(outDir + u"/MainWindow.slint"_s))
        return u"MainWindow.slint was not written"_s;
    return {};
}

// One exported psd-zoo file and its running "slint-viewer --check"
struct Check
{
    QTemporaryDir dir;
    QString exportError;
    QProcess process;
};

} // namespace

// Crash-only smoke test of the Slint exporter.
//
// smoke: every PSD/PSB of the ag-psd and psd-tools submodules is exported.
// These files come from third-party PSD libraries and are never ground truth,
// so nothing is compared with their PNGs, data.json or other outputs and
// nothing is scored. A row passes when the export finishes (no crash, assert
// or hang) and writes MainWindow.slint.
//
// check: every psd-zoo PSD/PSB is exported and "slint-viewer --check" must
// accept its MainWindow.slint (compile only, no display, no rendering).
// Set QTPSD_SLINT_VIEWER to use a slint-viewer that is not on PATH.
class tst_SlintSmoke3rdParty : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void smoke_data();
    void smoke();
    void check_data();
    void check();

private:
    void startCheck(int index);

    QString m_viewer;
    QStringList m_zooFiles;
    // std::unordered_map: Check is neither copyable nor movable
    std::unordered_map<int, std::unique_ptr<Check>> m_checks;
};

void tst_SlintSmoke3rdParty::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
    m_viewer = qEnvironmentVariable("QTPSD_SLINT_VIEWER");
    if (m_viewer.isEmpty())
        m_viewer = QStandardPaths::findExecutable(u"slint-viewer"_s);
}

void tst_SlintSmoke3rdParty::smoke_data()
{
    QTest::addColumn<QString>("path");

    int count = 0;
    for (const QString &base : { QStringLiteral(AG_PSD_DIR), QStringLiteral(PSD_TOOLS_DIR) }) {
        const QString name = QFileInfo(base).fileName();
        for (const QString &f : psdFiles(base)) {
            QTest::newRow(qPrintable(name + u"/"_s + QDir(base).relativeFilePath(f))) << f;
            ++count;
        }
    }
    if (count == 0)
        QSKIP("ag-psd / psd-tools submodules are not checked out");
}

void tst_SlintSmoke3rdParty::smoke()
{
    QFETCH(QString, path);

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString error = exportSlint(path, tmp.path() + u"/export"_s);
    QVERIFY2(error.isEmpty(), qPrintable(error));
}

void tst_SlintSmoke3rdParty::check_data()
{
    if (m_viewer.isEmpty())
        QSKIP("slint-viewer not found (set QTPSD_SLINT_VIEWER)");

    QTest::addColumn<int>("index");

    const QString base = QStringLiteral(PSD_ZOO_DIR);
    m_zooFiles = psdFiles(base);
    if (m_zooFiles.isEmpty())
        QSKIP("psd-zoo submodule is not checked out");
    for (int i = 0; i < m_zooFiles.size(); ++i)
        QTest::newRow(qPrintable(QDir(base).relativeFilePath(m_zooFiles.at(i)))) << i;
}

// Exports in this process (one at a time) and leaves the check running
void tst_SlintSmoke3rdParty::startCheck(int index)
{
    if (m_checks.count(index))
        return;
    auto &check = m_checks[index];
    check = std::make_unique<Check>();
    const QString out = check->dir.path() + u"/export"_s;
    check->exportError = exportSlint(m_zooFiles.at(index), out);
    if (!check->exportError.isEmpty())
        return;
    // To a file: a check nobody is reading yet must not block on a full pipe
    check->process.setProcessChannelMode(QProcess::MergedChannels);
    check->process.setStandardOutputFile(check->dir.path() + u"/check.log"_s);
    check->process.start(m_viewer, { u"--check"_s, out + u"/MainWindow.slint"_s });
}

void tst_SlintSmoke3rdParty::check()
{
    QFETCH(int, index);

    // Keep this row's check and the next ones running at the same time
    const int parallel = qBound(2, QThread::idealThreadCount(), 8);
    for (int i = index; i < qMin(index + parallel, int(m_zooFiles.size())); ++i)
        startCheck(i);

    const std::unique_ptr<Check> check = std::move(m_checks[index]);
    m_checks.erase(index);
    QVERIFY2(check->exportError.isEmpty(), qPrintable(check->exportError));
    QVERIFY2(check->process.waitForFinished(120000)
                 || check->process.error() != QProcess::Timedout,
             "slint-viewer --check timed out");
    QVERIFY2(check->process.error() != QProcess::FailedToStart,
             qPrintable(check->process.errorString()));

    QFile log(check->dir.path() + u"/check.log"_s);
    const QByteArray output = log.open(QIODevice::ReadOnly) ? log.readAll() : QByteArray();
    QVERIFY2(check->process.exitStatus() == QProcess::NormalExit, output.constData());
    QVERIFY2(check->process.exitCode() == 0, output.constData());
}

QTEST_MAIN(tst_SlintSmoke3rdParty)
#include "tst_psdexporter_slint_smoke_3rdparty.moc"
