// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/qpsddescriptor.h>
#include <QtPsdCore/qpsdlayerrecord.h>
#include <QtPsdCore/qpsdlayerandmaskinformation.h>
#include <QtPsdCore/qpsdimagedata.h>
#include <QtPsdGui/qpsdadjustmentlayeritem.h>
#include <QtPsdGui/qpsdadjustments.h>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <cmath>
#include <limits>

using namespace QtPsdGui;
using namespace Qt::StringLiterals;

namespace {

// A clrd (Camera Raw: clarity / dehaze) adjustment layer record.
QPsdLayerRecord makeRecord(const QVariant &clrd, quint8 opacity = 255, const QByteArray &key = "clrd")
{
    QHash<QByteArray, QVariant> ali;
    ali.insert(key, clrd);
    QPsdLayerRecord record;
    record.setOpacity(opacity);
    record.setAdditionalLayerInformation(ali);
    return record;
}

QVariantMap dehazeMap(double dehaze)
{
    QVariantMap map;
    map.insert(u"dehaze"_s, dehaze);
    return map;
}

// A hazy synthetic scene: coloured, textured content J seen through uniform
// haze, I = J * t + A * (1 - t), so every channel is compressed toward A.
QImage hazyImage(int size = 48, int alpha = 255)
{
    QImage image(size, size, QImage::Format_ARGB32);
    const double A[3] = { 205, 210, 220 };
    const double t = 0.55;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const double u = double(x) / (size - 1);
            const double v = double(y) / (size - 1);
            const double J[3] = { 255 * u, 255 * v, 255 * (1 - u) * (0.3 + 0.7 * ((x / 6 + y / 6) % 2)) };
            int c[3];
            for (int i = 0; i < 3; ++i)
                c[i] = qBound(0, qRound(J[i] * t + A[i] * (1 - t)), 255);
            image.setPixel(x, y, qRgba(c[0], c[1], c[2], alpha));
        }
    }
    return image;
}

double lumaStdDev(const QImage &image)
{
    double sum = 0, sum2 = 0;
    const qint64 n = qint64(image.width()) * image.height();
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x) {
            const QRgb p = image.pixel(x, y);
            const double l = 0.2126 * qRed(p) + 0.7152 * qGreen(p) + 0.0722 * qBlue(p);
            sum += l;
            sum2 += l * l;
        }
    const double mean = sum / n;
    return std::sqrt(qMax(0.0, sum2 / n - mean * mean));
}

double meanSaturation(const QImage &image)
{
    double sum = 0;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            sum += QColor::fromRgb(image.pixel(x, y)).hsvSaturationF();
    return sum / (qint64(image.width()) * image.height());
}

double meanAbsDiff(const QImage &a, const QImage &b)
{
    double sum = 0;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x) {
            const QRgb p = a.pixel(x, y), q = b.pixel(x, y);
            sum += qAbs(qRed(p) - qRed(q)) + qAbs(qGreen(p) - qGreen(q)) + qAbs(qBlue(p) - qBlue(q));
        }
    return sum / (3.0 * a.width() * a.height());
}

