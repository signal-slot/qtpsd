// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdSection>
#include <QtCore/QBuffer>
#include <QtTest/QtTest>

#include <atomic>
#include <thread>

class Helper : public QPsdSection
{
public:
    using QPsdSection::skip;
    using QPsdSection::read;
    using QPsdSection::readU32;
    using QPsdSection::readU16;
    using QPsdSection::readU32LE;

    // Counts iterations of a bytesAvailable() loop, capped so a hang is a failure.
    static int drain(QIODevice *io, qint64 length, int cap)
    {
        EnsureSeek es(io, length);
        int n = 0;
        while (es.bytesAvailable() > 0 && n < cap) {
            readU16(io);
            ++n;
        }
        return n;
    }
};

class tst_SectionHelpers : public QObject
{
    Q_OBJECT
private slots:
    void readDoesNotWrapLength();
    void readLEDoesNotWrapLength();
    void skipDoesNotWrapLength();
    void shortReadIsZeroFilled();
    void validReadsUnchanged();
    void bytesAvailableTerminatesAtEof();
    void bytesAvailableNeverNegative();
};

void tst_SectionHelpers::readDoesNotWrapLength()
{
    QBuffer b;
    b.setData(QByteArray(16, '\x01'));
    b.open(QIODevice::ReadOnly);
    quint32 length = 2;
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("exceeds"));
    Helper::readU32(&b, &length);
    QCOMPARE(length, quint32(0));
}

void tst_SectionHelpers::readLEDoesNotWrapLength()
{
    QBuffer b;
    b.setData(QByteArray(16, '\x01'));
    b.open(QIODevice::ReadOnly);
    quint32 length = 1;
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("exceeds"));
    Helper::readU32LE(&b, &length);
    QCOMPARE(length, quint32(0));
}

void tst_SectionHelpers::skipDoesNotWrapLength()
{
    QBuffer b;
    b.setData(QByteArray(16, '\x01'));
    b.open(QIODevice::ReadOnly);
    quint32 length = 3;
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("exceeds"));
    Helper::skip(&b, 8, &length);
    QCOMPARE(length, quint32(0));
}

void tst_SectionHelpers::shortReadIsZeroFilled()
{
    QBuffer b;
    b.setData(QByteArray("\x12\x34", 2));
    b.open(QIODevice::ReadOnly);
    quint32 length = 100;
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("short read"));
    const quint32 v = Helper::readU32(&b, &length);
    QCOMPARE(v, quint32(0x12340000));
    QCOMPARE(length, quint32(96));
}

void tst_SectionHelpers::validReadsUnchanged()
{
    QBuffer b;
    b.setData(QByteArray("\x00\x00\x00\x05\x00\x07\xff", 7));
    b.open(QIODevice::ReadOnly);
    quint32 length = 7;
    QCOMPARE(Helper::readU32(&b, &length), quint32(5));
    QCOMPARE(length, quint32(3));
    Helper::skip(&b, 1, &length);
    QCOMPARE(length, quint32(2));
    QCOMPARE(Helper::readU16(&b, &length), quint16(0x07ff));
    QCOMPARE(length, quint32(0));
}

void tst_SectionHelpers::bytesAvailableTerminatesAtEof()
{
    // The declared length is larger than the buffer: the loop must stop at EOF.
    QBuffer b;
    b.setData(QByteArray(6, '\x01'));
    b.open(QIODevice::ReadOnly);
    std::atomic<int> n(-1);
    std::thread t([&] { n = Helper::drain(&b, 1000, 100000); });
    t.join();
    QCOMPARE(n.load(), 3);
}

void tst_SectionHelpers::bytesAvailableNeverNegative()
{
    QBuffer b;
    b.setData(QByteArray(8, '\x01'));
    b.open(QIODevice::ReadOnly);
    QCOMPARE(Helper::drain(&b, 4, 100), 2);
}

QTEST_MAIN(tst_SectionHelpers)
#include "tst_sectionhelpers.moc"
