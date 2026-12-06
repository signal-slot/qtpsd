// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/qpsddescriptor.h>
#include <QtPsdCore/qpsdlayerandmaskinformation.h>
#include <QtPsdCore/qpsdlayerinfo.h>
#include <QtPsdCore/qpsdlayerrecord.h>
#include <QtPsdGui/qpsdadjustmentlayeritem.h>
#include <QtPsdGui/qpsdadjustments.h>
#include <QtPsdGui/qpsdcolorlookup.h>

using namespace QtPsdGui;
using namespace Qt::StringLiterals;

namespace {

// Builds .cube text for an n^3 table computed by `f`, red changing fastest.
template <typename F>
QByteArray makeCube(int n, F f, const char *eol = "\n")
{
    QByteArray text;
    text += "# synthetic test LUT"; text += eol;
    text += "TITLE \"test\""; text += eol;
    text += "LUT_3D_SIZE " + QByteArray::number(n); text += eol;
    text += eol;
    for (int b = 0; b < n; ++b)
        for (int g = 0; g < n; ++g)
            for (int r = 0; r < n; ++r) {
                float out[3];
                f(float(r) / (n - 1), float(g) / (n - 1), float(b) / (n - 1), out);
                text += QByteArray::number(out[0], 'f', 6) + ' '
                        + QByteArray::number(out[1], 'f', 6) + ' '
                        + QByteArray::number(out[2], 'f', 6);
                text += eol;
            }
    return text;
}

void identity(float r, float g, float b, float out[3]) { out[0] = r; out[1] = g; out[2] = b; }
void swapInvert(float r, float g, float b, float out[3]) { out[0] = 1 - b; out[1] = g; out[2] = 1 - r; }

bool closeTo(QRgb a, QRgb b, int tolerance = 1)
{
    return qAbs(qRed(a) - qRed(b)) <= tolerance && qAbs(qGreen(a) - qGreen(b)) <= tolerance
           && qAbs(qBlue(a) - qBlue(b)) <= tolerance && qAlpha(a) == qAlpha(b);
}

// A clrL adjustment layer record carrying `clrl` as its ALI value.
QPsdLayerRecord makeClrlRecord(const QVariant &clrl, quint8 opacity = 255)
{
    QHash<QByteArray, QVariant> ali;
    ali.insert("clrL", clrl);
    QPsdLayerRecord record;
    record.setOpacity(opacity);
    record.setAdditionalLayerInformation(ali);
    return record;
}

const QList<QRgb> samples = {
    qRgba(0, 0, 0, 255), qRgba(255, 255, 255, 255), qRgba(10, 20, 30, 128),
    qRgba(200, 100, 50, 255), qRgba(127, 128, 129, 0), qRgba(255, 0, 255, 77),
};

} // namespace

class tst_ColorLookup : public QObject
{
    Q_OBJECT
private slots:
    void cubeIdentity_data();
    void cubeIdentity();
    void cubeKnownMapping();
    void cubeTrilinear();
    void cubeDomain();
    void cube1D();
    void cubeInvalid_data();
    void cubeInvalid();
    void threeDL();
    void cubeHugeValues();
    void layerInformationMap();
    void layerInformationEmpty();
    void adjustmentLayer();
    void adjustmentOpacityAndMask();
    void adjustmentWithoutTable();
    void psdZoo();
};

void tst_ColorLookup::cubeIdentity_data()
{
    QTest::addColumn<int>("size");
    QTest::addColumn<QByteArray>("eol");
    QTest::newRow("2 LF") << 2 << QByteArray("\n");
    QTest::newRow("17 CRLF") << 17 << QByteArray("\r\n");
    QTest::newRow("33 CR") << 33 << QByteArray("\r");
}

void tst_ColorLookup::cubeIdentity()
{
    QFETCH(int, size);
    QFETCH(QByteArray, eol);
    const ColorLookup lut = ColorLookup::fromCube(makeCube(size, identity, eol.constData()));
    QVERIFY2(lut.isValid(), qPrintable(lut.errorString()));
    QCOMPARE(lut.size(), size);
    QCOMPARE(lut.table().size(), size * size * size * 3);
    QCOMPARE(lut.lutFormat(), ColorLookup::LutFormat::Cube);
    for (QRgb c : samples)
        QVERIFY2(closeTo(lut.apply(c), c, 0), qPrintable(QString::number(c, 16)));
}