// Same metric as tests/auto/psdexporter/similarity (compareImages), which
// scripts/measure_qpsdview_similarity.sh reports in the QPsdView column.
double compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return 0.0;
    const QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    const QImage b = img2.convertToFormat(QImage::Format_ARGB32);

    auto over = [](QRgb p) {
        const int al = qAlpha(p);
        return std::array<int, 3> { (qRed(p) * al + 255 * (255 - al)) / 255,
                                    (qGreen(p) * al + 255 * (255 - al)) / 255,
                                    (qBlue(p) * al + 255 * (255 - al)) / 255 };
    };
    auto hsv = [](const std::array<int, 3> &c) {
        const double rf = c[0] / 255.0, gf = c[1] / 255.0, bf = c[2] / 255.0;
        const double cmax = qMax(qMax(rf, gf), bf), cmin = qMin(qMin(rf, gf), bf);
        const double diff = cmax - cmin;
        double h = 0.0;
        if (diff > 0.0) {
            if (cmax == rf)
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            else if (cmax == gf)
                h = 60.0 * ((bf - rf) / diff + 2.0);
            else
                h = 60.0 * ((rf - gf) / diff + 4.0);
        }
        if (h < 0.0)
            h += 360.0;
        return std::array<double, 3> { h, cmax > 0.0 ? diff / cmax : 0.0, cmax };
    };
    auto dist = [&](QRgb p1, QRgb p2) {
        const auto h1 = hsv(over(p1)), h2 = hsv(over(p2));
        double hd = qAbs(h1[0] - h2[0]);
        if (hd > 180.0)
            hd = 360.0 - hd;
        hd /= 180.0;
        const double sd = qAbs(h1[1] - h2[1]);
        const double vd = qAbs(h1[2] - h2[2]);
        return qMax(hd * 0.3 + sd * 0.3 + vd * 0.4, vd);
    };
    constexpr double rampStart = 0.08, rampFull = 0.30;
    auto ramp = [&](double d) { return qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0); };

    const int w = a.width(), h = a.height();
    double total = 0.0;
    qint64 content = 0;
    for (int y = 0; y < h; ++y) {
        const QRgb *la = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *lb = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const auto c1 = over(la[x]), c2 = over(lb[x]);
            if (c1[0] >= 250 && c1[1] >= 250 && c1[2] >= 250
                && c2[0] >= 250 && c2[1] >= 250 && c2[2] >= 250)
                continue;
            ++content;
            double d = dist(la[x], lb[x]);
            if (d > rampStart) {
                for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                    const int ny = y + dy;
                    if (ny < 0 || ny >= h)
                        continue;
                    for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                        const int nx = x + dx;
                        if (nx < 0 || nx >= w || (dx == 0 && dy == 0))
                            continue;
                        d = qMin(d, dist(la[x], reinterpret_cast<const QRgb *>(b.constScanLine(ny))[nx]));
                        d = qMin(d, dist(reinterpret_cast<const QRgb *>(a.constScanLine(ny))[nx], lb[x]));
                    }
                }
            }
            total += ramp(d);
        }
    }
    return content == 0 ? 100.0 : 100.0 * (1.0 - total / double(content));
}

QImage renderPsdView(const QString &filePath)
{
    QPsdParser parser;
    parser.load(filePath);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const QSize canvasSize = model.size();
    if (canvasSize.isEmpty())
        return QImage();

    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({ 1, 1, 1, 1 }));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    view.render(&painter);
    return rendered;
}

// The Photoshop-merged composite ("Image Data") of the file, as
// tst_image_data_to_image generateImages saves it.
QImage photoshopComposite(const QString &filePath)
{
    QPsdParser parser;
    parser.load(filePath);
    const auto imageData = parser.imageData();
    if (imageData.width() <= 0 || imageData.height() <= 0)
        return QImage();
    QImage image = imageDataToImage(imageData, parser.fileHeader(), parser.colorModeData(),
                                    parser.iccProfile());
    if (!parser.layerAndMaskInformation().hasMergedAlpha())
        image = image.convertToFormat(QImage::Format_RGB32);
    return image;
}

// Current QPsdView similarity (percent) minus 2.0 pp, per psd-zoo file
// (relative path without extension), measured with
// scripts/measure_qpsdview_similarity.sh --filter 'adjustment/*dehaze*'.
const QList<QPair<QString, double>> floors = {
    { u"adjustment/clarity_dehaze"_s, 98.0 },
    { u"adjustment/clarity_dehaze_both"_s, 98.0 },
    { u"adjustment/clarity_dehaze_max"_s, 95.76 },
    { u"adjustment/dehaze_negative"_s, 98.0 },
    { u"adjustment/dehaze_positive"_s, 98.0 },
};

