// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdAbstractImage>
#include <QtPsdCore/QPsdColorModeData>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtTest/QtTest>
#include <cstring>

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

// Native-endian floats, the layout the 32-bit conversions read.
static QByteArray floatBytes(const float *values, int count)
{
    QByteArray bytes(int(count) * int(sizeof(float)), '\0');
    memcpy(bytes.data(), values, size_t(count) * sizeof(float));
    return bytes;
}

// 16-bit grayscale sample as the conversion wrote it. Format_Grayscale16
// stores native-endian quint16, one per pixel.
static quint16 gray16At(const QImage &image, int x, int y)
{
    const auto *line = reinterpret_cast<const quint16 *>(image.constScanLine(y));
    return line[x];
}

class tst_ShortImageData : public QObject
{
    Q_OBJECT
private slots:
    void shortData_data();
    void shortData();
    void validDataStillConverts();
    void gray32Short_data();
    void gray32Short();
    void gray32CompleteConverts();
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

// A 32-bit grayscale layer is converted one 4-byte float per pixel, so a
// channel buffer that stops short of width * height * 4 must give a null image
// instead of reading past its end. The rows step across the exact boundary.
void tst_ShortImageData::gray32Short_data()
{
    QTest::addColumn<int>("bytes");
    QTest::addColumn<bool>("isNull");

    // 4x3 = 12 pixels, so 48 bytes are needed
    QTest::newRow("empty") << 0 << true;
    QTest::newRow("one-float") << 4 << true;
    QTest::newRow("all-but-one-float") << 44 << true;
    QTest::newRow("three-bytes-short") << 45 << true;
    QTest::newRow("complete") << 48 << false;
}

void tst_ShortImageData::gray32Short()
{
    QFETCH(int, bytes);
    QFETCH(bool, isNull);

    QPsdFileHeader header;
    header.setColorMode(QPsdFileHeader::Grayscale);
    header.setDepth(32);

    FakeImage image(4, 3, QByteArray(bytes, '\x7f'));
    image.setHeader(header);

    const QImage result = QtPsdGui::imageDataToImage(image, header, QPsdColorModeData(), QByteArray());
    if (isNull) {
        QVERIFY2(result.isNull(), "short 32-bit grayscale data must not be converted");
    } else {
        QVERIFY(!result.isNull());
        QCOMPARE(result.size(), QSize(4, 3));
        QCOMPARE(int(result.format()), int(QImage::Format_Grayscale16));
    }
}

// The guard must not change what a complete 32-bit grayscale layer converts to.
void tst_ShortImageData::gray32CompleteConverts()
{
    QPsdFileHeader header;
    header.setColorMode(QPsdFileHeader::Grayscale);
    header.setDepth(32);

    const float values[] = { 0.0f, -1.0f, 1.0f, 0.5f };
    FakeImage image(4, 1, floatBytes(values, 4));
    image.setHeader(header);

    const QImage result = QtPsdGui::imageDataToImage(image, header);
    QVERIFY(!result.isNull());
    QCOMPARE(result.size(), QSize(4, 1));
    QCOMPARE(int(result.format()), int(QImage::Format_Grayscale16));
    QCOMPARE(gray16At(result, 0, 0), quint16(0));      // 0.0 stays black
    QCOMPARE(gray16At(result, 1, 0), quint16(0));      // negative clamps to black
    QCOMPARE(gray16At(result, 2, 0), quint16(65535));  // 1.0 is white
    // 0.5 linear is 0.735356... after the sRGB encode, i.e. 48192 of 65535
    const int mid = gray16At(result, 3, 0);
    QVERIFY2(qAbs(mid - 48192) <= 1, qPrintable(QStringLiteral("mid grey is %1").arg(mid)));
}

QTEST_MAIN(tst_ShortImageData)
#include "tst_shortimagedata.moc"
