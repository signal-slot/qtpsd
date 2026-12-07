// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdColorSpace>
#include <QtPsdCore/QPsdGlobalLayerMaskInfo>
#include <QtCore/QBuffer>
#include <QtTest/QtTest>

class tst_GlobalMaskInfo : public QObject
{
    Q_OBJECT
private slots:
    void colorSpaceId_data();
    void colorSpaceId();
    void validBlock();
};

static void put16(QByteArray &b, quint16 v)
{
    b.append(char(v >> 8));
    b.append(char(v & 0xff));
}

// Hand-built global layer mask info: length (4), overlay color space (2),
// four color components (8), opacity (2), kind (1).
static QByteArray block(quint16 overlayColorSpace)
{
    QByteArray body;
    put16(body, overlayColorSpace);
    for (int i = 0; i < 4; ++i)
        put16(body, 0x0100 + i);
    put16(body, 100); // opacity
    body.append(char(128)); // kind: UseValueStoredPerLayer

    QByteArray data;
    const quint32 len = body.size();
    for (int s = 24; s >= 0; s -= 8)
        data.append(char(len >> s));
    data.append(body);
    return data;
}

void tst_GlobalMaskInfo::colorSpaceId_data()
{
    QTest::addColumn<quint16>("raw");
    QTest::addColumn<int>("expected");
    QTest::newRow("rgb") << quint16(0) << int(QPsdColorSpace::RGB);
    QTest::newRow("lab") << quint16(7) << int(QPsdColorSpace::Lab);
    QTest::newRow("grayscale") << quint16(8) << int(QPsdColorSpace::Grayscale);
    QTest::newRow("hks") << quint16(10) << int(QPsdColorSpace::HKS);
    QTest::newRow("in-range-undefined-9") << quint16(9) << int(QPsdColorSpace::Unknown);
    QTest::newRow("in-range-undefined-15") << quint16(15) << int(QPsdColorSpace::Unknown);
    // Real files store ids outside the documented set (35 in sai/src.psd).
    QTest::newRow("sai-35") << quint16(35) << int(QPsdColorSpace::Unknown);
    // A raw static_cast of these out-of-range values to the enum lets a
    // compiler that honours the enum's value range (e.g. -fshort-enums, or
    // clang under -fsanitize=undefined) wrap them into defined enumerators:
    // 256 -> 0 (RGB) and 0x408 -> 8 (Grayscale).  Parsing must never report
    // a colour space the file did not store.
    QTest::newRow("truncate-to-rgb-256") << quint16(256) << int(QPsdColorSpace::Unknown);
    QTest::newRow("truncate-to-grayscale-0x408") << quint16(0x408) << int(QPsdColorSpace::Unknown);
    QTest::newRow("huge") << quint16(0x7fff) << int(QPsdColorSpace::Unknown);
    QTest::newRow("ffff") << quint16(0xffff) << int(QPsdColorSpace::Unknown);
}

void tst_GlobalMaskInfo::colorSpaceId()
{
    QFETCH(quint16, raw);
    QFETCH(int, expected);

    QByteArray data = block(raw);
    QBuffer buf(&data);
    QVERIFY(buf.open(QIODevice::ReadOnly));
    const QPsdGlobalLayerMaskInfo info(&buf);
    QCOMPARE(int(info.colorSpace().id()), expected);
    QCOMPARE(int(info.overlayColorSpace()), expected == -1 ? 0xffff : expected);
    // The rest of the block must still parse.
    QCOMPARE(info.length(), quint32(13));
    QCOMPARE(info.opacity(), quint16(100));
    QCOMPARE(int(info.kind()), int(QPsdGlobalLayerMaskInfo::UseValueStoredPerLayer));
}

void tst_GlobalMaskInfo::validBlock()
{
    QByteArray data = block(quint16(QPsdColorSpace::CMYK));
    QBuffer buf(&data);
    QVERIFY(buf.open(QIODevice::ReadOnly));
    const QPsdGlobalLayerMaskInfo info(&buf);
    QVERIFY(info.colorSpace().isValid());
    QCOMPARE(info.colorSpace().id(), QPsdColorSpace::CMYK);
    QCOMPARE(info.colorSpace().color().raw.value1, quint16(0x0100));
    QCOMPARE(info.colorSpace().color().raw.value4, quint16(0x0103));
}

QTEST_MAIN(tst_GlobalMaskInfo)
#include "tst_globalmaskinfo.moc"