// The similarity metric above saturates at 100 on these files, so the Dehaze
// fit is also held by the mean absolute error (8-bit levels, RGB) of the
// QPsdView render against the Photoshop composite. Ceilings are the error
// after the mid-amount re-fit plus about 0.1-0.25; the errors before it were
// dehaze_positive 5.22, clarity_dehaze_both 6.48 and dehaze_negative 2.61.
// clarity_dehaze_max (amount 100, 3.79) guards the full-strength fit.
const QList<QPair<QString, double>> errorCeilings = {
    { u"adjustment/dehaze_positive"_s, 3.2 },      // dehaze 50: 2.95
    { u"adjustment/clarity_dehaze_both"_s, 3.0 },  // clarity 40, dehaze 20: 2.76
    { u"adjustment/dehaze_negative"_s, 1.2 },      // dehaze -30: 1.02
    { u"adjustment/clarity_dehaze_max"_s, 3.9 },   // clarity 100, dehaze 100: 3.79
};

} // namespace

class tst_Dehaze : public QObject
{
    Q_OBJECT
private slots:
    void zeroLeavesImageUnchanged();
    void positiveIncreasesContrast();
    void negativeDecreasesContrast();
    void descriptorAndMapAgree();
    void alphaIsKept();
    void weightMaskZeroMeansNoChange();
    void weightMaskScalesEffect();
    void opacityScalesEffect();
    void clarityOnly();
    void grainIsUnrendered();
    void malformedData_data();
    void malformedData();
    void tinyImages();
    void psdZooFloor_data();
    void psdZooFloor();
    void psdZooMeanError_data();
    void psdZooMeanError();
};

void tst_Dehaze::zeroLeavesImageUnchanged()
{
    const QImage original = hazyImage();
    for (const QVariant &v : { QVariant(dehazeMap(0.0)), QVariant(QVariantMap()) }) {
        const QPsdLayerRecord record = makeRecord(v);
        QPsdAdjustmentLayerItem layer(record, "clrd");
        QImage image = original;
        applyAdjustmentToImage(image, &layer);
        QCOMPARE(image, original);
    }
}

void tst_Dehaze::positiveIncreasesContrast()
{
    const QImage original = hazyImage();
    const QPsdLayerRecord record = makeRecord(dehazeMap(60));
    QPsdAdjustmentLayerItem layer(record, "clrd");
    QImage image = original;
    QVERIFY(applyAdjustmentToImage(image, &layer));
    QVERIFY(image != original);
    QVERIFY2(lumaStdDev(image) > lumaStdDev(original) * 1.05,
             qPrintable(u"%1 vs %2"_s.arg(lumaStdDev(image)).arg(lumaStdDev(original))));
    QVERIFY2(meanSaturation(image) > meanSaturation(original),
             qPrintable(u"%1 vs %2"_s.arg(meanSaturation(image)).arg(meanSaturation(original))));
}

void tst_Dehaze::negativeDecreasesContrast()
{
    const QImage original = hazyImage();
    const QPsdLayerRecord record = makeRecord(dehazeMap(-60));
    QPsdAdjustmentLayerItem layer(record, "clrd");
    QImage image = original;
    QVERIFY(applyAdjustmentToImage(image, &layer));
    QVERIFY(image != original);
    QVERIFY2(lumaStdDev(image) < lumaStdDev(original) * 0.95,
             qPrintable(u"%1 vs %2"_s.arg(lumaStdDev(image)).arg(lumaStdDev(original))));
    QVERIFY2(meanSaturation(image) < meanSaturation(original),
             qPrintable(u"%1 vs %2"_s.arg(meanSaturation(image)).arg(meanSaturation(original))));
}

void tst_Dehaze::descriptorAndMapAgree()
{
    QPsdDescriptor descriptor;
    descriptor.setClassID("null");
    QHash<QByteArray, QVariant> items;
    items.insert("dehaze", 40.0);
    descriptor.setData(items);

    const QImage original = hazyImage();
    QImage fromMap = original, fromDescriptor = original;
    const QPsdLayerRecord mapRecord = makeRecord(dehazeMap(40));
    const QPsdLayerRecord descRecord = makeRecord(QVariant::fromValue(descriptor));
    QPsdAdjustmentLayerItem mapLayer(mapRecord, "clrd");
    QPsdAdjustmentLayerItem descLayer(descRecord, "clrd");
    QVERIFY(applyAdjustmentToImage(fromMap, &mapLayer));
    QVERIFY(applyAdjustmentToImage(fromDescriptor, &descLayer));
    QVERIFY(fromMap != original);
    QCOMPARE(fromDescriptor, fromMap);
}

