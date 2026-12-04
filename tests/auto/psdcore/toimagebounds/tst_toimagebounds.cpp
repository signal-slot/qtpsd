// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdChannelImageData>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdParser>
#include <QtTest/QtTest>

class tst_ToImageBounds : public QObject
{
    Q_OBJECT
private slots:
    void groupDividerBlendMode();
    void shortBuffer_data();
    void shortBuffer();
};

void tst_ToImageBounds::groupDividerBlendMode()
{
    const QString path = QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/blend-modes/group-divider-blend-mode.psd");
    if (path.isEmpty())
        QSKIP("psd-tools submodule not initialised");

    QPsdParser parser;
    parser.load(path);
    const auto header = parser.fileHeader();
    const int bpc = qMax<int>(header.depth() / 8, 1);

    const auto composite = parser.imageData();
    const QByteArray merged = composite.toImage(header.colorMode());
    QCOMPARE(merged.size() % (qsizetype(header.width()) * header.height() * bpc), 0);

    const auto layers = parser.layerAndMaskInformation().layerInfo().channelImageData();
    QVERIFY(!layers.isEmpty());
    for (const auto &layer : layers) {
        const qsizetype pixels = qsizetype(layer.width()) * layer.height();
        const QByteArray out = layer.toImage(header.colorMode());
        // Always a whole number of pixels, never more than 4 channels worth.
        if (pixels > 0) {
            QCOMPARE(out.size() % (pixels * bpc), 0);
            QVERIFY(out.size() <= pixels * bpc * 4);
        }
    }
}

void tst_ToImageBounds::shortBuffer_data()
{
    QTest::addColumn<int>("bufferSize");
    QTest::newRow("empty") << 0;
    QTest::newRow("one pixel") << 3;
    QTest::newRow("almost") << (4 * 4 * 3 - 1);
}

void tst_ToImageBounds::shortBuffer()
{
    QFETCH(int, bufferSize);

    QPsdFileHeader header;
    header.setWidth(4);
    header.setHeight(4);
    header.setDepth(8);
    header.setChannels(3);
    header.setColorMode(QPsdFileHeader::RGB);

    QPsdImageData image;
    image.setHeader(header);
    image.setWidth(4);
    image.setHeight(4);
    image.setImageData(QByteArray(bufferSize, char(0x7f)));

    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("toImage"));
    const QByteArray out = image.toImage(QPsdFileHeader::RGB);
    // 4x4 BGR, no alpha; missing pixels are zero.
    QCOMPARE(out.size(), qsizetype(4 * 4 * 3));
    // Planar R,G,B (16 bytes each); output is interleaved B,G,R.
    for (int i = 0; i < 16; ++i) {
        QCOMPARE(out.at(3 * i + 2), i < bufferSize ? char(0x7f) : char(0));
        QCOMPARE(out.at(3 * i + 1), 16 + i < bufferSize ? char(0x7f) : char(0));
        QCOMPARE(out.at(3 * i + 0), 32 + i < bufferSize ? char(0x7f) : char(0));
    }
}

QTEST_MAIN(tst_ToImageBounds)
#include "tst_toimagebounds.moc"
