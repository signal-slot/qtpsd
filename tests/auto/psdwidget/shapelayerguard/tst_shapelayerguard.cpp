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
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdScene>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <cstdio>
#include <tuple>

#include "../../shared/textface.h"

using namespace Qt::Literals::StringLiterals;

// QPsdView regression guard for the psd-zoo shape, layer and color_mode files.
// QPsdView's offscreen rendering, with QPsdScene::setCompositeFallbackEnabled(false)
// so that nothing is drawn from the composite itself, is compared with the
// Photoshop-merged composite ("Image Data") decoded by qtpsd from the same
// Photoshop-authored file. Only Photoshop output is used as ground truth.
//
// Three scores are printed for every file ("SCORE <file> tolerant strict
// exact"), so that the CI log shows them:
//  - tolerant: the metric of scripts/measure_qpsdview_similarity.sh (a pixel
//    may match a neighbour within 3x3); reference only.
//  - strict: the same metric without the 3x3 tolerance. The floors are on it.
//  - exact: percentage of the non-blank pixels whose colour (over white) is
//    identical in both images.
//
// Floors: no CI score of this suite could be read when it was written, so each
// floor is the strict score of one machine (Linux x86-64, offscreen, Qt 6.10.2,
// the fonts of TextFace::measuredFaces) minus a margin of 2.0 points, rounded
// down; it is a floor from one environment only. Replace it with the lower of
// CI and local once the CI log prints the scores. Raise a floor when rendering
// improves, never lower one to hide a regression.
//
// What can make another host score differently, and how this suite handles it:
//  - Text. The glyphs depend on the faces and the font engine (Core Text on
//    macOS, the Windows font engine on Windows), so a document with a text
//    layer (layer/many_layers.psd, layer/mixed_layers.psd) is skipped, naming
//    the needed and the resolved face, on a host whose faces or font engine are
//    not the ones of TextFace::measuredFaces (as in textguard and miscguard);
//    its scores are still printed there. Unless QTPSD_STRICT_TEXT_FLOORS is set
//    the floor of a document with text is capped at kPortableFloor.
//  - Everything else was checked not to depend on the build: the strict, tolerant
//    and exact scores of every file were identical to two decimals in a Debug
//    build, a RelWithDebInfo build (the CI build type) and a RelWithDebInfo
//    build with -mfma -ffp-contract=fast (fused multiply-add, as clang
//    contracts by default on arm64, the macOS runner), and with Qt's SIMD
//    blending paths turned off (QT_NO_CPU_FEATURE). So the 2.0-point margin is
//    not there for a platform difference, only for future harmless drift.
//  - The shape fills and strokes are read by the psddescriptor and
//    psdadditionallayerinformation plugins: without them a shape is drawn
//    black and the score drops to about 0. Build the plugins with the test.
//
// Files that the measurement script labels "composite only" (no layer
// records), "n/a" (no content: both images are white) or "no reference" (no
// Photoshop composite) are listed in kSkipped with the reason and never
// scored; the test fails if a scored file turns out to be one of those.
//
// Files below 95 strict, or below 99 tolerant, are findings for later work:
// their row says "FINDING:" and what differs. A row that scores below its
// neighbours without being under those lines says so too ("below its
// neighbours"); a floor is never lowered to hide either.
//
// Set QTPSD_GUARD_PRINT=1 to print the scores without asserting the floors, and
// QTPSD_GUARD_DUMP=<dir> to write the composite and the rendering of each file
// there as PNG.
struct Row {
    const char *file;
    int floor; // percent, on the strict score
};

struct Skipped {
    const char *file;
    const char *reason;
};

constexpr int kPortableFloor = 50;


