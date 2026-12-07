// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdAbstractImage>
#include <QtPsdCore/QPsdColorModeData>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtTest/QtTest>

// Synthetic image whose pixel data is whatever the test hands in; channel
// accessors are null so toImage() has nothing to pad from.
class FakeImage : public QPsdAbstractImage
{
public:
    FakeImage(quint32 w, quint32 h, const QByteArray &bytes, bool alpha = false)
        : m_bytes(bytes), m_alpha(alpha)
    {
        setWidth(w);
        setHeight(h);
    }
    QByteArray imageData() const override { return m_bytes; }
    bool hasAlpha() const override { return m_alpha; }

protected:
    const unsigned char *gray() const override { return nullptr; }
    const unsigned char *r() const override { return nullptr; }
    const unsigned char *g() const override { return nullptr; }
    const unsigned char *b() const override { return nullptr; }

private:
    QByteArray m_bytes;
    bool m_alpha;
};

class tst_ShortImageData : public QObject
{
    Q_OBJECT
private slots:
    void shortData_data();
    void shortData();
    void validDataStillConverts();
};

void tst_ShortImageData::shortData_data()
{
    QTest::addColumn<int>("mode");
    QTest::addColumn<int>("depth");
    QTest::addColumn<bool>("alpha");
    QTest::addColumn<QByteArray>("palette");

    using M = QPsdFileHeader;
    const QByteArray pal(768, '\x01');
    QTest::newRow("bitmap1") << int(M::Bitmap) << 1 << false << QByteArray();
    QTest::newRow("gray8") << int(M::Grayscale) << 8 << false << QByteArray();
    QTest::newRow("gray16") << int(M::Grayscale) << 16 << false << QByteArray();
    QTest::newRow("gray32") << int(M::Grayscale) << 32 << false << QByteArray();
    QTest::newRow("rgb8-alpha") << int(M::RGB) << 8 << true << QByteArray();
    QTest::newRow("rgb16-alpha") << int(M::RGB) << 16 << true << QByteArray();
    QTest::newRow("rgb32-alpha") << int(M::RGB) << 32 << true << QByteArray();
    QTest::newRow("indexed-palette") << int(M::Indexed) << 8 << false << pal;
    QTest::newRow("indexed-nopalette") << int(M::Indexed) << 8 << false << QByteArray();
}

void tst_ShortImageData::shortData()
{
    QFETCH(int, mode);
    QFETCH(int, depth);
    QFETCH(bool, alpha);
    QFETCH(QByteArray, palette);

    QPsdFileHeader header;
    header.setColorMode(QPsdFileHeader::ColorMode(mode));
    header.setDepth(depth);

    // 8x8 pixels need far more than 3 bytes in every branch
    FakeImage image(8, 8, QByteArray(3, '\x7f'), alpha);
    image.setHeader(header);

    // The synthetic data is too short; a null image must come back instead of an abort.
    const QImage result = QtPsdGui::imageDataToImage(image, header, QPsdColorModeData(), QByteArray());
    QVERIFY(result.isNull());
}

void tst_ShortImageData::validDataStillConverts()
{
    QPsdFileHeader header;
    header.setColorMode(QPsdFileHeader::Grayscale);
    header.setDepth(8);
    FakeImage image(4, 4, QByteArray(16, '\x40'));
    image.setHeader(header);
    const QImage result = QtPsdGui::imageDataToImage(image, header);
    QVERIFY(!result.isNull());
    QCOMPARE(result.size(), QSize(4, 4));
    QCOMPARE(qGray(result.pixel(1, 1)), 0x40);
}

QTEST_MAIN(tst_ShortImageData)
#include "tst_shortimagedata.moc"
