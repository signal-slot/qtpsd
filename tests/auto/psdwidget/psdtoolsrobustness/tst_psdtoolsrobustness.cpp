// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Robustness test over every .psd/.psb file of the psd-tools corpus.
// Each file is processed in a child process (this binary re-invoked with
// --psdtools-child <file>), so a crash or Q_ASSERT abort fails only that row.

#include <QtTest/QtTest>
#include <QtCore/QDirIterator>
#include <QtCore/QProcess>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdLayerTreeItemModel>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <functional>

using namespace Qt::Literals::StringLiterals;

static const char childArg[] = "--psdtools-child";

// Known failures: path relative to psd_files/ -> reason.
// Rows listed here are QEXPECT_FAIL'ed; fix items remove their entry.
// Entry format:
//     // psd-tools triage: <reason>
//     { u"dir/file.psd"_s, "<reason>" },
// As of this commit every file passes (no crash, no assert, exit code 0).
static const QHash<QString, const char *> &knownFailures()
{
    static const QHash<QString, const char *> failures = {
        // KNOWN_FAILURES_BEGIN
        // KNOWN_FAILURES_END
    };
    return failures;
}

static int runChild(const QString &filePath)
{
    QPsdParser parser;
    parser.load(filePath);

    // Layer tree walk, decoding every layer's image.
    QPsdLayerTreeItemModel layerTree;
    layerTree.fromParser(parser);
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &index) {
        if (index.isValid()) {
            const auto *record = layerTree.data(index, QPsdLayerTreeItemModel::Roles::LayerRecordObjectRole)
                                     .value<const QPsdLayerRecord *>();
            if (record) {
                const auto channelData = record->imageData();
                if (channelData.width() > 0 && channelData.height() > 0)
                    QtPsdGui::imageDataToImage(channelData, channelData.header());
            }
        }
        for (int row = 0; row < layerTree.rowCount(index); ++row)
            walk(layerTree.index(row, 0, index));
    };
    walk(QModelIndex());

    // Image Data section
    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    if (imageData.width() > 0 && imageData.height() > 0)
        QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());

    // QPsdView render, as tst_qpsdview renderPsdView()
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const QSize canvasSize = model.size();
    if (!canvasSize.isEmpty()) {
        QPsdView view;
        view.setAttribute(Qt::WA_TranslucentBackground);
        view.resize(canvasSize.grownBy({1, 1, 1, 1}));
        view.viewport()->resize(canvasSize);
        view.setModel(&model);
        QImage rendered(canvasSize, QImage::Format_ARGB32);
        rendered.fill(Qt::transparent);
        QPainter painter(&rendered);
        view.render(&painter);
    }
    return 0;
}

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
    QTest::addColumn<QString>("relative");

    const QDir root(m_root);
    QStringList files;
    QDirIterator it(m_root, {"*.psd"_L1, "*.psb"_L1}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        files << root.relativeFilePath(it.next());
    files.sort();
    for (const auto &rel : std::as_const(files))
        QTest::newRow(qPrintable(rel)) << root.absoluteFilePath(rel) << rel;
}

void tst_PsdToolsRobustness::parseAndRender()
{
    QFETCH(QString, path);
    QFETCH(QString, relative);

    QProcess child;
    child.setProcessChannelMode(QProcess::SeparateChannels);
    child.setStandardOutputFile(QProcess::nullDevice());
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("QT_QPA_PLATFORM"_L1, "offscreen"_L1);
    // Tag every message with its severity so warnings/criticals can be triaged
    env.insert("QT_MESSAGE_PATTERN"_L1, "[%{type}] %{message}"_L1);
    child.setProcessEnvironment(env);
    child.start(QCoreApplication::applicationFilePath(), {QString::fromLatin1(childArg), path});
    QVERIFY2(child.waitForStarted(), "cannot start child process");

    const bool finished = child.waitForFinished(120000);
    if (!finished) {
        child.kill();
        child.waitForFinished();
    }
    const QByteArray err = child.readAllStandardError().trimmed();
    if (!err.isEmpty())
        qInfo().noquote() << relative << "stderr:\n" << err.left(4000);

    const bool ok = finished && child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0;
    if (knownFailures().contains(relative)) {
        // psd-tools triage: see the table at the top of this file
        QEXPECT_FAIL("", knownFailures().value(relative), Continue);
    }
    QVERIFY2(ok, qPrintable(u"%1: %2 (exit code %3)\n%4"_s
                                .arg(relative,
                                     !finished ? u"timeout"_s
                                               : child.exitStatus() == QProcess::CrashExit ? u"crashed"_s
                                                                                           : u"failed"_s)
                                .arg(child.exitCode())
                                .arg(QString::fromLocal8Bit(err.right(2000)))));
}

int main(int argc, char *argv[])
{
    for (int i = 1; i + 1 < argc; ++i) {
        if (qstrcmp(argv[i], childArg) == 0) {
            QApplication app(argc, argv);
            return runChild(QString::fromLocal8Bit(argv[i + 1]));
        }
    }
    QApplication app(argc, argv);
    tst_PsdToolsRobustness tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "tst_psdtoolsrobustness.moc"
