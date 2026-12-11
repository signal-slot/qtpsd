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

#include <tuple>

using namespace Qt::Literals::StringLiterals;

// QPsdView regression guard for the psd-zoo adjustment and blend_mode files.
// QPsdView's offscreen rendering, with QPsdScene's composite fallback switched
// off so that nothing is drawn from the composite itself, is compared with the
// Photoshop-merged composite ("Image Data") decoded by qtpsd from the same
// Photoshop-authored file, with the metric of
// scripts/measure_qpsdview_similarity.sh. Only Photoshop output is used as
// ground truth.
//
// The floor is on the strict score (the metric without its 3x3 neighborhood
// search). The tolerant score and the exact-match percentage are printed in
// every SCORE line for reference only.
//
// Each floor is the strict score measured on Linux (offscreen, Debug build,
// scripts/measure_qpsdview_similarity.sh --no-composite) minus a margin of 2.0
// points, rounded down to an integer, and never below 0. No CI score of this
// suite was available when the floors were set, so they come from one
// environment only; the SCORE lines in the test output show what CI measures.
// A low floor is not a statement that the file is fine: files below 95 (strict)
// or 99 (tolerant) are listed under "Findings" below.
// Raise a floor when rendering of that file improves; never lower one to hide a
// regression.
//
// Skipped rows carry the reason of the measurement's label for the file. They are
// never scored: "n/a" files have no content (every pixel of both images is 250 or
// more over white, so any score would be a meaningless 100); "composite only"
// files have no layer records and "no reference" files have no Photoshop
// composite. A scored row is checked to have layer records.
//
// Findings (scores of the --no-composite measurement, strict / tolerant / exact):
//   blend_mode/dissolve.psd: 33.89 / 100.00 / 33.89. Photoshop's Dissolve is a random
//     two-colour dither (both images hold the same two colours and almost the same
//     mean); QPsdView's pattern differs pixel by pixel, so only about a third of the
//     pixels agree. Only the 3x3 search hides it. Photoshop's seed is not stored.
//   adjustment/grain_max.psd: 67.55 / 99.62 / 0.76, grain_smooth_large.psd: 69.63 /
//     99.67 / 0.74, grain_coarse.psd: 79.91 / 99.94 / 1.11, grain_fine.psd:
//     94.05 / 100.00 / 1.95, grain.psd: 96.01 / 100.00 / 2.14 (above 95 but listed
//     with its family), grain_blend_overlay.psd: 97.92 / 100.00 / 0.72, grain_clipped.psd:
//     96.71 / 99.98 / 41.79. With the composite fallback off the Grain adjustment layer
//     is not drawn at all: QPsdView shows the underlying image (160 distinct colours)
//     while Photoshop's composite carries the noise (1000-1300 distinct colours, a
//     larger spread). The score falls with the grain amount and size. With the
//     fallback on, the six files score 100.00 only because the composite is drawn.
//   adjustment/clarity_grain_stacked.psd: 91.13 / 99.99 / 1.48. Clarity + Grain
//     stacked: the Grain part is missing as above (175 against 2689 distinct colours).
//   Strict 100.00 with exact below 50 (small colour differences below the
//     score ramp, not examined further): brightness 0.00, gradient_map_custom 0.00, photo_filter
//     0.00, vibrance 0.00, blend_mode/linearlight 0.00, luminosity 0.00, pinlight 0.00,
//     adjustment/clarity_dehaze_both 22.64, clarity_dehaze_max 25.43, clarity_positive
//     32.15, dehaze_negative 29.77, dehaze_positive 27.64, color_lookup 39.00,
//     gradient_map_perceptual 33.50, clarity_clipped 41.67 and the other clarity rows.
//     These are not below the 95 / 99 limits.
struct Row {
    const char *file;
    int floor;               // strict score, percent
    const char *skipReason;  // not scored when set
};