void tst_ColorLookup::cubeKnownMapping()
{
    // A linear mapping is reproduced exactly by trilinear interpolation.
    const ColorLookup lut = ColorLookup::fromCube(makeCube(3, swapInvert));
    QVERIFY2(lut.isValid(), qPrintable(lut.errorString()));
    for (QRgb c : samples) {
        const QRgb expected = qRgba(255 - qBlue(c), qGreen(c), 255 - qRed(c), qAlpha(c));
        QVERIFY2(closeTo(lut.apply(c), expected), qPrintable(QString::number(c, 16)));
    }
}

void tst_ColorLookup::cubeTrilinear()
{
    // 2^3 table where output red is the product r*g*b: trilinear interpolation
    // of the corners gives r*g*b exactly; green/blue are constant.
    const QByteArray cube =
        "LUT_3D_SIZE 2\n"
        "0 0.5 0.25\n0 0.5 0.25\n0 0.5 0.25\n0 0.5 0.25\n"
        "0 0.5 0.25\n0 0.5 0.25\n0 0.5 0.25\n1 0.5 0.25\n";
    const ColorLookup lut = ColorLookup::fromCube(cube);
    QVERIFY2(lut.isValid(), qPrintable(lut.errorString()));
    float rgb[3] = { 0.5f, 0.5f, 0.5f };
    lut.apply(rgb);
    QCOMPARE_LE(qAbs(rgb[0] - 0.125f), 1e-6f);
    QCOMPARE_LE(qAbs(rgb[1] - 0.5f), 1e-6f);
    QCOMPARE_LE(qAbs(rgb[2] - 0.25f), 1e-6f);
    QVERIFY(closeTo(lut.apply(qRgb(255, 255, 255)), qRgb(255, 128, 64)));
    QVERIFY(closeTo(lut.apply(qRgb(255, 255, 0)), qRgb(0, 128, 64)));
}

void tst_ColorLookup::cubeDomain()
{
    // Domain 0..2: input 1.0 lands in the middle of the table.
    QByteArray cube = "DOMAIN_MIN 0 0 0\nDOMAIN_MAX 2 2 2\n" + makeCube(2, identity);
    const ColorLookup lut = ColorLookup::fromCube(cube);
    QVERIFY2(lut.isValid(), qPrintable(lut.errorString()));
    float rgb[3] = { 1.f, 0.5f, 2.f };
    lut.apply(rgb);
    QCOMPARE_LE(qAbs(rgb[0] - 0.5f), 1e-6f);
    QCOMPARE_LE(qAbs(rgb[1] - 0.25f), 1e-6f);
    QCOMPARE_LE(qAbs(rgb[2] - 1.f), 1e-6f);
}

void tst_ColorLookup::cube1D()
{
    // Per-channel inversion as a 1D LUT.
    const QByteArray cube = "LUT_1D_SIZE 2\n1 1 1\n0 0 0\n";
    const ColorLookup lut = ColorLookup::fromCube(cube);
    QVERIFY2(lut.isValid(), qPrintable(lut.errorString()));
    for (QRgb c : samples)
        QVERIFY(closeTo(lut.apply(c), qRgba(255 - qRed(c), 255 - qGreen(c), 255 - qBlue(c), qAlpha(c))));
}

void tst_ColorLookup::cubeInvalid_data()
{
    QTest::addColumn<QByteArray>("text");
    QTest::newRow("empty") << QByteArray();
    QTest::newRow("no size") << QByteArray("0 0 0\n1 1 1\n");
    QTest::newRow("too few") << QByteArray("LUT_3D_SIZE 2\n0 0 0\n1 1 1\n");
    QTest::newRow("bad number") << QByteArray("LUT_3D_SIZE 2\n0 0 x\n");
    QTest::newRow("size 1") << QByteArray("LUT_3D_SIZE 1\n0 0 0\n");
    QTest::newRow("huge") << QByteArray("LUT_3D_SIZE 100000\n");
}

void tst_ColorLookup::cubeInvalid()
{
    QFETCH(QByteArray, text);
    const ColorLookup lut = ColorLookup::fromCube(text);
    QCOMPARE(lut.status(), ColorLookup::Status::Invalid);
    QVERIFY(!lut.errorString().isEmpty());
    QCOMPARE(lut.apply(qRgb(1, 2, 3)), qRgb(1, 2, 3));
}

