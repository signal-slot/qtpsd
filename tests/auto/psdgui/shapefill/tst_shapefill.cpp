// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdGui/qpsdgradientsampler.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

using namespace Qt::StringLiterals;

// Fill layers (SoCo, GdFl, PtFl) are defined by their descriptor; their
// pixel channels are only a cached rendering. Photoshop may store a fill
// layer without that cache, with an empty layer rectangle, and still fills
// the whole canvas (clipped by the vector mask, if any). Each row renders a
// psd-tools file with QPsdView and compares one pixel against the merged
// Image Data of a file whose composite is real: the file itself, or, for the
// layers-minimal files (saved without a composite), their layers/ twin, as
// psd-tools' own test_composite_minimal does.
class tst_ShapeFill : public QObject
{
    Q_OBJECT
private slots:
    void fillWithoutPixelCache_data();
    void fillWithoutPixelCache();
    void smoothGradientAlphaRamp();
    void classicGradientEase();
    void classicGradientThreeStops();
};

namespace {

QString psdToolsFile(const QString &name)
{
    return QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/" + name);
}

QImage renderView(const QString &path)
{
    QPsdParser parser;
    parser.load(path);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    QPsdView view;
    const QSize size = model.size();
    if (size.isEmpty())
        return {};
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(size.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(size);
    view.setModel(&model);
    QImage image(size, QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    view.render(&painter);
    painter.end();
    return image;
}

QImage decodeImageData(const QString &path, bool *hasAlpha)
{
    QPsdParser parser;
    parser.load(path);
    *hasAlpha = parser.layerAndMaskInformation().hasMergedAlpha();
    QImage image = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                              parser.colorModeData(), parser.iccProfile());
    return image.convertToFormat(QImage::Format_ARGB32);
}

} // namespace

void tst_ShapeFill::fillWithoutPixelCache_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("reference");
    QTest::addColumn<QPoint>("point");

    // SoCo fill, layer rect 0x0: renders nothing without the fix
    QTest::newRow("layers-minimal/solid-color-fill")
            << u"layers-minimal/solid-color-fill.psd"_s << u"layers/solid-color-fill.psd"_s << QPoint(16, 16);
    // GdFl fill, layer rect 0x0
    QTest::newRow("layers-minimal/gradient-fill")
            << u"layers-minimal/gradient-fill.psd"_s << u"layers/gradient-fill.psd"_s << QPoint(16, 18);
    // PtFl fill, layer rect 0x0
    QTest::newRow("layers-minimal/pattern-fill")
            << u"layers-minimal/pattern-fill.psd"_s << u"layers/pattern-fill.psd"_s << QPoint(10, 14);
    // GdFl fill behind the shapes, layer rect 0x-1, with a vector mask
    QTest::newRow("vector-mask2")
            << u"vector-mask2.psd"_s << u"vector-mask2.psd"_s << QPoint(30, 11);
}

void tst_ShapeFill::fillWithoutPixelCache()
{
    QFETCH(QString, file);
    QFETCH(QString, reference);
    QFETCH(QPoint, point);

    const QString path = psdToolsFile(file);
    const QString referencePath = psdToolsFile(reference);
    if (path.isEmpty() || referencePath.isEmpty())
        QSKIP("psd-tools submodule not checked out");

    const QImage view = renderView(path);
    bool hasAlpha = false;
    const QImage expected = decodeImageData(referencePath, &hasAlpha);
    QVERIFY(!view.isNull());
    QVERIFY(!expected.isNull());
    QVERIFY(view.rect().contains(point));
    QVERIFY(expected.rect().contains(point));

    // Photoshop mattes the colour of a merged image with alpha against
    // white, so its colour channels are the appearance over white
    const QRgb e = expected.pixel(point);
    const int expectedAlpha = hasAlpha ? qAlpha(e) : 255;
    const QRgb v = view.pixel(point);
    const int a = qAlpha(v);
    auto overWhite = [a](int c) { return (c * a + 255 * (255 - a) + 127) / 255; };

    constexpr int Tolerance = 16;
    const QString message = u"view %1 vs Image Data %2 at (%3, %4)"_s
            .arg(v, 8, 16, QChar(u'0')).arg(e, 8, 16, QChar(u'0')).arg(point.x()).arg(point.y());
    QVERIFY2(qAbs(a - expectedAlpha) <= Tolerance, qPrintable(message));
    QVERIFY2(qAbs(overWhite(qRed(v)) - qRed(e)) <= Tolerance, qPrintable(message));
    QVERIFY2(qAbs(overWhite(qGreen(v)) - qGreen(e)) <= Tolerance, qPrintable(message));
    QVERIFY2(qAbs(overWhite(qBlue(v)) - qBlue(e)) <= Tolerance, qPrintable(message));
}