static const Row kRows[] = {
    {"color_mode/cmyk_mode.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/cmyk_with_color.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/depth_16bit_layers.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/grayscale_16bit.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/grayscale_alpha.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/grayscale_mode.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/lab_mode.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/lab_with_layers.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/100.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/background_layer.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/background_locked.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/color_blue.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/color_gray.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/color_green.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/color_orange.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/color_red.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/color_tag.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/color_violet.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/color_yellow.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/flipped_horizontal.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/flipped_vertical.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/linked_layers.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/locked_all.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/locked_layer.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/locked_pixels.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/locked_position.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/locked_transparent.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/long_name.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/many_layers.psd", 96}, // tolerant 99.97, strict 98.02, exact 12.48 text layer: the coverage of the glyph edge pixels differs from Photoshop's (FreeType anti-aliasing, 1109 px over 8), see kPortableFloor
    {"layer/mixed_layers.psd", 97}, // tolerant 100.00, strict 99.89, exact 98.93 text layer: see kPortableFloor
    {"layer/moved.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/name_empty.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/name_special.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/name_special_chars.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/name_unicode.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/negative_bounds.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/opacity.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/opacity_99.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/opacity_gradient.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/order.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/order_rgb.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/outside_canvas.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/raster_transparency.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/rotated.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/scaled.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/transformed.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/transparency_shapes_layer.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/circle.psd", 97}, // tolerant 100.00, strict 99.92, exact 97.56
    {"shape/ellipse.psd", 97}, // tolerant 100.00, strict 99.96, exact 97.15
    {"shape/ellipse_tall.psd", 97}, // tolerant 99.99, strict 99.70, exact 96.87
    {"shape/ellipse_wide.psd", 97}, // tolerant 100.00, strict 99.97, exact 96.86
    {"shape/gradient_fill.psd", 98}, // tolerant 100.00, strict 100.00, exact 34.85
    {"shape/gradient_fill_perceptual.psd", 97}, // tolerant 100.00, strict 99.92, exact 26.96
    {"shape/gradient_fill_stripes.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/multiple_on_layer.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/multiple_paths.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/no_fill.psd", 84}, // tolerant 100.00, strict 86.27, exact 50.00 FINDING: the 3 px stroke of a shape without fill is drawn aliased, three solid pixels (x 29..31 on the left edge), where Photoshop anti-aliases it over x 28.5..31.5 (x 28 at 47% and x 31 at 53% coverage); half of the stroke pixels differ, the tolerant score hides it
    {"shape/path_bezier.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/pattern_fill_angle.psd", 80}, // tolerant 100.00, strict 82.29, exact 48.39 FINDING: rotated pattern fill: the tile lattice does not line up with the one of the Photoshop composite (other phase and spacing) over the whole shape (viewed in the dumped PNGs), the colours match; the tolerant score hides it
    {"shape/rect_full.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/rect_small.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/saved_path.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/square.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/stroke_gradient.psd", 95}, // tolerant 100.00, strict 97.13, exact 84.88 below its neighbours: the gradient stroke is drawn aliased (no anti-aliased outer and inner edge pixel as in Photoshop) and its colours are 1 level off along the gradient
    {"shape/stroke_gradient_perceptual.psd", 98}, // tolerant 100.00, strict 100.00, exact 70.54
    {"shape/stroke_pattern_angle.psd", 65}, // tolerant 100.00, strict 67.97, exact 20.70 FINDING: pattern stroke with an angle: QPsdView draws the tile lattice axis-aligned, Photoshop rotates it (viewed in the dumped PNGs), the colours match; the tolerant score hides it
    {"shape/vector_stroke.psd", 94}, // tolerant 100.00, strict 96.85, exact 94.60 below its neighbours: the same aliased stroke as shape/no_fill.psd (x 29..31 solid, Photoshop anti-aliases x 28 and x 31 into the fill)
};

static const Skipped kSkipped[] = {
    {"color_mode/bitmap_1bit.psd", "composite only: the file has no layer records, so QPsdView has nothing but the Photoshop composite to show"},
    {"color_mode/bitmap_mode.psd", "composite only: the file has no layer records, so QPsdView has nothing but the Photoshop composite to show"},
    {"color_mode/cmyk_16bit.psd", "composite only: the file has no layer records, so QPsdView has nothing but the Photoshop composite to show"},
    {"color_mode/depth_16bit.psd", "n/a: no content, every pixel of the composite and of the rendering is white, so the score says nothing"},
    {"color_mode/depth_32bit.psd", "no reference: the file has no Photoshop composite (a blank merged image), nothing to compare with"},
    {"color_mode/depth_32bit_layers.psd", "composite only: the file has no layer records, so QPsdView has nothing but the Photoshop composite to show"},
    {"color_mode/indexed_color.psd", "composite only: the file has no layer records, so QPsdView has nothing but the Photoshop composite to show"},
    {"color_mode/multichannel_mode.psd", "composite only: the file has no layer records, so QPsdView has nothing but the Photoshop composite to show"},
    {"layer/50.psd", "n/a: no content, every pixel of the composite and of the rendering is white, so the score says nothing"},
    {"layer/empty.psd", "n/a: no content, every pixel of the composite and of the rendering is white, so the score says nothing"},
    {"layer/empty_layer.psd", "n/a: no content, every pixel of the composite and of the rendering is white, so the score says nothing"},
    {"layer/hidden.psd", "n/a: no content, every pixel of the composite and of the rendering is white, so the score says nothing"},
    {"layer/opacity_1.psd", "n/a: no content, every pixel of the composite and of the rendering is white, so the score says nothing"},
};

