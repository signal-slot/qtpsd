// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-3.0-only

// Guard for vertical text in QPsdTextItem (psd-zoo text/vertical.psd).
// Photoshop's merged composite ("Image Data") of that file shows "Vertical"
// running top to bottom from the text anchor, the Latin glyphs rotated 90
// degrees clockwise, with their em box centred on the anchor's x. QPsdView
// used to draw the run horizontally at the top (ink 80x18 at x 100,
// similarity 89.552).
//
// The file is rendered offscreen with QPsdView and compared with the Image
// Data stored in the same file:
//  - the layer decodes as vertical text (QPsdTextLayerItem::orientation());
//  - the ink bounding box is taller than wide and each of its edges lies
//    within inkEdgeTolerance pixels of the Image Data's (91,51 18x79; the
//    rendering is 90,50 19x79 after the fix);
//  - the whole-image similarity (the metric of tst_psdexporter_similarity, as
//    copied into tst_effectguard) is at least simFloor: 89.552 before the
//    change, 97.495 after it.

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

// Allowed distance of each ink edge from the Image Data's
constexpr int inkEdgeTolerance = 2;

// Similarity floor in percent: 89.552 before the change, 97.495 after it
constexpr double simFloor = 97.0;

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

class tst_VerticalText : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void vertical();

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

QTEST_MAIN(tst_VerticalText)

#include "tst_verticaltext.moc"