void tst_ColorLookup::cubeHugeValues()
{
    QByteArray text = "LUT_3D_SIZE 2\n";
    for (int i = 0; i < 8; ++i)
        text += (i & 1) ? "3e38 -3e38 3e38\n" : "-3e38 3e38 -3e38\n";
    const ColorLookup lut = ColorLookup::fromCube(text);
    QVERIFY(lut.status() != ColorLookup::Status::Ok);
    QVERIFY(!lut.errorString().isEmpty());
    QCOMPARE(lut.apply(qRgb(10, 128, 250)), qRgb(10, 128, 250));
}

void tst_ColorLookup::threeDL()
{
    // 2-point mesh, 12-bit output, blue changing fastest; maps to swapInvert.
    QByteArray text = "# test\r\nMesh 1 12\r\n0 1023\r\n";
    for (int r = 0; r < 2; ++r)
        for (int g = 0; g < 2; ++g)
            for (int b = 0; b < 2; ++b) {
                float out[3];
                swapInvert(r, g, b, out);
                text += QByteArray::number(int(out[0] * 4095)) + ' ' + QByteArray::number(int(out[1] * 4095))
                        + ' ' + QByteArray::number(int(out[2] * 4095)) + "\r\n";
            }
    const ColorLookup lut = ColorLookup::fromLutFile(text, ColorLookup::LutFormat::ThreeDL);
    QVERIFY2(lut.isValid(), qPrintable(lut.errorString()));
    QCOMPARE(lut.lutFormat(), ColorLookup::LutFormat::ThreeDL);
    for (QRgb c : samples) {
        const QRgb expected = qRgba(255 - qBlue(c), qGreen(c), 255 - qRed(c), qAlpha(c));
        QVERIFY2(closeTo(lut.apply(c), expected), qPrintable(QString::number(c, 16)));
    }
    // Format detection without a hint.
    QVERIFY(ColorLookup::fromLutFile(text).isValid());
    QCOMPARE(ColorLookup::fromLutFile(makeCube(2, identity)).lutFormat(), ColorLookup::LutFormat::Cube);
}

void tst_ColorLookup::layerInformationMap()
{
    // Same keys as the clrL descriptor, in a QVariantMap and in a QPsdDescriptor.
    QVariantMap map;
    map.insert(u"lookupType"_s, u"3DLUT"_s);
    map.insert(u"Nm  "_s, u"Swap"_s);
    map.insert(u"dither"_s, true);
    map.insert(u"LUTFormat"_s, u"LUTFormatCUBE"_s);
    map.insert(u"LUT3DFileName"_s, u"swap.cube"_s);
    map.insert(u"LUT3DFileData"_s, makeCube(3, swapInvert, "\r\n"));

    QHash<QByteArray, QVariant> hash;
    for (auto it = map.cbegin(); it != map.cend(); ++it)
        hash.insert(it.key().toLatin1(), it.value());
    QPsdDescriptor descriptor;
    descriptor.setClassID("null");
    descriptor.setData(hash);

    for (const QVariant &v : { QVariant(map), QVariant::fromValue(descriptor) }) {
        const ColorLookup lut = ColorLookup::fromLayerInformation(v);
        QVERIFY2(lut.isValid(), qPrintable(lut.errorString()));
        QCOMPARE(lut.name(), u"Swap"_s);
        QCOMPARE(lut.fileName(), u"swap.cube"_s);
        QCOMPARE(lut.lookupType(), ColorLookup::LookupType::Lut3D);
        QCOMPARE(lut.lutFormat(), ColorLookup::LutFormat::Cube);
        QVERIFY(lut.dither());
        QVERIFY(closeTo(lut.apply(qRgb(200, 100, 50)), qRgb(205, 100, 55)));
    }

    // ICC profile data is reported, not silently ignored.
    QVariantMap icc;
    icc.insert(u"lookupType"_s, u"abstractProfile"_s);
    icc.insert(u"profile"_s, QByteArray("not really an ICC profile"));
    const ColorLookup iccLut = ColorLookup::fromLayerInformation(icc);
    QCOMPARE(iccLut.status(), ColorLookup::Status::Unsupported);
    QCOMPARE(iccLut.lookupType(), ColorLookup::LookupType::AbstractProfile);
    QCOMPARE(iccLut.apply(qRgb(1, 2, 3)), qRgb(1, 2, 3));
}

