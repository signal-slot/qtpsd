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

// QPsdView regression guard for the psd-zoo canvas, document, psb files.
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
// floor is the strict score of one machine (Linux, offscreen, Debug, the fonts
// of that machine) minus a margin of 2.0 points, rounded down; it is a floor
// from one environment only. Replace it with the lower of CI and local once
// the CI log prints the scores. A document with text is skipped, naming the
// needed and the resolved face, on a host whose faces or font engine are not
// the ones of TextFace::measuredFaces (as in textguard); on such a host the
// scores are still printed. Unless QTPSD_STRICT_TEXT_FLOORS is set the floor of
// a document with text is capped at kPortableFloor. Raise a floor when rendering improves,
// never lower one to hide a regression.
//
// Files that the measurement script labels "composite only" (no layer
// records), "n/a" (no content: both images are white) or "no reference" (no
// Photoshop composite) are listed in kSkipped with the reason and never
// scored; the test fails if a scored file turns out to be one of those.
//
// Files below 95 strict, or below 99 tolerant, are findings for later work:
// their row says what differs.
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
    {"canvas/1024.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/1x1_rgb.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/4000.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/4000x3000.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/512.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/landscape.psd", 97}, // tolerant 99.62, strict 99.02, exact 59.88
    {"canvas/large.psd", 96}, // tolerant 99.73, strict 98.55, exact 71.14
    {"canvas/portrait.psd", 97}, // tolerant 99.56, strict 99.04, exact 61.95
    {"canvas/purple_bg.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/tall.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/transparent.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/transparent_background.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/wide.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/artboard_bg_black.psd", 97}, // tolerant 100.00, strict 99.98, exact 95.65
    {"document/artboard_bg_custom_color.psd", 97}, // tolerant 100.00, strict 99.98, exact 95.65
    {"document/artboard_bg_transparent.psd", 97}, // tolerant 100.00, strict 99.98, exact 95.65
    {"document/artboard_bg_white.psd", 97}, // tolerant 100.00, strict 99.98, exact 95.65
    {"document/artboard_with_text_and_adjustment.psd", 92}, // tolerant 100.00, strict 94.89, exact 0.56 FINDING: Grain adjustment layer: without the composite fallback QPsdAdjustmentItem draws no grain (it only exists as the changed region of the composite), so the grain-covered area differs (max channel diff 165, 45187 px over 8, box 0,0-299,199)
    {"document/artboards_grid_four.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/artboards_two.psd", 97}, // tolerant 100.00, strict 99.96, exact 98.40
    {"document/dpi_300.psd", 94}, // tolerant 99.31, strict 96.56, exact 61.53
    {"document/foreground_background_color.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/guides_hv.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/high_resolution.psd", 96}, // tolerant 99.67, strict 98.83, exact 77.45
    {"document/icc_adobe_rgb.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/icc_none.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/icc_prophoto_rgb.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/icc_srgb.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/pixel_aspect_nonsquare.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/resolution_150dpi.psd", 94}, // tolerant 99.17, strict 96.29, exact 62.02
    {"document/resolution_600dpi.psd", 94}, // tolerant 99.51, strict 96.09, exact 87.81
    {"document/resolution_96dpi.psd", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"psb/artboards.psb", 97}, // tolerant 100.00, strict 99.96, exact 98.40
    {"psb/clarity_and_grain.psb", 90}, // tolerant 99.99, strict 92.84, exact 1.66 FINDING: Grain adjustment layer: without the composite fallback no grain is drawn (it only exists in the composite), the whole canvas differs by up to 93 (max channel diff 93, 28908 px over 8, box 0,0-199,199)
    {"psb/cmyk.psb", 75}, // tolerant 78.33, strict 77.84, exact 0.00 FINDING: CMYK document: the disc is a visibly lighter, more saturated cyan than in the Photoshop composite (layer colours converted to RGB differently), the shape and position match (max channel diff 54, 11468 px over 8, box 40,40-159,159)
    {"psb/depth_16bit.psb", 98}, // tolerant 100.00, strict 100.00, exact 29.64
    {"psb/depth_32bit.psb", 97}, // tolerant 100.00, strict 99.94, exact 96.48
    {"psb/gradient_and_adjustment.psb", 98}, // tolerant 100.00, strict 100.00, exact 16.00
    {"psb/grayscale.psb", 97}, // tolerant 99.99, strict 99.62, exact 96.41
    {"psb/group_nested.psb", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"psb/lab.psb", 98}, // tolerant 100.00, strict 100.00, exact 0.00
    {"psb/layer_mask.psb", 98}, // tolerant 100.00, strict 100.00, exact 1.82
    {"psb/layers.psb", 97}, // tolerant 100.00, strict 99.95, exact 52.64
    {"psb/many_layers.psb", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"psb/pattern_fill.psb", 80}, // tolerant 100.00, strict 82.49, exact 49.38 FINDING: rotated pattern fill: the lattice of the tiles looks different from the Photoshop composite over the whole canvas (viewed in the dumped PNGs), colours match; the tolerant score hides it (max channel diff 241, 9940 px over 8, box 0,0-199,199)
    {"psb/smart_object.psb", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"psb/tall_40000.psb", 98}, // tolerant 100.00, strict 100.00, exact 100.00
    {"psb/text_and_effects.psb", 97}, // tolerant 99.89, strict 99.54, exact 24.62
    {"psb/text_list.psb", 95}, // tolerant 99.02, strict 97.28, exact 33.56
    {"psb/wide_40000.psb", 98}, // tolerant 100.00, strict 100.00, exact 100.00
};

