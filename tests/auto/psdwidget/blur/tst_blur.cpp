// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <cmath>
#include <vector>
#include "qpsdblur_p.h"

QT_USE_NAMESPACE

// Hard-edge (left half transparent, right half opaque) falloff of boxBlurAlpha
class tst_Blur : public QObject
{
    Q_OBJECT
private slots:
    void sizeZero();
    void threePassProfile_data();
    void threePassProfile();
    void photoshopTotalRadius();
    void largeSize();
    void borders();
};

static QImage hardEdge(int w, int h, int edge)
{
    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    for (int y = 0; y < h; ++y)
        for (int x = edge; x < w; ++x)
            img.setPixel(x, y, qRgba(0, 0, 0, 255));
    return img;
}

// Exact (floating point, replicated borders) reference of repeated box blurs on a row
static std::vector<double> reference(int w, int edge, const std::vector<int> &radii)
{
    std::vector<double> v(w);
    for (int x = 0; x < w; ++x)
        v[x] = x >= edge ? 255.0 : 0.0;
    for (int r : radii) {
        std::vector<double> o(w);
        for (int x = 0; x < w; ++x) {
            double s = 0;
            for (int k = -r; k <= r; ++k)
                s += v[qBound(0, x + k, w - 1)];
            o[x] = s / (2 * r + 1);
        }
        v = o;
    }
    return v;
}

static void checkProfile(const QImage &img, int edge, const std::vector<int> &radii, double tol)
{
    const int w = img.width();
    const auto ref = reference(w, edge, radii);
    double signedSum = 0;
    for (int x = 0; x < w; ++x) {
        const int a = qAlpha(img.pixel(x, img.height() / 2));
        QVERIFY2(std::abs(a - ref[x]) <= tol,
                 qPrintable(QStringLiteral("x=%1 got %2 expected %3").arg(x).arg(a).arg(ref[x])));
        signedSum += a - ref[x];
    }
    // No systematic darkening of the falloff
    QVERIFY2(std::abs(signedSum) < w * 0.25, qPrintable(QString::number(signedSum)));
}

void tst_Blur::sizeZero()
{
    QImage img = hardEdge(20, 5, 10);
    const QImage before = img.convertToFormat(QImage::Format_ARGB32);
    boxBlurAlpha(img, 0);
    QCOMPARE(img, before);
    boxBlurAlpha3(img, 0);
    QCOMPARE(img, before);
    QImage null;
    boxBlurAlpha(null, 3);
    QVERIFY(null.isNull());
}

void tst_Blur::threePassProfile_data()
{
    QTest::addColumn<int>("radius");
    QTest::newRow("1") << 1;
    QTest::newRow("3") << 3;
    QTest::newRow("5") << 5;
    QTest::newRow("8") << 8;
}

void tst_Blur::threePassProfile()
{
    QFETCH(int, radius);
    const int w = 100;
    QImage img = hardEdge(w, 3, 50);
    for (int i = 0; i < 3; ++i)
        boxBlurAlpha(img, radius);
    checkProfile(img, 50, {radius, radius, radius}, 1.0);
}

void tst_Blur::photoshopTotalRadius()
{
    for (int size : {1, 2, 4, 7, 10}) {
        QImage img = hardEdge(120, 3, 60);
        boxBlurAlpha3(img, size);
        const int base = size / 3, extra = size % 3;
        checkProfile(img, 60, {base + (extra > 0), base + (extra > 1), base}, 1.0);
        // Falloff reaches exactly `size` pixels either side of the edge
        const int y = 1;
        QCOMPARE(qAlpha(img.pixel(60 - size - 1, y)), 0);
        QCOMPARE(qAlpha(img.pixel(60 + size, y)), 255);
        QVERIFY(qAlpha(img.pixel(60, y)) > 100 && qAlpha(img.pixel(60, y)) < 200);
    }
}

void tst_Blur::largeSize()
{
    // Radius far beyond the image: must not crash and must stay in range
    QImage img = hardEdge(10, 4, 5);
    boxBlurAlpha3(img, 500);
    QCOMPARE(img.size(), QSize(10, 4));
    for (int x = 0; x < 10; ++x) {
        const int a = qAlpha(img.pixel(x, 1));
        QVERIFY(a >= 0 && a <= 255);
    }
}

void tst_Blur::borders()
{
    // Uniform opaque image stays opaque (replicated borders, no leakage of transparency)
    QImage img(8, 8, QImage::Format_ARGB32);
    img.fill(qRgba(1, 2, 3, 255));
    for (int i = 0; i < 3; ++i)
        boxBlurAlpha(img, 4);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
            QCOMPARE(qAlpha(img.pixel(x, y)), 255);
    // Colour channels are preserved
    QCOMPARE(qRed(img.pixel(3, 3)), 1);
}

QTEST_APPLESS_MAIN(tst_Blur)
#include "tst_blur.moc"
