// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtCore/QBuffer>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtEndian>
#include <QtTest/QtTest>

// Each row builds a minimal PSD whose single layer record carries one bad
// additional layer info block and parses it in a child process, so that an
// abort (Q_ASSERT, qFatal, crash) fails only that row.

static void put16(QByteArray &b, quint16 v)
{
    char t[2];
    qToBigEndian(v, t);
    b.append(t, 2);
}

static void put32(QByteArray &b, quint32 v)
{
    char t[4];
    qToBigEndian(v, t);
    b.append(t, 4);
}

static QByteArray zeros(int n) { return QByteArray(n, '\0'); }

static QByteArray be16(quint16 v) { QByteArray b; put16(b, v); return b; }
static QByteArray be32(quint32 v) { QByteArray b; put32(b, v); return b; }

static QByteArray buildPsd(const QByteArray &key, const QByteArray &payload, qint64 declaredLength = -1)
{
    QByteArray psd("8BPS");
    put16(psd, 1);
    psd += zeros(6);
    put16(psd, 3);   // channels
    put32(psd, 1);   // height
    put32(psd, 1);   // width
    put16(psd, 8);   // depth
    put16(psd, 3);   // RGB
    put32(psd, 0);   // colour mode data
    put32(psd, 0);   // image resources

    QByteArray ali("8BIM");
    ali += key;
    put32(ali, declaredLength < 0 ? quint32(payload.size()) : quint32(declaredLength));
    ali += payload;

    QByteArray record;
    put32(record, 0); put32(record, 0); put32(record, 1); put32(record, 1); // rect
    put16(record, 0);                                                      // channels
    record += "8BIMnorm";
    record += QByteArray("\xff\x00\x08\x00", 4);                            // opacity, clip, flags, filler
    QByteArray extra;
    put32(extra, 0);                 // layer mask data
    put32(extra, 0);                 // blending ranges
    extra += QByteArray("\x01" "A\0\0", 4);
    extra += ali;
    put32(record, extra.size());
    record += extra;

    QByteArray layerInfo;
    put16(layerInfo, 1);
    layerInfo += record;
    if (layerInfo.size() % 2)
        layerInfo += '\0';

    QByteArray lm;
    put32(lm, layerInfo.size());
    lm += layerInfo;
    put32(lm, 0);                    // global layer mask info
    put32(psd, lm.size());
    psd += lm;

    put16(psd, 0);                   // raw image data
    psd += zeros(3);
    return psd;
}

class tst_PluginRobustness2 : public QObject
{
    Q_OBJECT
private slots:
    void parse_data();
    void parse();
    void oversize_data();
    void oversize();
private:
    void run(const QByteArray &psd, const QByteArray &expectedWarning = {});
};

