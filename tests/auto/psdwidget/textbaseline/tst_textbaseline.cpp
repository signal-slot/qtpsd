// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Guard for the baseline shift of text runs in QPsdTextItem. psd-zoo
// text/baseline_shift.psd is the only psd-zoo file with a non-zero
// BaselineShift in its engine data: point text "Shifted", Roboto Regular
// 36 px, shifted 10 px up. Photoshop's merged composite ("Image Data") of
// the file is the reference; the file is rendered offscreen with QPsdView
// and the vertical position of its ink is compared:
//  - the best whole-pixel vertical offset between the two (the one with the
//    smallest difference of ink darkness) is 0;
//  - the vertical centre of the ink darkness, of the whole word and of each
//    slice of it, lies within centreTolerance px of the composite's;
//  - the top and bottom ink rows lie within edgeTolerance px.
// With the shift ignored the ink lands 10 px low and every check fails.
//
// The numbers were measured with Roboto Regular drawn by FreeType (the
// faces of TextFace::measuredFaces()); on any other face or font engine the
// guard skips (tests/auto/shared/textface.h).

#include <QtTest/QtTest>
#include <QtCore/QDir>
#include <QtCore/QFile>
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

#include "../../shared/textface.h"

using namespace Qt::Literals::StringLiterals;

namespace {

// "Ink": a pixel clearly darker than the white paper (as in tst_verticaltext)
constexpr int inkThreshold = 160;
// Allowed distance of the top and bottom ink rows from the composite's
constexpr int edgeTolerance = 1;
// Allowed distance of a vertical ink centre from the composite's, in px
constexpr qreal centreTolerance = 0.5;
// Number of vertical slices the word is cut into
constexpr int sliceCount = 12;
// Whole-pixel offsets searched for the best match
constexpr int searchRange = 20;

// Darkness of a pixel flattened over white: 0 (paper) .. 255 (black)
int darkness(QRgb p)
{
    const int a = qAlpha(p);
    const int v = qMin(qMin(qRed(p), qGreen(p)), qBlue(p)) * a / 255 + 255 - a;
    return 255 - v;
}

bool isInk(QRgb p)
{
    return 255 - darkness(p) < inkThreshold;
}

// Darkness-weighted mean row of the columns x0..x1 (pixel centres), or -1
// without ink
qreal inkCentre(const QImage &image, int x0, int x1)
{
    qint64 sum = 0, weight = 0;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = qMax(0, x0); x <= qMin(x1, image.width() - 1); ++x) {
            const int d = darkness(line[x]);
            sum += qint64(d) * y;
            weight += d;
        }
    }
    return weight ? qreal(sum) / weight + 0.5 : -1;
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

// The whole-pixel vertical offset of `rendered` (positive: lower) with the
// smallest sum of darkness differences to `reference`
int bestVerticalOffset(const QImage &reference, const QImage &rendered)
{
    int best = 0;
    qint64 bestSum = std::numeric_limits<qint64>::max();
    for (int dy = -searchRange; dy <= searchRange; ++dy) {
        qint64 sum = 0;
        for (int y = 0; y < reference.height(); ++y) {
            const int ry = y + dy;
            const auto *a = reinterpret_cast<const QRgb *>(reference.constScanLine(y));
            const QRgb *b = (ry >= 0 && ry < rendered.height())
                ? reinterpret_cast<const QRgb *>(rendered.constScanLine(ry)) : nullptr;
            for (int x = 0; x < reference.width(); ++x)
                sum += qAbs(darkness(a[x]) - (b ? darkness(b[x]) : 0));
        }
        if (sum < bestSum) {
            bestSum = sum;
            best = dy;
        }
    }
    return best;
}

// The Photoshop-merged composite, prepared like tst_verticaltext's
QImage compositeImage(const QPsdParser &parser)
{
    const auto imageData = parser.imageData();
    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, parser.fileHeader(), parser.colorModeData(),
                                           parser.iccProfile());
        if (!parser.layerAndMaskInformation().hasMergedAlpha())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    if (!image.isNull() && image.format() != QImage::Format_ARGB32)
        image = image.convertToFormat(QImage::Format_ARGB32);
    return image;
}

} // namespace

class tst_TextBaseline : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void baselineShift();

private:
    QDir m_zooDir;
};

