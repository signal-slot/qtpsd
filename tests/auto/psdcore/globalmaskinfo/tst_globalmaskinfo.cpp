// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdColorSpace>
#include <QtPsdCore/QPsdGlobalLayerMaskInfo>
#include <QtTest/QtTest>

class tst_GlobalMaskInfo : public QObject
{
    Q_OBJECT
private slots:
    void colorSpaceId_data();
    void colorSpaceId();
};

static QByteArray block(quint16 colorSpaceId)
{
    QByteArray b;
    auto u16 = [&b](quint16 v) { b.append(char(v >> 8)); b.append(char(v & 0xff)); };
    b.append(char(0)); b.append(char(0)); b.append(char(0)); b.append(char(13)); // length
    u16(colorSpaceId);
    u16(1); u16(2); u16(3); u16(4);
    u16(100);       // opacity
    b.append(char(128)); // kind
    return b;
}

void tst_GlobalMaskInfo::colorSpaceId_data()
{
    QTest::addColumn<int>("value");
    QTest::addColumn<int>("expected");
    QTest::addColumn<bool>("warns");
    QTest::newRow("rgb") << 0 << int(QPsdColorSpace::RGB) << false;
    QTest::newRow("lab") << 7 << int(QPsdColorSpace::Lab) << false;
    QTest::newRow("undefined-9") << 9 << int(QPsdColorSpace::Unknown) << true;
    QTest::newRow("invalid-99") << 99 << int(QPsdColorSpace::Unknown) << true;
    QTest::newRow("invalid-65535") << 65535 << int(QPsdColorSpace::Unknown) << true;
}

void tst_GlobalMaskInfo::colorSpaceId()
{
    QFETCH(int, value);
    QFETCH(int, expected);
    QFETCH(bool, warns);

    QByteArray data = block(quint16(value));
    QBuffer buffer(&data);
    QVERIFY(buffer.open(QIODevice::ReadOnly));
    if (warns)
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("unknown colour space id"));
    const QPsdGlobalLayerMaskInfo info(&buffer);

    QCOMPARE(int(info.colorSpace().id()), expected);
    QCOMPARE(info.opacity(), quint16(100));
    QCOMPARE(info.kind(), QPsdGlobalLayerMaskInfo::Kind(128));
    // Raw colour components are preserved
    QCOMPARE(info.colorSpace().color().raw.value1, quint16(1));
}

QTEST_MAIN(tst_GlobalMaskInfo)
#include "tst_globalmaskinfo.moc"