void tst_PluginRobustness2::parse_data()
{
    QTest::addColumn<QByteArray>("key");
    QTest::addColumn<QByteArray>("payload");

    // trailing bytes left over after the plugin parsed (scope guard sites)
    QTest::newRow("blnc-trailing") << QByteArray("blnc") << zeros(24);
    QTest::newRow("brit-trailing") << QByteArray("brit") << zeros(16);
    QTest::newRow("brst-trailing") << QByteArray("brst") << zeros(6);
    QTest::newRow("expa-trailing") << QByteArray("expA") << (be16(1) + zeros(12 + 8));
    QTest::newRow("levl-length") << QByteArray("levl") << zeros(0x100);
    QTest::newRow("lsct-trailing") << QByteArray("lsct") << (be32(0) + QByteArray("8BIMpass") + be32(0) + zeros(8));
    QTest::newRow("lsdk-trailing") << QByteArray("lsdk") << (be32(0) + QByteArray("8BIMpass") + be32(0) + zeros(8));
    QTest::newRow("mixr-trailing") << QByteArray("mixr") << zeros(2 + 4 * 10 + 20);
    QTest::newRow("phfl-trailing") << QByteArray("phfl") << (be16(3) + zeros(14 + 20));
    QTest::newRow("qpointf-trailing") << QByteArray("fxrp") << zeros(32);
    QTest::newRow("selc-trailing") << QByteArray("selc") << (be16(1) + zeros(2 + 8 + 9 * 10 * 2 + 20));
    QTest::newRow("u16-trailing") << QByteArray("post") << zeros(16);
    QTest::newRow("curv-trailing") << QByteArray("curv") << (zeros(1) + be16(1) + be16(0) + be16(0) + QByteArray("Crv ") + be16(1) + be16(1) + be16(0) + zeros(16));

    // unsupported versions
    QTest::newRow("curv-version") << QByteArray("curv") << (zeros(1) + be16(9) + be16(1) + be16(0) + zeros(16));
    QTest::newRow("curv-channels-version") << QByteArray("curv") << (zeros(1) + be16(1) + be16(9) + be16(0) + zeros(16));
    QTest::newRow("curv-signature") << QByteArray("curv") << (zeros(1) + be16(1) + be16(0) + be16(0) + QByteArray("XXXX") + zeros(8));
    QTest::newRow("curv-point-count") << QByteArray("curv") << (zeros(1) + be16(1) + be16(1) + be16(1) + be16(0xffff) + zeros(8));
    QTest::newRow("expa-version") << QByteArray("expA") << (be16(9) + zeros(12));
    QTest::newRow("hue2-version") << QByteArray("hue2") << (be16(9) + zeros(100));
    QTest::newRow("levl-version") << QByteArray("levl") << (be16(9) + zeros(0x278 - 2));
    QTest::newRow("phfl-version") << QByteArray("phfl") << (be16(9) + zeros(30));
    QTest::newRow("selc-version") << QByteArray("selc") << (be16(9) + zeros(200));
    QTest::newRow("lfx2-version") << QByteArray("lfx2") << (be32(9) + be32(16) + zeros(16));
    QTest::newRow("lfx2-descriptor-version") << QByteArray("lfx2") << (be32(0) + be32(9) + zeros(16));
    QTest::newRow("vogk-version") << QByteArray("vogk") << (be32(9) + be32(16) + zeros(16));
    QTest::newRow("vogk-descriptor-version") << QByteArray("vogk") << (be32(1) + be32(9) + zeros(16));
}

void tst_PluginRobustness2::oversize_data()
{
    QTest::addColumn<QByteArray>("key");
    QTest::addColumn<QByteArray>("payload");
    QTest::addColumn<qint64>("declared");

    // declared block length larger than the data that follows (truncated block)
    QTest::newRow("data-truncated") << QByteArray("Txt2") << zeros(16) << qint64(0x7ffffff0);
    QTest::newRow("data-wrapped") << QByteArray("Txt2") << zeros(16) << qint64(0xfffffff0);
    QTest::newRow("levl-truncated") << QByteArray("levl") << (be16(2) + zeros(40)) << qint64(0x278);
    QTest::newRow("levl-wrapped") << QByteArray("levl") << (be16(2) + zeros(40)) << qint64(0xfffffff0);
}

void tst_PluginRobustness2::oversize()
{
    QFETCH(QByteArray, key);
    QFETCH(QByteArray, payload);
    QFETCH(qint64, declared);
    run(buildPsd(key, payload, declared), "exceeds the");
}

void tst_PluginRobustness2::parse()
{
    QFETCH(QByteArray, key);
    QFETCH(QByteArray, payload);
    run(buildPsd(key, payload));
}

void tst_PluginRobustness2::run(const QByteArray &data, const QByteArray &expectedWarning)
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(u"bad.psd"_s);
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
    f.close();

    QProcess child;
    child.setProcessChannelMode(QProcess::MergedChannels);
    child.start(QCoreApplication::applicationFilePath(), {u"--parse"_s, path});
    QVERIFY(child.waitForFinished(30000));
    const QByteArray output = child.readAll();
    QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0,
             output.constData());
    // the plugin must report the bad length instead of silently reading short
    QVERIFY2(output.contains(expectedWarning), output.constData());
}

int main(int argc, char **argv)
{
    if (argc == 3 && QByteArray(argv[1]) == "--parse") {
        QCoreApplication app(argc, argv);
        QPsdParser parser;
        parser.load(QString::fromLocal8Bit(argv[2]));
        return 0;
    }
    QCoreApplication app(argc, argv);
    tst_PluginRobustness2 tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "tst_pluginrobustness2.moc"