class tst_Shapelayerguard : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void similarity_data();
    void similarity();
    void skipped_data();
    void skipped();

private:
    QDir m_zoo;
};

static QImage renderPsdView(QPsdWidgetTreeItemModel &model)
{
    const QSize canvasSize = model.size();
    if (canvasSize.isEmpty())
        return QImage();

    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    // The layers alone: neither the alpha nor the pixels of the composite
    auto *scene = qobject_cast<QPsdScene *>(view.scene());
    if (!scene)
        return QImage();
    scene->setCompositeFallbackEnabled(false);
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

// Whether a layer of the file is a text layer (its glyphs depend on the fonts)
static bool hasTextLayer(const QPsdParser &parser)
{
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &record : records) {
        if (record.additionalLayerInformation().contains("TySh"))
            return true;
    }
    return false;
}

struct Scores {
    double tolerant = 0.0;
    double strict = 0.0;
    double exact = 0.0;
    qint64 content = 0; // pixels that are not white in both images
};

// The metric of tst_psdexporter_similarity (compareImages); `strict` is the
// same without the 3x3 neighbour tolerance.
static Scores compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return {};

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
    double totalDiffStrict = 0.0;
    qint64 pixelsWithContent = 0;
    qint64 identical = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const QRgb p1 = linesA[y][x];
            const QRgb p2 = linesB[y][x];
            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 && cr2 >= 250 && cg2 >= 250 && cb2 >= 250)
                continue;
            ++pixelsWithContent;
            if (cr1 == cr2 && cg1 == cg2 && cb1 == cb2)
                ++identical;
            double d = pixelDist(p1, p2);
            totalDiffStrict += ramp(d);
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
        return {100.0, 100.0, 100.0, 0};
    const double n = static_cast<double>(pixelsWithContent);
    return {100.0 * (1.0 - totalDiff / n), 100.0 * (1.0 - totalDiffStrict / n), 100.0 * identical / n, pixelsWithContent};
}

static QString sizeToString(const QSize &size)
{
    return u"%1x%2"_s.arg(size.width()).arg(size.height());
}


// Where the images differ: the largest channel difference (over white), the
// number of pixels that differ by more than 8 in some channel, and their box
static QString diffSummary(const QImage &img1, const QImage &img2)
{
    const QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    const QImage b = img2.convertToFormat(QImage::Format_ARGB32);
    int maxDiff = 0;
    qint64 over = 0;
    QRect box;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *la = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *lb = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            auto over255 = [](QRgb p, int c) {
                return (c * qAlpha(p) + 255 * (255 - qAlpha(p))) / 255;
            };
            const int d = qMax(qMax(qAbs(over255(la[x], qRed(la[x])) - over255(lb[x], qRed(lb[x]))),
                                    qAbs(over255(la[x], qGreen(la[x])) - over255(lb[x], qGreen(lb[x])))),
                               qAbs(over255(la[x], qBlue(la[x])) - over255(lb[x], qBlue(lb[x]))));
            maxDiff = qMax(maxDiff, d);
            if (d > 8) {
                ++over;
                box = box.isNull() ? QRect(x, y, 1, 1) : box.united(QRect(x, y, 1, 1));
            }
        }
    }
    return u"max channel diff %1, %2 px over 8, box %3,%4-%5,%6"_s
        .arg(maxDiff).arg(over).arg(box.left()).arg(box.top()).arg(box.right()).arg(box.bottom());
}

void tst_Shapelayerguard::initTestCase()
{
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/shape/circle.psd");
    if (probe.isEmpty() || !QFile::exists(probe)) {
        QSKIP("psd-zoo submodule is not available");
        return;
    }
    QDir root(QFileInfo(probe).absolutePath());
    QVERIFY2(root.cdUp(), qPrintable(u"cannot reach the psd-zoo root from %1"_s
                                     .arg(QFileInfo(probe).absolutePath())));
    m_zoo = root;
}

