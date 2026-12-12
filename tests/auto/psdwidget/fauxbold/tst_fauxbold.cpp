// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-3.0-only

// Guard for the faux bold rendering of QPsdTextItem. Photoshop synthetically
// emboldens the base face of a Faux Bold run by dilating its glyph outlines;
// QPsdView used to switch the run to the real bold face (setWeight(Bold)),
// which is far heavier than the Image Data. The fix strokes the glyph paths
// of the base face instead, with a width proportional to the em size
// (FauxBoldStrokeFactor in qpsdtextitem.cpp), fitted to the ink extent of the
// Photoshop-merged composite ("Image Data") of psd-zoo text/faux_bold.psd,
// while the real bold face overshot its ink mass by 24%.
//
// A Faux Bold run on a real Bold face is emboldened the same way: Photoshop
// strokes psd-zoo text/bold.psd (Roboto-Bold + Faux Bold) too. The stroke
// raised its similarity from 85.883 to 89.334 (ink mass 1075, Image Data 1127).
//
// Each file is rendered offscreen with QPsdView and compared with the Image
// Data stored in the same file:
//  - the ink bounding box: the left edge within 2 px, the right edge not
//    shorter than the Image Data's by more than RightEdgeAllowance, and the
//    ink mass (the stroke thickness proxy) within 10%;
//  - the whole-image similarity (the metric of tst_psdexporter_similarity,
//    as copied into tst_effectguard) not below the value measured before the
//    change ("today's value"): faux_bold.psd 81.831 (86.310 after the fix),
//    bold.psd 85.883 (89.334 after it).
//
// Photoshop also widens every advance of a faux bold run by about 2.5% of
// the em size (FauxBoldAdvanceFactor), and the emboldened glyphs are
// anti-aliased like any other text: the right edges of the Image Data used
// to run past the rendering by ~8 px (faux_bold.psd) resp. ~4 px (bold.psd),
// which an earlier version of this test put down to the local Roboto. The
// same Roboto without faux bold (text/faux_italic.psd) lands on the Image
// Data's glyph positions. With both, faux_bold.psd scores 97.482 and
// bold.psd 99.385.
//
// QPsdTextItem then took over Photoshop's text gamma (blendTextWithGamma),
// which lightens the anti-aliased edges of dark text on a light background;
// the stroke was refitted from 1/50 to 1/36 em under it, and faux_bold.psd
// scores 97.973, bold.psd 99.456.
//
// Audit (b98c2d04): the ink masses and scores of the test run as it stands
// are 1192 against 1102 and 97.973 for faux_bold.psd, 1139 against 1127 and
// 99.456 for bold.psd (the INK and SCORE lines it prints). The older figures
// above (24 % over for the real bold face, ink mass 1075 against 1127,
// 1102 against 1200, 81.831 ... 97.482, the refit from 1/50 em) are of
// renderings the code no longer has and were not re-run: unverified. What
// the 1/36 em and the 2.5 % are, against Photoshop's own pixels, is in the
// comments of FauxBoldStrokeFactor and FauxBoldAdvanceFactor
// (scripts/measure_text_glyphs.py fauxbold): the stroke is a fit of the ink,
// not a measured dilation.
//
// The ink was right but in the wrong place: the glyphs sat 0.3 to 1.2 px
// left of the Image Data's, growing along the line, and 0.25 px high, which
// the 3x3 search of the score forgives and the strict score (54.27 for
// faux_bold.psd, 72.26 for bold.psd at 8eecbdd0) does not. Photoshop puts
// faux bold glyphs on the glyph grid like any other, widens the advances by
// 0.0267 em and grows the glyph right and down only (see
// FauxBoldVerticalGrowth in qpsdtextitem.cpp); with that the strict scores
// are 91.08 and 98.20, and each row checks them (strictFloor). The rendering
// is of the layers alone (composite fallbacks off).

#include <QtTest/QtTest>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtGui/QFontDatabase>
#include <QtGui/QFontInfo>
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

#include <tuple>

#include "../../shared/textface.h"

using namespace Qt::Literals::StringLiterals;

