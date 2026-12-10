// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-3.0-only

// Guard for tracking and horizontal scale in QPsdTextItem (QPsdView).
//
// psd-zoo text/tracking.psd (/Tracking 200, i.e. 200/1000 em of letter
// spacing) and text/horizontal_scale.psd (/HorizontalScale 1.5 on the glyph
// width) are rendered offscreen with QPsdView and compared with the
// Photoshop-merged composite ("Image Data") stored in the same file:
//  - the ink left and right edges of the line within edgeTolerance;
//  - the horizontal ink centroid of every glyph within
//    glyphCentroidTolerance, so a wrong letter spacing or glyph scale shows
//    up as a drift along the line;
//  - the whole-image similarity (the metric of tst_psdexporter_similarity,
//    as copied into tst_fauxbold) not below the floor, the measured value
//    minus about 2.
//
// The remaining similarity gap (~5%) is not tracking- or scale-specific:
// the rendered ink is 5-10% heavier than the Image Data's here and ~15% on
// the untracked, unscaled text/single_text_layer.psd (94.58).

#include <QtTest/QtTest>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtGui/QFontDatabase>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdGui/QPsdFontMapper>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <tuple>

#include "../../shared/textface.h"

using namespace Qt::Literals::StringLiterals;

namespace {

// "Ink": a pixel clearly darker than the white paper it is composited over
// (the same semantics as the Image Data flattened over white).
constexpr int inkThreshold = 160;

bool isInk(QRgb p)
{
    const int a = qAlpha(p);
    const int v = qMin(qMin(qRed(p), qGreen(p)), qBlue(p)) * a / 255 + 255 - a;
    return v < inkThreshold;
}

QRect inkBounds(const QImage &image)
{
    QRect r;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (isInk(line[x]))
                r |= QRect(x, y, 1, 1);
        }
    }
    return r;
}

qint64 inkCount(const QImage &image)
{
    qint64 count = 0;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (isInk(line[x]))
                ++count;
        }
    }
    return count;
}

// Darkness of a pixel over white paper, 0 (paper) to 255 (black)
int darkness(QRgb p)
{
    const int a = qAlpha(p);
    return 255 - (qMin(qMin(qRed(p), qGreen(p)), qBlue(p)) * a / 255 + 255 - a);
}

// Darkness of each column, summed over the image height
QList<qint64> columnDarkness(const QImage &image)
{
    QList<qint64> columns(image.width(), 0);
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x)
            columns[x] += darkness(line[x]);
    }
    return columns;
}

// Column ranges [first, last] whose summed darkness exceeds a faint
// anti-aliasing fringe: the glyphs of a single line of text
QList<std::pair<int, int>> inkColumnRuns(const QImage &image)
{
    constexpr qint64 threshold = 50;
    const QList<qint64> columns = columnDarkness(image);
    QList<std::pair<int, int>> runs;
    int start = -1;
    for (int x = 0; x <= columns.size(); ++x) {
        const bool ink = x < columns.size() && columns.at(x) > threshold;
        if (ink && start < 0)
            start = x;
        else if (!ink && start >= 0) {
            runs.append({start, x - 1});
            start = -1;
        }
    }
    return runs;
}

// Darkness-weighted mean column within [first, last]
double inkCentroidX(const QImage &image, int first, int last)
{
    const QList<qint64> columns = columnDarkness(image);
    double weighted = 0;
    double total = 0;
    for (int x = qMax(0, first); x <= qMin<int>(columns.size() - 1, last); ++x) {
        weighted += double(x) * columns.at(x);
        total += columns.at(x);
    }
    return total > 0 ? weighted / total : -1.0;
}

