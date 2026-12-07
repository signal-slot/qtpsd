// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtTest/QtTest>

// ASan reserves a huge address space, so an RLIMIT_AS cap would break it.
#if defined(__SANITIZE_ADDRESS__)
#  define QTPSD_ASAN 1
#elif defined(__has_feature)
#  if __has_feature(address_sanitizer)
#    define QTPSD_ASAN 1
#  endif
#endif

#if defined(Q_OS_LINUX) && !defined(QTPSD_ASAN)
#  define QTPSD_LIMIT_ADDRESS_SPACE 1
#  include <sys/resource.h>
#endif

// Reproducers are loaded in a child process (this executable with
// --child <file>) so that an abort, qFatal or memory exhaustion fails only
// the row instead of the whole test.
class tst_ImageDataRobustness : public QObject
{
    Q_OBJECT
private slots:
    void reproducers_data();
    void reproducers();
};

void tst_ImageDataRobustness::reproducers_data()
{
    QTest::addColumn<QByteArray>("base64");
    QTest::newRow("E_imagedata_trailing")
        << QByteArray("OEJQUwABAAAAAAAAAAEAAAABAAAAAQAIAAEAAAAAAAAAAAAAAAAAAQACAKoAAAAA");
    QTest::newRow("F_imagedata_badcomp")
        << QByteArray("OEJQUwABAAAAAAAAAAEAAAABAAAAAQAIAAEAAAAAAAAAAAAAAAAACQA=");
    QTest::newRow("G2_channel_len_huge")
        << QByteArray("OEJQUwABAAAAAAAAAAEAAAABAAAAAQAIAAEAAAAAAAAAAAAAAEIAAAA6AAEAAAAAAAAAAAAAAAEAAAABAAEAAP////A4QklNbm9ybf8AAAAAAAAMAAAAAAAAAAABYQAAAAAAAAAAAAA=");
    QTest::newRow("H_channel_badcomp")
        << QByteArray("OEJQUwABAAAAAAAAAAEAAAABAAAAAQAIAAEAAAAAAAAAAAAAAEgAAABAAAEAAAAAAAAAAAAAAAEAAAABAAEAAAAAAAY4QklNbm9ybf8AAAAAAAAMAAAAAAAAAAABYQAAAAkAAAAAAAAAAAAAAAA=");
    QTest::newRow("I_channel_raw_slack")
        << QByteArray("OEJQUwABAAAAAAAAAAEAAAABAAAAAQAIAAEAAAAAAAAAAAAAAEoAAABCAAEAAAAAAAAAAAAAAAEAAAABAAEAAAAAAAg4QklNbm9ybf8AAAAAAAAMAAAAAAAAAAABYQAAAACqAAAAAAAAAAAAAAAAAA==");
    QTest::newRow("J_channel_rle_slack")
        << QByteArray("OEJQUwABAAAAAAAAAAEAAAABAAAAAQAIAAEAAAAAAAAAAAAAAE4AAABGAAEAAAAAAAAAAAAAAAEAAAABAAEAAAAAAAw4QklNbm9ybf8AAAAAAAAMAAAAAAAAAAABYQAAAAEAAgAAAKoAAAAAAAAAAAAAAAA=");
}

static int childMain(const QString &path)
{
#ifdef QTPSD_LIMIT_ADDRESS_SPACE
    // Soft-cap the address space (generous: 4 GiB) so that a corrupt size
    // field fails the allocation instead of exhausting the machine.
    struct rlimit rl;
    if (getrlimit(RLIMIT_AS, &rl) == 0) {
        const rlim_t cap = rlim_t(4) << 30;
        if (rl.rlim_max == RLIM_INFINITY || rl.rlim_max > cap) {
            rl.rlim_cur = cap;
            setrlimit(RLIMIT_AS, &rl);
        }
    }
#endif
    QPsdParser parser;
    parser.load(path);
    const auto header = parser.fileHeader();
    parser.imageData().toImage(header.colorMode());
    const auto layers = parser.layerAndMaskInformation().layerInfo().channelImageData();
    for (const auto &layer : layers)
        layer.toImage(header.colorMode());
    return 0;
}

void tst_ImageDataRobustness::reproducers()
{
    QFETCH(QByteArray, base64);
    QTemporaryFile file;
    QVERIFY(file.open());
    file.write(QByteArray::fromBase64(base64));
    file.close();

    QProcess child;
    child.setProcessChannelMode(QProcess::MergedChannels);
    child.start(QCoreApplication::applicationFilePath(), { "--child", file.fileName() });
    QVERIFY(child.waitForFinished(60000));
    const QByteArray out = child.readAll();
    QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0, out.constData());
    QVERIFY2(!out.contains("ASSERT") && !out.contains("FATAL"), out.constData());
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    if (argc == 3 && QByteArray(argv[1]) == "--child")
        return childMain(QString::fromLocal8Bit(argv[2]));
    tst_ImageDataRobustness tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "tst_imagedatarobustness.moc"
