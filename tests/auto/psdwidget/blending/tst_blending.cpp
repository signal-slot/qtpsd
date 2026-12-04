// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtCore/QBuffer>
#include <QtCore/QTemporaryFile>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdLayerBlendingRangesData>
#include <QtPsdCore/QPsdParser>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>
#include <QtPsdWriter/QPsdWriter>

using namespace Qt::Literals::StringLiterals;

// Blend If (layer blending ranges) and compositing accuracy of QPsdView
class tst_Blending : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void parseRanges();
    void parseDefaultRanges();
    void parseAgPsdBlendIf();
    void renderUnderlyingLayerRange();
    void renderThisLayerRange();

private:
    QString m_blendIfPsd;
};

using Range = QPsdLayerBlendingRangesData::Range;

static QByteArray rangeBytes(const QList<Range> &ranges)
{
    QByteArray body;
    for (const auto &r : ranges) {
        body.append(char(r.blackLow));
        body.append(char(r.blackHigh));
        body.append(char(r.whiteLow));
        body.append(char(r.whiteHigh));
    }
    QByteArray data;
    const quint32 length = body.size();
    data.append(char((length >> 24) & 0xff));
    data.append(char((length >> 16) & 0xff));
    data.append(char((length >> 8) & 0xff));
    data.append(char(length & 0xff));
    return data + body;
}

static QPsdLayerBlendingRangesData parseRangeBytes(const QByteArray &bytes)
{
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    return QPsdLayerBlendingRangesData(&buffer);
}

static QImage renderPsdView(const QString &filePath)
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
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    view.render(&painter);
    painter.end();
    return rendered;
}

// Photoshop's Blend If fade for one slider pair
static qreal expectedWeight(int value, const Range &r)
{
    if (value < r.blackLow || value > r.whiteHigh)
        return 0.0;
    if (value < r.blackHigh)
        return qreal(value - r.blackLow) / (r.blackHigh - r.blackLow);
    if (value > r.whiteLow)
        return qreal(r.whiteHigh - value) / (r.whiteHigh - r.whiteLow);
    return 1.0;
}

// Checks the red ellipse of ag-psd read/blend-if over its horizontal gray
// gradient: at every sampled x on the ellipse's middle row the result must
// be red faded to `weight(backdropGray)` over the backdrop. The backdrop is
// read from row 100, above the ellipse, so the check does not depend on the
// direction the gradient is drawn in.
template<typename WeightFn>
static void verifyFadedEllipse(const QImage &image, WeightFn weight, int *faded, int *kept)
{
    QCOMPARE(image.size(), QSize(1000, 1000));
    constexpr int ellipseRow = 495;
    constexpr int backdropRow = 100;
    constexpr int tolerance = 6;
    for (int x = 220; x <= 740; x += 20) {
        const QRgb backdrop = image.pixel(x, backdropRow);
        const int gray = qRed(backdrop);
        // The backdrop is a neutral gray gradient
        QVERIFY2(qAbs(qGreen(backdrop) - gray) <= 2 && qAbs(qBlue(backdrop) - gray) <= 2,
                 qPrintable(u"backdrop at x=%1 is not gray"_s.arg(x)));
        const qreal w = weight(gray);
        if (w < 0.5)
            ++*faded;
        else
            ++*kept;
        const int er = qRound(255 * w + gray * (1.0 - w));
        const int eg = qRound(gray * (1.0 - w));
        const QRgb actual = image.pixel(x, ellipseRow);
        const QString message = u"x=%1 backdrop=%2 weight=%3 expected=(%4,%5,%5) actual=(%6,%7,%8)"_s
                                    .arg(x).arg(gray).arg(w, 0, 'f', 3).arg(er).arg(eg)
                                    .arg(qRed(actual)).arg(qGreen(actual)).arg(qBlue(actual));
        QVERIFY2(qAbs(qRed(actual) - er) <= tolerance, qPrintable(message));
        QVERIFY2(qAbs(qGreen(actual) - eg) <= tolerance, qPrintable(message));
        QVERIFY2(qAbs(qBlue(actual) - eg) <= tolerance, qPrintable(message));
    }
}

void tst_Blending::initTestCase()
{
    m_blendIfPsd = QFINDTESTDATA("../../3rdparty/ag-psd/test/read/blend-if/src.psd");
    if (m_blendIfPsd.isEmpty())
        QSKIP("ag-psd submodule not initialized");
}