void tst_Dehaze::alphaIsKept()
{
    QImage original = hazyImage();
    for (int y = 0; y < original.height(); ++y)
        for (int x = 0; x < original.width(); ++x) {
            QRgb p = original.pixel(x, y);
            original.setPixel(x, y, qRgba(qRed(p), qGreen(p), qBlue(p), (x * 5 + y * 3) % 256));
        }
    for (double amount : { 70.0, -70.0 }) {
        const QPsdLayerRecord record = makeRecord(dehazeMap(amount));
        QPsdAdjustmentLayerItem layer(record, "clrd");
        QImage image = original;
        QVERIFY(applyAdjustmentToImage(image, &layer));
        QVERIFY(image != original);
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                QCOMPARE(qAlpha(image.pixel(x, y)), qAlpha(original.pixel(x, y)));
    }
}

void tst_Dehaze::weightMaskZeroMeansNoChange()
{
    const QImage original = hazyImage();
    QImage mask(original.size(), QImage::Format_Grayscale8);
    mask.fill(0);
    for (double amount : { 70.0, -70.0 }) {
        const QPsdLayerRecord record = makeRecord(dehazeMap(amount));
        QPsdAdjustmentLayerItem layer(record, "clrd");
        QImage image = original;
        applyAdjustmentToImage(image, &layer, mask);
        QCOMPARE(image, original);
    }
}

void tst_Dehaze::weightMaskScalesEffect()
{
    const QImage original = hazyImage();
    const QPsdLayerRecord record = makeRecord(dehazeMap(60));
    QPsdAdjustmentLayerItem layer(record, "clrd");

    QImage full = original;
    QVERIFY(applyAdjustmentToImage(full, &layer));
    QImage mask(original.size(), QImage::Format_Grayscale8);
    mask.fill(128);
    QImage half = original;
    QVERIFY(applyAdjustmentToImage(half, &layer, mask));

    const double dFull = meanAbsDiff(full, original);
    const double dHalf = meanAbsDiff(half, original);
    QVERIFY(dFull > 1.0);
    QVERIFY2(qAbs(dHalf - dFull * 128.0 / 255.0) < dFull * 0.1,
             qPrintable(u"half %1 full %2"_s.arg(dHalf).arg(dFull)));
}

void tst_Dehaze::opacityScalesEffect()
{
    const QImage original = hazyImage();
    QImage full = original, half = original, none = original;
    {
        const QPsdLayerRecord record = makeRecord(dehazeMap(60), 255);
        QPsdAdjustmentLayerItem layer(record, "clrd");
        QVERIFY(applyAdjustmentToImage(full, &layer));
    }
    {
        const QPsdLayerRecord record = makeRecord(dehazeMap(60), 128);
        QPsdAdjustmentLayerItem layer(record, "clrd");
        QVERIFY(applyAdjustmentToImage(half, &layer));
    }
    {
        const QPsdLayerRecord record = makeRecord(dehazeMap(60), 0);
        QPsdAdjustmentLayerItem layer(record, "clrd");
        applyAdjustmentToImage(none, &layer);
    }
    const double dFull = meanAbsDiff(full, original);
    const double dHalf = meanAbsDiff(half, original);
    QVERIFY(dFull > 1.0);
    QVERIFY2(qAbs(dHalf - dFull * 128.0 / 255.0) < dFull * 0.1,
             qPrintable(u"half %1 full %2"_s.arg(dHalf).arg(dFull)));
    QCOMPARE(none, original);
}

