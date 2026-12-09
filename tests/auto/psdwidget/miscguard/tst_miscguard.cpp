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

// QPsdView regression guard for the psd-zoo adjustment, bevel, blend_mode, channel, color_mode, filter, layer, layer_comp, misc, smart and text_warp files.
// QPsdView's offscreen rendering is compared with the Photoshop-merged
// composite ("Image Data") decoded by qtpsd from the same Photoshop-authored
// file, with the metric of tst_psdexporter_similarity (compareImages). Only
// Photoshop output is used as ground truth.
//
// Every .psd of the categories is scored (psb is skipped). Floors live in
// kFloors: the score measured on Linux (offscreen) minus about 2 points, or 0
// (smoke only: must render at document size) for very low files. Files without a
// row are smoke-only. Raise a floor when rendering of that file improves.
// Scores depend on the installed fonts.
//
// Set QTPSD_GUARD_PRINT=1 to print "SCORE <file> <score>" lines without asserting
// the floors.
struct Floor {
    const char *file;
    int floor; // percent
};

static const Floor kFloors[] = {
    {"adjustment/black_white.psd", 98}, // 100.00
    {"adjustment/brightness.psd", 98}, // 100.00
    {"adjustment/brightness_legacy.psd", 98}, // 100.00
    {"adjustment/clarity_clipped.psd", 98}, // 100.00
    {"adjustment/clarity_dehaze.psd", 98}, // 100.00
    {"adjustment/clarity_dehaze_both.psd", 97}, // 100.00
    {"adjustment/clarity_dehaze_max.psd", 95}, // 97.76
    {"adjustment/clarity_grain_stacked.psd", 97}, // 99.96
    {"adjustment/clarity_negative.psd", 98}, // 100.00
    {"adjustment/clarity_positive.psd", 98}, // 100.00
    {"adjustment/clipped.psd", 98}, // 100.00
    {"adjustment/color_balance.psd", 98}, // 100.00
    {"adjustment/color_lookup.psd", 98}, // 100.00
    {"adjustment/curves.psd", 98}, // 100.00
    {"adjustment/curves_perchannel.psd", 98}, // 100.00
    {"adjustment/dehaze_negative.psd", 98}, // 100.00
    {"adjustment/dehaze_positive.psd", 97}, // 100.00
    {"adjustment/disabled.psd", 98}, // 100.00
    {"adjustment/exposure.psd", 98}, // 100.00
    {"adjustment/gradient_map.psd", 98}, // 100.00
    {"adjustment/gradient_map_custom.psd", 98}, // 100.00
    {"adjustment/gradient_map_perceptual.psd", 98}, // 100.00
    {"adjustment/grain.psd", 98}, // 100.00
    {"adjustment/grain_blend_overlay.psd", 97}, // 100.00
    {"adjustment/grain_clipped.psd", 97}, // 99.98
    {"adjustment/grain_coarse.psd", 97}, // 99.94
    {"adjustment/grain_fine.psd", 97}, // 100.00
    {"adjustment/grain_hidden.psd", 98}, // 100.00
    {"adjustment/grain_max.psd", 97}, // 99.62
    {"adjustment/grain_smooth_large.psd", 97}, // 99.67
    {"adjustment/hue_saturation.psd", 98}, // 100.00
    {"adjustment/invert.psd", 98}, // 100.00
    {"adjustment/levels.psd", 98}, // 100.00
    {"adjustment/levels_perchannel.psd", 98}, // 100.00
    {"adjustment/photo_filter.psd", 98}, // 100.00
    {"adjustment/posterize.psd", 98}, // 100.00
    {"adjustment/selective_color.psd", 98}, // 100.00
    {"adjustment/selective_perchannel.psd", 98}, // 100.00
    {"adjustment/threshold.psd", 98}, // 100.00
    {"adjustment/vibrance.psd", 98}, // 100.00
    {"adjustment/with_mask.psd", 98}, // 100.00
    {"bevel/chisel_hard.psd", 98}, // 100.00
    {"bevel/chisel_soft.psd", 98}, // 100.00
    {"bevel/emboss.psd", 98}, // 100.00
    {"bevel/emboss_style.psd", 98}, // 100.00
    {"bevel/outer.psd", 98}, // 100.00
    {"bevel/pillow.psd", 98}, // 100.00
    {"bevel/stroke_emboss.psd", 98}, // 100.00
    {"bevel/texture.psd", 98}, // 100.00
    {"blend_mode/blend_interior_effects.psd", 98}, // 100.00
    {"blend_mode/color.psd", 98}, // 100.00
    {"blend_mode/colorburn.psd", 98}, // 100.00
    {"blend_mode/colordodge.psd", 98}, // 100.00
    {"blend_mode/darken.psd", 98}, // 100.00
    {"blend_mode/darkercolor.psd", 98}, // 100.00
    {"blend_mode/difference.psd", 98}, // 100.00
    {"blend_mode/dissolve.psd", 97}, // 100.00
    {"blend_mode/divide.psd", 98}, // 100.00
    {"blend_mode/exclusion.psd", 98}, // 100.00
    {"blend_mode/hardlight.psd", 98}, // 100.00
    {"blend_mode/hardmix.psd", 98}, // 100.00
    {"blend_mode/hue.psd", 98}, // 100.00
    {"blend_mode/lighten.psd", 98}, // 100.00
    {"blend_mode/lightercolor.psd", 98}, // 100.00
    {"blend_mode/linearburn.psd", 98}, // 100.00
    {"blend_mode/lineardodge.psd", 98}, // 100.00
    {"blend_mode/linearlight.psd", 98}, // 100.00
    {"blend_mode/luminosity.psd", 98}, // 100.00
    {"blend_mode/multiply.psd", 98}, // 100.00
    {"blend_mode/opacity_fill_blend_combined.psd", 98}, // 100.00
    {"blend_mode/overlay.psd", 98}, // 100.00
    {"blend_mode/pinlight.psd", 98}, // 100.00
    {"blend_mode/saturation.psd", 98}, // 100.00
    {"blend_mode/screen.psd", 98}, // 100.00
    {"blend_mode/softlight.psd", 98}, // 100.00
    {"blend_mode/subtract.psd", 98}, // 100.00
    {"blend_mode/vividlight.psd", 98}, // 100.00
    {"channel/alpha.psd", 98}, // 100.00
    {"channel/multiple_alpha.psd", 98}, // 100.00
    {"channel/selection.psd", 98}, // 100.00
    {"channel/spot_color.psd", 98}, // 100.00
    {"color_mode/bitmap_1bit.psd", 98}, // 100.00
    {"color_mode/bitmap_mode.psd", 98}, // 100.00
    {"color_mode/cmyk_16bit.psd", 98}, // 100.00
    {"color_mode/cmyk_mode.psd", 98}, // 100.00
    {"color_mode/cmyk_with_color.psd", 98}, // 100.00
    {"color_mode/depth_16bit.psd", 98}, // 100.00
    {"color_mode/depth_16bit_layers.psd", 98}, // 100.00
    {"color_mode/depth_32bit.psd", 98}, // 100.00
    {"color_mode/depth_32bit_layers.psd", 98}, // 100.00
    {"color_mode/grayscale_16bit.psd", 98}, // 100.00
    {"color_mode/grayscale_alpha.psd", 98}, // 100.00
    {"color_mode/grayscale_mode.psd", 98}, // 100.00
    {"color_mode/indexed_color.psd", 98}, // 100.00
    {"color_mode/lab_mode.psd", 98}, // 100.00
    {"color_mode/lab_with_layers.psd", 98}, // 100.00
    {"color_mode/multichannel_mode.psd", 98}, // 100.00
    {"filter/add_noise.psd", 98}, // 100.00
    {"filter/emboss.psd", 98}, // 100.00
    {"filter/gaussian_blur.psd", 98}, // 100.00
    {"filter/median.psd", 98}, // 100.00
    {"filter/motion_blur.psd", 98}, // 100.00
    {"filter/radial_blur.psd", 98}, // 100.00
    {"filter/spherize.psd", 98}, // 100.00
    {"filter/twirl.psd", 98}, // 100.00
    {"filter/unsharp_mask.psd", 98}, // 100.00
    {"layer/100.psd", 98}, // 100.00
    {"layer/50.psd", 98}, // 100.00
    {"layer/background_layer.psd", 98}, // 100.00
    {"layer/background_locked.psd", 98}, // 100.00
    {"layer/color_blue.psd", 98}, // 100.00
    {"layer/color_gray.psd", 98}, // 100.00
    {"layer/color_green.psd", 98}, // 100.00
    {"layer/color_orange.psd", 98}, // 100.00
    {"layer/color_red.psd", 98}, // 100.00
    {"layer/color_tag.psd", 98}, // 100.00
    {"layer/color_violet.psd", 98}, // 100.00
    {"layer/color_yellow.psd", 98}, // 100.00
    {"layer/empty.psd", 98}, // 100.00
    {"layer/empty_layer.psd", 98}, // 100.00
    {"layer/flipped_horizontal.psd", 98}, // 100.00
    {"layer/flipped_vertical.psd", 98}, // 100.00
    {"layer/hidden.psd", 98}, // 100.00
    {"layer/linked_layers.psd", 98}, // 100.00
    {"layer/locked_all.psd", 98}, // 100.00
    {"layer/locked_layer.psd", 98}, // 100.00
    {"layer/locked_pixels.psd", 98}, // 100.00
    {"layer/locked_position.psd", 98}, // 100.00
    {"layer/locked_transparent.psd", 98}, // 100.00
    {"layer/long_name.psd", 98}, // 100.00
    {"layer/many_layers.psd", 97}, // 99.78
    {"layer/mixed_layers.psd", 97}, // 99.99
    {"layer/moved.psd", 98}, // 100.00
    {"layer/name_empty.psd", 98}, // 100.00
    {"layer/name_special.psd", 98}, // 100.00
    {"layer/name_special_chars.psd", 98}, // 100.00
    {"layer/name_unicode.psd", 98}, // 100.00
    {"layer/negative_bounds.psd", 98}, // 100.00
    {"layer/opacity.psd", 98}, // 100.00
    {"layer/opacity_1.psd", 98}, // 100.00
    {"layer/opacity_99.psd", 98}, // 100.00
    {"layer/opacity_gradient.psd", 98}, // 100.00
    {"layer/order.psd", 98}, // 100.00
    {"layer/order_rgb.psd", 98}, // 100.00
    {"layer/outside_canvas.psd", 98}, // 100.00
    {"layer/raster_transparency.psd", 98}, // 100.00
    {"layer/rotated.psd", 98}, // 100.00
    {"layer/scaled.psd", 98}, // 100.00
    {"layer/transformed.psd", 98}, // 100.00
    {"layer/transparency_shapes_layer.psd", 94}, // 96.37
    {"layer_comp/appearance.psd", 98}, // 100.00
    {"layer_comp/comp.psd", 98}, // 100.00
    {"layer_comp/comps.psd", 98}, // 100.00
    {"layer_comp/position.psd", 98}, // 100.00
    {"layer_comp/visibility.psd", 98}, // 100.00
    {"misc/complex_layout.psd", 97}, // 99.87
    {"misc/mixed_text_shape_raster.psd", 97}, // 99.79
    {"misc/normal_content.psd", 98}, // 100.00
    {"smart/filter_blur.psd", 98}, // 100.00
    {"smart/filter_gaussian_20.psd", 98}, // 100.00
    {"smart/filter_motion_blur.psd", 98}, // 100.00
    {"smart/filter_multiple.psd", 98}, // 100.00
    {"smart/filter_noise.psd", 98}, // 100.00
    {"smart/filter_sharpen.psd", 98}, // 100.00
    {"smart/filter_stack.psd", 98}, // 100.00
    {"smart/object_embedded.psd", 98}, // 100.00
    {"smart/object_linked.psd", 98}, // 100.00
    {"text_warp/arc.psd", 94}, // 96.96
    {"text_warp/arclower.psd", 96}, // 98.18
    {"text_warp/arcupper.psd", 95}, // 97.38
    {"text_warp/bulge.psd", 94}, // 96.87
    {"text_warp/fish.psd", 92}, // 94.11
    {"text_warp/fisheye.psd", 95}, // 97.62
    {"text_warp/flag.psd", 94}, // 96.74
    {"text_warp/hdistort.psd", 95}, // 97.32
    {"text_warp/inflate.psd", 95}, // 97.36
    {"text_warp/negative.psd", 95}, // 97.66
    {"text_warp/rise.psd", 94}, // 96.96
    {"text_warp/shelllower.psd", 95}, // 97.64
    {"text_warp/shellupper.psd", 95}, // 97.92
    {"text_warp/squeeze.psd", 95}, // 97.55
    {"text_warp/twist.psd", 95}, // 97.45
    {"text_warp/vdistort.psd", 95}, // 97.72
    {"text_warp/wave.psd", 93}, // 95.95
};

