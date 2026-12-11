// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <tuple>

using namespace Qt::Literals::StringLiterals;

// Regression guard for QPsdView's layer-effect rendering: every Photoshop-authored
// file of psd-zoo/effect is rendered offscreen and compared with the
// Photoshop-merged composite ("Image Data") stored in the same file, using the
// metric of scripts/measure_qpsdview_similarity.sh. Each floor is the score
// measured on Linux (offscreen) minus about 2 points, rounded down. Raise a floor
// when rendering of that file improves; never lower one to hide a regression.
struct Row {
    const char *file;
    int floor; // percent
};

static const Row kRows[] = {
    {"effect/color_overlay.psd", 98}, // 100.000
    {"effect/color_overlay_blendmode.psd", 98}, // 100.000
    {"effect/combined_3.psd", 98}, // 100.000
    {"effect/disabled.psd", 98}, // 100.000
    {"effect/drop_shadow.psd", 98}, // 100.000
    {"effect/drop_shadow_knockout.psd", 98}, // 100.000
    {"effect/drop_shadow_noise.psd", 98}, // 100.000
    {"effect/drop_shadow_spread.psd", 98}, // 100.000
    {"effect/global_light.psd", 98}, // 100.000
    {"effect/gradient_overlay.psd", 98}, // 100.000
    {"effect/gradient_overlay2.psd", 98}, // 100.000
    {"effect/gradient_overlay_classic.psd", 98}, // 100.000
    {"effect/gradient_overlay_linear.psd", 98}, // 100.000
    {"effect/gradient_overlay_perceptual.psd", 98}, // 100.000
    {"effect/gradient_overlay_perceptual_radial.psd", 98}, // 100.000
    {"effect/gradient_overlay_smooth.psd", 98}, // 100.000
    {"effect/gradient_overlay_stripes.psd", 98}, // 100.000
    {"effect/inner_glow.psd", 98}, // 100.000
    {"effect/inner_glow_center.psd", 98}, // 100.000
    {"effect/inner_shadow.psd", 98}, // 99.887
    {"effect/knockout_deep.psd", 98}, // 100.000
    {"effect/knockout_shallow.psd", 98}, // 100.000
    {"effect/multiple_effects.psd", 98}, // 100.000
    {"effect/multiple_styled_layers.psd", 98}, // 100.000
    {"effect/outer_glow.psd", 98}, // 100.000
    {"effect/outer_glow_spread.psd", 98}, // 100.000
    {"effect/pattern_overlay_angle.psd", 98}, // 100.000
    {"effect/satin.psd", 98}, // 99.948
    {"effect/scaled.psd", 98}, // 100.000
    {"effect/stroke_center.psd", 98}, // 100.000
    {"effect/stroke_effect.psd", 98}, // 100.000
    {"effect/stroke_gradient.psd", 98}, // 100.000
    {"effect/stroke_gradient_smooth.psd", 98}, // 100.000
    {"effect/stroke_gradient_stripes.psd", 98}, // 100.000
    {"effect/stroke_inside.psd", 98}, // 100.000
    {"effect/stroke_outside.psd", 98}, // 99.993
    {"effect/stroke_pattern_angle.psd", 98}, // 99.993
};

class tst_EffectGuard : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void similarity_data();
    void similarity();
    void dropShadowSoftness_data();
    void dropShadowSoftness();
    void innerShadowSoftness_data();
    void innerShadowSoftness();

private:
    QDir m_zoo;
};

static QImage renderPsdView(const QPsdParser &parser)
{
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

// The Photoshop-merged composite, prepared like tst_image_data_to_image does.
static QImage compositeImage(const QPsdParser &parser)
{
    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());
        if (!parser.layerAndMaskInformation().hasMergedAlpha())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    if (!image.isNull() && image.format() != QImage::Format_ARGB32)
        image = image.convertToFormat(QImage::Format_ARGB32);
    return image;
}

