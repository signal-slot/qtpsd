// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdsection.h>
#include <QtCore/QBuffer>
#include <QtTest/QtTest>

class Helper : public QPsdSection
{
public:
    using QPsdSection::skip;
    using QPsdSection::read;
    using QPsdSection::readU8;
    using QPsdSection::readU32;
    using EnsureSeek = QPsdSection::EnsureSeek;
};

class tst_SectionHelpers : public QObject
{
    Q_OBJECT
private slots:
    void readShortBufferDoesNotWrapLength()
    {
        QByteArray data("\x01\x02", 2);
        QBuffer buf(&data);
        QVERIFY(buf.open(QIODevice::ReadOnly));
        quint32 length = 2;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(".*"));
        Helper::readU32(&buf, &length);
        QCOMPARE(length, 0u);
    }
    void readMoreThanLengthDoesNotWrap()
    {
        QByteArray data(16, '\x01');
        QBuffer buf(&data);
        QVERIFY(buf.open(QIODevice::ReadOnly));
        quint32 length = 1;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(".*"));
        Helper::readU32(&buf, &length);
        QCOMPARE(length, 0u);
    }
    void validReadIsExact()
    {
        QByteArray data("\x00\x00\x01\x02\x03", 5);
        QBuffer buf(&data);
        QVERIFY(buf.open(QIODevice::ReadOnly));
        quint32 length = 5;
        QCOMPARE(Helper::readU32(&buf, &length), 0x102u);
        QCOMPARE(length, 1u);
        QCOMPARE(Helper::readU8(&buf, &length), quint8(3));
        QCOMPARE(length, 0u);
    }
    void skipDoesNotWrapLength()
    {
        QByteArray data(4, '\0');
        QBuffer buf(&data);
        QVERIFY(buf.open(QIODevice::ReadOnly));
        quint32 length = 2;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(".*"));
        Helper::skip(&buf, 10, &length);
        QCOMPARE(length, 0u);
    }
    void ensureSeekLoopTerminatesAtEof()
    {
        QByteArray data(4, '\0');
        QBuffer buf(&data);
        QVERIFY(buf.open(QIODevice::ReadOnly));
        int iterations = 0;
        {
            Helper::EnsureSeek es(&buf, 100);
            // guard: a spinning loop is cut off and fails the test
            while (es.bytesAvailable() > 0 && iterations < 1000) {
                buf.read(3);
                ++iterations;
            }
        }
        QVERIFY2(iterations < 1000, "bytesAvailable() never reached 0 at EOF");
    }
    void ensureSeekNeverNegative()
    {
        QByteArray data(8, '\0');
        QBuffer buf(&data);
        QVERIFY(buf.open(QIODevice::ReadOnly));
        Helper::EnsureSeek es(&buf, 2);
        buf.seek(6);
        QCOMPARE(es.bytesAvailable(), 0);
    }
};

QTEST_GUILESS_MAIN(tst_SectionHelpers)
#include "tst_sectionhelpers.moc"
