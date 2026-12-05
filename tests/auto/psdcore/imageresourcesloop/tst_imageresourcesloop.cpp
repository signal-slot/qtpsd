// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdImageResources>
#include <QtPsdCore/QPsdParser>
#include <QtCore/QProcess>
#include <QtCore/QTemporaryFile>
#include <QtTest/QtTest>

// Declared image resources length exceeds the file; used to spin forever.
static const char hangBase64[] = "OEJQUwABAAAAAAAAAAEAAAABAAAAAQAIAAEAAAAAAAAAIAAAAAA=";

class tst_ImageResourcesLoop : public QObject
{
    Q_OBJECT
private slots:
    void badLength();
    void realFile();
private:
    static int runChild(const QString &mode, const QString &path);
};

// Child mode: parse the file given in argv and exit.
static int childMain(const QString &path)
{
    QPsdParser parser;
    parser.load(path);
    return 0;
}

int tst_ImageResourcesLoop::runChild(const QString &mode, const QString &path)
{
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(QCoreApplication::applicationFilePath(), { mode, path });
    if (!p.waitForFinished(10000)) {
        p.kill();
        p.waitForFinished();
        return -1;
    }
    return p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -2;
}

void tst_ImageResourcesLoop::badLength()
{
    QTemporaryFile f;
    QVERIFY(f.open());
    f.write(QByteArray::fromBase64(hangBase64));
    f.close();
    // -1 means the child hung and was killed
    QCOMPARE(runChild(QStringLiteral("--child"), f.fileName()), 0);
}

void tst_ImageResourcesLoop::realFile()
{
    const QString path = QFINDTESTDATA("../../3rdparty/ag-psd/test/read-write/animation-frame/expected.psd");
    if (path.isEmpty())
        QSKIP("ag-psd submodule not initialised");
    QPsdParser parser;
    parser.load(path);
    QVERIFY(!parser.imageResources().imageResourceBlocks().isEmpty());
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    if (argc == 3 && QByteArray(argv[1]) == "--child")
        return childMain(QString::fromLocal8Bit(argv[2]));
    tst_ImageResourcesLoop tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "tst_imageresourcesloop.moc"