void tst_Shapelayerguard::similarity_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("floor");
    for (const auto &row : kRows)
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << row.floor;
}

void tst_Shapelayerguard::similarity()
{
    QFETCH(QString, file);
    QFETCH(int, floor);

    const bool printOnly = qEnvironmentVariableIsSet("QTPSD_GUARD_PRINT");
    const QString path = m_zoo.filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(u"%1: file not found"_s.arg(file)));

    QPsdParser parser;
    parser.load(path);
    const QSize docSize = parser.fileHeader().size();
    QVERIFY2(!docSize.isEmpty(), qPrintable(u"%1: no PSD file header"_s.arg(file)));

    const QImage composite = compositeImage(parser);
    QVERIFY2(!composite.isNull(), qPrintable(u"%1: no Image Data composite"_s.arg(file)));
    QVERIFY2(composite.size() == docSize,
             qPrintable(u"%1: composite is %2, not the document size %3"_s
                        .arg(file).arg(sizeToString(composite.size())).arg(sizeToString(docSize))));

    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const bool noLayers = model.rowCount() == 0;
    if (noLayers && !printOnly)
        QFAIL(qPrintable(u"%1: no layer records, QPsdView would only show the composite; list it in kSkipped"_s.arg(file)));

    const QString faceProblem = TextFace::modelMismatch(model, TextFace::measuredFaces(true));

    const QImage rendered = renderPsdView(model);
    QVERIFY2(!rendered.isNull(), qPrintable(u"%1: QPsdView rendering is empty"_s.arg(file)));
    QVERIFY2(rendered.size() == docSize,
             qPrintable(u"%1: rendering is %2, not the document size %3"_s
                        .arg(file).arg(sizeToString(rendered.size())).arg(sizeToString(docSize))));

    const bool text = hasTextLayer(parser);
    const Scores s = compareImages(composite, rendered);
    // Not qInfo(): QTest drops messages once a test has logged too many warnings.
    std::fprintf(stdout, "\nSCORE %s tolerant=%.3f strict=%.3f exact=%.3f text=%d content=%lld nolayers=%d\n",
                 qPrintable(file), s.tolerant, s.strict, s.exact, text ? 1 : 0,
                 static_cast<long long>(s.content), noLayers ? 1 : 0);
    std::fflush(stdout);
    if (s.strict < 95.0 || s.tolerant < 99.0)
        std::fprintf(stdout, "DIFF %s %s\n", qPrintable(file), qPrintable(diffSummary(composite, rendered)));
    const QString dump = qEnvironmentVariable("QTPSD_GUARD_DUMP");
    if (!dump.isEmpty()) {
        // For looking at a difference: the composite and the rendering as PNG
        const QString base = dump + u"/"_s + QString(file).replace(u'/', u'_');
        composite.save(base + u"_composite.png"_s);
        rendered.save(base + u"_render.png"_s);
    }
    if (printOnly)
        return;
    // A document with text needs the faces its floor was measured with: the
    // scores above are printed anyway, the floor is not asserted without them
    QPSD_REQUIRE_FACES(faceProblem);
    QVERIFY2(s.content > 0, qPrintable(u"%1: no content, the score says nothing; list it in kSkipped"_s.arg(file)));
    if (text && !qEnvironmentVariableIsSet("QTPSD_STRICT_TEXT_FLOORS"))
        floor = qMin(floor, kPortableFloor);
    QVERIFY2(s.strict >= floor, qPrintable(u"%1: strict similarity %2 < floor %3"_s
                                               .arg(file).arg(s.strict, 0, 'f', 2).arg(floor)));
}

void tst_Shapelayerguard::skipped_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("reason");
    for (const auto &row : kSkipped)
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << QString::fromLatin1(row.reason);
}

void tst_Shapelayerguard::skipped()
{
    QFETCH(QString, file);
    QFETCH(QString, reason);
    QVERIFY2(QFile::exists(m_zoo.filePath(file)), qPrintable(u"%1: file not found"_s.arg(file)));
    QSKIP(qPrintable(u"%1 is not scored: %2"_s.arg(file, reason)));
}

QTEST_MAIN(tst_Shapelayerguard)

#include "tst_shapelayerguard.moc"
