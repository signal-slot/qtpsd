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
#include <QtPsdWidget/QPsdScene>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <cmath>
#include <tuple>

using namespace Qt::Literals::StringLiterals;

// QPsdView regression guard for the psd-zoo shape, layer and color_mode files.
// QPsdView's offscreen rendering is compared with the Photoshop-merged
// composite ("Image Data") decoded by qtpsd from the same Photoshop-authored
// file, with the metric of scripts/measure_qpsdview_similarity.sh. Only
// Photoshop output is used as ground truth.
//
// QPsdScene::setCompositeFallbackEnabled(false) is set, so nothing is drawn
// from the composite itself: the layers alone have to reproduce it.
//
// The floors are on the STRICT score (the metric without the 3x3 neighbourhood
// search). The tolerant score and the exact-match percentage are printed with
// every file as "SCORE file tolerant strict exact", so a CI log shows them.
//
// Each floor is the strict score measured on Linux (offscreen, this suite's
// own rendering), minus a margin, rounded down. The margin is 2.0 points for
// layer and shape files whose exact-match is 100% (axis-aligned raster pixels:
// nothing platform-dependent to anti-alias), 5.0 points for the color_mode
// files (the colour-managed CMYK/Lab/16-bit conversion may differ by platform)
// and for every other file, and 10.0 points for the three files that score
// below 95 strict today (rotated patterns and the unantialiased outline vary
// most between platforms; the floor still stays far above a broken render), since
// edge anti-aliasing, gradient and pattern fills, and opacity rounding differ
// a little between Qt platforms. No CI score of this suite was available
// (the CI log, including the macOS job, could not be read when the floors were
// set), so the floors come from ONE environment only, Linux; the first CI run
// prints "SCORE file tolerant strict exact" for every platform, and a floor
// should be re-set to the lower of the CI and Linux scores minus the margin if
// a platform scores lower. Raise a floor when rendering of that file improves.
//
// Files that cannot be scored are listed in kSkipped with the reason and are
// never compared: files without layer records ("composite only": with the
// composite fallback off there is nothing to draw), files without content
// ("n/a": every pixel 250 or more over white, the score is a meaningless 100)
// and files without a Photoshop composite ("no reference"). The labels are the
// ones of scripts/measure_qpsdview_similarity.sh.
//
// Findings (files scoring below 95 strict, for later work; what differs from
// the Photoshop composite, in document pixels):
//  - shape/no_fill.psd: the 3 px red outline is drawn without anti-aliasing and
//    0.5 px right/down of Photoshop's (Photoshop: x 28.5..31.5 with half
//    covered edge pixels; QPsdView: x 29..32, three solid pixels).
//  - shape/pattern_fill_angle.psd: the rotated pattern fill is a different
//    phase/scale lattice than Photoshop's (same colours, cells do not line up).
//  - shape/stroke_pattern_angle.psd: same for the pattern stroke; QPsdView's
//    cells are visibly smaller than Photoshop's.
struct Row {
    const char *file;
    int floor; // percent, strict score
};

struct Skipped {
    const char *file;
    const char *reason;
};

struct Scores {
    double tolerant = 0.0;
    double strict = 0.0;
    double exact = 0.0;
};

static const Row kRows[] = {
    {"color_mode/cmyk_mode.psd", 95}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/cmyk_with_color.psd", 95}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/depth_16bit_layers.psd", 95}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/grayscale_16bit.psd", 95}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/grayscale_alpha.psd", 95}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/grayscale_mode.psd", 95}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/lab_mode.psd", 95}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/lab_with_layers.psd", 95}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/100.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/background_layer.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/background_locked.psd", 95}, // tolerant 100.00, strict 100.00, exact 0.00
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
    {"layer/many_layers.psd", 93}, // tolerant 99.97, strict 98.02, exact 12.48
    {"layer/mixed_layers.psd", 94}, // tolerant 100.00, strict 99.89, exact 98.93
    {"layer/moved.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/name_empty.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/name_special_chars.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/name_special.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/name_unicode.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/negative_bounds.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/opacity_99.psd", 95}, // tolerant 100.00, strict 100.00, exact 0.00
    {"layer/opacity_gradient.psd", 95}, // tolerant 100.00, strict 100.00, exact 20.00
    {"layer/opacity.psd", 95}, // tolerant 100.00, strict 100.00, exact 0.00
    {"layer/order.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/order_rgb.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/outside_canvas.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/raster_transparency.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/rotated.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/scaled.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/transformed.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/transparency_shapes_layer.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/circle.psd", 94}, // tolerant 100.00, strict 99.92, exact 97.56
    {"shape/ellipse.psd", 94}, // tolerant 100.00, strict 99.96, exact 97.15
    {"shape/ellipse_tall.psd", 94}, // tolerant 99.99, strict 99.70, exact 96.87
    {"shape/ellipse_wide.psd", 94}, // tolerant 100.00, strict 99.97, exact 96.86
    {"shape/gradient_fill_perceptual.psd", 94}, // tolerant 100.00, strict 99.92, exact 26.96
    {"shape/gradient_fill.psd", 95}, // tolerant 100.00, strict 100.00, exact 34.85
    {"shape/gradient_fill_stripes.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/multiple_on_layer.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/multiple_paths.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/no_fill.psd", 76}, // tolerant 100.00, strict 86.27, exact 50.00
    {"shape/path_bezier.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/pattern_fill_angle.psd", 72}, // tolerant 100.00, strict 82.29, exact 48.39
    {"shape/rect_full.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/rect_small.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/saved_path.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/square.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"shape/stroke_gradient_perceptual.psd", 95}, // tolerant 100.00, strict 100.00, exact 70.54
    {"shape/stroke_gradient.psd", 92}, // tolerant 100.00, strict 97.13, exact 84.88
    {"shape/stroke_pattern_angle.psd", 57}, // tolerant 100.00, strict 67.97, exact 20.70
    {"shape/vector_stroke.psd", 91}, // tolerant 100.00, strict 96.85, exact 94.60
};

