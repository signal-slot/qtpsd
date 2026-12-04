// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdImageResources>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>

// These ag-psd files score ~0% for "Image Data" against the Photoshop render
// because the merged composite stored in the file is a blank placeholder, not
// because the decoder is wrong. Photoshop saved most of them with "Maximize
// Compatibility" off: the Version Info resource (1057) says
// hasRealMergedData = 0 and the composite is opaque white. Photoshop itself
// ignores such a composite and rebuilds the image from the layers. The ag-psd
// writer output (write/float-size, write/group-blend) has no Version Info and
// a blank composite (white, or fully transparent with an alpha channel). This test pins that: the decoder must reproduce the stored
// composite exactly (right size, one pixel per sample, blank placeholder), so a
// regression in RLE/channel/alpha handling is caught, and nobody "fixes" the
// score by faking a composite from the layers inside the decoder.
class tst_CompositeDecode : public QObject
{
    Q_OBJECT
private slots:
    void blankPlaceholder_data();
    void blankPlaceholder();
    void truncatedRawData();
};

void tst_CompositeDecode::blankPlaceholder_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<bool>("transparent");
    QTest::addColumn<bool>("photoshopPlaceholder");
    const char *opaque[] = {
        "read/lantern/src", "read/layer-comps/src", "read-write/layer-comps/src",
        "read/animation-offset/src", "read-write/animation-offset/src",
        "read-write/layer-comps/expected", "read-write/animation-offset/expected",
        "read/smart-object-png/src", "read/smart-object-png/expected", "write/groups/original",
        "read-write/stroke/src", "read-write/stroke/expected",
        "read-write/smart-filters/src", "read-write/smart-filters-2/src",
    };
    for (auto p : opaque)
        QTest::newRow(p) << QString::fromLatin1(p) << false << true;
    // Written by ag-psd itself, no Version Info resource.
    QTest::newRow("write/float-size/expected") << QStringLiteral("write/float-size/expected") << false << false;
    QTest::newRow("write/group-blend/expected") << QStringLiteral("write/group-blend/expected") << true << false;
}

void tst_CompositeDecode::blankPlaceholder()
{
    QFETCH(QString, path);
    QFETCH(bool, transparent);
    QFETCH(bool, photoshopPlaceholder);
    const QString psd = QFINDTESTDATA("../../3rdparty/ag-psd/test/" + path + ".psd");
    if (psd.isEmpty())
        QSKIP("ag-psd submodule not checked out");

    QPsdParser parser;
    parser.load(psd);
    const auto header = parser.fileHeader();

    // Version Info: 4-byte version followed by the hasRealMergedData byte.
    bool hasVersionInfo = false;
    bool hasRealMergedData = true;
    for (const auto &block : parser.imageResources().imageResourceBlocks()) {
        if (block.id() == 1057 && block.data().size() > 4) {
            hasVersionInfo = true;
            hasRealMergedData = block.data().at(4) != 0;
        }
    }
    QCOMPARE(hasVersionInfo, photoshopPlaceholder);
    QVERIFY(!hasRealMergedData || !photoshopPlaceholder);

    const auto imageData = parser.imageData();
    QCOMPARE(imageData.width(), header.width());
    QCOMPARE(imageData.height(), header.height());

    const QImage image = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());
    QVERIFY(!image.isNull());
    QCOMPARE(image.size(), QSize(int(header.width()), int(header.height())));
    QCOMPARE(image.hasAlphaChannel(), transparent);

    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    const QRgb expected = transparent ? qRgba(0, 0, 0, 0) : qRgb(255, 255, 255);
    qsizetype bad = 0;
    for (int y = 0; y < argb.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        for (int x = 0; x < argb.width(); ++x)
            bad += line[x] != expected;
    }
    QCOMPARE(bad, 0);
}

// The raw composite of this file is shorter than its header promises. The
// decoder must zero-fill so the channel pointers stay inside the buffer
// (reading past it crashed on Windows).
void tst_CompositeDecode::truncatedRawData()
{
    const QString psd = QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/blend-modes/group-divider-blend-mode.psd");
    if (psd.isEmpty())
        QSKIP("psd-tools submodule not checked out");

    QPsdParser parser;
    parser.load(psd);
    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    QCOMPARE(imageData.imageData().size(),
             qsizetype(header.width()) * header.height() * header.channels() * (header.depth() / 8));
    const QImage image = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());
    QVERIFY(!image.isNull());
    QCOMPARE(image.size(), QSize(int(header.width()), int(header.height())));
}

QTEST_MAIN(tst_CompositeDecode)
#include "tst_compositedecode.moc"