void tst_TextBaseline::initTestCase()
{
    m_zooDir = QFINDTESTDATA("../../3rdparty/psd-zoo/text/");
    if (m_zooDir.isEmpty())
        QSKIP("the psd-zoo submodule is not checked out");

    // Font mappings saved by a user in QSettings would change the result
    auto *fontMapper = QPsdFontMapper::instance();
    const auto mappings = fontMapper->globalMappings();
    for (auto it = mappings.cbegin(); it != mappings.cend(); ++it)
        fontMapper->removeGlobalMapping(it.key());
}

void tst_TextBaseline::baselineShift()
{
    const QString path = m_zooDir.filePath(u"baseline_shift.psd"_s);
    QVERIFY2(QFile::exists(path), "baseline_shift.psd: file not found");

    QPsdParser parser;
    parser.load(path);
    QPsdTextLayerItem::setCurrentPsdPath(path);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    QPSD_REQUIRE_FACES(TextFace::modelMismatch(model, TextFace::measuredFaces(false)));

    // Decoded by qtpsd from the engine data: one run, shifted 10 px up
    const QPsdTextLayerItem *text = nullptr;
    for (int row = 0; row < model.rowCount(); ++row) {
        const auto *item = model.layerItem(model.index(row, 0));
        if (item && item->type() == QPsdAbstractLayerItem::Text)
            text = static_cast<const QPsdTextLayerItem *>(item);
    }
    QVERIFY(text);
    QCOMPARE(text->textType(), QPsdTextLayerItem::TextType::PointText);
    const auto runs = text->runs();
    QCOMPARE(runs.size(), 1);
    QCOMPARE(runs.first().baselineShift, 10.0);

    const QImage composite = compositeImage(parser);
    QVERIFY(!composite.isNull());

    const QSize canvasSize = model.size();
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
    QCOMPARE(rendered.size(), composite.size());

    const QRect refInk = inkBounds(composite);
    const QRect renInk = inkBounds(rendered);
    QVERIFY2(!refInk.isEmpty(), "the Image Data has no ink");
    QVERIFY2(!renInk.isEmpty(), "the rendering has no ink");
    const qreal refCentre = inkCentre(composite, 0, composite.width() - 1);
    const qreal renCentre = inkCentre(rendered, 0, rendered.width() - 1);
    const int offset = bestVerticalOffset(composite, rendered);
    const QString info = u"Image Data ink rows %1..%2 centre %3, rendered %4..%5 centre %6, "
                         "best vertical offset %7 px"_s
            .arg(refInk.top()).arg(refInk.bottom()).arg(refCentre, 0, 'f', 2)
            .arg(renInk.top()).arg(renInk.bottom()).arg(renCentre, 0, 'f', 2).arg(offset);
    qInfo().noquote() << "INK" << info << "anchor" << text->textOrigin();

    // Photoshop's composite has the ink above the unshifted baseline (the
    // layer's text origin): the reference itself shows the shift
    QVERIFY2(refInk.bottom() < text->textOrigin().y() - 5, qPrintable(info));

    QVERIFY2(offset == 0, qPrintable(info));
    QVERIFY2(qAbs(renCentre - refCentre) <= centreTolerance, qPrintable(info));
    QVERIFY2(qAbs(renInk.top() - refInk.top()) <= edgeTolerance
                 && qAbs(renInk.bottom() - refInk.bottom()) <= edgeTolerance,
             qPrintable(info));

    // Slice by slice: every glyph of the shifted run, not only their mean
    const int w = refInk.width();
    qreal worst = 0;
    for (int i = 0; i < sliceCount; ++i) {
        const int x0 = refInk.left() + i * w / sliceCount;
        const int x1 = refInk.left() + (i + 1) * w / sliceCount - 1;
        const qreal ref = inkCentre(composite, x0, x1);
        const qreal ren = inkCentre(rendered, x0, x1);
        if (ref < 0)
            continue;
        const QString slice = u"slice %1 (x %2..%3): Image Data centre %4, rendered %5; %6"_s
                .arg(i).arg(x0).arg(x1).arg(ref, 0, 'f', 2).arg(ren, 0, 'f', 2).arg(info);
        QVERIFY2(ren >= 0, qPrintable(slice));
        worst = qMax(worst, qAbs(ren - ref));
        QVERIFY2(qAbs(ren - ref) <= centreTolerance, qPrintable(slice));
    }
    qInfo().noquote() << "SLICES worst centre distance" << QString::number(worst, 'f', 2) << "px";
}

QTEST_MAIN(tst_TextBaseline)

#include "tst_textbaseline.moc"