static const QStringList kCategories = {u"adjustment"_s, u"bevel"_s, u"blend_mode"_s, u"channel"_s, u"color_mode"_s, u"filter"_s, u"layer"_s, u"layer_comp"_s, u"misc"_s, u"smart"_s, u"text_warp"_s};

class tst_Miscguard : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void similarity_data();
    void similarity();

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

void tst_Miscguard::initTestCase()
{
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/adjustment");
    if (probe.isEmpty() || !QFileInfo(probe).isDir()) {
        QSKIP("psd-zoo submodule is not available");
        return;
    }
    QDir root(probe);
    QVERIFY(root.cdUp());
    m_zoo = root;
}

void tst_Miscguard::similarity_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("floor");
    for (const QString &category : kCategories) {
        const auto files = QDir(m_zoo.filePath(category))
                               .entryList({u"*.psd"_s}, QDir::Files, QDir::Name);
        for (const QString &name : files) {
            const QString rel = category + u'/' + name;
            int floor = 0;
            for (const auto &f : kFloors) {
                if (rel == QLatin1StringView(f.file))
                    floor = f.floor;
            }
            QTest::newRow(qPrintable(rel)) << rel << floor;
        }
    }
}

void tst_Miscguard::similarity()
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
    // Not qInfo(): QTest drops messages once a test has logged too many warnings.
    std::fprintf(stdout, "\nSCORE %s %.3f\n", qPrintable(file), score);
    std::fflush(stdout);
    if (qEnvironmentVariableIsSet("QTPSD_GUARD_PRINT"))
        return;
    QVERIFY2(score >= floor, qPrintable(u"%1: similarity %2 < floor %3"_s
                                            .arg(file).arg(score, 0, 'f', 2).arg(floor)));
}

QTEST_MAIN(tst_Miscguard)

#include "tst_miscguard.moc"
