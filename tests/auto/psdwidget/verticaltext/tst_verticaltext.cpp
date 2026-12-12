// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-3.0-only

// Guard for vertical text in QPsdTextItem (psd-zoo text/vertical.psd, the
// only psd-zoo file with vertical text: point text "Vertical", Roboto Regular
// 24 px, Crisp). Photoshop's merged composite ("Image Data") of that file
// shows "Vertical" running top to bottom from the text anchor, the Latin
// glyphs rotated 90 degrees clockwise, with their cap height centred on the
// anchor's x. QPsdView used to draw the run horizontally at the top (ink 80x18
// at x 100, similarity 89.552).
//
// The file is rendered offscreen with QPsdView, with
// QPsdScene::setCompositeFallbackEnabled(false), and compared with the Image
// Data stored in the same file. vertical():
//  - the layer decodes as vertical text (QPsdTextLayerItem::orientation());
//  - the ink bounding box is taller than wide and each of its edges lies
//    within inkEdgeTolerance pixels of the Image Data's (91,51 18x79; the
//    rendering is 91,51 18x78);
//  - the whole-image similarity (the metric of tst_psdexporter_similarity, as
//    copied into tst_effectguard) is at least simFloor: 89.552 before the
//    column was drawn, 99.462 with the baseline 0.12 em above the em box's
//    bottom, 99.505 with the cap height centred.
// acrossColumn(), on the strict score (the same metric without the 3x3
// neighbourhood search, the "strict" column of
// scripts/measure_qpsdview_similarity.sh):
//  - the column is cut into glyphs at the rows without ink; each glyph's
//    darkness-weighted centre across the column (x) lies within
//    glyphCentreTolerance px of the Image Data's. With the baseline 0.12 em
//    above the em box's bottom every glyph was 0.72 to 0.92 px left of it;
//    with the cap height centred the worst is 0.13 px;
//  - the strict score is at least strictFloor: 49.63 before, 92.67 after.
// Along the column the glyphs are printed, not checked: the last one, l,
// lies 1 px above the Image Data's (see the commit that added acrossColumn).
//
// The numbers were measured with the faces of TextFace::measuredFaces (Roboto
// 2.138, FreeType); on another face or font engine the guard skips.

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
#include <QtPsdWidget/QPsdScene>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <cstdio>
#include <tuple>

#include "../../shared/textface.h"

using namespace Qt::Literals::StringLiterals;

namespace {

// "Ink": a pixel clearly darker than the white paper it is composited over
// (the same semantics as the Image Data flattened over white).
constexpr int inkThreshold = 160;

// Allowed distance of each ink edge from the Image Data's
constexpr int inkEdgeTolerance = 2;

// Similarity floor in percent (tolerant metric): 99.505 measured
constexpr double simFloor = 97.0;

// Strict similarity floor in percent: 92.67 measured, minus a margin of 2.0
// points, rounded down (as the floors of tst_textguard); 49.63 before the cap
// height was centred on the column
constexpr double strictFloor = 90.0;

// Allowed distance of a glyph's centre across the column from the Image
// Data's, in px (0.13 measured; 0.72 or more before)
constexpr qreal glyphCentreTolerance = 0.3;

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

// Darkness of a pixel flattened over white: 0 (paper) .. 255 (black)
int darkness(QRgb p)
{
    const int a = qAlpha(p);
    const int v = qMin(qMin(qRed(p), qGreen(p)), qBlue(p)) * a / 255 + 255 - a;
    return 255 - v;
}

// One glyph of a column: a band of rows with ink, separated from the next
// one by rows without any
struct GlyphInk {
    int top = 0;      // first and last row with ink
    int bottom = 0;
    qreal cx = 0;     // darkness-weighted centre (pixel centres at +0.5)
    qreal cy = 0;
};

// The glyphs of the column of ink in the columns x0..x1, top to bottom. A
// row belongs to a glyph when one of its pixels is darker than gapDarkness.
QList<GlyphInk> columnGlyphs(const QImage &image, int x0, int x1, int gapDarkness = 24)
{
    QList<GlyphInk> glyphs;
    bool inGlyph = false;
    qint64 sx = 0, sy = 0, sw = 0;
    GlyphInk g;
    auto close = [&](int lastRow) {
        g.bottom = lastRow;
        g.cx = sw ? qreal(sx) / sw + 0.5 : 0;
        g.cy = sw ? qreal(sy) / sw + 0.5 : 0;
        glyphs.append(g);
        inGlyph = false;
    };
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        int maxD = 0;
        for (int x = qMax(0, x0); x <= qMin(x1, image.width() - 1); ++x)
            maxD = qMax(maxD, darkness(line[x]));
        if (maxD <= gapDarkness) {
            if (inGlyph)
                close(y - 1);
            continue;
        }
        if (!inGlyph) {
            inGlyph = true;
            g = GlyphInk();
            g.top = y;
            sx = sy = sw = 0;
        }
        for (int x = qMax(0, x0); x <= qMin(x1, image.width() - 1); ++x) {
            const int d = darkness(line[x]);
            sx += qint64(d) * x;
            sy += qint64(d) * y;
            sw += d;
        }
    }
    if (inGlyph)
        close(image.height() - 1);
    return glyphs;
}

