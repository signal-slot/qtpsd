// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtCore/QBuffer>
#include <QtCore/qendian.h>
#include <QtTest/QtTest>

namespace {

void be16(QByteArray &b, quint16 v)
{
    char t[2];
    qToBigEndian(v, t);
    b.append(t, 2);
}

void be32(QByteArray &b, quint32 v)
{
    char t[4];
    qToBigEndian(v, t);
    b.append(t, 4);
}

QByteArray block(const QByteArray &key, const QByteArray &data)
{
    QByteArray b("8BIM");
    b += key;
    be32(b, quint32(data.size()));
    b += data;
    return b;
}

// A layer record without channels whose extra data ends with \a tail
// (additional layer information blocks and padding), followed by a marker
// that must be the next thing read after the record.
QByteArray record(const QByteArray &tail)
{
    QByteArray extra;
    be32(extra, 0); // layer mask data
    be32(extra, 0); // blending ranges
    extra += QByteArray("\x01" "a\0\0", 4); // Pascal name padded to 4
    extra += tail;

    QByteArray b;
    be32(b, 0); be32(b, 0); be32(b, 10); be32(b, 10); // rect
    be16(b, 0); // channels
    b += "8BIMnorm";
    b.append(char(255)); // opacity
    b.append(char(0));   // clipping
    b.append(char(0x08)); // flags
    b.append(char(0));   // filler
    be32(b, quint32(extra.size()));
    b += extra;
    b += "MARK";
    return b;
}

} // namespace

class tst_AliLoop : public QObject
{
    Q_OBJECT
private slots:
    void agPsdAdjustmentKeys_data();
    void agPsdAdjustmentKeys();
    void trailingBlocks_data();
    void trailingBlocks();
};

void tst_AliLoop::agPsdAdjustmentKeys_data()
{
    QTest::addColumn<QByteArray>("layer");
    QTest::addColumn<QByteArray>("key");

    QTest::newRow("brightness") << QByteArray("Brightness/Contrast 1") << QByteArray("brit");
    QTest::newRow("levels") << QByteArray("Levels 1") << QByteArray("levl");
    QTest::newRow("curves") << QByteArray("Curves 1") << QByteArray("curv");
    QTest::newRow("exposure") << QByteArray("Exposure 1") << QByteArray("expA");
    QTest::newRow("vibrance") << QByteArray("Vibrance 1") << QByteArray("vibA");
    QTest::newRow("hue") << QByteArray("Hue/Saturation 1") << QByteArray("hue2");
    QTest::newRow("balance") << QByteArray("Color Balance 1") << QByteArray("blnc");
    QTest::newRow("blackwhite") << QByteArray("Black & White 1") << QByteArray("blwh");
    QTest::newRow("photofilter") << QByteArray("Photo Filter 1") << QByteArray("phfl");
    QTest::newRow("mixer") << QByteArray("Channel Mixer 1") << QByteArray("mixr");
    QTest::newRow("lookup") << QByteArray("Color Lookup 1") << QByteArray("clrL");
    // 'nvrt' has no data: a 12-byte block that ends exactly at the record end.
    QTest::newRow("invert") << QByteArray("Invert 1") << QByteArray("nvrt");
    QTest::newRow("posterize") << QByteArray("Posterize 1") << QByteArray("post");
    QTest::newRow("threshold") << QByteArray("Threshold 1") << QByteArray("thrs");
    QTest::newRow("gradientmap") << QByteArray("Gradient Map 1") << QByteArray("grdm");
    QTest::newRow("selective") << QByteArray("Selective Color 1") << QByteArray("selc");
}

void tst_AliLoop::agPsdAdjustmentKeys()
{
    QFETCH(QByteArray, layer);
    QFETCH(QByteArray, key);

    const QString path = QFINDTESTDATA("../../3rdparty/ag-psd/test/read-write/adjustments/expected.psd");
    if (path.isEmpty())
        QSKIP("ag-psd submodule is not checked out");

    QPsdParser parser;
    parser.load(path);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();

    bool found = false;
    for (const auto &r : records) {
        if (r.name() != layer)
            continue;
        found = true;
        QVERIFY2(r.additionalLayerInformation().contains(key),
                 qPrintable(QStringLiteral("%1 lacks %2").arg(QString::fromUtf8(layer), QString::fromLatin1(key))));
        QVERIFY(r.aliKeyOrder().contains(key));
        // Every layer of this file ends with the same unicode name block.
        QVERIFY(r.additionalLayerInformation().contains("luni"));
    }
    QVERIFY2(found, layer.constData());
}

void tst_AliLoop::trailingBlocks_data()
{
    QTest::addColumn<QByteArray>("tail");
    QTest::addColumn<QByteArrayList>("keys");

    const QByteArray lyid = block("lyid", QByteArray("\0\0\0\x07", 4));
    const QByteArray nvrt = block("nvrt", QByteArray());

    QTest::newRow("empty block last") << lyid + nvrt << QByteArrayList { "lyid", "nvrt" };
    QTest::newRow("only empty block") << nvrt << QByteArrayList { "nvrt" };
    QTest::newRow("2-byte padding") << lyid + nvrt + QByteArray(2, '\0')
                                    << QByteArrayList { "lyid", "nvrt" };
    QTest::newRow("4-byte padding") << lyid + nvrt + QByteArray(4, '\0')
                                    << QByteArrayList { "lyid", "nvrt" };
    QTest::newRow("12-byte zero padding") << lyid + nvrt + QByteArray(12, '\0')
                                          << QByteArrayList { "lyid", "nvrt" };
    QTest::newRow("short tail") << lyid + QByteArray("8BIMnvr", 7) << QByteArrayList { "lyid" };
    QTest::newRow("bad signature") << lyid + QByteArray("XXXXnvrt\0\0\0\0", 12) + nvrt
                                   << QByteArrayList { "lyid" };
}

void tst_AliLoop::trailingBlocks()
{
    QFETCH(QByteArray, tail);
    QFETCH(QByteArrayList, keys);

    QByteArray data = record(tail);
    QBuffer buffer(&data);
    QVERIFY(buffer.open(QIODevice::ReadOnly));

    const QPsdLayerRecord r(&buffer);
    QCOMPARE(r.name(), QByteArray("a"));
    QCOMPARE(r.aliKeyOrder(), keys);
    for (const auto &key : keys)
        QVERIFY(r.additionalLayerInformation().contains(key));
    // The record leaves the device at the end of its extra data.
    QCOMPARE(buffer.read(4), QByteArray("MARK"));
}

QTEST_MAIN(tst_AliLoop)
#include "tst_aliloop.moc"
