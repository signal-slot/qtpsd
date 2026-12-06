// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>

#include <cmath>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

// ag-psd read/blend-if: a shape layer with a vscg linear gradient at angle
// -180 (light on the left, dark on the right in Photoshop)
class tst_ShapeGradient : public QObject
{
    Q_OBJECT
private slots:
    void gradientAngle();
    void strokePatternRing();
};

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

void tst_ShapeGradient::gradientAngle()
{
    const QString psd = QFINDTESTDATA("../../3rdparty/ag-psd/test/read/blend-if/src.psd");
    if (psd.isEmpty())
        QSKIP("ag-psd submodule not available");
    const QImage img = renderPsdView(psd);
    QVERIFY(!img.isNull());
    QVERIFY(img.width() > 990 && img.height() > 500);
    const int left = qGray(img.pixel(5, 500));
    const int right = qGray(img.pixel(990, 500));
    QVERIFY2(left > right + 100, qPrintable(QStringLiteral("left=%1 right=%2").arg(left).arg(right)));
}

// psd-zoo shape/stroke_pattern_angle: an ellipse with a 20 px centred vector
// stroke (vstk) whose content is a red/blue checker pattern at angle 45 and
// scale 50%. The only truth is the Photoshop-merged composite in the file.
// The stroke must carry the pattern (not a solid black ring) and match the
// composite on the ring pixels.
void tst_ShapeGradient::strokePatternRing()
{
    const QString psd = QFINDTESTDATA("../../3rdparty/psd-zoo/shape/stroke_pattern_angle.psd");
    if (psd.isEmpty())
        QSKIP("psd-zoo submodule not available");

    QPsdParser parser;
    parser.load(psd);
    const auto header = parser.fileHeader();
    const QImage composite = QtPsdGui::imageDataToImage(parser.imageData(), header,
                                                        parser.colorModeData(),
                                                        parser.iccProfile())
                                     .convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!composite.isNull());

    const QImage img = renderPsdView(psd);
    QCOMPARE(img.size(), composite.size());

    // Ring pixels: the stroke is a circle centred on the canvas. Its inner and
    // outer radius are taken from the saturated (red, blue or blended) pixels
    // of the composite; the ring pixels are those of the annulus between them,
    // 2 px away from both anti-aliased edges.
    auto isColoured = [](QRgb c) {
        return qAlpha(c) > 128
                && qMax(qRed(c), qMax(qGreen(c), qBlue(c))) - qMin(qRed(c), qMin(qGreen(c), qBlue(c))) > 64;
    };
    const QPointF centre(composite.width() / 2.0, composite.height() / 2.0);
    auto radius = [&](int x, int y) { return std::hypot(x + 0.5 - centre.x(), y + 0.5 - centre.y()); };
    double innerRadius = composite.width();
    double outerRadius = 0;
    for (int y = 0; y < composite.height(); ++y) {
        for (int x = 0; x < composite.width(); ++x) {
            if (!isColoured(composite.pixel(x, y)))
                continue;
            innerRadius = qMin(innerRadius, radius(x, y));
            outerRadius = qMax(outerRadius, radius(x, y));
        }
    }
    QVERIFY2(outerRadius - innerRadius > 15 && outerRadius - innerRadius < 25,
             qPrintable(QStringLiteral("ring radii %1..%2").arg(innerRadius).arg(outerRadius)));

    // Mean absolute channel difference between the composite and the
    // rendering shifted by (dx, dy), over the ring pixels
    auto ringDiff = [&](int dx, int dy, qint64 *count) {
        qint64 n = 0, sum = 0;
        for (int y = 0; y < composite.height(); ++y) {
            for (int x = 0; x < composite.width(); ++x) {
                const double rr = radius(x, y);
                if (rr < innerRadius + 2 || rr > outerRadius - 2)
                    continue;
                if (!img.rect().contains(x + dx, y + dy))
                    continue;
                const QRgb c = composite.pixel(x, y);
                const QRgb r = img.pixel(x + dx, y + dy);
                sum += qAbs(qRed(c) - qRed(r)) + qAbs(qGreen(c) - qGreen(r)) + qAbs(qBlue(c) - qBlue(r));
                ++n;
            }
        }
        if (count)
            *count = n;
        return n ? double(sum) / n / 3.0 : 255.0;
    };

    qint64 ringPixels = 0;
    const double diff = ringDiff(0, 0, &ringPixels);
    QVERIFY2(ringPixels > 1000, qPrintable(QStringLiteral("ring pixels=%1").arg(ringPixels)));

    qint64 dark = 0, red = 0, blue = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const double rr = radius(x, y);
            if (rr < innerRadius + 2 || rr > outerRadius - 2)
                continue;
            const QRgb r = img.pixel(x, y);
            if (qMax(qRed(r), qMax(qGreen(r), qBlue(r))) < 64)
                ++dark;
            if (qRed(r) > 160 && qBlue(r) < 96)
                ++red;
            if (qBlue(r) > 160 && qRed(r) < 96)
                ++blue;
        }
    }
    const QString info = QStringLiteral("ring=%1 dark=%2 red=%3 blue=%4 meanDiff=%5")
            .arg(ringPixels).arg(dark).arg(red).arg(blue).arg(diff, 0, 'f', 1);

    // The stroke carries the pattern: no black ring, both pattern colours
    QVERIFY2(dark * 20 < ringPixels, qPrintable(info));
    QVERIFY2(red * 10 > ringPixels && blue * 10 > ringPixels, qPrintable(info));
    // Per-pixel agreement with the composite (a black ring is about 100 off;
    // the residual is the resampling of a 45 degree checker)
    QVERIFY2(diff < 45, qPrintable(info));
    // Angle, scale and phase anchor the pattern like Photoshop: the rendering
    // as it is matches clearly better than when shifted by 2 px
    const QPoint shifts[] = { {2, 0}, {-2, 0}, {0, 2}, {0, -2} };
    for (const QPoint &s : shifts) {
        const double shifted = ringDiff(s.x(), s.y(), nullptr);
        QVERIFY2(diff + 15 < shifted,
                 qPrintable(info + QStringLiteral(" shifted(%1,%2)=%3").arg(s.x()).arg(s.y()).arg(shifted, 0, 'f', 1)));
    }
}

QTEST_MAIN(tst_ShapeGradient)
#include "tst_shapegradient.moc"
