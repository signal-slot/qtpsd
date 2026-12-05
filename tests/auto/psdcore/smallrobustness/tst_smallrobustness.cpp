// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdImageResourceBlock>
#include <QtPsdCore/QPsdResolutionInfo>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtCore/QBuffer>
#include <QtTest/QtTest>

class tst_SmallRobustness : public QObject
{
    Q_OBJECT
private:
    static QPsdResolutionInfo resInfo(const QByteArray &data)
    {
        QByteArray blk("8BIM");
        blk.append(char(0x03)).append(char(0xED));   // id 1005
        blk.append(char(0)).append(char(0));         // empty pascal name (padded)
        const quint32 n = data.size();
        for (int i = 3; i >= 0; --i)
            blk.append(char((n >> (8 * i)) & 0xff));
        blk.append(data);
        if (data.size() & 1)
            blk.append(char(0));
        QBuffer buf(&blk);
        buf.open(QIODevice::ReadOnly);
        QPsdImageResourceBlock block(&buf);
        return QPsdResolutionInfo(block);
    }
    static QByteArray be32(quint32 v)
    {
        QByteArray a;
        for (int i = 3; i >= 0; --i)
            a.append(char((v >> (8 * i)) & 0xff));
        return a;
    }
    static QByteArray be16(quint16 v) { return QByteArray().append(char(v >> 8)).append(char(v & 0xff)); }

private slots:
    void resolutionValid();
    void resolutionDegenerate();
    void unitFloatValid();
    void unitFloatUnknownUnit();
    void unitFloatTruncated_data();
    void unitFloatTruncated();
    void enumValid();
    void enumBad_data();
    void enumBad();
};

void tst_SmallRobustness::resolutionValid()
{
    const auto r = resInfo(be32(300 << 16) + be16(1) + be16(1) + be32(150 << 16) + be16(2) + be16(2));
    QVERIFY(r.isValid());
    QCOMPARE(r.horizontalResolution(), 300.0);
    QCOMPARE(r.verticalResolution(), 150.0);
    QCOMPARE(r.verticalResolutionDisplayUnit(), QPsdResolutionInfo::Centimeters);
}

void tst_SmallRobustness::resolutionDegenerate()
{
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("zero horizontal"));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("unknown horizontal display unit 0"));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("unknown vertical display unit 99"));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("unknown width unit 65535"));
    const auto r = resInfo(be32(0) + be16(0) + be16(0xffff) + be32(0x80000000u) + be16(99) + be16(3));
    QVERIFY(r.isValid());
    QCOMPARE(r.horizontalResolution(), 72.0);
    QVERIFY(r.verticalResolution() > 0);
    QCOMPARE(r.horizontalResolutionDisplayUnit(), QPsdResolutionInfo::Inches);
    QCOMPARE(r.verticalResolutionDisplayUnit(), QPsdResolutionInfo::Inches);
    QCOMPARE(r.widthUnit(), QPsdResolutionInfo::Inches);
    QCOMPARE(r.heightUnit(), QPsdResolutionInfo::Points);
}

void tst_SmallRobustness::unitFloatValid()
{
    QByteArray d("#Pxl");
    QBuffer w;
    w.open(QIODevice::WriteOnly);
    QPsdSection::writeDouble(&w, 12.5);
    d += w.data();
    QBuffer b(&d);
    b.open(QIODevice::ReadOnly);
    quint32 len = d.size();
    QPsdUnitFloat u(&b, &len);
    QCOMPARE(u.unit(), QPsdUnitFloat::Pixels);
    QCOMPARE(u.value(), 12.5);
    QCOMPARE(len, 0u);
}

void tst_SmallRobustness::unitFloatUnknownUnit()
{
    QByteArray d("#Zzz");
    d += QByteArray(8, '\0');
    QBuffer b(&d);
    b.open(QIODevice::ReadOnly);
    quint32 len = d.size();
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("not a valid unit"));
    QPsdUnitFloat u(&b, &len);
    QCOMPARE(u.unit(), QPsdUnitFloat::None);
}

void tst_SmallRobustness::unitFloatTruncated_data()
{
    QTest::addColumn<int>("size");
    for (int n : {0, 1, 4, 7, 11})
        QTest::newRow(qPrintable(QString::number(n))) << n;
}

void tst_SmallRobustness::unitFloatTruncated()
{
    QFETCH(int, size);
    QByteArray d = QByteArray("#Pxl\x40\x29\0\0\0\0\0\0", 12).left(size);
    QBuffer b(&d);
    b.open(QIODevice::ReadOnly);
    quint32 len = d.size();
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("truncated"));
    QPsdUnitFloat u(&b, &len);
    QCOMPARE(u.unit(), QPsdUnitFloat::None);
    QCOMPARE(u.value(), 0.0);
    QCOMPARE(len, 0u);
}

void tst_SmallRobustness::enumValid()
{
    QByteArray d = be32(0) + "Ornt" + be32(0) + "Hrzn";
    QBuffer b(&d);
    b.open(QIODevice::ReadOnly);
    quint32 len = d.size();
    QPsdEnum e(&b, &len);
    QCOMPARE(e.type(), QByteArray("Ornt"));
    QCOMPARE(e.value(), QByteArray("Hrzn"));
    QCOMPARE(len, 0u);
}

void tst_SmallRobustness::enumBad_data()
{
    QTest::addColumn<QByteArray>("data");
    QTest::newRow("empty") << QByteArray();
    QTest::newRow("short-size") << QByteArray("\0\0", 2);
    QTest::newRow("negative-size") << (be32(0xffffffffu) + "abcd");
    QTest::newRow("huge-size") << (be32(0x7fffffffu) + "abcd");
    QTest::newRow("size-past-end") << (be32(100) + "abcd");
    QTest::newRow("missing-value") << (be32(0) + "Ornt");
    QTest::newRow("short-value") << (be32(0) + "Ornt" + be32(0) + "Hr");
}

void tst_SmallRobustness::enumBad()
{
    QFETCH(QByteArray, data);
    QBuffer b(&data);
    b.open(QIODevice::ReadOnly);
    quint32 len = data.size();
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("QPsdEnum"));
    QPsdEnum e(&b, &len);
    QVERIFY(len <= quint32(data.size()));   // no underflow
    Q_UNUSED(e);
}

QTEST_APPLESS_MAIN(tst_SmallRobustness)
#include "tst_smallrobustness.moc"