// Same metric as tst_psdexporter_similarity (compareImages), as copied into
// tst_effectguard.
double compareImages(const QImage &img1, const QImage &img2, double *strict = nullptr)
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
    double totalStrictDiff = 0.0;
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
    if (strict)
        *strict = pixelsWithContent == 0
                ? 100.0 : 100.0 * (1.0 - totalStrictDiff / static_cast<double>(pixelsWithContent));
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
    // The layers alone: nothing is drawn from the composite itself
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

class tst_VerticalText : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void vertical();
    void acrossColumn();

private:
    QDir m_zooDir;
};

void tst_VerticalText::initTestCase()
{
    m_zooDir = QFINDTESTDATA("../../3rdparty/psd-zoo/text/");
    if (m_zooDir.isEmpty())
        QSKIP("the psd-zoo submodule is not checked out");
    // The expected ink numbers and the floor are Roboto Regular 2.138's;
    // vertical() checks that the document resolves to it

    auto *fontMapper = QPsdFontMapper::instance();
    const auto mappings = fontMapper->globalMappings();
    for (auto it = mappings.cbegin(); it != mappings.cend(); ++it)
        fontMapper->removeGlobalMapping(it.key());
}

void tst_VerticalText::vertical()
{
    const QString path = m_zooDir.filePath(u"vertical.psd"_s);
    QVERIFY2(QFile::exists(path), "vertical.psd: file not found");

    QPsdParser parser;
    parser.load(path);
    const QSize docSize = parser.fileHeader().size();
    QVERIFY(!docSize.isEmpty());

    const QImage composite = compositeImage(parser);
    QVERIFY(!composite.isNull());
    QCOMPARE(composite.size(), docSize);
    QString faceProblem;
    const QImage rendered = renderPsdView(path, parser, &faceProblem);
    QPSD_REQUIRE_FACES(faceProblem);
    QVERIFY(!rendered.isNull());
    QCOMPARE(rendered.size(), docSize);

    // The layer is vertical point text
    bool foundVertical = false;
    for (const auto &record : parser.layerAndMaskInformation().layerInfo().records()) {
        QPsdTextLayerItem text(record);
        if (!text.runs().isEmpty() && text.orientation() == Qt::Vertical)
            foundVertical = true;
    }
    QVERIFY2(foundVertical, "vertical.psd: no text layer decodes as vertical");

    const QRect refInk = inkBounds(composite);
    const QRect renInk = inkBounds(rendered);
    QVERIFY2(!refInk.isEmpty(), "the Image Data has no ink");
    QVERIFY2(!renInk.isEmpty(), "the rendering has no ink");
    qInfo().noquote() << "INK ref" << refInk << "rendered" << renInk;

    // Top to bottom: a column, not a row
    QVERIFY2(renInk.height() > renInk.width(),
             qPrintable(u"rendered ink %1x%2 is not taller than wide"_s
                        .arg(renInk.width()).arg(renInk.height())));

    auto edgeClose = [](int rendered, int reference) {
        return qAbs(rendered - reference) <= inkEdgeTolerance;
    };
    QVERIFY2(edgeClose(renInk.left(), refInk.left()) && edgeClose(renInk.right(), refInk.right())
             && edgeClose(renInk.top(), refInk.top()) && edgeClose(renInk.bottom(), refInk.bottom()),
             qPrintable(u"rendered ink (%1,%2)-(%3,%4), Image Data (%5,%6)-(%7,%8), tolerance %9"_s
                        .arg(renInk.left()).arg(renInk.top()).arg(renInk.right()).arg(renInk.bottom())
                        .arg(refInk.left()).arg(refInk.top()).arg(refInk.right()).arg(refInk.bottom())
                        .arg(inkEdgeTolerance)));

    const double score = compareImages(composite, rendered);
    qInfo().noquote() << "SCORE" << QString::number(score, 'f', 3);
    QVERIFY2(score >= simFloor, qPrintable(u"similarity %1 < floor %2"_s
                                            .arg(score, 0, 'f', 3).arg(simFloor, 0, 'f', 1)));
}