namespace {

// "Ink": a pixel clearly darker than the white paper it is composited over
// (the same semantics as the Image Data flattened over white).
constexpr int inkThreshold = 160;

// The right edge of the rendering may fall short of the Image Data's by this
// many pixels.
constexpr int rightEdgeAllowance = 2;

// The ink mass of the rendering must stay within this fraction of the Image
// Data's: the real bold face overshot it by 24% (faux_bold.psd), the
// anti-aliased emboldening (1102 ink pixels, rendering 1200) by 9%; with
// the text gamma the rendering has 1192.
constexpr int inkMassTolerancePercent = 10;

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

// Same metric as tst_psdexporter_similarity (compareImages), as copied into
// tst_effectguard. `strict`, when given, receives the score without the 3x3
// neighbourhood search (the "strict" column of
// scripts/measure_qpsdview_similarity.sh).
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
    if (strict) {
        *strict = pixelsWithContent == 0
                ? 100.0 : 100.0 * (1.0 - totalStrictDiff / static_cast<double>(pixelsWithContent));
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
    // Layers only: never the composite the rendering is compared with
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

struct Row {
    const char *file;
    double simFloor; // percent; the value measured before the change
    // percent; the strict score (no 3x3 search) measured with the placement
    // of faux bold glyphs (grid, left-and-top anchored dilation, 0.0267 em
    // advance; see FauxBoldVerticalGrowth in qpsdtextitem.cpp) less 2
    // points, rounded down. Before it the glyphs sat 0.3 to 1.2 px left of
    // the Image Data's and 0.25 px high, which the 3x3 search of simFloor
    // forgives and this does not.
    int strictFloor;
};

static const Row kRows[] = {
    // 81.831 before the stroke; 86.310 after it; 97.482 with the advance; 97.973 with the text
    // gamma; 98.30 (strict 91.08, 54.27 before) with the placement
    {"faux_bold.psd", 97.9, 89},
    // 85.883 before the real-Bold stroke; 89.334 after it; 99.385 with the advance; 99.456 with
    // the text gamma; 99.50 (strict 98.20, 72.26 before) with the placement
    {"bold.psd", 99.4, 96},
};

class tst_FauxBold : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void guard_data();
    void guard();

private:
    QDir m_zooDir;
};

void tst_FauxBold::initTestCase()
{
    m_zooDir = QFINDTESTDATA("../../3rdparty/psd-zoo/text/");
    if (m_zooDir.isEmpty())
        QSKIP("the psd-zoo submodule is not checked out");
    // The expected ink numbers and floors are those of the real Roboto
    // Regular (faux_bold.psd) and Roboto Bold (bold.psd), version 2.138; each
    // row checks the faces its document resolves to (see guard()). A
    // fallback family, or a Bold the host would synthesise from the Regular,
    // measures something else.

    auto *fontMapper = QPsdFontMapper::instance();
    const auto mappings = fontMapper->globalMappings();
    for (auto it = mappings.cbegin(); it != mappings.cend(); ++it)
        fontMapper->removeGlobalMapping(it.key());
}

void tst_FauxBold::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("simFloor");
    QTest::addColumn<int>("strictFloor");
    for (const auto &row : kRows)
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << row.simFloor << row.strictFloor;
}

void tst_FauxBold::guard()
{
    QFETCH(QString, file);
    QFETCH(double, simFloor);
    QFETCH(int, strictFloor);

    const QString path = m_zooDir.filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(u"%1: file not found"_s.arg(file)));

    QPsdParser parser;
    parser.load(path);
    const QSize docSize = parser.fileHeader().size();
    QVERIFY2(!docSize.isEmpty(), qPrintable(u"%1: no PSD file header"_s.arg(file)));

    const QImage composite = compositeImage(parser);
    QVERIFY2(!composite.isNull(), qPrintable(u"%1: no Image Data composite"_s.arg(file)));
    QVERIFY2(composite.size() == docSize,
             qPrintable(u"%1: composite is %2x%3, not the document size %4x%5"_s
                        .arg(file).arg(composite.width()).arg(composite.height())
                        .arg(docSize.width()).arg(docSize.height())));

    QString faceProblem;
    const QImage rendered = renderPsdView(path, parser, &faceProblem);
    QPSD_REQUIRE_FACES(faceProblem);
    QVERIFY2(!rendered.isNull(), qPrintable(u"%1: QPsdView rendering is empty"_s.arg(file)));
    QVERIFY2(rendered.size() == docSize,
             qPrintable(u"%1: rendering is %2x%3, not the document size %4x%5"_s
                        .arg(file).arg(rendered.width()).arg(rendered.height())
                        .arg(docSize.width()).arg(docSize.height())));

    const QRect refInk = inkBounds(composite);
    const QRect renInk = inkBounds(rendered);
    QVERIFY2(!refInk.isEmpty(), qPrintable(u"%1: the Image Data has no ink"_s.arg(file)));
    QVERIFY2(!renInk.isEmpty(), qPrintable(u"%1: the rendering has no ink"_s.arg(file)));

    const qint64 refMass = inkCount(composite);
    const qint64 renMass = inkCount(rendered);
    qInfo().noquote() << "INK" << file << "ref" << refInk << "mass" << refMass
                      << "rendered" << renInk << "mass" << renMass;

    // The text starts at the layer origin in both images.
    QVERIFY2(qAbs(renInk.left() - refInk.left()) <= 2,
             qPrintable(u"%1: ink left edge %2, Image Data %3"_s
                        .arg(file).arg(renInk.left()).arg(refInk.left())));
    // The right edge falls short by the advance drift of the local Roboto
    // (see the comment at the top); it must not fall shorter than that.
    QVERIFY2(renInk.right() >= refInk.right() - rightEdgeAllowance,
             qPrintable(u"%1: ink right edge %2, Image Data %3 (allowance %4)"_s
                        .arg(file).arg(renInk.right()).arg(refInk.right())
                        .arg(rightEdgeAllowance)));
    // The ink mass is the stroke thickness proxy: the real bold face of the
    // old code overshot the Image Data by 24% on faux_bold.psd.
    const qint64 massTolerance = refMass * inkMassTolerancePercent / 100;
    QVERIFY2(std::abs(renMass - refMass) <= massTolerance,
             qPrintable(u"%1: ink mass %2, Image Data %3 (tolerance %4)"_s
                        .arg(file).arg(renMass).arg(refMass).arg(massTolerance)));

    double strict = 0;
    const double score = compareImages(composite, rendered, &strict);
    qInfo().noquote() << "SCORE" << file << QString::number(score, 'f', 3)
                      << "strict" << QString::number(strict, 'f', 2);
    QVERIFY2(strict >= strictFloor, qPrintable(u"%1: strict similarity %2 < floor %3"_s
                                                .arg(file).arg(strict, 0, 'f', 2)
                                                .arg(strictFloor)));
    QVERIFY2(score >= simFloor, qPrintable(u"%1: similarity %2 < floor %3"_s
                                            .arg(file).arg(score, 0, 'f', 2)
                                            .arg(simFloor, 0, 'f', 1)));
}

QTEST_MAIN(tst_FauxBold)

#include "tst_fauxbold.moc"