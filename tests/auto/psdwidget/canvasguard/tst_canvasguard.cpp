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

// QPsdView regression guard for the psd-zoo canvas and document files.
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
    {"canvas/1024.psd", 98}, // 100.00
    {"canvas/1x1.psd", 98}, // 100.00
    {"canvas/1x1_rgb.psd", 98}, // 100.00
    {"canvas/4000.psd", 98}, // 100.00
    {"canvas/4000x3000.psd", 98}, // 100.00
    {"canvas/512.psd", 98}, // 100.00
    {"canvas/landscape.psd", 95}, // 97.36
    {"canvas/large.psd", 95}, // 97.82
    {"canvas/no_background.psd", 98}, // 100.00
    {"canvas/portrait.psd", 93}, // 95.71
    {"canvas/purple_bg.psd", 98}, // 100.00
    {"canvas/tall.psd", 98}, // 100.00
    {"canvas/transparent.psd", 98}, // 100.00
    {"canvas/transparent_background.psd", 98}, // 100.00
    {"canvas/wide.psd", 98}, // 100.00
    {"document/artboard.psd", 98}, // 100.00
    {"document/artboard_bg_black.psd", 98}, // 100.00
    {"document/artboard_bg_custom_color.psd", 98}, // 100.00
    {"document/artboard_bg_transparent.psd", 98}, // 100.00
    {"document/artboard_bg_white.psd", 98}, // 100.00
    {"document/artboard_different_backgrounds.psd", 98}, // 100.00
    {"document/artboard_with_text_and_adjustment.psd", 98}, // 100.00
    {"document/artboards_grid_four.psd", 98}, // 100.00
    {"document/artboards_three_sizes.psd", 98}, // 100.00
    {"document/artboards_two.psd", 98}, // 100.00
    {"document/blank_document.psd", 98}, // 100.00
    {"document/dpi_300.psd", 93}, // 95.39
    {"document/flattened.psd", 98}, // 100.00
    {"document/flattened_bg.psd", 98}, // 100.00
    {"document/foreground_background_color.psd", 98}, // 100.00
    {"document/frame_ellipse.psd", 98}, // 100.00
    {"document/frame_hidden.psd", 98}, // 100.00
    {"document/frame_inside_artboard.psd", 98}, // 100.00
    {"document/frame_overlapping_canvas_edge.psd", 98}, // 100.00
    {"document/frame_rect.psd", 98}, // 100.00
    {"document/frame_two.psd", 98}, // 100.00
    {"document/guides.psd", 98}, // 100.00
    {"document/guides_grid.psd", 98}, // 100.00
    {"document/guides_hv.psd", 98}, // 100.00
    {"document/guides_multiple.psd", 98}, // 100.00
    {"document/high_resolution.psd", 96}, // 98.40
    {"document/icc_adobe_rgb.psd", 98}, // 100.00
    {"document/icc_none.psd", 98}, // 100.00
    {"document/icc_prophoto_rgb.psd", 98}, // 100.00
    {"document/icc_srgb.psd", 98}, // 100.00
    {"document/pixel_aspect_nonsquare.psd", 98}, // 100.00
    {"document/resolution_150dpi.psd", 91}, // 93.57
    {"document/resolution_600dpi.psd", 97}, // 99.63
    {"document/resolution_96dpi.psd", 98}, // 100.00
};

static const QStringList kCategories = {u"canvas"_s, u"document"_s};

class tst_Canvasguard : public QObject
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

void tst_Canvasguard::initTestCase()
{
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/canvas");
    if (probe.isEmpty() || !QFileInfo(probe).isDir()) {
        QSKIP("psd-zoo submodule is not available");
        return;
    }
    QDir root(probe);
    QVERIFY(root.cdUp());
    m_zoo = root;
}

void tst_Canvasguard::similarity_data()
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

QTEST_MAIN(tst_Canvasguard)

#include "tst_canvasguard.moc"
