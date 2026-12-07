// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// 16-bit documents keep their layer records in the top-level additional
// layer information block 'Lr16' (as 32-bit documents use 'Lr32'), not in
// the regular layer info. Without unpacking it a 16-bit document has no
// layers and only its merged composite can be shown.
//
// The only reference used is the Photoshop-merged composite (Image Data)
// stored in the same file.

#include <QtGui/QImage>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdLayerTreeItemModel>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_Lr16Layers : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void hasLayers_data();
    void hasLayers();
    void alphaLayerChannelOrder();
};

static QString zooFile(const QString &relativePath)
{
    return QStringLiteral(PSD_ZOO_DIR "/") + relativePath;
}

void tst_Lr16Layers::initTestCase()
{
    if (!QFileInfo::exists(zooFile(u"color_mode/depth_16bit_layers.psd"_s)))
        QSKIP("psd-zoo submodule not checked out");
}

void tst_Lr16Layers::hasLayers_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("psb/depth_16bit.psb") << u"psb/depth_16bit.psb"_s;
    QTest::newRow("color_mode/depth_16bit.psd") << u"color_mode/depth_16bit.psd"_s;
    QTest::newRow("color_mode/depth_16bit_layers.psd") << u"color_mode/depth_16bit_layers.psd"_s;
    QTest::newRow("color_mode/grayscale_16bit.psd") << u"color_mode/grayscale_16bit.psd"_s;
}

void tst_Lr16Layers::hasLayers()
{
    QFETCH(QString, file);
    const QString path = zooFile(file);
    QVERIFY2(QFileInfo::exists(path), qPrintable(path));

    QPsdParser parser;
    parser.load(path);
    QCOMPARE(parser.fileHeader().depth(), 16);
    const auto &layerAndMask = parser.layerAndMaskInformation();
    QVERIFY(layerAndMask.additionalLayerInformation().contains("Lr16"));
    QVERIFY(!layerAndMask.layerInfo().records().isEmpty());

    QPsdLayerTreeItemModel model;
    model.fromParser(parser);
    QVERIFY(model.rowCount() > 0);
}

void tst_Lr16Layers::alphaLayerChannelOrder()
{
    const QString path = zooFile(u"color_mode/depth_16bit_layers.psd"_s);
    QPsdParser parser;
    parser.load(path);
    const QPsdFileHeader header = parser.fileHeader();
    QCOMPARE(header.depth(), 16);
    QCOMPARE(header.colorMode(), QPsdFileHeader::RGB);

    const QImage composite = QtPsdGui::imageDataToImage(parser.imageData(), header,
                                                        parser.colorModeData(), parser.iccProfile());
    QVERIFY(!composite.isNull());

    // Records are stored bottom to top: the topmost pixel layer's opaque
    // pixels are what the composite shows, if it is a plain normal layer.
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (qsizetype i = records.size() - 1; i >= 0; --i) {
        const QPsdLayerRecord &record = records.at(i);
        const QRect rect = record.rect();
        if (rect.isEmpty())
            continue; // group markers and other non-pixel records
        // isVisible() returns the PSD "hidden" flag (bit 1).
        QVERIFY(!record.isVisible());
        QCOMPARE(record.blendMode(), QPsdBlend::Normal);
        QCOMPARE(record.opacity(), 255);
        QVERIFY(record.imageData().hasAlpha());

        const QImage layer = QtPsdGui::imageDataToImage(record.imageData(), header,
                                                        parser.colorModeData(), parser.iccProfile());
        QCOMPARE(layer.format(), QImage::Format_RGBA64);
        QCOMPARE(layer.size(), rect.size());

        int checked = 0;
        int asymmetric = 0;
        for (int y = 0; y < layer.height(); y += qMax(1, layer.height() / 8)) {
            for (int x = 0; x < layer.width(); x += qMax(1, layer.width() / 8)) {
                const QColor c = layer.pixelColor(x, y);
                if (c.alpha() != 255)
                    continue;
                const QPoint pos = rect.topLeft() + QPoint(x, y);
                if (!composite.rect().contains(pos))
                    continue;
                const QColor e = composite.pixelColor(pos);
                const auto msg = u"layer %1 at (%2,%3): rgb(%4,%5,%6), composite rgb(%7,%8,%9)"_s
                        .arg(QString::fromUtf8(record.name())).arg(pos.x()).arg(pos.y())
                        .arg(c.red()).arg(c.green()).arg(c.blue())
                        .arg(e.red()).arg(e.green()).arg(e.blue());
                QVERIFY2(qAbs(c.red() - e.red()) <= 2
                         && qAbs(c.green() - e.green()) <= 2
                         && qAbs(c.blue() - e.blue()) <= 2, qPrintable(msg));
                ++checked;
                if (qAbs(e.red() - e.blue()) > 16)
                    ++asymmetric;
            }
        }
        QVERIFY2(checked > 0, "no opaque pixel in the topmost layer");
        // A colour with R == B would not reveal a swapped channel order.
        QVERIFY2(asymmetric > 0, "the compared pixels do not tell R from B");
        return;
    }
    QFAIL("no pixel layer found");
}

QTEST_MAIN(tst_Lr16Layers)
#include "tst_lr16layers.moc"
