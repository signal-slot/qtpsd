// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Checks shared/renderdiff.h on synthetic images.

#include "renderdiff.h"

#include <QtGui/QPainter>
#include <QtTest/QTest>

class tst_PsdExporterRenderDiffSelftest : public QObject
{
    Q_OBJECT
private slots:
    void identical();
    void blank();
    void noInk();
    void shiftedByOnePixel();
    void disjoint();
    void sizeMismatch();
    void levelDifference_data();
    void levelDifference();
    void antiAliasing();
    void transparencyIsWhite();
};

namespace {

QImage filled(const QColor &color, const QSize &size = QSize(16, 16))
{
    QImage image(size, QImage::Format_ARGB32);
    image.fill(color);
    return image;
}

// A black block on white
QImage block(const QRect &rect, const QColor &color = Qt::black)
{
    QImage image = filled(Qt::white);
    QPainter painter(&image);
    painter.fillRect(rect, color);
    return image;
}

} // namespace

void tst_PsdExporterRenderDiffSelftest::identical()
{
    const QImage image = block(QRect(4, 4, 8, 8), QColor(200, 40, 90));
    QCOMPARE(RenderDiff::inkOverlap(image, image), 100.0);
    QCOMPARE(RenderDiff::maxChannelDiff(image, image, false), 0);
    QCOMPARE(RenderDiff::maxChannelDiff(image, image, true), 0);
}

void tst_PsdExporterRenderDiffSelftest::blank()
{
    // a thin stroke, which the similarity metric hardly sees
    const QImage truth = block(QRect(8, 2, 1, 12));
    const QImage render = filled(Qt::white);
    QCOMPARE(RenderDiff::inkOverlap(truth, render), 0.0);
    QCOMPARE(RenderDiff::inkOverlap(render, truth), 0.0);
    QCOMPARE(RenderDiff::maxChannelDiff(truth, render, false), 255);
}

void tst_PsdExporterRenderDiffSelftest::noInk()
{
    const QImage white = filled(Qt::white);
    QCOMPARE(RenderDiff::inkOverlap(white, white), 100.0);
}

void tst_PsdExporterRenderDiffSelftest::shiftedByOnePixel()
{
    // 4 columns, 3 of them shared: difference 2 columns out of 8
    const QImage truth = block(QRect(4, 4, 4, 8));
    const QImage render = block(QRect(5, 4, 4, 8));
    QCOMPARE(RenderDiff::inkOverlap(truth, render), 75.0);
    QCOMPARE(RenderDiff::maxChannelDiff(truth, render, false), 255);
    // every differing pixel is next to an edge of the truth
    QCOMPARE(RenderDiff::maxChannelDiff(truth, render, true), 0);
}

void tst_PsdExporterRenderDiffSelftest::disjoint()
{
    const QImage truth = block(QRect(2, 2, 1, 12));
    const QImage render = block(QRect(3, 2, 1, 12));
    QCOMPARE(RenderDiff::inkOverlap(truth, render), 0.0);
}

void tst_PsdExporterRenderDiffSelftest::sizeMismatch()
{
    const QImage truth = filled(Qt::white);
    const QImage render = filled(Qt::white, QSize(16, 17));
    QCOMPARE(RenderDiff::inkOverlap(truth, render), 0.0);
    QCOMPARE(RenderDiff::maxChannelDiff(truth, render, false), 255);
    QCOMPARE(RenderDiff::maxChannelDiff(truth, render, true), 255);
    QCOMPARE(RenderDiff::inkOverlap(truth, QImage()), 0.0);
    QCOMPARE(RenderDiff::inkOverlap(QImage(), QImage()), 0.0);
    QCOMPARE(RenderDiff::maxChannelDiff(QImage(), QImage(), false), 255);
}

void tst_PsdExporterRenderDiffSelftest::levelDifference_data()
{
    QTest::addColumn<int>("levels");
    QTest::newRow("1") << 1;
    QTest::newRow("37") << 37;
}

void tst_PsdExporterRenderDiffSelftest::levelDifference()
{
    QFETCH(int, levels);
    const QImage truth = filled(QColor(100, 120, 140));
    // one channel only, in either direction
    for (const QColor &color : { QColor(100 + levels, 120, 140), QColor(100, 120 - levels, 140),
                                 QColor(100, 120, 140 + levels) }) {
        const QImage render = filled(color);
        QCOMPARE(RenderDiff::maxChannelDiff(truth, render, false), levels);
        QCOMPARE(RenderDiff::maxChannelDiff(truth, render, true), levels);
    }
    const QImage darker = filled(QColor(100 - levels, 120 - levels, 140 - levels));
    QVERIFY(RenderDiff::inkOverlap(truth, darker) < 100.0);
}

void tst_PsdExporterRenderDiffSelftest::antiAliasing()
{
    const QImage truth = block(QRect(4, 4, 8, 8));
    QImage render = truth;
    render.setPixelColor(4, 8, QColor(128, 128, 128)); // on the edge
    QCOMPARE(RenderDiff::maxChannelDiff(truth, render, false), 128);
    QCOMPARE(RenderDiff::maxChannelDiff(truth, render, true), 0);
    render.setPixelColor(8, 8, QColor(37, 37, 37)); // inside the flat block
    QCOMPARE(RenderDiff::maxChannelDiff(truth, render, true), 37);
}

void tst_PsdExporterRenderDiffSelftest::transparencyIsWhite()
{
    const QImage transparent = filled(Qt::transparent);
    const QImage white = filled(Qt::white);
    QCOMPARE(RenderDiff::inkOverlap(white, transparent), 100.0);
    QCOMPARE(RenderDiff::maxChannelDiff(white, transparent, false), 0);
}

QTEST_APPLESS_MAIN(tst_PsdExporterRenderDiffSelftest)
#include "tst_psdexporter_render_diff_selftest.moc"
