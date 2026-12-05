// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdAdditionalLayerInformation>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdParser>
#include <QtTest/QtTest>
#include <QtCore/QBuffer>
#include <QtCore/QTemporaryFile>

// A bad additional layer info signature must not abort the process.
static const char badSig[] =
    "OEJQUwABAAAAAAAAAAEAAAABAAAAAQAIAAEAAAAAAAAAAAAAAFIAAABKAAEAAAAAAAAAAAAAAAEAAAABAAEAAAAAAAA4QklNbm9ybf8AAAAAAAAgAAAAAAAAAAABYQAAWFhYWGxjbHIAAAAIAAAAAAAAAAAAAAAA";

class tst_AliSignature : public QObject
{
    Q_OBJECT
private slots:
    void stopsAtBadSignature();
    void badSignature();
};

static int parseLayers(const QString &path)
{
    QPsdParser p;
    p.load(path);
    return p.layerAndMaskInformation().layerInfo().records().size();
}

void tst_AliSignature::stopsAtBadSignature()
{
    QByteArray data;
    data += "8BIMXXXX";
    data += QByteArray::fromHex("00000004") + "abcd";
    data += "ZZZZXXXX"; // bad signature
    data += QByteArray::fromHex("00000000");
    data += QByteArray(32, '\0');
    QBuffer buf(&data);
    QVERIFY(buf.open(QIODevice::ReadOnly));

    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("not supported"));
    QPsdAdditionalLayerInformation first(&buf);
    QCOMPARE(first.key(), QByteArray("XXXX"));

    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("bad signature"));
    QPsdAdditionalLayerInformation bad(&buf);
    QVERIFY(bad.key().isEmpty());
    // The device is left at its end so that callers looping on their
    // remaining length stop.
    QVERIFY(buf.atEnd());
}

// The published fixture has a channel with length 0, which trips an assert in
// QPsdChannelImageData (the business of the imagedata-robustness item). To check
// the one-layer expectation independently of that, give the channel valid data:
// length 3 = compression (raw) + one byte, and grow the enclosing lengths.
static QByteArray fixtureWithValidChannel()
{
    QByteArray d = QByteArray::fromBase64(badSig);
    auto put32 = [&](int off, quint32 v) {
        for (int i = 0; i < 4; ++i)
            d[off + i] = char(v >> (24 - 8 * i));
    };
    auto get32 = [&](int off) {
        quint32 v = 0;
        for (int i = 0; i < 4; ++i)
            v = (v << 8) | quint8(d.at(off + i));
        return v;
    };
    put32(0x40, 3);                         // channel data length
    put32(0x22, get32(0x22) + 3);           // layer and mask information length
    put32(0x26, get32(0x26) + 3);           // layer info length
    d += QByteArray(3, '\0');               // compression 0 (raw) + one pixel
    return d;
}

void tst_AliSignature::badSignature()
{
    QTemporaryFile f;
    QVERIFY(f.open());
    f.write(fixtureWithValidChannel());
    f.close();

    // Since the layer record loop checks the signature itself, the parser may
    // or may not reach the bad signature; either way it must not abort.
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("ends before the image data"));
    QCOMPARE(parseLayers(f.fileName()), 1);
}

QTEST_MAIN(tst_AliSignature)
#include "tst_alisignature.moc"
