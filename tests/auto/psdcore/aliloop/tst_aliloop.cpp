// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtTest/QtTest>

class tst_AliLoop : public QObject
{
    Q_OBJECT
private slots:
    void lastBlockIsRead_data();
    void lastBlockIsRead();
};

static void be16(QByteArray &b, quint16 v) { b.append(char(v >> 8)); b.append(char(v)); }
static void be32(QByteArray &b, quint32 v) { be16(b, v >> 16); be16(b, v & 0xffff); }

static QByteArray block(const QByteArray &key, const QByteArray &payload)
{
    QByteArray b = "8BIM" + key;
    be32(b, payload.size());
    return b + payload;
}

// Builds a 1x1 grayscale PSD with a single layer whose additional layer
// information consists of the given blocks (already padded).
static QByteArray makePsd(const QByteArray &blocks)
{
    QByteArray rec;
    be32(rec, 0); be32(rec, 0); be32(rec, 1); be32(rec, 1); // rect
    be16(rec, 1);                                           // channels
    be16(rec, 0); be32(rec, 3);                             // channel 0, data length
    rec += "8BIMnorm";
    rec.append(char(255)); rec.append(char(0)); rec.append(char(0)); rec.append(char(0));
    QByteArray extra;
    be32(extra, 0);                       // layer mask data
    be32(extra, 0);                       // blending ranges
    extra.append(char(1)); extra.append('A'); extra.append(char(0)); extra.append(char(0)); // name
    extra += blocks;
    be32(rec, extra.size());
    rec += extra;

    QByteArray layerInfo;
    be16(layerInfo, 1);
    layerInfo += rec;
    be16(layerInfo, 0); layerInfo.append(char(0x7f)); // raw channel data
    if (layerInfo.size() & 1)
        layerInfo.append(char(0));

    QByteArray lm;
    be32(lm, layerInfo.size());
    lm += layerInfo;
    be32(lm, 0); // global layer mask info

    QByteArray psd = "8BPS";
    be16(psd, 1);
    psd.append(QByteArray(6, '\0'));
    be16(psd, 1); be32(psd, 1); be32(psd, 1); be16(psd, 8); be16(psd, 1);
    be32(psd, 0); // color mode data
    be32(psd, 0); // image resources
    be32(psd, lm.size());
    psd += lm;
    be16(psd, 0); psd.append(char(0x7f)); // image data
    return psd;
}

void tst_AliLoop::lastBlockIsRead_data()
{
    QTest::addColumn<QByteArray>("blocks");
    QTest::addColumn<QList<QByteArray>>("keys");
    // A 12-byte block (empty payload) is the minimum size and sits exactly at
    // the old '> 12' bound.
    QTest::newRow("only-empty") << block("zzzz", {}) << QList<QByteArray>{"zzzz"};
    QTest::newRow("trailing-empty")
        << (block("aaaa", QByteArray(4, '\0')) + block("zzzz", {}))
        << QList<QByteArray>{"aaaa", "zzzz"};
    QTest::newRow("regular") << block("aaaa", QByteArray(4, '\0')) << QList<QByteArray>{"aaaa"};
}

void tst_AliLoop::lastBlockIsRead()
{
    QFETCH(QByteArray, blocks);
    QFETCH(QList<QByteArray>, keys);

    QTemporaryFile file;
    QVERIFY(file.open());
    file.write(makePsd(blocks));
    file.close();

    QPsdParser parser;
    parser.load(file.fileName());
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    QCOMPARE(records.size(), 1);
    const auto ali = records.first().additionalLayerInformation();
    QCOMPARE(ali.size(), keys.size());
    for (const auto &k : keys)
        QVERIFY2(ali.contains(k), k.constData());
}

QTEST_MAIN(tst_AliLoop)
#include "tst_aliloop.moc"