void tst_Blending::parseRanges()
{
    // Each range is 4 bytes: black low, black high, white low, white high
    const Range graySrc{10, 20, 200, 250};
    const Range grayDst{81, 255, 255, 255};
    const Range redSrc{1, 2, 3, 4};
    const Range redDst{5, 6, 7, 8};
    const auto ranges = parseRangeBytes(rangeBytes({graySrc, grayDst, redSrc, redDst}));

    QVERIFY(ranges.grayBlendSourceRange() == graySrc);
    QVERIFY(ranges.grayBlendDestinationRange() == grayDst);
    QCOMPARE(ranges.channelSourceRanges().size(), 1);
    QCOMPARE(ranges.channelDestinationRanges().size(), 1);
    QVERIFY(ranges.channelSourceRanges().first() == redSrc);
    QVERIFY(ranges.channelDestinationRanges().first() == redDst);
    QVERIFY(ranges.hasBlendIf());
}

void tst_Blending::parseDefaultRanges()
{
    QVERIFY(!QPsdLayerBlendingRangesData().hasBlendIf());

    const Range full{0, 0, 255, 255};
    QVERIFY(!parseRangeBytes(rangeBytes({full, full, full, full, full, full})).hasBlendIf());

    // All-zero sections (written by some tools) must not hide the layer
    const Range zero{0, 0, 0, 0};
    QVERIFY(!parseRangeBytes(rangeBytes({zero, zero, zero, zero})).hasBlendIf());
}

void tst_Blending::parseAgPsdBlendIf()
{
    QPsdParser parser;
    parser.load(m_blendIfPsd);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    QCOMPARE(records.size(), 2);

    // Rectangle 1: the gradient backdrop, no Blend If
    QVERIFY(!records.at(0).layerBlendingRangesData().hasBlendIf());

    // Ellipse 1: Underlying Layer gray black slider split to 81..255
    QCOMPARE(records.at(1).name(), "Ellipse 1"_ba);
    const auto ranges = records.at(1).layerBlendingRangesData();
    QVERIFY(ranges.hasBlendIf());
    QVERIFY(ranges.grayBlendSourceRange() == (Range{0, 0, 255, 255}));
    QVERIFY(ranges.grayBlendDestinationRange() == (Range{81, 255, 255, 255}));
    QCOMPARE(ranges.channelSourceRanges().size(), 4);
    for (const auto &range : ranges.channelSourceRanges())
        QVERIFY(range.isDefault());
    for (const auto &range : ranges.channelDestinationRanges())
        QVERIFY(range.isDefault());
}

void tst_Blending::renderUnderlyingLayerRange()
{
    // The ellipse fades out where the gradient below is darker than 255 and
    // vanishes below gray 81
    const QImage image = renderPsdView(m_blendIfPsd);
    const Range underlying{81, 255, 255, 255};
    int faded = 0;
    int kept = 0;
    verifyFadedEllipse(image, [&](int backdropGray) {
        return expectedWeight(backdropGray, underlying);
    }, &faded, &kept);
    if (QTest::currentTestFailed())
        return;
    // The sampled row must cover both mostly hidden and mostly kept parts,
    // so the check is meaningful whichever way the gradient runs
    QVERIFY(faded > 0);
    QVERIFY(kept > 0);
}

void tst_Blending::renderThisLayerRange()
{
    // Replace the ellipse's ranges with a "This Layer" white slider split to
    // 50..100: its red (gray 77) keeps (100 - 77) / 50 of its opacity
    QPsdParser parser;
    parser.load(m_blendIfPsd);
    auto info = parser.layerAndMaskInformation();
    auto layerInfo = info.layerInfo();
    auto records = layerInfo.records();
    QCOMPARE(records.size(), 2);

    const Range full{0, 0, 255, 255};
    const Range thisLayer{0, 0, 50, 100};
    records[1].setLayerBlendingRangesData(parseRangeBytes(rangeBytes(
        {thisLayer, full, full, full, full, full, full, full, full, full})));
    layerInfo.setRecords(records);
    info.setLayerInfo(layerInfo);

    QPsdWriter writer;
    writer.setFileHeader(parser.fileHeader());
    writer.setColorModeData(parser.colorModeData());
    writer.setImageResources(parser.imageResources());
    writer.setLayerAndMaskInformation(info);
    writer.setImageData(parser.imageData());

    QTemporaryFile file;
    QVERIFY(file.open());
    const QString path = file.fileName();
    file.close();
    QVERIFY2(writer.write(path), qPrintable(writer.errorString()));

    // The writer keeps the ranges
    QPsdParser written;
    written.load(path);
    const auto writtenRecords = written.layerAndMaskInformation().layerInfo().records();
    QCOMPARE(writtenRecords.size(), 2);
    QVERIFY(writtenRecords.at(1).layerBlendingRangesData().grayBlendSourceRange() == thisLayer);

    const QImage image = renderPsdView(path);
    const qreal weight = qreal(100 - 77) / 50;
    int faded = 0;
    int kept = 0;
    verifyFadedEllipse(image, [&](int) { return weight; }, &faded, &kept);
}

QTEST_MAIN(tst_Blending)
#include "tst_blending.moc"
