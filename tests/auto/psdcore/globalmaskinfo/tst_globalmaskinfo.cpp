// Copyright (C) 2024 Signal Slot Inc.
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
};

static void put16(QByteArray &b, quint16 v)
{
    b.append(char(v >> 8));
    b.append(char(v & 0xff));
}

void tst_GlobalMaskInfo::colorSpaceId_data()
{
    QTest::addColumn<quint16>("raw");
    QTest::addColumn<int>("expected");
    QTest::newRow("rgb") << quint16(0) << int(QPsdColorSpace::RGB);
    QTest::newRow("lab") << quint16(7) << int(QPsdColorSpace::Lab);
    QTest::newRow("undefined-9") << quint16(9) << int(QPsdColorSpace::Unknown);
    QTest::newRow("sai-35") << quint16(35) << int(QPsdColorSpace::Unknown);
    QTest::newRow("huge") << quint16(0x7fff) << int(QPsdColorSpace::Unknown);
    QTest::newRow("ffff") << quint16(0xffff) << int(QPsdColorSpace::Unknown);
}

void tst_GlobalMaskInfo::colorSpaceId()
{
    QFETCH(quint16, raw);
    QFETCH(int, expected);

    // Hand-built global layer mask info: overlay color space (2), four color
    // components (8), opacity (2), kind (1).  An id outside QPsdColorSpace::Id
    // must be mapped to Unknown without invoking undefined behaviour (an
    // out-of-range static_cast traps under -fsanitize=undefined).
    QByteArray body;
    put16(body, raw);
    for (int i = 0; i < 4; ++i)
        put16(body, 0);
    put16(body, 100); // opacity
    body.append(char(128)); // kind

    QByteArray data;
    const quint32 len = body.size();
    for (int s = 24; s >= 0; s -= 8)
        data.append(char(len >> s));
    data.append(body);

    QBuffer buf(&data);
    QVERIFY(buf.open(QIODevice::ReadOnly));
    const QPsdGlobalLayerMaskInfo info(&buf);
    QCOMPARE(int(info.colorSpace().id()), expected);
    QCOMPARE(info.opacity(), quint16(100));
    QCOMPARE(int(info.kind()), 128);
}

QTEST_MAIN(tst_GlobalMaskInfo)
#include "tst_globalmaskinfo.moc"