static const Row kRows[] = {
    {"adjustment/black_white.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"adjustment/brightness.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 0.00
    {"adjustment/brightness_legacy.psd", 0, "n/a: no content, every pixel of both images is 250 or more over white"},
    {"adjustment/clarity_clipped.psd", 97, nullptr}, // strict 99.96, tolerant 100.00, exact 41.67
    {"adjustment/clarity_dehaze.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 43.55
    {"adjustment/clarity_dehaze_both.psd", 97, nullptr}, // strict 99.86, tolerant 100.00, exact 22.64
    {"adjustment/clarity_dehaze_max.psd", 97, nullptr}, // strict 99.37, tolerant 99.98, exact 25.43
    {"adjustment/clarity_grain_stacked.psd", 89, nullptr}, // strict 91.13, tolerant 99.99, exact 1.48
    {"adjustment/clarity_negative.psd", 97, nullptr}, // strict 99.96, tolerant 100.00, exact 52.28
    {"adjustment/clarity_positive.psd", 97, nullptr}, // strict 99.73, tolerant 100.00, exact 32.15
    {"adjustment/clipped.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"adjustment/color_balance.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"adjustment/color_lookup.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 39.00
    {"adjustment/curves.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"adjustment/curves_perchannel.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"adjustment/dehaze_negative.psd", 97, nullptr}, // strict 99.87, tolerant 100.00, exact 29.77
    {"adjustment/dehaze_positive.psd", 97, nullptr}, // strict 99.62, tolerant 100.00, exact 27.64
    {"adjustment/disabled.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"adjustment/exposure.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"adjustment/gradient_map.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"adjustment/gradient_map_custom.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 0.00
    {"adjustment/gradient_map_perceptual.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 33.50
    {"adjustment/grain.psd", 94, nullptr}, // strict 96.01, tolerant 100.00, exact 2.14
    {"adjustment/grain_blend_overlay.psd", 95, nullptr}, // strict 97.92, tolerant 100.00, exact 0.72
    {"adjustment/grain_clipped.psd", 94, nullptr}, // strict 96.71, tolerant 99.98, exact 41.79
    {"adjustment/grain_coarse.psd", 77, nullptr}, // strict 79.91, tolerant 99.94, exact 1.11
    {"adjustment/grain_fine.psd", 92, nullptr}, // strict 94.05, tolerant 100.00, exact 1.95
    {"adjustment/grain_hidden.psd", 97, nullptr}, // strict 99.97, tolerant 100.00, exact 53.85
    {"adjustment/grain_max.psd", 65, nullptr}, // strict 67.55, tolerant 99.62, exact 0.76
    {"adjustment/grain_smooth_large.psd", 67, nullptr}, // strict 69.63, tolerant 99.67, exact 0.74
    {"adjustment/hue_saturation.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"adjustment/invert.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"adjustment/levels.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"adjustment/levels_perchannel.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"adjustment/photo_filter.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 0.00
    {"adjustment/posterize.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"adjustment/selective_color.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"adjustment/selective_perchannel.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"adjustment/threshold.psd", 0, "n/a: no content, every pixel of both images is 250 or more over white"},
    {"adjustment/vibrance.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 0.00
    {"adjustment/with_mask.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"blend_mode/blend_interior_effects.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 75.94
    {"blend_mode/color.psd", 0, "n/a: no content, every pixel of both images is 250 or more over white"},
    {"blend_mode/colorburn.psd", 0, "n/a: no content, every pixel of both images is 250 or more over white"},
    {"blend_mode/colordodge.psd", 0, "n/a: no content, every pixel of both images is 250 or more over white"},
    {"blend_mode/darken.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"blend_mode/darkercolor.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"blend_mode/difference.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"blend_mode/dissolve.psd", 31, nullptr}, // strict 33.89, tolerant 100.00, exact 33.89
    {"blend_mode/divide.psd", 0, "n/a: no content, every pixel of both images is 250 or more over white"},
    {"blend_mode/exclusion.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"blend_mode/hardlight.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"blend_mode/hardmix.psd", 0, "n/a: no content, every pixel of both images is 250 or more over white"},
    {"blend_mode/hue.psd", 0, "n/a: no content, every pixel of both images is 250 or more over white"},
    {"blend_mode/lighten.psd", 0, "n/a: no content, every pixel of both images is 250 or more over white"},
    {"blend_mode/lightercolor.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"blend_mode/linearburn.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"blend_mode/lineardodge.psd", 0, "n/a: no content, every pixel of both images is 250 or more over white"},
    {"blend_mode/linearlight.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 0.00
    {"blend_mode/luminosity.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 0.00
    {"blend_mode/multiply.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"blend_mode/opacity_fill_blend_combined.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"blend_mode/overlay.psd", 0, "n/a: no content, every pixel of both images is 250 or more over white"},
    {"blend_mode/pinlight.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 0.00
    {"blend_mode/saturation.psd", 0, "n/a: no content, every pixel of both images is 250 or more over white"},
    {"blend_mode/screen.psd", 0, "n/a: no content, every pixel of both images is 250 or more over white"},
    {"blend_mode/softlight.psd", 0, "n/a: no content, every pixel of both images is 250 or more over white"},
    {"blend_mode/subtract.psd", 98, nullptr}, // strict 100.00, tolerant 100.00, exact 100.00
    {"blend_mode/vividlight.psd", 0, "n/a: no content, every pixel of both images is 250 or more over white"},
};

class tst_AdjustBlendGuard : public QObject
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
    // Nothing may be drawn from the Photoshop composite the rendering is scored against.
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

// Same metric as tst_psdexporter_similarity (compareImages).
struct Scores {
    double tolerant = 0.0; // with the 3x3 neighborhood search (the measurement script's "score")
    double strict = 0.0;   // without it
    double exact = 0.0;    // % of content pixels identical over white
};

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
    if (pixelsWithContent == 0)
        return {100.0, 100.0, 100.0};
    const double n = static_cast<double>(pixelsWithContent);
    return {100.0 * (1.0 - totalDiff / n),
            100.0 * (1.0 - totalStrictDiff / n),
            100.0 * static_cast<double>(exactPixels) / n};
}

static QString sizeToString(const QSize &size)
{
    return u"%1x%2"_s.arg(size.width()).arg(size.height());
}

void tst_AdjustBlendGuard::initTestCase()
{
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/adjustment/invert.psd");
    if (probe.isEmpty() || !QFile::exists(probe)) {
        QSKIP("psd-zoo submodule is not available");
        return;
    }
    QDir root(QFileInfo(probe).absolutePath());
    QVERIFY2(root.cdUp(), qPrintable(u"cannot reach the psd-zoo root from %1"_s
                                     .arg(QFileInfo(probe).absolutePath())));
    m_zoo = root;
}

void tst_AdjustBlendGuard::similarity_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("floor");
    QTest::addColumn<QString>("skipReason");
    for (const auto &row : kRows)
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << row.floor
                                << QString::fromLatin1(row.skipReason ? row.skipReason : "");
}

void tst_AdjustBlendGuard::similarity()
{
    QFETCH(QString, file);
    QFETCH(int, floor);
    QFETCH(QString, skipReason);

    if (!skipReason.isEmpty())
        QSKIP(qPrintable(u"%1: not scored, %2"_s.arg(file, skipReason)));

    const QString path = m_zoo.filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(u"%1: file not found"_s.arg(file)));

    QPsdParser parser;
    parser.load(path);
    const QSize docSize = parser.fileHeader().size();
    QVERIFY2(!docSize.isEmpty(), qPrintable(u"%1: no PSD file header"_s.arg(file)));

    QVERIFY2(!parser.layerAndMaskInformation().layerInfo().records().isEmpty(),
             qPrintable(u"%1: no layer records, a composite-only file must be a skipped row"_s.arg(file)));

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
                      << "strict" << QString::number(scores.strict, 'f', 2)
                      << "tolerant" << QString::number(scores.tolerant, 'f', 2)
                      << "exact" << QString::number(scores.exact, 'f', 2)
                      << "floor" << floor;
    QVERIFY2(scores.strict >= floor, qPrintable(u"%1: strict similarity %2 < floor %3"_s
                                                    .arg(file).arg(scores.strict, 0, 'f', 2).arg(floor)));
}

QTEST_MAIN(tst_AdjustBlendGuard)

#include "tst_adjustblendguard.moc"
