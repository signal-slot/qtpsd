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

// Similarity floors for the psd-zoo files added by psd-zoo commits fe32dda and
// 4ac396b (adjustment, document, effect, fill, shape and text; without the
// proprietary clarity/grain filters). QPsdView's rendering is compared with the
// Photoshop-merged composite ("Image Data") stored in the same file.
//
// A row is either
//   ScoreFloor - the similarity must reach the row's floor, or
//   RenderOnly - the file must open and render to a non-null image of the
//                document size; the score is reported but not asserted.
//
// A ScoreFloor floor is the score measured on Linux (offscreen) minus 2.0
// points, rounded down, so antialiasing differences on other platforms do not
// fail the test. The scores were measured with scripts/measure_qpsdview_similarity.sh
// --build-dir build/check, which gives the same values as this test; re-measure
// the same way and raise a floor when rendering of that file improves.
//
// A row becomes RenderOnly when its score depends mainly on glyph rasterisation:
// the fonts installed on Windows and macOS differ from the ones on Linux, so the
// score is a property of the machine and not of the renderer. The text layers are
// still checked for crashes, asserts and an empty rendering. Text is judged by its
// layout attributes in the text tests, not by a similarity score here.
enum class RowCheck {
    ScoreFloor,
    RenderOnly,
};

struct Row {
    const char *file;
    RowCheck check;
    int floor; // percent; only read for RowCheck::ScoreFloor
};

