// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/qpsdguiglobal.h>

using namespace QtPsdGui;

class tst_BlendFormulas : public QObject
{
    Q_OBJECT
private:
    static QRgb blend(QRgb backdrop, QRgb source, QPsdBlend::Mode mode)
    {
        QImage dst(1, 1, QImage::Format_ARGB32_Premultiplied);
        QImage src(1, 1, QImage::Format_ARGB32_Premultiplied);
        dst.setPixel(0, 0, backdrop);
        src.setPixel(0, 0, source);
        customBlend(dst, src, mode, 1.0);
        return dst.pixel(0, 0);
    }
private slots:
    void hardMix_data();
    void hardMix();
    void vividLight_data();
    void vividLight();
};

void tst_BlendFormulas::hardMix_data()
{
    QTest::addColumn<QRgb>("backdrop");
    QTest::addColumn<QRgb>("source");
    QTest::addColumn<QRgb>("expected");
    // Cs + Cb == 1 is asymmetric: Cb == 1 gives 1, Cs == 1 over Cb == 0 gives 0
    QTest::newRow("red over cyan (sum == 1)") << qRgb(0, 255, 255) << qRgb(255, 0, 0) << qRgb(0, 255, 255);
    QTest::newRow("blue under green (sum == 1)") << qRgb(0, 0, 255) << qRgb(0, 255, 0) << qRgb(0, 0, 255);
    QTest::newRow("white over white (sum > 1)") << qRgb(255, 255, 255) << qRgb(255, 255, 255) << qRgb(255, 255, 255);
    QTest::newRow("black over black") << qRgb(0, 0, 0) << qRgb(0, 0, 0) << qRgb(0, 0, 0);
}

void tst_BlendFormulas::hardMix()
{
    QFETCH(QRgb, backdrop);
    QFETCH(QRgb, source);
    QFETCH(QRgb, expected);
    QCOMPARE(blend(backdrop, source, QPsdBlend::Mode::HardMix), expected);
}

void tst_BlendFormulas::vividLight_data()
{
    QTest::addColumn<QRgb>("backdrop");
    QTest::addColumn<QRgb>("source");
    QTest::addColumn<QRgb>("expected");
    // Source 0 -> 0 and source 1 -> 1, regardless of the backdrop
    QTest::newRow("green over blue") << qRgb(0, 0, 255) << qRgb(0, 255, 0) << qRgb(0, 255, 0);
    QTest::newRow("red over cyan") << qRgb(0, 255, 255) << qRgb(255, 0, 0) << qRgb(255, 0, 0);
    QTest::newRow("white over black") << qRgb(0, 0, 0) << qRgb(255, 255, 255) << qRgb(255, 255, 255);
    QTest::newRow("black over white") << qRgb(255, 255, 255) << qRgb(0, 0, 0) << qRgb(0, 0, 0);
}

void tst_BlendFormulas::vividLight()
{
    QFETCH(QRgb, backdrop);
    QFETCH(QRgb, source);
    QFETCH(QRgb, expected);
    QCOMPARE(blend(backdrop, source, QPsdBlend::Mode::VividLight), expected);
}

QTEST_MAIN(tst_BlendFormulas)
#include "tst_blendformulas.moc"
