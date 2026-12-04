// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Robustness test over every .psd and .psb file of the psd-tools corpus.
//
// Each data row parses one file, walks its layer tree, decodes the Image Data
// section and every layer's image, and renders it with QPsdView. The work is
// done in a child process (this binary started again with --psdtools-child
// <file>), so a crash or a Q_ASSERT/qFatal in the library fails only the row
// of that file, and the failure names the file.
//
// The test is equally strict on every platform: a row passes only when its
// child exits normally with code 0. Files that are known to fail are listed
// one by one in knownFailures().

#include <QtTest/QtTest>
#include <QtCore/QDirIterator>
#include <QtCore/QProcess>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdLayerTreeItemModel>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <cstdio>
#include <cstdlib>

#ifdef Q_OS_WIN
#  include <QtCore/qt_windows.h>
#endif

using namespace Qt::Literals::StringLiterals;

namespace {

const char childArgument[] = "--psdtools-child";

// Exit code of a child that stopped in qFatal() or Q_ASSERT.
const int fatalExitCode = 70;

// How long one file may take. The slowest file needs a few seconds in Debug.
const int childTimeoutMs = 120000;

struct KnownFailure
{
    const char *file;   // path below tests/psd_files/, with forward slashes
    const char *reason;
};

// Files whose row is expected to fail, on the platforms where it does. Each
// entry is preceded by a comment of the form
//     // psd-tools triage: <reason>
// and, when the failure is specific to a platform, is wrapped in the #if of
// that platform. A fix removes the entry: the row then has to pass, because an
// expected failure that passes is reported as XPASS and fails the test.
//
// No file is known to fail.
const KnownFailure knownFailures[] = {
    { nullptr, nullptr } // end marker; keeps the array non-empty
};

const char *knownFailureReason(const QString &relativePath)
{
    for (const auto &failure : knownFailures) {
        if (failure.file && relativePath == QLatin1StringView(failure.file))
            return failure.reason;
    }
    return nullptr;
}

// --- child process ---

// Writes warnings and worse to stderr, tagged with their severity, for the
// parent to report. A fatal message ends the process here with fatalExitCode
// instead of abort(), which would open a dialog on some platforms.
void childMessageHandler(QtMsgType type, const QMessageLogContext &, const QString &message)
{
    const char *tag = nullptr;
    switch (type) {
    case QtDebugMsg:
    case QtInfoMsg:
        return;
    case QtWarningMsg:
        tag = "warning";
        break;
    case QtCriticalMsg:
        tag = "critical";
        break;
    case QtFatalMsg:
        tag = "fatal";
        break;
    }
    fprintf(stderr, "[%s] %s\n", tag, qPrintable(message));
    fflush(stderr);
    if (type == QtFatalMsg)
        std::_Exit(fatalExitCode);
}

void decodeLayerImages(const QPsdLayerTreeItemModel &layerTree, const QModelIndex &parent)
{
    for (int row = 0; row < layerTree.rowCount(parent); ++row) {
        const QModelIndex index = layerTree.index(row, 0, parent);
        const auto *record = layerTree.data(index, QPsdLayerTreeItemModel::Roles::LayerRecordObjectRole)
                                 .value<const QPsdLayerRecord *>();
        if (record) {
            // As QPsdAbstractLayerItem decodes a layer's image
            const auto imageData = record->imageData();
            QtPsdGui::imageDataToImage(imageData, imageData.header());
        }
        decodeLayerImages(layerTree, index);
    }
}

void processFile(const QString &filePath)
{
    QPsdParser parser;
    parser.load(filePath);

    QPsdLayerTreeItemModel layerTree;
    layerTree.fromParser(parser);
    decodeLayerImages(layerTree, QModelIndex());

    // Image Data section
    QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                               parser.colorModeData(), parser.iccProfile());

    // QPsdView rendering, as renderPsdView() of tst_qpsdview does it
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);

    QPsdView view;
    const QSize canvasSize = model.size();
    if (canvasSize.isEmpty())
        return;

    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);

    QPainter painter(&rendered);
    view.render(&painter);
}

int childMain(int argc, char *argv[])
{
#ifdef Q_OS_WIN
    // Let a crash end the process instead of opening an error dialog.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
    qInstallMessageHandler(childMessageHandler);

    QApplication app(argc, argv);
    // arguments() decodes the path correctly on every platform
    const QStringList arguments = QCoreApplication::arguments();
    const qsizetype index = arguments.indexOf(QLatin1StringView(childArgument));
    if (index < 0 || index + 1 >= arguments.size())
        return 2;
    processFile(arguments.at(index + 1));
    return 0;
}

} // namespace

// --- test ---

class tst_PsdToolsRobustness : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void parseAndRender_data();
    void parseAndRender();

private:
    QString m_root;
};

void tst_PsdToolsRobustness::initTestCase()
{
    m_root = QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/");
    if (m_root.isEmpty())
        QSKIP("psd-tools submodule not initialized");
}

void tst_PsdToolsRobustness::parseAndRender_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<QString>("relativePath");

    const QDir root(m_root);
    QStringList files;
    QDirIterator it(m_root, {u"*.psd"_s, u"*.psb"_s}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        files.append(root.relativeFilePath(it.next()));
    files.sort();
    QVERIFY2(!files.isEmpty(), "no .psd/.psb file found in the psd-tools submodule");

    for (const auto &relativePath : std::as_const(files))
        QTest::newRow(qPrintable(relativePath)) << root.absoluteFilePath(relativePath) << relativePath;
}

void tst_PsdToolsRobustness::parseAndRender()
{
    QFETCH(QString, path);
    QFETCH(QString, relativePath);

    QProcess child;
    child.setStandardOutputFile(QProcess::nullDevice());
    child.start(QCoreApplication::applicationFilePath(), {QLatin1StringView(childArgument), path});
    QVERIFY2(child.waitForStarted(), qPrintable(child.errorString()));

    const bool finished = child.waitForFinished(childTimeoutMs);
    if (!finished) {
        child.kill();
        child.waitForFinished();
    }

    // The child writes only warning, critical and fatal messages to stderr
    // (and the platform writes there when the child crashes).
    const QByteArray messages = child.readAllStandardError().trimmed();
    if (!messages.isEmpty())
        qInfo().noquote().nospace() << relativePath << ":\n" << messages.left(4000);

    QString outcome;
    if (!finished)
        outcome = u"timed out after %1 s"_s.arg(childTimeoutMs / 1000);
    else if (child.exitStatus() == QProcess::CrashExit)
        outcome = u"crashed (exit code %1)"_s.arg(child.exitCode());
    else if (child.exitCode() == fatalExitCode)
        outcome = u"stopped in qFatal or Q_ASSERT"_s;
    else if (child.exitCode() != 0)
        outcome = u"exited with code %1"_s.arg(child.exitCode());

    QString failure;
    if (!outcome.isEmpty())
        failure = u"%1 %2\n%3"_s.arg(relativePath, outcome, QString::fromLocal8Bit(messages.right(2000)));
    if (const char *reason = knownFailureReason(relativePath))
        QEXPECT_FAIL("", reason, Abort);
    QVERIFY2(outcome.isEmpty(), qPrintable(failure));
}

int main(int argc, char *argv[])
{
    for (int i = 1; i < argc; ++i) {
        if (qstrcmp(argv[i], childArgument) == 0)
            return childMain(argc, argv);
    }

    QApplication app(argc, argv);
    tst_PsdToolsRobustness test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_psdtoolsrobustness.moc"