// Same metric as tst_psdexporter_similarity (compareImages).
static double compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return 0.0;

    const QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    const QImage b = img2.convertToFormat(QImage::Format_ARGB32);

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        return {(r * alpha + 255 * (255 - alpha)) / 255,
                (g * alpha + 255 * (255 - alpha)) / 255,
                (b * alpha + 255 * (255 - alpha)) / 255};
    };

    auto rgbToHsv = [](int r, int g, int b) -> std::tuple<double, double, double> {
        const double rf = r / 255.0;
        const double gf = g / 255.0;
        const double bf = b / 255.0;
        const double cmax = qMax(qMax(rf, gf), bf);
        const double cmin = qMin(qMin(rf, gf), bf);
        const double diff = cmax - cmin;
        double h = 0.0;
        if (diff > 0.0) {
            // Pick the dominant channel by index instead of comparing the values:
            // an exact float equality on converted colours is fragile.
            const int dominant = (rf >= gf && rf >= bf) ? 0 : ((gf >= bf) ? 1 : 2);
            if (dominant == 0)
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            else if (dominant == 1)
                h = 60.0 * ((bf - rf) / diff + 2.0);
            else
                h = 60.0 * ((rf - gf) / diff + 4.0);
        }
        if (h < 0.0)
            h += 360.0;
        return {h, cmax > 0.0 ? (diff / cmax) : 0.0, cmax};
    };

    auto pixelDist = [&](QRgb p1, QRgb p2) -> double {
        const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
        const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
        const auto [h1, s1, v1] = rgbToHsv(cr1, cg1, cb1);
        const auto [h2, s2, v2] = rgbToHsv(cr2, cg2, cb2);
        double hDiff = qAbs(h1 - h2);
        if (hDiff > 180.0)
            hDiff = 360.0 - hDiff;
        hDiff /= 180.0;
        const double sDiff = qAbs(s1 - s2);
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;
    auto ramp = [](double d) -> double {
        return qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0);
    };

    const int w = a.width();
    const int h = a.height();
    QList<const QRgb *> linesA(h), linesB(h);
    for (int y = 0; y < h; ++y) {
        linesA[y] = reinterpret_cast<const QRgb *>(a.scanLine(y));
        linesB[y] = reinterpret_cast<const QRgb *>(b.scanLine(y));
    }

    double totalDiff = 0.0;
    qint64 pixelsWithContent = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const QRgb p1 = linesA[y][x];
            const QRgb p2 = linesB[y][x];
            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 && cr2 >= 250 && cg2 >= 250 && cb2 >= 250)
                continue;
            ++pixelsWithContent;
            double d = pixelDist(p1, p2);
            if (d > rampStart) {
                for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                    const int ny = y + dy;
                    if (ny < 0 || ny >= h)
                        continue;
                    for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                        const int nx = x + dx;
                        if (nx < 0 || nx >= w || (dx == 0 && dy == 0))
                            continue;
                        d = qMin(d, pixelDist(p1, linesB[ny][nx]));
                        d = qMin(d, pixelDist(linesA[ny][nx], p2));
                    }
                }
            }
            totalDiff += ramp(d);
        }
    }
    if (pixelsWithContent == 0)
        return 100.0;
    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

static QString sizeToString(const QSize &size)
{
    return u"%1x%2"_s.arg(size.width()).arg(size.height());
}

void tst_EffectGuard::initTestCase()
{
    // The probe lives in <psd-zoo>/effect; the rows are relative to <psd-zoo>.
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/effect/drop_shadow.psd");
    if (probe.isEmpty() || !QFile::exists(probe)) {
        QSKIP("psd-zoo submodule is not available");
        return;
    }
    QDir root(QFileInfo(probe).absolutePath());
    QVERIFY2(root.cdUp(), qPrintable(u"cannot reach the psd-zoo root from %1"_s
                                     .arg(QFileInfo(probe).absolutePath())));
    m_zoo = root;
    QVERIFY2(QFile::exists(m_zoo.filePath("effect/drop_shadow.psd"_L1)),
             qPrintable(u"psd-zoo effect directory not found under %1"_s.arg(m_zoo.path())));
}

void tst_EffectGuard::similarity_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("floor");
    for (const auto &row : kRows)
        QTest::newRow(row.file) << QString::fromLatin1(row.file)
                                << row.floor;
}