void tst_Dehaze::clarityOnly()
{
    // Positive clarity is rendered (tests/auto/psdwidget/clarity checks it
    // against the Photoshop composite); negative clarity is accepted but
    // leaves the image unchanged (no visible effect in clarity_negative.psd)
    const QImage original = hazyImage();
    for (double clarity : { 100.0, 40.0, -100.0 }) {
        QVariantMap map;
        map.insert(u"clarity"_s, clarity);
        map.insert(u"dehaze"_s, 0.0);
        const QPsdLayerRecord record = makeRecord(map);
        QPsdAdjustmentLayerItem layer(record, "clrd");
        QImage image = original;
        QVERIFY(applyAdjustmentToImage(image, &layer));
        if (clarity > 0.0)
            QVERIFY2(image != original, qPrintable(u"clarity %1 left the image unchanged"_s.arg(clarity)));
        else
            QCOMPARE(image, original);
    }
}

void tst_Dehaze::grainIsUnrendered()
{
    // Documents the current behaviour: grain (grnA) is not rendered
    const QImage original = hazyImage();
    QVariantMap map;
    map.insert(u"grain"_s, 80.0);
    map.insert(u"size"_s, 25.0);
    map.insert(u"roughness"_s, 50.0);
    const QPsdLayerRecord record = makeRecord(map, 255, "grnA");
    QPsdAdjustmentLayerItem layer(record, "grnA");
    QImage image = original;
    QVERIFY(!applyAdjustmentToImage(image, &layer));
    QCOMPARE(image, original);
}

void tst_Dehaze::malformedData_data()
{
    QTest::addColumn<QVariant>("clrd");

    QTest::newRow("invalid variant") << QVariant();
    QTest::newRow("empty map") << QVariant(QVariantMap());
    QTest::newRow("unrelated keys") << QVariant(QVariantMap { { u"foo"_s, 1 } });
    QTest::newRow("string value") << QVariant(QVariantMap { { u"dehaze"_s, u"abc"_s } });
    QTest::newRow("list value") << QVariant(QVariantMap { { u"dehaze"_s, QVariantList { 1, 2 } } });
    QTest::newRow("bytearray value") << QVariant(QVariantMap { { u"dehaze"_s, QByteArray("xyz") } });
    QTest::newRow("too large") << QVariant(QVariantMap { { u"dehaze"_s, 1e12 } });
    QTest::newRow("too small") << QVariant(QVariantMap { { u"dehaze"_s, -1e12 } });
    QTest::newRow("slightly over") << QVariant(QVariantMap { { u"dehaze"_s, 101 } });
    QTest::newRow("slightly under") << QVariant(QVariantMap { { u"dehaze"_s, -101 } });
    QTest::newRow("int max") << QVariant(QVariantMap { { u"dehaze"_s, std::numeric_limits<int>::max() } });
    QTest::newRow("infinity") << QVariant(QVariantMap { { u"dehaze"_s, std::numeric_limits<double>::infinity() } });
    QTest::newRow("negative infinity") << QVariant(QVariantMap { { u"dehaze"_s, -std::numeric_limits<double>::infinity() } });
    QTest::newRow("nan") << QVariant(QVariantMap { { u"dehaze"_s, std::numeric_limits<double>::quiet_NaN() } });
    QTest::newRow("empty descriptor") << QVariant::fromValue(QPsdDescriptor());
}

void tst_Dehaze::malformedData()
{
    QFETCH(QVariant, clrd);
    const QImage original = hazyImage(24);
    const QPsdLayerRecord record = makeRecord(clrd);
    QPsdAdjustmentLayerItem layer(record, "clrd");

    // No crash; the result keeps its size and alpha whatever the data says.
    QImage image = original;
    applyAdjustmentToImage(image, &layer);
    QCOMPARE(image.size(), original.size());
    QCOMPARE(qAlpha(image.pixel(3, 3)), 255);

    // A null image and a missing layer are rejected
    QImage null;
    QVERIFY(!applyAdjustmentToImage(null, &layer));
    QImage copy = original;
    QVERIFY(!applyAdjustmentToImage(copy, nullptr));
    QCOMPARE(copy, original);
}

