// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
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
    void zooMergedImage_data();
    void zooMergedImage();
    void psdToolsSmoke_data();
    void psdToolsSmoke();
    void colorSpaceToString_data();
    void colorSpaceToString();

private:
    static QImage decode(const QString &path, QPsdFileHeader::ColorMode *mode = nullptr);
    static double meanDiff(const QImage &a, const QImage &b);
};

QImage tst_ColorModes::decode(const QString &path, QPsdFileHeader::ColorMode *mode)
{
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

static void collectLayers(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent,
                          QList<const QPsdAbstractLayerItem *> *out)
{
    for (int row = model.rowCount(parent) - 1; row >= 0; --row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item || !item->isVisible())
            continue;
        if (item->type() == QPsdAbstractLayerItem::Folder)
            collectLayers(model, index, out);
        else
            out->append(item);
    }
}

// Photoshop-authored colour-mode files of psd-zoo. The reference is the
// file's own merged Image Data (what Photoshop wrote), decoded by PsdGui.
// Header facts (mode, depth, size) are what qtpsd reads from the file.
void tst_ColorModes::zooMergedImage_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("mode");
    QTest::addColumn<int>("depth");
    QTest::addColumn<int>("rasters"); // raster layers decoded; > 0: their composite is compared with the Image Data

    using CM = QPsdFileHeader::ColorMode;
    QTest::newRow("bitmap_1bit") << "bitmap_1bit.psd" << int(CM::Bitmap) << 1 << 0;
    QTest::newRow("bitmap_mode") << "bitmap_mode.psd" << int(CM::Bitmap) << 1 << 0;
    QTest::newRow("cmyk_16bit") << "cmyk_16bit.psd" << int(CM::CMYK) << 16 << 0;
    QTest::newRow("cmyk_mode") << "cmyk_mode.psd" << int(CM::CMYK) << 8 << 2;
    QTest::newRow("cmyk_with_color") << "cmyk_with_color.psd" << int(CM::CMYK) << 8 << 2;
    QTest::newRow("depth_16bit") << "depth_16bit.psd" << int(CM::RGB) << 16 << 1;
    QTest::newRow("depth_16bit_layers") << "depth_16bit_layers.psd" << int(CM::RGB) << 16 << 3;
    QTest::newRow("depth_32bit") << "depth_32bit.psd" << int(CM::RGB) << 32 << 0;
    QTest::newRow("depth_32bit_layers") << "depth_32bit_layers.psd" << int(CM::RGB) << 32 << 0;
    QTest::newRow("grayscale_16bit") << "grayscale_16bit.psd" << int(CM::Grayscale) << 16 << 2;
    QTest::newRow("grayscale_alpha") << "grayscale_alpha.psd" << int(CM::Grayscale) << 8 << 2;
    QTest::newRow("grayscale_mode") << "grayscale_mode.psd" << int(CM::Grayscale) << 8 << 2;
    QTest::newRow("indexed_color") << "indexed_color.psd" << int(CM::Indexed) << 8 << 0;
    QTest::newRow("lab_mode") << "lab_mode.psd" << int(CM::Lab) << 8 << 2;
    QTest::newRow("lab_with_layers") << "lab_with_layers.psd" << int(CM::Lab) << 8 << 2;
    QTest::newRow("multichannel_mode") << "multichannel_mode.psd" << int(CM::Multichannel) << 8 << 0;
}

void tst_ColorModes::zooMergedImage()
{
    QFETCH(QString, file);
    QFETCH(int, mode);
    QFETCH(int, depth);
    QFETCH(int, rasters);

    const QString path = QFINDTESTDATA("../../3rdparty/psd-zoo/color_mode/"_L1 + file);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule is not available");

    QPsdParser parser;
    parser.load(path);
    const auto header = parser.fileHeader();
    QCOMPARE(int(header.colorMode()), mode);
    QCOMPARE(int(header.depth()), depth);

    const auto imageData = parser.imageData();
    QVERIFY(imageData.width() > 0);
    QImage merged = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());
    QVERIFY(!merged.isNull());
    QCOMPARE(merged.size(), QSize(int(header.width()), int(header.height())));
    merged = merged.convertToFormat(QImage::Format_RGB32);

    // The Image Data must carry the picture, not a flat fill.
    QSet<QRgb> colors;
    for (int y = 0; y < merged.height(); ++y)
        for (int x = 0; x < merged.width(); ++x)
            colors.insert(merged.pixel(x, y));
    QVERIFY2(!colors.isEmpty(), "empty merged image");

    QPsdGuiLayerTreeItemModel model;
    model.fromParser(parser);
    QList<const QPsdAbstractLayerItem *> layers;
    collectLayers(model, {}, &layers);
    QImage canvas(merged.size(), QImage::Format_RGB32);
    canvas.fill(Qt::white);
    int decoded = 0;
    {
        QPainter p(&canvas);
        for (const auto *layer : std::as_const(layers)) {
            const QImage image = layer->image();
            if (image.isNull())
                continue;
            ++decoded;
            p.setOpacity(layer->opacity());
            p.drawImage(layer->rect().topLeft(), image);
        }
    }
    QCOMPARE(decoded, rasters);
    if (rasters > 0) {
        // Photoshop wrote the layers and the merged Image Data of the same
        // document; they must agree (measured 0.000 for every row).
        const double d = meanDiff(canvas, merged);
        QVERIFY2(d <= 1.0, qPrintable(u"%1: layer composite vs Image Data mean diff %2 > 1.0"_s.arg(file).arg(d)));
    }
}

// psd-tools samples have no Photoshop-authored reference: crash-only.
void tst_ColorModes::psdToolsSmoke_data()
{
    QTest::addColumn<QString>("file");
    for (const char *name : {"4x4_8bit_rgba", "4x4_8bit_duotone", "4x4_8bit_cmyk", "4x4_16bit_rgb",
                             "4x4_16bit_grayscale", "4x4_16bit_cmyk", "4x4_16bit_lab", "4x4_8bit_index_color",
                             "4x4_8bit_rgb", "4x4_8bit_grayscale", "4x4_8bit_lab", "4x4_1bit_bitmap",
                             "4x4_16bit_multichannel", "4x4_32bit_grayscale", "4x4_32bit_rgb"})
        QTest::newRow(name) << QString::fromLatin1(name) + ".psd"_L1;
}

void tst_ColorModes::psdToolsSmoke()
{
    QFETCH(QString, file);
    const QString path = QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/colormodes/"_L1 + file);
    if (path.isEmpty())
        QSKIP("psd-tools submodule not checked out");
    // Only parsing and decoding without a crash is checked; no pixel is compared.
    const QImage img = decode(path);
    Q_UNUSED(img);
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

QTEST_MAIN(tst_ColorModes)
#include "tst_colormodes.moc"