void tst_EffectGuard::similarity()
{
    QFETCH(QString, file);
    QFETCH(int, floor);

    const QString path = m_zoo.filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(u"%1: file not found"_s.arg(file)));

    QPsdParser parser;
    parser.load(path);
    const QSize docSize = parser.fileHeader().size();
    QVERIFY2(!docSize.isEmpty(), qPrintable(u"%1: no PSD file header"_s.arg(file)));

    const QImage composite = compositeImage(parser);
    QVERIFY2(!composite.isNull(), "no Image Data composite");
    QVERIFY2(composite.size() == docSize,
             qPrintable(u"%1: composite is %2, not the document size %3"_s
                        .arg(file).arg(sizeToString(composite.size())).arg(sizeToString(docSize))));

    const QImage rendered = renderPsdView(parser);
    QVERIFY2(!rendered.isNull(), "QPsdView rendering is empty");
    QVERIFY2(rendered.size() == docSize,
             qPrintable(u"%1: rendering is %2, not the document size %3"_s
                        .arg(file).arg(sizeToString(rendered.size())).arg(sizeToString(docSize))));

    const double score = compareImages(composite, rendered);
    qInfo().noquote() << "SCORE" << file << QString::number(score, 'f', 3);
    QVERIFY2(score >= floor, qPrintable(u"%1: similarity %2 < floor %3"_s
                                            .arg(file).arg(score, 0, 'f', 2).arg(floor)));
}

// Guard: the soft edge of a drop shadow is Photoshop's, a box as wide as the
// effect's size applied twice, not a Gaussian. Image layers with hard edges
// and a drop shadow straight below them (global light at 90 degrees), so
// nothing but the softening decides the pixels around the layer.
// Measure: the mean difference in levels (0-255, the three channels
// averaged) between the rendering and the Photoshop-merged Image Data of
// the same file, over the pixels where either has content, and the largest
// difference of a channel. Measured with a Gaussian of a third of the size
// / with the box applied twice:
//   effect/drop_shadow            size 5   0.81, 20 / 0.00, 0
//   effect/multiple_effects       size 5   0.62, 20 / 0.00, 0
//   effect/multiple_styled_layers size 5   1.02, 20 / 0.00, 0
//   effect/scaled                 size 5   0.81, 20 / 0.00, 0
// The limits leave room for one level of rounding.
void tst_EffectGuard::dropShadowSoftness_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("drop_shadow") << u"effect/drop_shadow.psd"_s;
    QTest::newRow("multiple_effects") << u"effect/multiple_effects.psd"_s;
    QTest::newRow("multiple_styled_layers") << u"effect/multiple_styled_layers.psd"_s;
    QTest::newRow("scaled") << u"effect/scaled.psd"_s;
}

void tst_EffectGuard::dropShadowSoftness()
{
    QFETCH(QString, file);
    const QString path = m_zoo.filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(u"%1: file not found"_s.arg(file)));

    QPsdParser parser;
    parser.load(path);
    const QImage composite = compositeImage(parser);
    QVERIFY2(!composite.isNull(), "no Image Data composite");
    const QImage rendered = renderPsdView(parser);
    QVERIFY2(!rendered.isNull(), "QPsdView rendering is empty");
    QCOMPARE(rendered.size(), composite.size());

    auto overWhite = [](QRgb p) {
        const int a = qAlpha(p);
        return qRgb((qRed(p) * a + 255 * (255 - a)) / 255, (qGreen(p) * a + 255 * (255 - a)) / 255,
                    (qBlue(p) * a + 255 * (255 - a)) / 255);
    };
    auto blank = [](QRgb p) { return qRed(p) >= 250 && qGreen(p) >= 250 && qBlue(p) >= 250; };
    qint64 content = 0;
    qint64 sum = 0;
    int largest = 0;
    for (int y = 0; y < composite.height(); ++y) {
        for (int x = 0; x < composite.width(); ++x) {
            const QRgb a = overWhite(composite.pixel(x, y));
            const QRgb b = overWhite(rendered.pixel(x, y));
            if (blank(a) && blank(b))
                continue;
            ++content;
            const int d[3] = { qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b)), qAbs(qBlue(a) - qBlue(b)) };
            sum += d[0] + d[1] + d[2];
            largest = qMax(largest, qMax(d[0], qMax(d[1], d[2])));
        }
    }
    QVERIFY2(content > 0, qPrintable(u"%1: no content"_s.arg(file)));
    const double mean = double(sum) / (3.0 * double(content));
    const QString info = u"%1: mean difference %2 levels, largest %3, over %4 pixels"_s
        .arg(file).arg(mean, 0, 'f', 3).arg(largest).arg(content);
    qInfo().noquote() << info;
    QVERIFY2(mean <= 0.1, qPrintable(info));
    QVERIFY2(largest <= 1, qPrintable(info));
}