void tst_ColorLookup::layerInformationEmpty()
{
    // A clrL block with an empty descriptor (no lookup chosen):
    // version 1, descriptor version 16, name "", classID "null", 0 items.
    const QByteArray raw = QByteArray::fromHex("0001" "00000010" "00000000" "00000000" "6e756c6c" "00000000");
    const ColorLookup lut = ColorLookup::fromLayerInformation(raw);
    QCOMPARE(lut.status(), ColorLookup::Status::NoTable);
    QCOMPARE(lut.apply(qRgba(1, 2, 3, 4)), qRgba(1, 2, 3, 4));

    QCOMPARE(ColorLookup::fromLayerInformation(QVariant()).status(), ColorLookup::Status::Invalid);
    QCOMPARE(ColorLookup::fromLayerInformation(QByteArray("xx")).status(), ColorLookup::Status::Invalid);
}

// A clrL adjustment layer is rendered through its decoded LUT by the shared
// adjustment path (the one QPsdAdjustmentItem::paint calls).
void tst_ColorLookup::adjustmentLayer()
{
    QVariantMap map;
    map.insert(u"lookupType"_s, u"3DLUT"_s);
    map.insert(u"LUTFormat"_s, u"LUTFormatCUBE"_s);
    map.insert(u"LUT3DFileData"_s, makeCube(3, swapInvert, "\r\n"));

    QHash<QByteArray, QVariant> hash;
    for (auto it = map.cbegin(); it != map.cend(); ++it)
        hash.insert(it.key().toLatin1(), it.value());
    QPsdDescriptor descriptor;
    descriptor.setClassID("null");
    descriptor.setData(hash);

    // The clrL plugin returns a QPsdDescriptor; plugin-less documents may
    // carry a QVariantMap. Both must render.
    for (const QVariant &clrl : { QVariant::fromValue(descriptor), QVariant(map) }) {
        const QPsdLayerRecord record = makeClrlRecord(clrl);
        QPsdAdjustmentLayerItem layer(record, "clrL");

        QImage image(samples.size(), 1, QImage::Format_ARGB32);
        for (int i = 0; i < samples.size(); ++i)
            image.setPixelColor(i, 0, QColor::fromRgba(samples[i]));

        QVERIFY(applyAdjustmentToImage(image, &layer));

        for (int i = 0; i < samples.size(); ++i) {
            const QRgb expected = qRgba(255 - qBlue(samples[i]), qGreen(samples[i]),
                                        255 - qRed(samples[i]), qAlpha(samples[i]));
            QVERIFY2(closeTo(image.pixel(i, 0), expected),
                     qPrintable(QStringLiteral("input %1 -> %2, expected %3")
                                    .arg(samples[i], 8, 16, u'0')
                                    .arg(image.pixel(i, 0), 8, 16, u'0')
                                    .arg(expected, 8, 16, u'0')));
        }
    }
}

void tst_ColorLookup::adjustmentOpacityAndMask()
{
    QVariantMap map;
    map.insert(u"LUTFormat"_s, u"LUTFormatCUBE"_s);
    map.insert(u"LUT3DFileData"_s, makeCube(2, swapInvert));

    // Layer opacity mixes the LUT result over the input, as for the other
    // adjustments
    {
        const QPsdLayerRecord record = makeClrlRecord(map, 128);
        QPsdAdjustmentLayerItem layer(record, "clrL");
        QImage image(1, 1, QImage::Format_ARGB32);
        image.setPixelColor(0, 0, QColor::fromRgba(qRgba(100, 200, 50, 255)));
        QVERIFY(applyAdjustmentToImage(image, &layer));
        const qreal w = 128.0 / 255.0;
        const QRgb p = image.pixel(0, 0);
        // swapInvert maps (100, 200, 50) -> (205, 200, 155)
        QCOMPARE(qAlpha(p), 255);
        QVERIFY2(qAbs(qRed(p) - qRound(100 + (205 - 100) * w)) <= 1, qPrintable(QString::number(qRed(p))));
        QVERIFY2(qAbs(qGreen(p) - 200) <= 1, qPrintable(QString::number(qGreen(p))));
        QVERIFY2(qAbs(qBlue(p) - qRound(50 + (155 - 50) * w)) <= 1, qPrintable(QString::number(qBlue(p))));
    }

    // The per-pixel weight mask gates the effect
    {
        const QPsdLayerRecord record = makeClrlRecord(map, 255);
        QPsdAdjustmentLayerItem layer(record, "clrL");
        QImage image(3, 1, QImage::Format_ARGB32);
        for (int x = 0; x < 3; ++x)
            image.setPixelColor(x, 0, QColor::fromRgba(qRgba(100, 200, 50, 255)));
        QImage mask(3, 1, QImage::Format_Grayscale8);
        uchar *m = mask.scanLine(0);
        m[0] = 0; m[1] = 128; m[2] = 255;
        QVERIFY(applyAdjustmentToImage(image, &layer, mask));
        const int weights[3] = { 0, 128, 255 };
        for (int x = 0; x < 3; ++x) {
            const qreal w = weights[x] / 255.0;
            const QRgb p = image.pixel(x, 0);
            QVERIFY2(qAbs(qRed(p) - qRound(100 + (205 - 100) * w)) <= 1, QString::number(x).toLatin1().constData());
            QVERIFY2(qAbs(qGreen(p) - 200) <= 1, QString::number(x).toLatin1().constData());
            QVERIFY2(qAbs(qBlue(p) - qRound(50 + (155 - 50) * w)) <= 1, QString::number(x).toLatin1().constData());
        }
    }
}