static const Row kRows[] = {
    // file, check, floor  // score measured at the time the floor was set
    {"adjustment/color_lookup.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"adjustment/dehaze_negative.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"adjustment/dehaze_positive.psd", RowCheck::ScoreFloor, 97}, // 99.995
    {"adjustment/gradient_map_perceptual.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"document/artboard_bg_black.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"document/artboard_bg_custom_color.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"document/artboard_bg_transparent.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"document/artboard_bg_white.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"document/artboard_different_backgrounds.psd", RowCheck::ScoreFloor, 98}, // 100.000
    // The "Card" text layer covers about 1% of the content pixels; a different
    // font changes its glyph ink by about as much as the 2.0-point margin allows.
    {"document/artboard_with_text_and_adjustment.psd", RowCheck::RenderOnly, 0}, // 100.000
    {"document/artboards_grid_four.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"document/artboards_three_sizes.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"document/artboards_two.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"document/frame_ellipse.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"document/frame_hidden.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"document/frame_inside_artboard.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"document/frame_overlapping_canvas_edge.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"document/frame_rect.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"document/frame_two.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"effect/gradient_overlay_classic.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"effect/gradient_overlay_linear.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"effect/gradient_overlay_perceptual.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"effect/gradient_overlay_perceptual_radial.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"effect/gradient_overlay_smooth.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"effect/gradient_overlay_stripes.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"effect/pattern_overlay_angle.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"effect/stroke_gradient_smooth.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"effect/stroke_gradient_stripes.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"effect/stroke_pattern_angle.psd", RowCheck::ScoreFloor, 97}, // 99.993
    {"fill/gradient_interp_all_stacked.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/gradient_interp_classic.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/gradient_interp_classic_midpoint.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/gradient_interp_linear.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/gradient_interp_linear_reverse_dither.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/gradient_interp_perceptual.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/gradient_interp_perceptual_angle.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/gradient_interp_perceptual_diamond.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/gradient_interp_perceptual_radial.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/gradient_interp_perceptual_reflected.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/gradient_interp_perceptual_scale_offset.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/gradient_interp_smooth.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/gradient_interp_smooth_transparency.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/gradient_interp_stripes.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/gradient_interp_stripes_five.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/gradient_interp_stripes_radial.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/pattern_angle_0.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"fill/pattern_angle_30.psd", RowCheck::ScoreFloor, 97}, // 99.997
    {"fill/pattern_angle_45_scale_50.psd", RowCheck::ScoreFloor, 97}, // 99.999
    {"fill/pattern_angle_negative_scale_200.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"shape/gradient_fill_perceptual.psd", RowCheck::ScoreFloor, 97}, // 99.999
    {"shape/gradient_fill_stripes.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"shape/pattern_fill_angle.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"shape/stroke_gradient_perceptual.psd", RowCheck::ScoreFloor, 98}, // 100.000
    {"shape/stroke_pattern_angle.psd", RowCheck::ScoreFloor, 97}, // 99.998
    {"text/list_alpha_lower.psd", RowCheck::RenderOnly, 0}, // 94.32 on Linux
    {"text/list_alpha_upper.psd", RowCheck::RenderOnly, 0}, // 93.62 on Linux
    {"text/list_bullet.psd", RowCheck::RenderOnly, 0}, // 97.23 on Linux
    {"text/list_bullet_bold_font.psd", RowCheck::RenderOnly, 0}, // 95.78 on Linux
    {"text/list_bullet_centered.psd", RowCheck::RenderOnly, 0}, // 97.42 on Linux
    {"text/list_bullet_colored.psd", RowCheck::RenderOnly, 0}, // 99.50 on Linux
    {"text/list_bullet_paragraph_box.psd", RowCheck::RenderOnly, 0}, // 95.69 on Linux
    {"text/list_bullet_three_tiers.psd", RowCheck::RenderOnly, 0}, // 97.97 on Linux
    {"text/list_bullet_with_effect.psd", RowCheck::RenderOnly, 0}, // 99.35 on Linux
    {"text/list_mixed_with_plain.psd", RowCheck::RenderOnly, 0}, // 97.12 on Linux
    {"text/list_nested.psd", RowCheck::RenderOnly, 0}, // 97.89 on Linux
    {"text/list_numbered.psd", RowCheck::RenderOnly, 0}, // 94.27 on Linux
    {"text/list_numbered_long.psd", RowCheck::RenderOnly, 0}, // 98.72 on Linux
    {"text/list_numbered_mixed_fonts.psd", RowCheck::RenderOnly, 0}, // 96.50 on Linux
    {"text/list_numbered_nested_alpha.psd", RowCheck::RenderOnly, 0}, // 95.88 on Linux
    {"text/list_numbered_paragraph_box.psd", RowCheck::RenderOnly, 0}, // 96.05 on Linux
    {"text/list_numbered_zero_prefix.psd", RowCheck::RenderOnly, 0}, // 95.31 on Linux
    {"text/list_roman_lower.psd", RowCheck::RenderOnly, 0}, // 94.32 on Linux
    {"text/list_roman_upper.psd", RowCheck::RenderOnly, 0}, // 93.60 on Linux
    {"text/list_two_layers.psd", RowCheck::RenderOnly, 0}, // 96.51 on Linux
};

class tst_NewZooFloor : public QObject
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

void tst_NewZooFloor::initTestCase()
{
    // The probe lives in <psd-zoo>/document; the rows are relative to <psd-zoo>.
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/document/artboards_two.psd");
    if (probe.isEmpty() || !QFile::exists(probe)) {
        QSKIP("psd-zoo submodule is not available");
        return;
    }
    QDir root(QFileInfo(probe).absolutePath());
    QVERIFY2(root.cdUp(), qPrintable(u"cannot reach the psd-zoo root from %1"_s
                                     .arg(QFileInfo(probe).absolutePath())));
    m_zoo = root;
    QVERIFY2(QFile::exists(m_zoo.filePath("document/artboards_two.psd"_L1)),
             qPrintable(u"psd-zoo document directory not found under %1"_s.arg(m_zoo.path())));
}

void tst_NewZooFloor::similarity_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("check");
    QTest::addColumn<int>("floor");
    for (const auto &row : kRows)
        QTest::newRow(row.file) << QString::fromLatin1(row.file)
                                << static_cast<int>(row.check) << row.floor;
}

void tst_NewZooFloor::similarity()
{
    QFETCH(QString, file);
    QFETCH(int, check);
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

    // The score is always reported, but only a ScoreFloor row asserts it: the
    // score of a text layer depends on the fonts installed on the machine.
    const double score = compareImages(composite, rendered);
    if (check != static_cast<int>(RowCheck::ScoreFloor)) {
        qInfo().noquote() << "SCORE" << file << QString::number(score, 'f', 3)
                          << "(render-only, no floor)";
        return;
    }
    qInfo().noquote() << "SCORE" << file << QString::number(score, 'f', 3);
    QVERIFY2(score >= floor, qPrintable(u"%1: similarity %2 < floor %3"_s
                                            .arg(file).arg(score, 0, 'f', 2).arg(floor)));
}

QTEST_MAIN(tst_NewZooFloor)

#include "tst_newzoofloor.moc"
