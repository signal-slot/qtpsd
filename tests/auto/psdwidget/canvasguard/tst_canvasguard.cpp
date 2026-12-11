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

using namespace Qt::Literals::StringLiterals;

// QPsdView regression guard for the psd-zoo canvas, document and psb files.
// QPsdView's offscreen rendering is compared with the Photoshop-merged
// composite ("Image Data") decoded by qtpsd from the same Photoshop-authored
// file. Only Photoshop output is used as ground truth.
//
// Three scores are printed for every file ("SCORE <file> tolerant strict
// exact"), so that the CI log shows them:
//  - tolerant: the metric of scripts/measure_qpsdview_similarity.sh (a pixel
//    may match a neighbour within 3x3); reference only.
//  - strict: the same metric without the 3x3 tolerance. The floors are on it.
//  - exact: percentage of the non-blank pixels whose colour (over white) is
//    identical in both images.
//
// Floors: there is no CI run of this suite to read a score from yet, so each
// floor is the strict score measured on one machine (Linux, offscreen, the
// fonts of that machine) minus a margin of 2.0 points, rounded down. It is
// therefore a floor from one environment only: replace it with the lower of
// CI and local once CI prints the scores. Rows that contain text layers are
// capped at kPortableFloor unless QTPSD_STRICT_TEXT_FLOORS is set, because
// text depends on the installed fonts. Raise a floor when rendering improves.
//
// Files that are "composite only" (drawn from the Photoshop composite by
// QPsdView itself, so scoring them would compare the composite with itself)
// or have no usable Photoshop composite are listed in kSkipped with the
// reason and are never scored. QPsdScene::setCompositeFallbackEnabled(false)
// does not exist at this commit (adding it needs a change under src/), so
// these files are the ones that would need it.
//
// Set QTPSD_GUARD_PRINT=1 to print the scores without asserting the floors, and
// QTPSD_GUARD_DUMP=<dir> to also write the composite and the rendering of each
// file there as PNG.
//
// Files below 95 strict are listed as findings in the comments of kRows, with
// what differs.
struct Row {
    const char *file;
    int floor;     // percent, on the strict score
    bool hasText;  // contains text layers: floor capped on other fonts
};

struct Skipped {
    const char *file;
    const char *reason;
};

constexpr int kPortableFloor = 50;

