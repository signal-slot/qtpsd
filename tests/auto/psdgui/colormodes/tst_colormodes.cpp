// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtGui/QImage>
#include <QtPsdCore/QPsdColorSpace>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;

class tst_ColorModes : public QObject
{
    Q_OBJECT
private slots:
    void mergedImage_data();
    void mergedImage();
    void indexedPalette();
    void colorSpaceToString_data();
    void colorSpaceToString();

private:
    static QImage decode(const QString &name, QPsdFileHeader::ColorMode *mode = nullptr);
    static double meanDiff(const QImage &a, const QImage &b);
};

QImage tst_ColorModes::decode(const QString &name, QPsdFileHeader::ColorMode *mode)
{
    const QString path = QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/colormodes/"_L1 + name);
    if (path.isEmpty())
        return {};
    QPsdParser parser;
    parser.load(path);
    if (mode)
        *mode = parser.fileHeader().colorMode();
    const auto imageData = parser.imageData();
    if (imageData.width() == 0)
        return {};
    return QtPsdGui::imageDataToImage(imageData, parser.fileHeader(), parser.colorModeData(), parser.iccProfile())
        .convertToFormat(QImage::Format_RGB32);
}

double tst_ColorModes::meanDiff(const QImage &a, const QImage &b)
{
    double sum = 0;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x) {
            const QRgb p = a.pixel(x, y), q = b.pixel(x, y);
            sum += qAbs(qRed(p) - qRed(q)) + qAbs(qGreen(p) - qGreen(q)) + qAbs(qBlue(p) - qBlue(q));
        }
    return sum / (3.0 * a.width() * a.height());
}

void tst_ColorModes::mergedImage_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("twin");
    QTest::addColumn<double>("tolerance");
    QTest::addColumn<bool>("knownBad");

    // Each pair stores the same image in a different mode/depth; the
    // reference is the same-mode 8-bit sibling (or RGB for CMYK, which is
    // an approximate conversion).
    QTest::newRow("8bit_rgba") << "4x4_8bit_rgba.psd" << "4x4_8bit_rgb.psd" << 2.0 << false;
    QTest::newRow("8bit_duotone") << "4x4_8bit_duotone.psd" << "4x4_8bit_grayscale.psd" << 6.0 << false;
    QTest::newRow("8bit_cmyk") << "4x4_8bit_cmyk.psd" << "4x4_8bit_rgb.psd" << 40.0 << false;
    // 16/32-bit decoding lives in qpsdabstractimage/qpsdguiglobal (not owned by this item):
    // the low byte of each 16-bit sample is used instead of the high byte.
    QTest::newRow("16bit_rgb") << "4x4_16bit_rgb.psd" << "4x4_8bit_rgb.psd" << 2.0 << true;
    QTest::newRow("32bit_rgb") << "4x4_32bit_rgb.psd" << "4x4_8bit_rgb.psd" << 2.0 << true;
    QTest::newRow("16bit_grayscale") << "4x4_16bit_grayscale.psd" << "4x4_8bit_grayscale.psd" << 6.0 << true;
    QTest::newRow("32bit_grayscale") << "4x4_32bit_grayscale.psd" << "4x4_8bit_grayscale.psd" << 40.0 << true;
    QTest::newRow("16bit_cmyk") << "4x4_16bit_cmyk.psd" << "4x4_8bit_cmyk.psd" << 6.0 << true;
    QTest::newRow("16bit_lab") << "4x4_16bit_lab.psd" << "4x4_8bit_lab.psd" << 6.0 << true;
}

void tst_ColorModes::mergedImage()
{
    QFETCH(QString, file);
    QFETCH(QString, twin);
    QFETCH(double, tolerance);
    QFETCH(bool, knownBad);

    const QImage ref = decode(twin);
    if (ref.isNull())
        QSKIP("psd-tools submodule not checked out");
    const QImage img = decode(file);
    QVERIFY(!img.isNull());
    QCOMPARE(img.size(), ref.size());
    const double d = meanDiff(img, ref);
    if (knownBad)
        QEXPECT_FAIL("", "16/32-bit sample decoding is in qpsdabstractimage (other item)", Continue);
    QVERIFY2(d <= tolerance, qPrintable(u"mean diff %1 > %2"_s.arg(d).arg(tolerance)));
}

void tst_ColorModes::indexedPalette()
{
    const QString path = QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/colormodes/4x4_8bit_index_color.psd");
    if (path.isEmpty())
        QSKIP("psd-tools submodule not checked out");
    QPsdParser parser;
    parser.load(path);
    const QByteArray palette = parser.colorModeData().colorData();
    QCOMPARE(palette.size(), 768);
    const QByteArray idx = parser.imageData().toImage(QPsdFileHeader::Indexed);
    const QImage img = decode(u"4x4_8bit_index_color.psd"_s);
    QCOMPARE(img.size(), QSize(4, 4));
    QCOMPARE(idx.size(), 16);
    QEXPECT_FAIL("", "imageDataToImage reads the planar palette as interleaved (qpsdguiglobal, other item)", Abort);
    for (int i = 0; i < 16; ++i) {
        const uchar n = uchar(idx[i]);
        const QRgb expected = qRgb(uchar(palette[n]), uchar(palette[256 + n]), uchar(palette[512 + n]));
        QCOMPARE(img.pixel(i % 4, i / 4), expected);
    }
}

void tst_ColorModes::colorSpaceToString_data()
{
    QTest::addColumn<int>("id");
    QTest::addColumn<int>("v1");
    QTest::addColumn<int>("v2");
    QTest::addColumn<int>("v3");
    QTest::addColumn<int>("v4");
    QTest::addColumn<QString>("expected");
    // CMYK is stored inverted in descriptors: 65535 = no ink
    QTest::newRow("cmyk-white") << int(QPsdColorSpace::CMYK) << 65535 << 65535 << 65535 << 65535 << "#ffffff";
    QTest::newRow("cmyk-cyan") << int(QPsdColorSpace::CMYK) << 0 << 65535 << 65535 << 65535 << "#00ffff";
    QTest::newRow("cmyk-red") << int(QPsdColorSpace::CMYK) << 65535 << 0 << 0 << 65535 << "#ff0000";
    QTest::newRow("cmyk-black") << int(QPsdColorSpace::CMYK) << 65535 << 65535 << 65535 << 0 << "#000000";
    QTest::newRow("gray-white") << int(QPsdColorSpace::Grayscale) << 10000 << 0 << 0 << 0 << "#ffffff";
    QTest::newRow("lab-white") << int(QPsdColorSpace::Lab) << 10000 << 0 << 0 << 0 << "#ffffff";
    QTest::newRow("lab-black") << int(QPsdColorSpace::Lab) << 0 << 0 << 0 << 0 << "#000000";
}

void tst_ColorModes::colorSpaceToString()
{
    QFETCH(int, id);
    QFETCH(int, v1);
    QFETCH(int, v2);
    QFETCH(int, v3);
    QFETCH(int, v4);
    QFETCH(QString, expected);
    QPsdColorSpace cs;
    cs.setId(QPsdColorSpace::Id(id));
    cs.color().raw = {quint16(v1), quint16(v2), quint16(v3), quint16(v4)};
    QCOMPARE(cs.toString(), expected);
}

QTEST_APPLESS_MAIN(tst_ColorModes)
#include "tst_colormodes.moc"