// Guard: an inner shadow is softened like a drop shadow, by a box as wide as
// the effect's size applied twice, not by a Gaussian. Rectangular image
// layers, opaque, whose only effect inside the layer is the inner shadow
// (effect/combined_3 also has a drop shadow and an outer glow, both outside
// the layer). Measure: the mean difference in levels (the three channels
// averaged) between the rendering and the Photoshop-merged Image Data over
// the layer's rectangle less its outermost pixel, and the largest
// difference of a channel. Measured with a Gaussian of a third of the size
// (as before) / the same with the shifted layer also covering the margin
// of the field / with that and the box applied twice:
//   effect/inner_shadow  size 5, 75 %   0.726, 27 / 0.472, 15 / 0.006, 1
//   effect/combined_3    size 5, 50 %   0.295, 18 / 0.198, 10 / 0.005, 1
// The limits leave room for one level of rounding.
void tst_EffectGuard::innerShadowSoftness_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::newRow("inner_shadow") << u"effect/inner_shadow.psd"_s << u"Inner Shadow Layer"_s;
    QTest::newRow("combined_3") << u"effect/combined_3.psd"_s << u"Multi Effects"_s;
}

void tst_EffectGuard::innerShadowSoftness()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    const QString path = m_zoo.filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(u"%1: file not found"_s.arg(file)));

    QPsdParser parser;
    parser.load(path);
    QRect area;
    for (const auto &record : parser.layerAndMaskInformation().layerInfo().records()) {
        if (QString::fromUtf8(record.name()) == layer)
            area = record.rect();
    }
    QVERIFY2(area.width() > 2 && area.height() > 2,
             qPrintable(u"%1: layer '%2' not found"_s.arg(file, layer)));
    area.adjust(1, 1, -1, -1);

    const QImage composite = compositeImage(parser);
    QVERIFY2(!composite.isNull(), "no Image Data composite");
    const QImage rendered = renderPsdView(parser);
    QVERIFY2(!rendered.isNull(), "QPsdView rendering is empty");
    QCOMPARE(rendered.size(), composite.size());
    area &= composite.rect();
    QVERIFY(!area.isEmpty());

    auto overWhite = [](QRgb p) {
        const int a = qAlpha(p);
        return qRgb((qRed(p) * a + 255 * (255 - a)) / 255, (qGreen(p) * a + 255 * (255 - a)) / 255,
                    (qBlue(p) * a + 255 * (255 - a)) / 255);
    };
    qint64 sum = 0;
    int largest = 0;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        for (int x = area.left(); x <= area.right(); ++x) {
            const QRgb a = overWhite(composite.pixel(x, y));
            const QRgb b = overWhite(rendered.pixel(x, y));
            const int d[3] = { qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b)), qAbs(qBlue(a) - qBlue(b)) };
            sum += d[0] + d[1] + d[2];
            largest = qMax(largest, qMax(d[0], qMax(d[1], d[2])));
        }
    }
    const qint64 pixels = qint64(area.width()) * area.height();
    const double mean = double(sum) / (3.0 * double(pixels));
    const QString info = u"%1: mean difference %2 levels, largest %3, over %4 pixels"_s
        .arg(file).arg(mean, 0, 'f', 3).arg(largest).arg(pixels);
    qInfo().noquote() << info;
    QVERIFY2(mean <= 0.1, qPrintable(info));
    QVERIFY2(largest <= 1, qPrintable(info));
}

QTEST_MAIN(tst_EffectGuard)

#include "tst_effectguard.moc"