void tst_VerticalText::acrossColumn()
{
    const QString path = m_zooDir.filePath(u"vertical.psd"_s);
    QVERIFY2(QFile::exists(path), "vertical.psd: file not found");

    QPsdParser parser;
    parser.load(path);
    const QImage composite = compositeImage(parser);
    QVERIFY(!composite.isNull());
    QString faceProblem;
    const QImage rendered = renderPsdView(path, parser, &faceProblem);
    QPSD_REQUIRE_FACES(faceProblem);
    QVERIFY(!rendered.isNull());
    QCOMPARE(rendered.size(), composite.size());

    const QRect refInk = inkBounds(composite);
    QVERIFY2(!refInk.isEmpty(), "the Image Data has no ink");
    // The column of the Image Data's ink, with room for a misplaced rendering
    const int x0 = refInk.left() - 6;
    const int x1 = refInk.right() + 6;
    const auto ref = columnGlyphs(composite, x0, x1);
    const auto ren = columnGlyphs(rendered, x0, x1);

    // The glyphs side by side: centre along the column (cy), the advance
    // from the previous glyph's centre, centre across the column (cx)
    QString table;
    for (qsizetype i = 0; i < qMax(ref.size(), ren.size()); ++i) {
        auto cell = [i](const QList<GlyphInk> &glyphs) {
            if (i >= glyphs.size())
                return u"-"_s;
            const auto &g = glyphs.at(i);
            const QString advance = i > 0
                    ? QString::number(g.cy - glyphs.at(i - 1).cy, 'f', 2) : u"-"_s;
            return u"rows %1..%2 cy %3 advance %4 cx %5"_s.arg(g.top).arg(g.bottom)
                    .arg(g.cy, 0, 'f', 2).arg(advance).arg(g.cx, 0, 'f', 2);
        };
        table += u"\n  glyph %1: Image Data %2 | rendered %3"_s.arg(i).arg(cell(ref), cell(ren));
    }
    double strict = 0;
    const double tolerant = compareImages(composite, rendered, &strict);
    const QString info = u"tolerant %1 strict %2%3"_s.arg(tolerant, 0, 'f', 3)
            .arg(strict, 0, 'f', 3).arg(table);
    // Not qInfo(): QTest drops messages once a test has logged too many
    std::fprintf(stdout, "GLYPHS %s\n", qPrintable(info));
    std::fflush(stdout);

    QVERIFY2(ref.size() == 8, qPrintable(u"the Image Data's column is not 8 glyphs: "_s + info));
    QVERIFY2(ren.size() == ref.size(), qPrintable(info));
    for (qsizetype i = 0; i < ref.size(); ++i) {
        const qreal dx = ren.at(i).cx - ref.at(i).cx;
        QVERIFY2(qAbs(dx) <= glyphCentreTolerance,
                 qPrintable(u"glyph %1 is %2 px off the Image Data's centre across the column; "_s
                            .arg(i).arg(dx, 0, 'f', 2) + info));
    }
    QVERIFY2(strict >= strictFloor,
             qPrintable(u"strict similarity %1 < floor %2; "_s.arg(strict, 0, 'f', 3)
                        .arg(strictFloor, 0, 'f', 1) + info));
}

QTEST_MAIN(tst_VerticalText)

#include "tst_verticaltext.moc"