static const Row kRows[] = {
    {"canvas/1024.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/1x1_rgb.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/4000.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/4000x3000.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/512.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/landscape.psd", 77, true}, // tolerant 97.36, strict 79.30, exact 54.40 FINDING: glyph-edge coverage of the text layer differs (max channel diff 158, 1294 px over 8 in the box 804,504-1033,550); the shape and position match
    {"canvas/large.psd", 88, true}, // tolerant 97.82, strict 90.59, exact 68.55 FINDING: glyph-edge coverage of the text layer differs (max channel diff 158, 2057 px over 8 in the box 1805,1948-2231,2015); the shape and position match
    {"canvas/no_background.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/portrait.psd", 79, true}, // tolerant 95.71, strict 81.64, exact 54.69 FINDING: glyph-edge coverage of the text layer differs (max channel diff 170, 821 px over 8 in the box 404,925-558,961); the shape and position match
    {"canvas/purple_bg.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/tall.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/transparent.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"canvas/wide.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/artboard.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/artboard_bg_black.psd", 97, false}, // tolerant 100.00, strict 99.98, exact 95.65
    {"document/artboard_bg_custom_color.psd", 97, false}, // tolerant 100.00, strict 99.98, exact 95.65
    {"document/artboard_bg_transparent.psd", 97, false}, // tolerant 100.00, strict 99.98, exact 95.65
    {"document/artboard_bg_white.psd", 97, false}, // tolerant 100.00, strict 99.98, exact 95.65
    {"document/dpi_300.psd", 83, true}, // tolerant 95.39, strict 85.53, exact 60.02 FINDING: glyph-edge coverage of the text layer differs (max channel diff 164, 834 px over 8 in the box 52,64-220,101); the shape and position match
    {"document/foreground_background_color.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/frame_ellipse.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/frame_hidden.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/frame_inside_artboard.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/frame_overlapping_canvas_edge.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/frame_rect.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/frame_two.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/guides_hv.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/high_resolution.psd", 88, true}, // tolerant 98.40, strict 90.68, exact 75.21 FINDING: glyph-edge coverage of the text layer differs (max channel diff 154, 1031 px over 8 in the box 34,27-193,101); the shape and position match
    {"document/icc_adobe_rgb.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/icc_none.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/icc_prophoto_rgb.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/icc_srgb.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/pixel_aspect_nonsquare.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"document/resolution_150dpi.psd", 81, true}, // tolerant 93.57, strict 83.29, exact 60.96 FINDING: glyph-edge coverage of the text layer differs (max channel diff 164, 797 px over 8 in the box 34,64-200,101); the shape and position match
    {"document/resolution_600dpi.psd", 94, true}, // tolerant 99.63, strict 96.33, exact 86.91
    {"document/resolution_96dpi.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"psb/depth_16bit.psb", 98, false}, // tolerant 100.00, strict 100.00, exact 29.64
    {"psb/depth_32bit.psb", 97, false}, // tolerant 100.00, strict 99.94, exact 96.48
    {"psb/gradient_and_adjustment.psb", 98, false}, // tolerant 100.00, strict 100.00, exact 16.00
    {"psb/grayscale.psb", 97, false}, // tolerant 99.99, strict 99.62, exact 96.41
    {"psb/group_nested.psb", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"psb/lab.psb", 98, false}, // tolerant 100.00, strict 100.00, exact 0.00
    {"psb/layer_mask.psb", 98, false}, // tolerant 100.00, strict 100.00, exact 1.82
    {"psb/layers.psb", 97, false}, // tolerant 100.00, strict 99.95, exact 52.64
    {"psb/many_layers.psb", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"psb/pattern_fill.psb", 80, false}, // tolerant 100.00, strict 82.49, exact 49.38 FINDING: rotated pattern fill: the diamond tile edges sit about one pixel away from Photoshop (max channel diff 241, 9940 px over 8 over the whole canvas); colours match, the tolerant score hides it
    {"psb/smart_object.psb", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"psb/tall_40000.psb", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"psb/text_and_effects.psb", 91, true}, // tolerant 99.13, strict 93.39, exact 20.80 FINDING: glyph-edge coverage of the text layer differs (max channel diff 153, 2015 px over 8 in the box 32,87-266,119); the shape and position match (text with effects)
    {"psb/text_list.psb", 73, true}, // tolerant 94.27, strict 75.73, exact 29.18 FINDING: glyph-edge coverage of the text layer differs (max channel diff 131, 1223 px over 8 in the box 46,42-156,119); the shape and position match; list/bullet text
    {"psb/wide_40000.psb", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
};

static const Skipped kSkipped[] = {
    {"canvas/1x1.psd", "no layer records: QPsdScene draws the Photoshop composite"},
    {"canvas/transparent_background.psd", "document alpha: QPsdScene clips the render to the alpha of the Photoshop composite"},
    {"document/artboard_different_backgrounds.psd", "document alpha: QPsdScene clips the render to the alpha of the Photoshop composite"},
    {"document/artboard_with_text_and_adjustment.psd", "Grain layer: QPsdAdjustmentItem draws the changed region from the Photoshop composite"},
    {"document/artboards_grid_four.psd", "document alpha: QPsdScene clips the render to the alpha of the Photoshop composite"},
    {"document/artboards_three_sizes.psd", "document alpha: QPsdScene clips the render to the alpha of the Photoshop composite"},
    {"document/artboards_two.psd", "document alpha: QPsdScene clips the render to the alpha of the Photoshop composite"},
    {"document/blank_document.psd", "no layer records: QPsdScene draws the Photoshop composite"},
    {"document/flattened.psd", "no layer records: QPsdScene draws the Photoshop composite"},
    {"document/flattened_bg.psd", "no layer records: QPsdScene draws the Photoshop composite"},
    {"document/guides.psd", "no layer records: QPsdScene draws the Photoshop composite"},
    {"document/guides_grid.psd", "no layer records: QPsdScene draws the Photoshop composite"},
    {"document/guides_multiple.psd", "no layer records: QPsdScene draws the Photoshop composite"},
    {"psb/artboards.psb", "document alpha: QPsdScene clips the render to the alpha of the Photoshop composite"},
    {"psb/blank.psb", "no layer records: QPsdScene draws the Photoshop composite"},
    {"psb/clarity_and_grain.psb", "Grain layer: QPsdAdjustmentItem draws the changed region from the Photoshop composite"},
    {"psb/cmyk.psb", "CMYK document: QPsdScene draws the Photoshop composite"},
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

// Why QPsdView would draw (part of) this document from the Photoshop
// composite instead of from its layers, or an empty string. Such a file would
// be scored against itself, so it must be listed in kSkipped. This is what
// QPsdScene::setCompositeFallbackEnabled(false) would switch off if it
// existed.
static QString compositeDrawnReason(const QPsdParser &parser, const QPsdWidgetTreeItemModel &model)
{
    if (parser.fileHeader().colorMode() == QPsdFileHeader::CMYK)
        return u"CMYK document: QPsdScene draws the Photoshop composite"_s;
    if (model.rowCount() == 0)
        return u"no layer records: QPsdScene draws the Photoshop composite"_s;
    for (const auto &record : parser.layerAndMaskInformation().layerInfo().records()) {
        if (record.additionalLayerInformation().contains("grnA"))
            return u"Grain layer: QPsdAdjustmentItem draws the changed region from the Photoshop composite"_s;
    }
    if (!model.documentAlphaMask().isNull())
        return u"document alpha: QPsdScene clips the render to the alpha of the Photoshop composite"_s;
    return {};
}

static QImage renderPsdView(const QPsdParser &parser, QString *compositeReason)
{
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    *compositeReason = compositeDrawnReason(parser, model);
    const QSize canvasSize = model.size();
    if (canvasSize.isEmpty())
        return QImage();

    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    if (auto *scene = qobject_cast<QPsdScene *>(view.scene()))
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

struct Scores {
    double tolerant = 0.0;
    double strict = 0.0;
    double exact = 0.0;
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
        return {100.0, 100.0, 100.0};
    const double n = static_cast<double>(pixelsWithContent);
    return {100.0 * (1.0 - totalDiff / n), 100.0 * (1.0 - totalDiffStrict / n), 100.0 * identical / n};
}

static QString sizeToString(const QSize &size)
{
    return u"%1x%2"_s.arg(size.width()).arg(size.height());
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
    const bool strictText = qEnvironmentVariableIsSet("QTPSD_STRICT_TEXT_FLOORS");
    for (const auto &row : kRows) {
        const int floor = (row.hasText && !strictText) ? qMin(row.floor, kPortableFloor) : row.floor;
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << floor;
    }
}

void tst_Canvasguard::similarity()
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

    QString compositeReason;
    const QImage rendered = renderPsdView(parser, &compositeReason);
    if (qEnvironmentVariableIsSet("QTPSD_GUARD_PRINT")) {
        std::fprintf(stdout, "\nCOMPOSITE %s %s\n", qPrintable(file), qPrintable(compositeReason));
        std::fflush(stdout);
    } else {
        QVERIFY2(compositeReason.isEmpty(),
                 qPrintable(u"%1: %2; list it in kSkipped, it cannot be scored"_s.arg(file, compositeReason)));
    }
    QVERIFY2(!rendered.isNull(), "QPsdView rendering is empty");
    QVERIFY2(rendered.size() == docSize,
             qPrintable(u"%1: rendering is %2, not the document size %3"_s
                        .arg(file).arg(sizeToString(rendered.size())).arg(sizeToString(docSize))));

    const Scores s = compareImages(composite, rendered);
    // Not qInfo(): QTest drops messages once a test has logged too many warnings.
    std::fprintf(stdout, "\nSCORE %s tolerant=%.3f strict=%.3f exact=%.3f\n",
                 qPrintable(file), s.tolerant, s.strict, s.exact);
    std::fflush(stdout);
    const QString dump = qEnvironmentVariable("QTPSD_GUARD_DUMP");
    if (!dump.isEmpty()) {
        // For looking at a difference: the composite and the rendering as PNG
        const QString base = dump + u"/"_s + QString(file).replace(u'/', u'_');
        composite.save(base + u"_composite.png"_s);
        rendered.save(base + u"_render.png"_s);
    }
    if (qEnvironmentVariableIsSet("QTPSD_GUARD_PRINT"))
        return;
    QVERIFY2(s.strict >= floor, qPrintable(u"%1: strict similarity %2 < floor %3"_s
                                               .arg(file).arg(s.strict, 0, 'f', 2).arg(floor)));
}

void tst_Canvasguard::skipped_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("reason");
    for (const auto &row : kSkipped) {
        if (!*row.file)
            continue;
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << QString::fromLatin1(row.reason);
    }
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
