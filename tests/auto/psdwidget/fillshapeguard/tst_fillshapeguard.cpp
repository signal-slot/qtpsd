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

// QPsdView regression guard for the psd-zoo fill+shape files. QPsdView's offscreen
// rendering is compared with the Photoshop-merged composite ("Image Data")
// decoded by qtpsd from the same Photoshop-authored file, with the metric of
// scripts/measure_qpsdview_similarity.sh. Only Photoshop output is used as
// ground truth.
//
// Each floor is the score measured on Linux (offscreen) minus 2.0 points,
// rounded down. Files that score below 50% today get half of their score as a
// low floor, so a regression still shows without pinning a known defect.
// Raise a floor when rendering of that file improves. Scores depend on the
// fonts installed, so the text floors are Linux-specific.
enum class RowCheck {
    ScoreFloor,
};

struct Row {
    const char *file;
    RowCheck check;
    int floor; // percent
};

static const Row kRows[] = {
    {"fill/gradient_angle.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_diamond.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_dither.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_interp_all_stacked.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_interp_classic.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_interp_classic_midpoint.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_interp_linear.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_interp_linear_reverse_dither.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_interp_perceptual.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_interp_perceptual_angle.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_interp_perceptual_diamond.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_interp_perceptual_radial.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_interp_perceptual_reflected.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_interp_perceptual_scale_offset.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_interp_smooth.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_interp_smooth_transparency.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_interp_stripes.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_interp_stripes_five.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_interp_stripes_radial.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_linear.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_opacity_stops.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_radial.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_reflected.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/gradient_three_stops.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/multiple_solid_colors.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/opacity.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/opacity_1.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/pattern.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/pattern_angle_0.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/pattern_angle_30.psd", RowCheck::ScoreFloor, 97}, // 100.00
    {"fill/pattern_angle_45_scale_50.psd", RowCheck::ScoreFloor, 97}, // 100.00
    {"fill/pattern_angle_negative_scale_200.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/solid_color_fill.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"fill/vs_opacity.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"shape/circle.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"shape/ellipse.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"shape/ellipse_tall.psd", RowCheck::ScoreFloor, 97}, // 99.99
    {"shape/ellipse_wide.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"shape/gradient_fill.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"shape/gradient_fill_perceptual.psd", RowCheck::ScoreFloor, 97}, // 100.00
    {"shape/gradient_fill_stripes.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"shape/multiple_on_layer.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"shape/multiple_paths.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"shape/no_fill.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"shape/path_bezier.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"shape/pattern_fill_angle.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"shape/rect_full.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"shape/rect_small.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"shape/saved_path.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"shape/square.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"shape/stroke_gradient.psd", RowCheck::ScoreFloor, 85}, // 87.44
    {"shape/stroke_gradient_perceptual.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"shape/stroke_pattern_angle.psd", RowCheck::ScoreFloor, 97}, // 100.00
    {"shape/vector_stroke.psd", RowCheck::ScoreFloor, 98}, // 100.00
};

class tst_Fillshapeguard : public QObject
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

void tst_Fillshapeguard::initTestCase()
{
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/fill/gradient_angle.psd");
    if (probe.isEmpty() || !QFile::exists(probe)) {
        QSKIP("psd-zoo submodule is not available");
        return;
    }
    QDir root(QFileInfo(probe).absolutePath());
    QVERIFY2(root.cdUp(), qPrintable(u"cannot reach the psd-zoo root from %1"_s
                                     .arg(QFileInfo(probe).absolutePath())));
    m_zoo = root;
}

void tst_Fillshapeguard::similarity_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("floor");
    for (const auto &row : kRows)
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << row.floor;
}

void tst_Fillshapeguard::similarity()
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

QTEST_MAIN(tst_Fillshapeguard)

#include "tst_fillshapeguard.moc"