void tst_Dehaze::tinyImages()
{
    const QPsdLayerRecord pos = makeRecord(dehazeMap(100));
    const QPsdLayerRecord neg = makeRecord(dehazeMap(-100));
    QPsdAdjustmentLayerItem posLayer(pos, "clrd");
    QPsdAdjustmentLayerItem negLayer(neg, "clrd");
    for (const QSize &size : { QSize(1, 1), QSize(1, 7), QSize(5, 1), QSize(3, 3) }) {
        for (QPsdAdjustmentLayerItem *layer : { &posLayer, &negLayer }) {
            QImage image(size, QImage::Format_ARGB32);
            image.fill(qRgba(120, 130, 140, 200));
            applyAdjustmentToImage(image, layer);
            QCOMPARE(image.size(), size);
            QCOMPARE(qAlpha(image.pixel(0, 0)), 200);
        }
    }
    // A weight mask of a different size than the image must not read out of bounds
    QImage image = hazyImage(16);
    QImage smallMask(4, 4, QImage::Format_Grayscale8);
    smallMask.fill(255);
    applyAdjustmentToImage(image, &posLayer, smallMask);
    QCOMPARE(image.size(), QSize(16, 16));
}

void tst_Dehaze::psdZooFloor_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<double>("floor");

    const QString root = QFINDTESTDATA("../../3rdparty/psd-zoo/");
    if (root.isEmpty() || !QDir(root).exists()) {
        QTest::newRow("psd-zoo missing") << QString() << 0.0;
        return;
    }
    for (const auto &entry : floors) {
        const QString path = QDir(root).filePath(entry.first + u".psd"_s);
        if (QFileInfo::exists(path))
            QTest::newRow(qPrintable(entry.first)) << path << entry.second;
    }
}

void tst_Dehaze::psdZooFloor()
{
    QFETCH(QString, psd);
    QFETCH(double, floor);
    if (psd.isEmpty())
        QSKIP("psd-zoo is not checked out (git submodule update --init tests/auto/3rdparty/psd-zoo)");

    const QImage reference = photoshopComposite(psd);
    QVERIFY2(!reference.isNull(), qPrintable(psd));
    const QImage rendered = renderPsdView(psd);
    QVERIFY2(!rendered.isNull(), qPrintable(psd));
    QCOMPARE(rendered.size(), reference.size());

    const double score = compareImages(reference, rendered);
    qInfo().noquote() << QFileInfo(psd).baseName() << "similarity" << QString::number(score, 'f', 2)
                      << "floor" << QString::number(floor, 'f', 2);
    QVERIFY2(score >= floor, qPrintable(u"similarity %1 below floor %2"_s.arg(score).arg(floor)));
}

void tst_Dehaze::psdZooMeanError_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<double>("ceiling");

    const QString root = QFINDTESTDATA("../../3rdparty/psd-zoo/");
    if (root.isEmpty() || !QDir(root).exists()) {
        QTest::newRow("psd-zoo missing") << QString() << 0.0;
        return;
    }
    for (const auto &entry : errorCeilings) {
        const QString path = QDir(root).filePath(entry.first + u".psd"_s);
        if (QFileInfo::exists(path))
            QTest::newRow(qPrintable(entry.first)) << path << entry.second;
    }
}

void tst_Dehaze::psdZooMeanError()
{
    QFETCH(QString, psd);
    QFETCH(double, ceiling);
    if (psd.isEmpty())
        QSKIP("psd-zoo is not checked out (git submodule update --init tests/auto/3rdparty/psd-zoo)");

    const QImage reference = photoshopComposite(psd).convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(!reference.isNull(), qPrintable(psd));
    const QImage rendered = renderPsdView(psd).convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(!rendered.isNull(), qPrintable(psd));
    QCOMPARE(rendered.size(), reference.size());

    const double error = meanAbsDiff(reference, rendered);
    qInfo().noquote() << QFileInfo(psd).baseName() << "mean error" << QString::number(error, 'f', 3)
                      << "ceiling" << QString::number(ceiling, 'f', 2);
    QVERIFY2(error <= ceiling, qPrintable(u"mean error %1 above ceiling %2"_s.arg(error).arg(ceiling)));
}

QTEST_MAIN(tst_Dehaze)

#include "tst_dehaze.moc"
