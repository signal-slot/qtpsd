// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>

// These ag-psd files score ~0% for "Image Data" against the Photoshop render
// because the merged composite stored in the file is a blank placeholder (the
// writer/Photoshop without "maximize compatibility" stores opaque white, or
// fully transparent when the document has an alpha channel), not because the
// decoder is wrong. This test pins that: the decoder must reproduce the stored
// composite exactly (right size, one pixel per sample, blank placeholder), so a
// regression in RLE/channel/alpha handling is caught, and nobody "fixes" the
// score by faking a composite from the layers inside the decoder.
class tst_CompositeDecode : public QObject
{
    Q_OBJECT
private slots:
    void blankPlaceholder_data();
    void blankPlaceholder();
};

void tst_CompositeDecode::blankPlaceholder_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<bool>("transparent");
    const char *opaque[] = {
        "read/lantern/src", "read/layer-comps/src", "read-write/layer-comps/src",
        "read/animation-offset/src", "read-write/animation-offset/src",
        "read/smart-object-png/src", "write/groups/original", "write/float-size/expected",
        "read-write/stroke/src",
    };
    for (auto p : opaque)
        QTest::newRow(p) << QString::fromLatin1(p) << false;
    QTest::newRow("write/group-blend/expected") << u"write/group-blend/expected"_s << true;
}

void tst_CompositeDecode::blankPlaceholder()
{
    QFETCH(QString, path);
    QFETCH(bool, transparent);
    const QString psd = QFINDTESTDATA("../../3rdparty/ag-psd/test/" + path + ".psd");
    if (psd.isEmpty())
        QSKIP("ag-psd submodule not checked out");

    QPsdParser parser;
    parser.load(psd);
    const auto header = parser.fileHeader();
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

QTEST_MAIN(tst_CompositeDecode)
#include "tst_compositedecode.moc"