static const Skipped kSkipped[] = {
    {"color_mode/bitmap_1bit.psd", "composite only: the file has no layer records, only the Photoshop composite"},
    {"color_mode/bitmap_mode.psd", "composite only: the file has no layer records, only the Photoshop composite"},
    {"color_mode/cmyk_16bit.psd", "composite only: the file has no layer records, only the Photoshop composite"},
    {"color_mode/depth_16bit.psd", "n/a: no content: every pixel of the Photoshop composite is 250 or more over white, so the score says nothing"},
    {"color_mode/depth_32bit_layers.psd", "composite only: the file has no layer records, only the Photoshop composite"},
    {"color_mode/depth_32bit.psd", "no reference: no Photoshop composite (32-bit file with a blank merged composite)"},
    {"color_mode/indexed_color.psd", "composite only: the file has no layer records, only the Photoshop composite"},
    {"color_mode/multichannel_mode.psd", "composite only: the file has no layer records, only the Photoshop composite"},
    {"layer/50.psd", "n/a: no content: every pixel of the Photoshop composite is 250 or more over white, so the score says nothing"},
    {"layer/empty_layer.psd", "n/a: no content: every pixel of the Photoshop composite is 250 or more over white, so the score says nothing"},
    {"layer/empty.psd", "n/a: no content: every pixel of the Photoshop composite is 250 or more over white, so the score says nothing"},
    {"layer/hidden.psd", "n/a: no content: every pixel of the Photoshop composite is 250 or more over white, so the score says nothing"},
    {"layer/opacity_1.psd", "n/a: no content: every pixel of the Photoshop composite is 250 or more over white, so the score says nothing"},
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
    // Nothing may be drawn from the Photoshop composite we compare against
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

// Same metric as tst_psdexporter_similarity (compareImages), with the strict
// score (no 3x3 search) and the exact-match percentage of its statistics.
static Scores compareImages(const QImage &img1, const QImage &img2)
{
    Scores scores;
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return scores;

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
    double totalStrictDiff = 0.0;
    qint64 exactPixels = 0;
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
            totalStrictDiff += ramp(d);
            if (cr1 == cr2 && cg1 == cg2 && cb1 == cb2)
                ++exactPixels;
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
    if (pixelsWithContent == 0) {
        scores.tolerant = scores.strict = scores.exact = 100.0;
        return scores;
    }
    const double n = static_cast<double>(pixelsWithContent);
    scores.tolerant = 100.0 * (1.0 - totalDiff / n);
    scores.strict = 100.0 * (1.0 - totalStrictDiff / n);
    scores.exact = 100.0 * static_cast<double>(exactPixels) / n;
    return scores;
}

static QString sizeToString(const QSize &size)
{
    return u"%1x%2"_s.arg(size.width()).arg(size.height());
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

    const Scores scores = compareImages(composite, rendered);
    qInfo().noquote() << "SCORE" << file
                      << "tolerant" << QString::number(scores.tolerant, 'f', 2)
                      << "strict" << QString::number(scores.strict, 'f', 2)
                      << "exact" << QString::number(scores.exact, 'f', 2);
    QVERIFY2(scores.strict >= floor, qPrintable(u"%1: strict similarity %2 < floor %3"_s
                                                    .arg(file).arg(scores.strict, 0, 'f', 2).arg(floor)));
}

// Listed with the reason and never scored
void tst_Shapelayerguard::skipped_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("reason");
    for (const auto &skip : kSkipped)
        QTest::newRow(skip.file) << QString::fromLatin1(skip.file) << QString::fromLatin1(skip.reason);
}

void tst_Shapelayerguard::skipped()
{
    QFETCH(QString, file);
    QFETCH(QString, reason);
    QVERIFY2(QFile::exists(m_zoo.filePath(file)), qPrintable(u"%1: file not found"_s.arg(file)));
    QSKIP(qPrintable(u"%1 not scored, %2"_s.arg(file, reason)));
}

QTEST_MAIN(tst_Shapelayerguard)

#include "tst_shapelayerguard.moc"
