// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdFilterMask>
#include <QtCore/QCoreApplication>
#include <QtCore/QProcess>
#include <QtCore/QTemporaryFile>
#include <QtCore/QtEndian>
#include <QtTest/QtTest>

static void put16(QByteArray &b, quint16 v) { char t[2]; qToBigEndian(v, t); b.append(t, 2); }
static void put32(QByteArray &b, quint32 v) { char t[4]; qToBigEndian(v, t); b.append(t, 4); }

// One layer (no channels) carrying a single FMsk block with the given payload.
static QByteArray buildPsd(const QByteArray &fmsk)
{
    QByteArray rec;
    put32(rec, 0); put32(rec, 0); put32(rec, 1); put32(rec, 1); // rect
    put16(rec, 0);                                              // channels
    rec += "8BIMnorm";
    rec.append(char(255)); rec.append(char(0)); rec.append(char(0)); rec.append(char(0));
    QByteArray extra;
    put32(extra, 0);                  // layer mask data
    put32(extra, 0);                  // blending ranges
    extra.append(char(0)); extra.append(QByteArray(3, '\0')); // empty name, padded to 4
    extra += "8BIMFMsk";
    put32(extra, fmsk.size());
    extra += fmsk;
    if (fmsk.size() % 4)
        extra += QByteArray(4 - fmsk.size() % 4, '\0');
    put32(rec, extra.size());
    rec += extra;

    QByteArray layerInfo;
    put16(layerInfo, 1);
    layerInfo += rec;
    if (layerInfo.size() % 2)
        layerInfo.append(char(0));
    QByteArray lmi;
    put32(lmi, layerInfo.size());
    lmi += layerInfo;
    put32(lmi, 0); // global layer mask info

    QByteArray f("8BPS");
    put16(f, 1);
    f += QByteArray(6, '\0');
    put16(f, 1);                 // channels
    put32(f, 1); put32(f, 1);    // height, width
    put16(f, 8); put16(f, 1);    // depth, grayscale
    put32(f, 0);                 // colour mode data
    put32(f, 0);                 // image resources
    put32(f, lmi.size());
    f += lmi;
    put16(f, 0);                 // raw
    f.append(char(0));           // 1 pixel
    return f;
}

static QByteArray payload(quint16 cs, quint16 opacity, int extraBytes = 0)
{
    QByteArray b;
    put16(b, cs);
    for (int i = 0; i < 4; ++i)
        put16(b, 0);
    put16(b, opacity);
    b += QByteArray(extraBytes, '\x7f');
    return b;
}

class tst_FMskRobustness : public QObject
{
    Q_OBJECT
private slots:
    void rows_data();
    void rows();
    void valid();
};

void tst_FMskRobustness::rows_data()
{
    QTest::addColumn<QByteArray>("block");
    QTest::newRow("empty") << QByteArray();
    QTest::newRow("one-byte") << QByteArray(1, '\1');
    QTest::newRow("short-11") << payload(0, 100).left(11);
    QTest::newRow("bad-colorspace") << payload(0x7777, 100);
    QTest::newRow("opacity-out-of-range") << payload(0, 0xffff);
    QTest::newRow("trailing-3") << payload(0, 100, 3);
    QTest::newRow("trailing-40") << payload(0, 100, 40);
}

void tst_FMskRobustness::rows()
{
    QFETCH(QByteArray, block);
    QTemporaryFile file;
    QVERIFY(file.open());
    file.write(buildPsd(block));
    file.close();

    QProcess child;
    child.setProcessChannelMode(QProcess::MergedChannels);
    child.start(QCoreApplication::applicationFilePath(), {"--child", file.fileName()});
    QVERIFY(child.waitForFinished(30000));
    QCOMPARE(child.exitStatus(), QProcess::NormalExit);
    QCOMPARE(child.exitCode(), 0);
}

void tst_FMskRobustness::valid()
{
    QTemporaryFile file;
    QVERIFY(file.open());
    file.write(buildPsd(payload(0, 50)));
    file.close();
    QPsdParser p;
    p.load(file.fileName());
    const auto layers = p.layerAndMaskInformation().layerInfo().records();
    QCOMPARE(layers.size(), 1);
    const auto v = layers.first().additionalLayerInformation().value("FMsk");
    QVERIFY(v.canConvert<QPsdFilterMask>());
    QCOMPARE(v.value<QPsdFilterMask>().opacity(), 0.5);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc == 3 && QByteArray(argv[1]) == "--child") {
        QPsdParser p;
        p.load(QString::fromLocal8Bit(argv[2]));
        return 0;
    }
    tst_FMskRobustness t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_fmskrobustness.moc"