// Same metric as tst_psdexporter_similarity (compareImages), as copied into
// tst_effectguard.
double compareImages(const QImage &img1, const QImage &img2)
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
            // Pick the dominant channel by index instead of comparing the
            // values: an exact float equality on converted colours is fragile.
            const int dominant = (rf >= gf && rf >= bf) ? 0 : ((gf >= bf) ? 1 : 2);
            if (dominant == 0)
                h = 60.0 * std::fmod((gf - bf) / diff, 6.0);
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
        double hDiff = std::abs(h1 - h2);
        if (hDiff > 180.0)
            hDiff = 360.0 - hDiff;
        hDiff /= 180.0;
        const double sDiff = std::abs(s1 - s2);
        const double vDiff = std::abs(v1 - v2);
        return std::max(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;
    auto ramp = [](double d) -> double {
        return std::clamp((d - rampStart) / (rampFull - rampStart), 0.0, 1.0);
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
                        d = std::min(d, pixelDist(p1, linesB[ny][nx]));
                        d = std::min(d, pixelDist(linesA[ny][nx], p2));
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

// The QPsdView rendering of the whole document, like tst_effectguard's. The
// text runs need the file path for the TySh engine data.
// faceProblem: why the faces of the rendering are not the ones the floors
// were measured with (empty when they are)
QImage renderPsdView(const QString &path, const QPsdParser &parser, QString *faceProblem)
{
    QPsdTextLayerItem::setCurrentPsdPath(path);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    *faceProblem = TextFace::modelMismatch(model, TextFace::measuredFaces(true));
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

// The Photoshop-merged composite, prepared like tst_effectguard's.
QImage compositeImage(const QPsdParser &parser)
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

} // namespace

// Ink left/right edges of the line against the Image Data, in pixels
constexpr int edgeTolerance = 2;

// Horizontal ink centroid of each glyph against the Image Data's, in pixels.
// Measured: at most 0.31 px (tracking.psd) and 0.42 px (horizontal_scale.psd),
// with no drift along the line. Without the tracking the eighth glyph of
// tracking.psd lands 50.4 px early; without the scale the glyphs of
// horizontal_scale.psd shrink to two thirds.
constexpr double glyphCentroidTolerance = 1.0;

struct Row {
    const char *file;
    int glyphs;          // glyph columns of the Image Data (separated by blank columns)
    double simFloor;     // percent
};

static const Row kRows[] = {
    // "Tracking", /Tracking 200 at /FontSize 36: 78.16 in the August report
    // (docs/similarity_report_psd-zoo.md), 95.012 now
    {"tracking.psd", 8, 93.0},
    // "Horizontal", /HorizontalScale 1.5 at /FontSize 36: 75.24 in the August
    // report, 95.754 now
    {"horizontal_scale.psd", 9, 93.7},
};

class tst_TextTracking : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void guard_data();
    void guard();

private:
    QDir m_zooDir;
};

void tst_TextTracking::initTestCase()
{
    m_zooDir = QFINDTESTDATA("../../3rdparty/psd-zoo/text/");
    if (m_zooDir.isEmpty())
        QSKIP("the psd-zoo submodule is not checked out");
    // The expected scores are Roboto Regular 2.138's; guard() checks that
    // each document resolves to it

    auto *fontMapper = QPsdFontMapper::instance();
    const auto mappings = fontMapper->globalMappings();
    for (auto it = mappings.cbegin(); it != mappings.cend(); ++it)
        fontMapper->removeGlobalMapping(it.key());
}

void tst_TextTracking::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("simFloor");
    QTest::addColumn<int>("glyphs");
    for (const auto &row : kRows)
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << row.simFloor << row.glyphs;
}

void tst_TextTracking::guard()
{
    QFETCH(QString, file);
    QFETCH(double, simFloor);
    QFETCH(int, glyphs);

    const QString path = m_zooDir.filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(u"%1: file not found"_s.arg(file)));

    QPsdParser parser;
    parser.load(path);
    const QSize docSize = parser.fileHeader().size();
    QVERIFY2(!docSize.isEmpty(), qPrintable(u"%1: no PSD file header"_s.arg(file)));

    const QImage composite = compositeImage(parser);
    QVERIFY2(!composite.isNull(), qPrintable(u"%1: no Image Data composite"_s.arg(file)));
    QCOMPARE(composite.size(), docSize);

    QString faceProblem;
    const QImage rendered = renderPsdView(path, parser, &faceProblem);
    QPSD_REQUIRE_FACES(faceProblem);
    QVERIFY2(!rendered.isNull(), qPrintable(u"%1: QPsdView rendering is empty"_s.arg(file)));
    QCOMPARE(rendered.size(), docSize);

    const QRect refInk = inkBounds(composite);
    const QRect renInk = inkBounds(rendered);
    QVERIFY2(!refInk.isEmpty(), qPrintable(u"%1: the Image Data has no ink"_s.arg(file)));
    QVERIFY2(!renInk.isEmpty(), qPrintable(u"%1: the rendering has no ink"_s.arg(file)));
    qInfo().noquote() << "INK" << file << "ref" << refInk << "mass" << inkCount(composite)
                      << "rendered" << renInk << "mass" << inkCount(rendered);

    // The letter spacing and the glyph width scale set where the line ends
    QVERIFY2(qAbs(renInk.left() - refInk.left()) <= edgeTolerance,
             qPrintable(u"%1: ink left edge %2, Image Data %3"_s
                        .arg(file).arg(renInk.left()).arg(refInk.left())));
    QVERIFY2(qAbs(renInk.right() - refInk.right()) <= edgeTolerance,
             qPrintable(u"%1: ink right edge %2, Image Data %3"_s
                        .arg(file).arg(renInk.right()).arg(refInk.right())));

    // Every glyph sits where Photoshop put it: the letter spacing moves the
    // glyphs apart, the horizontal scale widens them and their advances
    const QList<std::pair<int, int>> refGlyphs = inkColumnRuns(composite);
    QCOMPARE(refGlyphs.size(), glyphs);
    for (const auto &[first, last] : refGlyphs) {
        const double refX = inkCentroidX(composite, first - 3, last + 3);
        const double renX = inkCentroidX(rendered, first - 3, last + 3);
        qInfo().noquote() << "GLYPH" << file << first << last << "ref" << refX << "rendered" << renX;
        QVERIFY2(std::abs(renX - refX) <= glyphCentroidTolerance,
                 qPrintable(u"%1: glyph at columns %2-%3 centred at %4, Image Data %5"_s
                            .arg(file).arg(first).arg(last).arg(renX, 0, 'f', 2).arg(refX, 0, 'f', 2)));
    }

    const double score = compareImages(composite, rendered);
    qInfo().noquote() << "SCORE" << file << QString::number(score, 'f', 3);
    QVERIFY2(score >= simFloor, qPrintable(u"%1: similarity %2 < floor %3"_s
                                            .arg(file).arg(score, 0, 'f', 2)
                                            .arg(simFloor, 0, 'f', 1)));
}

QTEST_MAIN(tst_TextTracking)

#include "tst_texttracking.moc"
