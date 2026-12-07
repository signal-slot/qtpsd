// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

// Robustness test over every .psd/.psb file of the psd-tools corpus
// (tests/auto/3rdparty/psd-tools). Each file is parsed, its merged Image Data
// decoded, its layer tree model built and rendered with QPsdView offscreen.
// A row passes when none of that crashes, asserts or hangs. Documents above
// a pixel-count limit are only parsed, to keep one row's memory bounded on
// CI runners.
//
// Every file runs in a child process (this binary re-launched with
// --robustness-child <file>), so a crash or Q_ASSERT in one file fails only
// its own row.

#include <QtCore/QDirIterator>
#include <QtCore/QElapsedTimer>
#include <QtCore/QHash>
#include <QtCore/QProcess>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>
#include <QtTest/QtTest>
#include <QtWidgets/QApplication>

#include <cstdio>
#include <cstring>

using namespace Qt::Literals::StringLiterals;

namespace {

constexpr char ChildArgument[] = "--robustness-child";
// Child exit codes
constexpr int ChildOk = 0;
constexpr int ChildRenderSkipped = 3;
// Documents with more pixels than this are parsed and verified to open, but
// neither decoded nor rendered: the merged Image Data and a full-canvas
// rendering would allocate gigabytes. QTPSD_MAX_RENDER_PIXELS overrides the
// default (0 disables the guard).
constexpr qint64 DefaultMaxRenderPixels = 8LL * 1024 * 1024;

qint64 maxRenderPixels()
{
    bool ok = false;
    const qint64 value = qEnvironmentVariable("QTPSD_MAX_RENDER_PIXELS").toLongLong(&ok);
    if (ok && value >= 0)
        return value;
    return DefaultMaxRenderPixels;
}

// Per-file limit and overall budget, kept well below the 900 s ctest timeout
constexpr int FileTimeoutMs = 60 * 1000;
constexpr qint64 TotalBudgetMs = 780 * 1000;

void stage(const char *name)
{
    std::fprintf(stdout, "STAGE %s\n", name);
    std::fflush(stdout);
}

int runChild(int argc, char **argv, const QString &filePath)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);

    stage("parse");
    QPsdParser parser;
    parser.load(filePath);

    const auto &header = parser.fileHeader();
    const qint64 maxPixels = maxRenderPixels();
    const quint64 pixels = quint64(header.width()) * quint64(header.height());
    if (maxPixels > 0 && pixels > quint64(maxPixels)) {
        stage("done");
        return ChildRenderSkipped;
    }

    stage("imagedata");
    const QImage merged = QtPsdGui::imageDataToImage(parser.imageData(), header,
                                                      parser.colorModeData(),
                                                      parser.iccProfile());
    std::fprintf(stdout, "merged %dx%d\n", merged.width(), merged.height());

    stage("model");
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const QSize canvasSize = model.size();

    stage("render");
    const quint64 canvasPixels = quint64(canvasSize.width()) * quint64(canvasSize.height());
    if (!canvasSize.isEmpty() && (maxPixels <= 0 || canvasPixels <= quint64(maxPixels))) {
        QPsdView view;
        view.setAttribute(Qt::WA_TranslucentBackground);
        view.resize(canvasSize.grownBy({1, 1, 1, 1}));
        view.viewport()->resize(canvasSize);
        view.setModel(&model);

        QImage rendered(canvasSize, QImage::Format_ARGB32);
        rendered.fill(Qt::transparent);
        QPainter painter(&rendered);
        view.render(&painter);
        painter.end();
    }

    stage("done");
    return ChildOk;
}

QString lastLines(const QByteArray &output, int count)
{
    QStringList lines = QString::fromUtf8(output).split(u'\n', Qt::SkipEmptyParts);
    if (lines.size() > count)
        lines = lines.mid(lines.size() - count);
    return lines.join(u'\n');
}

QString lastStage(const QByteArray &output)
{
    QString result = u"(none)"_s;
    for (const QString &line : QString::fromUtf8(output).split(u'\n')) {
        if (line.startsWith("STAGE "_L1))
            result = line.mid(6).trimmed();
    }
    return result;
}

} // namespace

class tst_PsdToolsRobustness : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void file_data();
    void file();

private:
    QString m_root;
    QElapsedTimer m_budget;
};

void tst_PsdToolsRobustness::initTestCase()
{
    m_root = QFINDTESTDATA("../../3rdparty/psd-tools");
    m_budget.start();
}

void tst_PsdToolsRobustness::file_data()
{
    QTest::addColumn<QString>("path");

    const QString root = QFINDTESTDATA("../../3rdparty/psd-tools");
    if (root.isEmpty()) {
        QTest::newRow("psd-tools-missing") << QString();
        return;
    }
    QDir rootDir(root);
    QStringList files;
    QDirIterator it(root, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        if (path.endsWith(".psd"_L1, Qt::CaseInsensitive)
            || path.endsWith(".psb"_L1, Qt::CaseInsensitive)) {
            files.append(path);
        }
    }
    files.sort();
    for (const QString &path : std::as_const(files))
        QTest::newRow(qPrintable(rootDir.relativeFilePath(path))) << path;
}

void tst_PsdToolsRobustness::file()
{
    QFETCH(QString, path);
    if (path.isEmpty())
        QSKIP("psd-tools submodule not checked out");
    if (m_budget.elapsed() > TotalBudgetMs)
        QSKIP("overall time budget exhausted; file not checked");

    // Known failures: relative path -> reason. Remove an entry once the
    // underlying bug is fixed (the row then reports XPASS).
    static const QHash<QString, QString> knownFailures = {
    };

    QProcess child;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(u"QT_QPA_PLATFORM"_s, u"offscreen"_s);
    child.setProcessEnvironment(env);
    child.setProcessChannelMode(QProcess::MergedChannels);
    child.start(QCoreApplication::applicationFilePath(), { QString::fromLatin1(ChildArgument), path });
    QVERIFY2(child.waitForStarted(), qPrintable(child.errorString()));

    const bool finished = child.waitForFinished(FileTimeoutMs);
    if (!finished) {
        child.kill();
        child.waitForFinished();
    }
    const QByteArray output = child.readAll();
    const bool crashed = finished && child.exitStatus() != QProcess::NormalExit;
    const int exitCode = child.exitCode();

    QString message;
    if (!finished)
        message = u"timed out after %1 s in stage %2"_s.arg(FileTimeoutMs / 1000).arg(lastStage(output));
    else if (crashed)
        message = u"crashed in stage %1"_s.arg(lastStage(output));
    else if (exitCode != ChildOk && exitCode != ChildRenderSkipped)
        message = u"exit code %1 in stage %2"_s.arg(exitCode).arg(lastStage(output));
    if (!message.isEmpty())
        message += u"\n--- child output (tail) ---\n"_s + lastLines(output, 15);

    const QString relative = QDir(m_root).relativeFilePath(path);
    const auto known = knownFailures.constFind(relative);
    if (known != knownFailures.cend())
        QEXPECT_FAIL("", qPrintable(known.value()), Continue);
    QVERIFY2(message.isEmpty(), qPrintable(message));

    if (message.isEmpty() && exitCode == ChildRenderSkipped)
        QSKIP("above the render pixel limit: parsed only");
}

int main(int argc, char **argv)
{
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::strcmp(argv[i], ChildArgument) == 0)
            return runChild(argc, argv, QString::fromLocal8Bit(argv[i + 1]));
    }

    QCoreApplication app(argc, argv);
    tst_PsdToolsRobustness tc;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&tc, argc, argv);
}

#include "tst_psdtools_robustness.moc"
