// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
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

// Similarity floor for the non-text psd-zoo files added by psd-zoo commits
// fe32dda and 4ac396b (fill, effect, shape, document, adjustment; without the
// proprietary clarity/grain filters). QPsdView's rendering is compared with the
// Photoshop-merged composite ("Image Data") stored in the same file. Each floor
// is the score measured on Linux (offscreen) minus 2.0 points, rounded down, so
// antialiasing differences on other platforms do not fail the test. The scores
// were measured at qtpsd 8b804d8f with scripts/measure_qpsdview_similarity.sh,
// which gives the same values as this test; re-measure the same way and raise a
// floor when rendering of that file improves.
struct Floor {
    const char *file;
    int floor; // percent
};

static const Floor kFloors[] = {
    // file, floor  // score measured at the time the floor was set
    {"adjustment/color_lookup.psd", 98}, // 100.000
    {"adjustment/dehaze_negative.psd", 98}, // 100.000
    {"adjustment/dehaze_positive.psd", 97}, // 99.994
    {"adjustment/gradient_map_perceptual.psd", 98}, // 100.000
    {"document/artboard_bg_black.psd", 98}, // 100.000
    {"document/artboard_bg_custom_color.psd", 98}, // 100.000
    {"document/artboard_bg_transparent.psd", 98}, // 100.000
    {"document/artboard_bg_white.psd", 98}, // 100.000
    {"document/artboard_different_backgrounds.psd", 98}, // 100.000
    {"document/artboard_with_text_and_adjustment.psd", 98}, // 100.000
    {"document/artboards_grid_four.psd", 98}, // 100.000
    {"document/artboards_three_sizes.psd", 98}, // 100.000
    {"document/artboards_two.psd", 98}, // 100.000
    {"document/frame_ellipse.psd", 98}, // 100.000
    {"document/frame_hidden.psd", 98}, // 100.000
    {"document/frame_inside_artboard.psd", 98}, // 100.000
    {"document/frame_overlapping_canvas_edge.psd", 98}, // 100.000
    {"document/frame_rect.psd", 98}, // 100.000
    {"document/frame_two.psd", 98}, // 100.000
    {"effect/gradient_overlay_classic.psd", 98}, // 100.000
    {"effect/gradient_overlay_linear.psd", 98}, // 100.000
    {"effect/gradient_overlay_perceptual.psd", 98}, // 100.000
    {"effect/gradient_overlay_perceptual_radial.psd", 98}, // 100.000
    {"effect/gradient_overlay_smooth.psd", 98}, // 100.000
    {"effect/gradient_overlay_stripes.psd", 98}, // 100.000
    {"effect/pattern_overlay_angle.psd", 98}, // 100.000
    {"effect/stroke_gradient_smooth.psd", 98}, // 100.000
    {"effect/stroke_gradient_stripes.psd", 98}, // 100.000
    {"effect/stroke_pattern_angle.psd", 97}, // 99.998
    {"fill/gradient_interp_all_stacked.psd", 98}, // 100.000
    {"fill/gradient_interp_classic.psd", 98}, // 100.000
    {"fill/gradient_interp_classic_midpoint.psd", 98}, // 100.000
    {"fill/gradient_interp_linear.psd", 98}, // 100.000
    {"fill/gradient_interp_linear_reverse_dither.psd", 98}, // 100.000
    {"fill/gradient_interp_perceptual.psd", 98}, // 100.000
    {"fill/gradient_interp_perceptual_angle.psd", 98}, // 100.000
    {"fill/gradient_interp_perceptual_diamond.psd", 98}, // 100.000
    {"fill/gradient_interp_perceptual_radial.psd", 98}, // 100.000
    {"fill/gradient_interp_perceptual_reflected.psd", 98}, // 100.000
    {"fill/gradient_interp_perceptual_scale_offset.psd", 98}, // 100.000
    {"fill/gradient_interp_smooth.psd", 98}, // 100.000
    {"fill/gradient_interp_smooth_transparency.psd", 98}, // 100.000
    {"fill/gradient_interp_stripes.psd", 98}, // 100.000
    {"fill/gradient_interp_stripes_five.psd", 98}, // 100.000
    {"fill/gradient_interp_stripes_radial.psd", 98}, // 100.000
    {"fill/pattern_angle_0.psd", 98}, // 100.000
    {"fill/pattern_angle_30.psd", 97}, // 99.997
    {"fill/pattern_angle_45_scale_50.psd", 97}, // 99.999
    {"fill/pattern_angle_negative_scale_200.psd", 98}, // 100.000
    {"shape/gradient_fill_perceptual.psd", 97}, // 99.999
    {"shape/gradient_fill_stripes.psd", 98}, // 100.000
    {"shape/pattern_fill_angle.psd", 98}, // 100.000
    {"shape/stroke_gradient_perceptual.psd", 98}, // 100.000
    {"shape/stroke_pattern_angle.psd", 97}, // 99.998
};

class tst_NewZooFloor : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void similarity_data();
    void similarity();

private:
    QString m_zoo;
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
            if (cmax == rf)
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            else if (cmax == gf)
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

void tst_NewZooFloor::initTestCase()
{
    m_zoo = QFINDTESTDATA("../../3rdparty/psd-zoo/document/");
    if (m_zoo.isEmpty() || !QFile::exists(m_zoo + "artboards_two.psd"_L1))
        QSKIP("psd-zoo submodule is not available");
    m_zoo = QDir::cleanPath(m_zoo + "/.."_L1) + u'/';
}

void tst_NewZooFloor::similarity_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("floor");
    for (const auto &f : kFloors)
        QTest::newRow(f.file) << QString::fromLatin1(f.file) << f.floor;
}

void tst_NewZooFloor::similarity()
{
    QFETCH(QString, file);
    QFETCH(int, floor);

    QPsdParser parser;
    parser.load(m_zoo + file);
    const QImage composite = compositeImage(parser);
    QVERIFY2(!composite.isNull(), "no Image Data composite");
    const QImage rendered = renderPsdView(parser);
    QVERIFY2(!rendered.isNull(), "QPsdView rendering is empty");

    const double score = compareImages(composite, rendered);
    qInfo().noquote() << "SCORE" << file << QString::number(score, 'f', 3);
    QVERIFY2(score >= floor, qPrintable(u"%1: similarity %2 < floor %3"_s
                                            .arg(file).arg(score, 0, 'f', 2).arg(floor)));
}

QTEST_MAIN(tst_NewZooFloor)

#include "tst_newzoofloor.moc"
