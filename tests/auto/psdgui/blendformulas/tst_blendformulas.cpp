// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdCore/qpsdblend.h>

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
        QtPsdGui::customBlend(dst, src, mode, 1.0);
        return dst.pixel(0, 0);
    }
private slots:
    void hardMix_data()
    {
        QTest::addColumn<QRgb>("backdrop");
        QTest::addColumn<QRgb>("source");
        QTest::addColumn<QRgb>("expected");
        QTest::newRow("green over blue") << qRgb(0, 0, 255) << qRgb(0, 255, 0) << qRgb(0, 0, 0);
        // Cs + Cb == 1 on every channel must give 0
        QTest::newRow("red over cyan") << qRgb(0, 255, 255) << qRgb(255, 0, 0) << qRgb(0, 0, 0);
        QTest::newRow("white over gray") << qRgb(128, 128, 128) << qRgb(255, 255, 255) << qRgb(255, 255, 255);
    }
    void hardMix()
    {
        QFETCH(QRgb, backdrop); QFETCH(QRgb, source); QFETCH(QRgb, expected);
        QCOMPARE(blend(backdrop, source, QPsdBlend::Mode::HardMix), expected);
    }
    void vividLight_data()
    {
        QTest::addColumn<QRgb>("backdrop");
        QTest::addColumn<QRgb>("source");
        QTest::addColumn<QRgb>("expected");
        QTest::newRow("green over blue") << qRgb(0, 0, 255) << qRgb(0, 255, 0) << qRgb(0, 255, 0);
        QTest::newRow("red over cyan") << qRgb(0, 255, 255) << qRgb(255, 0, 0) << qRgb(255, 0, 0);
    }
    void vividLight()
    {
        QFETCH(QRgb, backdrop); QFETCH(QRgb, source); QFETCH(QRgb, expected);
        QCOMPARE(blend(backdrop, source, QPsdBlend::Mode::VividLight), expected);
    }
};

QTEST_MAIN(tst_BlendFormulas)
#include "tst_blendformulas.moc"