static const Skipped kSkipped[] = {
    {"canvas/1x1.psd", "composite only: the file has no layer records, so QPsdView has nothing but the Photoshop composite to show"},
    {"canvas/no_background.psd", "n/a: no content, every pixel of the composite and of the rendering is white, so the score says nothing"},
    {"document/artboard.psd", "n/a: no content, every pixel of the composite and of the rendering is white, so the score says nothing"},
    {"document/artboard_different_backgrounds.psd", "n/a: no content, every pixel of the composite and of the rendering is white, so the score says nothing"},
    {"document/artboards_three_sizes.psd", "n/a: no content, every pixel of the composite and of the rendering is white, so the score says nothing"},
    {"document/blank_document.psd", "composite only: the file has no layer records, so QPsdView has nothing but the Photoshop composite to show"},
    {"document/flattened.psd", "composite only: the file has no layer records, so QPsdView has nothing but the Photoshop composite to show"},
    {"document/flattened_bg.psd", "composite only: the file has no layer records, so QPsdView has nothing but the Photoshop composite to show"},
    {"document/frame_ellipse.psd", "n/a: no content, every pixel of the composite and of the rendering is white, so the score says nothing"},
    {"document/frame_hidden.psd", "n/a: no content, every pixel of the composite and of the rendering is white, so the score says nothing"},
    {"document/frame_inside_artboard.psd", "n/a: no content, every pixel of the composite and of the rendering is white, so the score says nothing"},
    {"document/frame_overlapping_canvas_edge.psd", "n/a: no content, every pixel of the composite and of the rendering is white, so the score says nothing"},
    {"document/frame_rect.psd", "n/a: no content, every pixel of the composite and of the rendering is white, so the score says nothing"},
    {"document/frame_two.psd", "n/a: no content, every pixel of the composite and of the rendering is white, so the score says nothing"},
    {"document/guides.psd", "composite only: the file has no layer records, so QPsdView has nothing but the Photoshop composite to show"},
    {"document/guides_grid.psd", "composite only: the file has no layer records, so QPsdView has nothing but the Photoshop composite to show"},
    {"document/guides_multiple.psd", "composite only: the file has no layer records, so QPsdView has nothing but the Photoshop composite to show"},
    {"psb/blank.psb", "composite only: the file has no layer records, so QPsdView has nothing but the Photoshop composite to show"},
};

class tst_Canvasguard : public QObject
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

void tst_Canvasguard::initTestCase()
{
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/canvas/1024.psd");
    if (probe.isEmpty() || !QFile::exists(probe)) {
        QSKIP("psd-zoo submodule is not available");
        return;
    }
    QDir root(QFileInfo(probe).absolutePath());
    QVERIFY2(root.cdUp(), qPrintable(u"cannot reach the psd-zoo root from %1"_s
                                     .arg(QFileInfo(probe).absolutePath())));
    m_zoo = root;
}

void tst_Canvasguard::similarity_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("floor");
    for (const auto &row : kRows)
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << row.floor;
}

void tst_Canvasguard::similarity()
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

void tst_Canvasguard::skipped_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("reason");
    for (const auto &row : kSkipped)
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << QString::fromLatin1(row.reason);
}

void tst_Canvasguard::skipped()
{
    QFETCH(QString, file);
    QFETCH(QString, reason);
    QVERIFY2(QFile::exists(m_zoo.filePath(file)), qPrintable(u"%1: file not found"_s.arg(file)));
    QSKIP(qPrintable(u"%1 is not scored: %2"_s.arg(file, reason)));
}

QTEST_MAIN(tst_Canvasguard)

#include "tst_canvasguard.moc"
