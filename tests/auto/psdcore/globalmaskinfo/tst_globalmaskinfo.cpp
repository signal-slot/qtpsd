// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdColorSpace>
#include <QtPsdCore/QPsdGlobalLayerMaskInfo>
#include <QtCore/QBuffer>
#include <QtCore/qendian.h>
#include <QtTest/QtTest>

namespace {

QPsdGlobalLayerMaskInfo parse(quint16 colorSpace)
{
    QByteArray b;
    auto u16 = [&b](quint16 v) {
        char t[2];
        qToBigEndian(v, t);
        b.append(t, 2);
    };
    u16(0); u16(13);            // length = 13 (as u32)
    u16(colorSpace);
    u16(1); u16(2); u16(3); u16(4);
    u16(100);                   // opacity
    b.append(char(128));        // kind
    QBuffer buf(&b);
    buf.open(QIODevice::ReadOnly);
    return QPsdGlobalLayerMaskInfo(&buf);
}

} // namespace

class tst_GlobalMaskInfo : public QObject
{
    Q_OBJECT
private slots:
    void validColorSpace();
    void invalidColorSpace_data();
    void invalidColorSpace();
};

void tst_GlobalMaskInfo::validColorSpace()
{
    const auto info = parse(QPsdColorSpace::RGB);
    QCOMPARE(info.colorSpace().id(), QPsdColorSpace::RGB);
    QCOMPARE(info.opacity(), quint16(100));
    QCOMPARE(info.kind(), QPsdGlobalLayerMaskInfo::UseValueStoredPerLayer);
}

void tst_GlobalMaskInfo::invalidColorSpace_data()
{
    QTest::addColumn<quint16>("value");
    QTest::newRow("unassigned") << quint16(9);
    QTest::newRow("large") << quint16(0x1234);
    QTest::newRow("max") << quint16(0xFFFF);
}

void tst_GlobalMaskInfo::invalidColorSpace()
{
    QFETCH(quint16, value);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("unknown colour space id"));
    const auto info = parse(value);
    QCOMPARE(info.colorSpace().id(), QPsdColorSpace::Unknown);
    QCOMPARE(info.overlayColorSpace(), quint16(QPsdColorSpace::Unknown));
    QCOMPARE(info.opacity(), quint16(100));
}

QTEST_MAIN(tst_GlobalMaskInfo)
#include "tst_globalmaskinfo.moc"
