// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdGui/QPsdImageLayerItem>

// Per-pixel gradient overlay (lfx2 'GrFl') sampling of QPsdAbstractLayerItem
class tst_GradientOverlay : public QObject
{
    Q_OBJECT
private slots:
    void linear();
    void radial();

private:
    static QImage overlayOf(const QString &relativePath, QSize *layerSize = nullptr);
};

QImage tst_GradientOverlay::overlayOf(const QString &relativePath, QSize *layerSize)
{
    const QString path = QFINDTESTDATA("../../3rdparty/psd-zoo/" + relativePath);
    if (path.isEmpty())
        return QImage();
    QPsdParser parser;
    parser.load(path);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &record : records) {
        if (!record.additionalLayerInformation().contains("lfx2"))
            continue;
        QPsdImageLayerItem item(record);
        if (!item.hasGradientOverlay())
            continue;
        if (layerSize)
            *layerSize = item.rect().size();
        return item.gradientOverlayImage(item.rect().size());
    }
    return QImage();
}

static bool near(QRgb actual, QRgb expected, int tolerance = 12)
{
    return qAbs(qRed(actual) - qRed(expected)) <= tolerance
        && qAbs(qGreen(actual) - qGreen(expected)) <= tolerance
        && qAbs(qBlue(actual) - qBlue(expected)) <= tolerance
        && qAbs(qAlpha(actual) - qAlpha(expected)) <= tolerance;
}

void tst_GradientOverlay::linear()
{
    // Red -> blue at 90 degrees: red at the bottom, blue at the top
    QSize size;
    const QImage image = overlayOf(u"effect/gradient_overlay_classic.psd"_qs, &size);
    if (image.isNull())
        QSKIP("psd-zoo submodule not available");
    QCOMPARE(image.size(), size);
    const int cx = size.width() / 2;
    QVERIFY(near(image.pixel(cx, size.height() - 1), qRgb(255, 0, 0)));
    QVERIFY(near(image.pixel(cx, 0), qRgb(0, 0, 255)));
    // Horizontally constant
    QCOMPARE(image.pixel(0, size.height() / 3), image.pixel(size.width() - 1, size.height() / 3));
}

void tst_GradientOverlay::radial()
{
    // Red centre, blue at half the layer width (the circle's edge)
    QSize size;
    const QImage image = overlayOf(u"effect/gradient_overlay_perceptual_radial.psd"_qs, &size);
    if (image.isNull())
        QSKIP("psd-zoo submodule not available");
    const QPoint center(size.width() / 2, size.height() / 2);
    QVERIFY(near(image.pixel(center), qRgb(255, 0, 0)));
    QVERIFY(near(image.pixel(size.width() - 1, center.y()), qRgb(0, 0, 255)));
    QVERIFY(near(image.pixel(center.x(), 0), qRgb(0, 0, 255)));
    // Radially symmetric
    QCOMPARE(image.pixel(center.x() - 20, center.y()), image.pixel(center.x(), center.y() - 20));
    // Halfway along the radius is a mix of both
    const QRgb mid = image.pixel(center.x() + size.width() / 4, center.y());
    QVERIFY(qRed(mid) > 60 && qBlue(mid) > 60);
}

QTEST_MAIN(tst_GradientOverlay)
#include "tst_gradientoverlay.moc"
