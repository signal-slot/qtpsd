// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdChannelImageData>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdParser>
#include <QtCore/QCoreApplication>
#include <QtCore/QProcess>
#include <QtCore/QTemporaryFile>
#include <QtTest/QtTest>

// Each reproducer is parsed in a child process (this very executable), so a
// hang or an assertion fails only that row instead of taking the run down.
static const char childEnv[] = "TST_RLEROBUSTNESS_FILE";

static int runChild(const QString &path)
{
    QPsdParser parser;
    parser.load(path);
    const auto header = parser.fileHeader();
    parser.imageData().toImage(header.colorMode());
    const auto layers = parser.layerAndMaskInformation().layerInfo().channelImageData();
    for (const auto &layer : layers)
        layer.toImage(header.colorMode());
    return 0;
}

class tst_RleRobustness : public QObject
{
    Q_OBJECT
private slots:
    void eof_data();
    void eof();
};

void tst_RleRobustness::eof_data()
{
    QTest::addColumn<QByteArray>("base64");
    // Image Data RLE row byte count points past EOF: readRLE spun forever.
    QTest::newRow("B_rle_hang")
        << QByteArray("OEJQUwABAAAAAAAAAAEAAAABAAAAAQAIAAEAAAAAAAAAAAAAAAAAAQBk");
    // RLE run header with no data byte: readByteArray(...).at(0) asserted.
    QTest::newRow("C_rle_at0")
        << QByteArray("OEJQUwABAAAAAAAAAAEAAAABAAAAAQAIAAEAAAAAAAAAAAAAAAAAAQABgQ==");
    // Layer channel RLE with a row count past EOF.
    QTest::newRow("layer_channel_rle")
        << QByteArray("OEJQUwABAAAAAAAAAAEAAAABAAAAAQAIAAEAAAAAAAAAAAAAAEIAAAA6AAEAAAAAAAAAAAAAAAEAAAABAAEAAAAAAAQ4QklNbm9ybf8AAAAAAAAMAAAAAAAAAAABQQAAAAEAZAAAAAAAAAA=");
    // Pattern block (Patt) whose RLE row count points past EOF.
    QTest::newRow("patt_rle")
        << QByteArray("OEJQUwABAAAAAAAAAAEAAAABAAAAAQAIAAEAAAAAAAAAAAAAAKsAAAA6AAEAAAAAAAAAAAAAAAEAAAABAAEAAAAAAAQ4QklNbm9ybf8AAAAAAAAMAAAAAAAAAAABQQAAAAEAZAAAAAA4QklNUGF0dAAAAF0AAABZAAAAAQAAAAMAAAAAAAAAAQBBAVgAAAADAAAAPQAAAAAAAAAAAAAAAQAAAAEAAAABAAAAAQAAABkAAAAIAAAAAAAAAAAAAAABAAAAAQAIAQBkAAAAAAAAAAAAAAA=");
}

void tst_RleRobustness::eof()
{
    QFETCH(QByteArray, base64);
    QTemporaryFile file;
    QVERIFY(file.open());
    file.write(QByteArray::fromBase64(base64));
    file.close();

    QProcess child;
    child.setProcessEnvironment([&] {
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert(QLatin1String(childEnv), file.fileName());
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        return env;
    }());
    child.start(QCoreApplication::applicationFilePath(), {});
    QVERIFY(child.waitForStarted());
    if (!child.waitForFinished(10000)) {
        child.kill();
        child.waitForFinished();
        QFAIL("decoder hung (did not finish within 10 s)");
    }
    QCOMPARE(child.exitStatus(), QProcess::NormalExit);
    QCOMPARE(child.exitCode(), 0);
}

int main(int argc, char *argv[])
{
    const QByteArray path = qgetenv(childEnv);
    if (!path.isEmpty()) {
        QCoreApplication app(argc, argv);
        return runChild(QString::fromLocal8Bit(path));
    }
    QCoreApplication app(argc, argv);
    tst_RleRobustness tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "tst_rlerobustness.moc"