void tst_ColorLookup::adjustmentWithoutTable()
{
    QImage image(1, 1, QImage::Format_ARGB32);
    const QRgb color = qRgba(10, 20, 30, 40);
    image.setPixelColor(0, 0, QColor::fromRgba(color));

    // A fresh Color Lookup layer (descriptor without a table): implemented,
    // renders as the identity
    QPsdDescriptor empty;
    empty.setClassID("null");
    {
        const QPsdLayerRecord record = makeClrlRecord(QVariant::fromValue(empty));
        QPsdAdjustmentLayerItem layer(record, "clrL");
        QVERIFY(applyAdjustmentToImage(image, &layer));
        QCOMPARE(image.pixel(0, 0), color);
    }

    // A format the decoder cannot read stays unimplemented: the caller warns
    // and leaves the image untouched
    QVariantMap icc;
    icc.insert(u"lookupType"_s, u"abstractProfile"_s);
    icc.insert(u"profile"_s, QByteArray("not really an ICC profile"));
    {
        const QPsdLayerRecord record = makeClrlRecord(icc);
        QPsdAdjustmentLayerItem layer(record, "clrL");
        QVERIFY(!applyAdjustmentToImage(image, &layer));
        QCOMPARE(image.pixel(0, 0), color);
    }
}

void tst_ColorLookup::psdZoo()
{
    const QString dir = QFINDTESTDATA("../../3rdparty/psd-zoo/adjustment");
    if (dir.isEmpty() || !QFileInfo(dir).isDir())
        QSKIP("psd-zoo submodule not checked out");
    const QStringList files = QDir(dir).entryList({ u"color_lookup*.psd"_s, u"color_lookup*.psb"_s }, QDir::Files, QDir::Name);
    if (files.isEmpty())
        QSKIP("psd-zoo has no color_lookup files");

    for (const QString &file : files) {
        QPsdParser parser;
        parser.load(QDir(dir).filePath(file));
        int found = 0;
        const auto records = parser.layerAndMaskInformation().layerInfo().records();
        for (const auto &record : records) {
            const auto ali = record.additionalLayerInformation();
            if (!ali.contains("clrL"))
                continue;
            ++found;
            const QVariant value = ali.value("clrL");
            // The plugin returns the parsed descriptor with the raw block kept.
            QCOMPARE(value.typeId(), qMetaTypeId<QPsdDescriptor>());
            const QPsdDescriptor descriptor = value.value<QPsdDescriptor>();
            QVERIFY(!descriptor.rawData().isEmpty());

            const ColorLookup lut = ColorLookup::fromLayerInformation(value);
            const ColorLookup fromRaw = ColorLookup::fromLayerInformation(descriptor.rawData());
            qInfo().noquote() << file << "lookupType" << int(lut.lookupType()) << "format" << int(lut.lutFormat())
                              << "status" << int(lut.status()) << "size" << lut.size() << lut.errorString();
            QVERIFY2(lut.status() == ColorLookup::Status::Ok || lut.status() == ColorLookup::Status::NoTable,
                     qPrintable(file + u": "_s + lut.errorString()));
            QCOMPARE(fromRaw.status(), lut.status());
            QCOMPARE(fromRaw.size(), lut.size());
            if (lut.status() == ColorLookup::Status::NoTable) {
                for (QRgb c : samples)
                    QCOMPARE(lut.apply(c), c);
            }
        }
        QVERIFY2(found > 0, qPrintable(file + u": no clrL layer"_s));
    }
}

QTEST_GUILESS_MAIN(tst_ColorLookup)
#include "tst_colorlookup.moc"