// A Smooth ("Smoo") gradient fades with a quadratic alpha ramp, not a linear
// one: Photoshop's composite of constant colour (0,120,255) going from 100% to
// 0% opacity is about 0.08 opaque at 30% of the way from the transparent end,
// 0.235 at 48% and 0.85 at 90% (linear would give 0.3, 0.48 and 0.9).
void tst_ShapeFill::smoothGradientAlphaRamp()
{
    const QString path = QFINDTESTDATA("../../3rdparty/psd-zoo/fill/gradient_interp_smooth_transparency.psd");
    if (path.isEmpty())
        QSKIP("psd-zoo submodule not checked out");

    const QImage view = renderView(path);
    bool hasAlpha = false;
    const QImage expected = decodeImageData(path, &hasAlpha);
    QVERIFY(!view.isNull());
    QCOMPARE(view.size(), expected.size());

    // The file has an opaque white backdrop, so compare the red channel
    // (255 * (1 - alpha) for the blue-ish fill) with the composite's. A
    // linear ramp is off by more than 40 levels at these rows.
    const int x = view.width() / 2;
    for (const double fraction : {0.12, 0.30, 0.48, 0.60, 0.72, 0.90}) {
        const int y = qBound(0, qRound(fraction * (view.height() - 1)), view.height() - 1);
        const int v = qRed(view.pixel(x, y));
        const int e = qRed(expected.pixel(x, y));
        const QString message = u"red %1 vs composite %2 at y=%3"_s.arg(v).arg(e).arg(y);
        QVERIFY2(qAbs(v - e) <= 8, qPrintable(message));
    }
}

// A gradient fill without an interpolation method (rendered like Classic) is
// eased by its smoothness (Intr 4096 = 100%), as are the other methods:
// each segment position f becomes f + 0.5 * (smoothstep(f) - f). fill/
// gradient_linear.psd is a black to white linear gradient from bottom to top
// with Intr 4096 and no method; a linear ramp is 10 to 13 levels too dark at
// 10% to 30% from the top of Photoshop's composite and as much too bright at
// 70% to 90%.
void tst_ShapeFill::classicGradientEase()
{
    const QString path = QFINDTESTDATA("../../3rdparty/psd-zoo/fill/gradient_linear.psd");
    if (path.isEmpty())
        QSKIP("psd-zoo submodule not checked out");

    const QImage view = renderView(path);
    bool hasAlpha = false;
    const QImage expected = decodeImageData(path, &hasAlpha);
    QVERIFY(!view.isNull());
    QCOMPARE(view.size(), expected.size());

    const int x = view.width() / 2;
    const int h = view.height();
    for (const double fraction : {0.1, 0.2, 0.3, 0.5, 0.7, 0.9}) {
        const int y = qRound(fraction * h);
        const int v = qGreen(view.pixel(x, y));
        const int e = qGreen(expected.pixel(x, y));
        // Pixel centre, measured from the white (top) end of the gradient
        const double u = (y + 0.5) / h;
        const double eased = u + 0.5 * (u * u * (3.0 - 2.0 * u) - u);
        const int model = qRound(255.0 * (1.0 - eased));
        const QString message = u"green %1 vs composite %2 and half-ease %3 at y=%4"_s
                .arg(v).arg(e).arg(model).arg(y);
        QVERIFY2(qAbs(v - e) <= 3, qPrintable(message));
        QVERIFY2(qAbs(v - model) <= 3, qPrintable(message));
    }
}

// Classic gradients with three or more stops are eased by a Hermite spline
// across all stops, not by a smoothstep per pair. The synthetic part checks
// the colours the fill path takes from the shared helper (black, orange, blue
// at 0, 50%, 100%) against a hand-computed Hermite value; the psd-zoo part compares a real three-stop
// fill with Photoshop's composite.
void tst_ShapeFill::classicGradientThreeStops()
{
    using namespace QtPsdGui;
    const QList<GradientColorStop> stops = {
        {0.0, QColor(0, 0, 0), 0.5},
        {0.5, QColor(255, 128, 0), 0.5},
        {1.0, QColor(0, 0, 255), 0.5},
    };
    QCOMPARE(easedClassicGradientColor(stops, 0.5, 0.5).rgb(), QColor(255, 128, 0).rgb());
    // Without ease the mix is linear; with full weight the red channel
    // follows the Hermite spline
    const QColor linear = easedClassicGradientColor(stops, 0.25, 0.0);
    QVERIFY(qAbs(linear.red() - 128) <= 1);
    const QColor eased = easedClassicGradientColor(stops, 0.25, 0.5);
    const double s = 0.5;
    const double p0 = 0.0, p1 = 255.0, m1 = (0.0 - 0.0) / 2.0, m0 = (p1 - p0) / 2.0;
    const double h = (2 * s * s * s - 3 * s * s + 1) * p0 + (s * s * s - 2 * s * s + s) * m0
            + (-2 * s * s * s + 3 * s * s) * p1 + (s * s * s - s * s) * m1;
    QVERIFY2(qAbs(eased.red() - qRound(h)) <= 1,
             qPrintable(u"red %1 vs hermite %2"_s.arg(eased.red()).arg(h)));

    const QString path = QFINDTESTDATA("../../3rdparty/psd-zoo/fill/gradient_three_stops.psd");
    if (path.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    const QImage view = renderView(path);
    bool hasAlpha = false;
    const QImage expected = decodeImageData(path, &hasAlpha);
    QVERIFY(!view.isNull());
    QCOMPARE(view.size(), expected.size());
    int maxError = 0;
    for (int y = 0; y < view.height(); y += 3) {
        for (int x = 0; x < view.width(); x += 3) {
            const QRgb a = view.pixel(x, y);
            const QRgb b = expected.pixel(x, y);
            maxError = qMax(maxError, qMax(qAbs(qRed(a) - qRed(b)),
                                           qMax(qAbs(qGreen(a) - qGreen(b)), qAbs(qBlue(a) - qBlue(b)))));
        }
    }
    QVERIFY2(maxError <= 2, qPrintable(u"max channel error %1"_s.arg(maxError)));
}

QTEST_MAIN(tst_ShapeFill)
#include "tst_shapefill.moc"
