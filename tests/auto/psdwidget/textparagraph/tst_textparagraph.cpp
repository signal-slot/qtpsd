// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Paragraph alignment and type on a path, checked against the Photoshop
// renderings of the ag-psd corpus (docs/images/psd2png/ag-psd).
//
// The fonts of the documents are mapped to the font shipped with the
// exporter regression test, so results do not depend on the fonts of the
// host. Glyph shapes are never compared, only layout: the horizontal ink
// extents of each line and where the glyphs sit along the path.

#include <QtTest/QtTest>
#include <QtGui/QFontDatabase>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtWidgets/QGraphicsScene>
#include <QtWidgets/QStyleOptionGraphicsItem>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdFontMapper>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdWidget/QPsdAbstractItem>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

using namespace Qt::Literals::StringLiterals;

namespace {

// A pixel is ink when, composited over white, its darkest channel is below
// this value. The text of read/text-paragraph-align is a light beige
// (203, 173, 155), so the threshold is close to white.
constexpr int inkThreshold = 225;

bool isInk(QRgb p)
{
    const int a = qAlpha(p);
    const int v = qMin(qMin(qRed(p), qGreen(p)), qBlue(p)) * a / 255 + 255 - a;
    return v < inkThreshold;
}

QRect inkBounds(const QImage &image, const QRect &area = {})
{
    const QRect r0 = area.isNull() ? image.rect() : area.intersected(image.rect());
    QRect r;
    for (int y = r0.top(); y <= r0.bottom(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = r0.left(); x <= r0.right(); ++x) {
            if (isInk(line[x]))
                r |= QRect(x, y, 1, 1);
        }
    }
    return r;
}

// Horizontal bands of rows containing ink, i.e. text lines; bands separated
// by at most maxGap empty rows are merged.
QList<QRect> lineBands(const QImage &image, int maxGap = 2)
{
    QList<QPair<int, int>> rows;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        bool ink = false;
        for (int x = 0; x < image.width() && !ink; ++x)
            ink = isInk(line[x]);
        if (!ink)
            continue;
        if (!rows.isEmpty() && y - rows.last().second - 1 <= maxGap)
            rows.last().second = y;
        else
            rows.append({y, y});
    }
    QList<QRect> bands;
    for (const auto &r : std::as_const(rows))
        bands.append(inkBounds(image, QRect(0, r.first, image.width(), r.second - r.first + 1)));
    return bands;
}

QString describe(const QRect &r)
{
    return u"(%1,%2 %3x%4)"_s.arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
}

QString describe(const QList<QRect> &rects)
{
    QStringList parts;
    for (const auto &r : rects)
        parts.append(u"x %1-%2 y %3-%4"_s.arg(r.left()).arg(r.right()).arg(r.top()).arg(r.bottom()));
    return parts.join(u", "_s);
}

// Centroid of the ink inside the columns [x0, x1]
QPointF inkCentroid(const QImage &image, int x0, int x1)
{
    qreal sx = 0, sy = 0;
    int n = 0;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = qMax(0, x0); x <= qMin(image.width() - 1, x1); ++x) {
            if (isInk(line[x])) {
                sx += x;
                sy += y;
                ++n;
            }
        }
    }
    return n ? QPointF(sx / n, sy / n) : QPointF(-1000, -1000);
}

} // namespace

class tst_TextParagraph : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();

    void justifyLastRight();
    void textOnPath();

private:
    QImage reference(const QString &relative) const;
    QImage renderTextLayer(const QString &relative) const;
    void pinFonts(const QString &path, const QPsdWidgetTreeItemModel &model,
                  const QModelIndex &parent = {}) const;

    QString m_agPsdDir;
    QString m_referenceDir;
    QString m_fontFamily;
};

void tst_TextParagraph::initTestCase()
{
    m_agPsdDir = QFINDTESTDATA("../../3rdparty/ag-psd/test/");
    m_referenceDir = QFINDTESTDATA("../../../../docs/images/psd2png/ag-psd/");
    if (m_agPsdDir.isEmpty())
        QSKIP("ag-psd submodule not checked out");
    if (m_referenceDir.isEmpty())
        QSKIP("Photoshop reference images not found");

    const QString fontFile = QFINDTESTDATA("../../psdexporter/regression/fonts/LINESeedJP_A_OTF_Rg.otf");
    QVERIFY2(!fontFile.isEmpty(), "test font not found");
    const int fontId = QFontDatabase::addApplicationFont(fontFile);
    QVERIFY2(fontId >= 0, qPrintable(fontFile));
    const QStringList families = QFontDatabase::applicationFontFamilies(fontId);
    QVERIFY(!families.isEmpty());
    m_fontFamily = families.first();

    // Font mappings saved by a user in QSettings would change the result
    auto *fontMapper = QPsdFontMapper::instance();
    const auto mappings = fontMapper->globalMappings();
    for (auto it = mappings.cbegin(); it != mappings.cend(); ++it)
        fontMapper->removeGlobalMapping(it.key());
}

void tst_TextParagraph::pinFonts(const QString &path, const QPsdWidgetTreeItemModel &model,
                                 const QModelIndex &parent) const
{
    auto *fontMapper = QPsdFontMapper::instance();
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Text) {
            QHash<QString, QString> mappings = fontMapper->contextMappings(path);
            for (const auto &run : static_cast<const QPsdTextLayerItem *>(item)->runs()) {
                if (!run.originalFontName.isEmpty())
                    mappings.insert(run.originalFontName, m_fontFamily);
            }
            fontMapper->setContextMappings(path, mappings);
        }
        pinFonts(path, model, index);
    }
}

QImage tst_TextParagraph::reference(const QString &relative) const
{
    QString png = relative;
    png.replace(".psd"_L1, ".png"_L1);
    return QImage(QDir(m_referenceDir).filePath(png)).convertToFormat(QImage::Format_ARGB32);
}

// Renders only the first text layer, as QPsdView paints it (QPsdScene would
// clip documents with a transparent background to the merged image).
QImage tst_TextParagraph::renderTextLayer(const QString &relative) const
{
    const QString path = QDir(m_agPsdDir).filePath(relative);
    QPsdTextLayerItem::setCurrentPsdPath(path);
    QPsdParser parser;
    parser.load(path);
    {
        // Fonts are resolved while the model is built
        QPsdWidgetTreeItemModel probe;
        probe.fromParser(parser);
        pinFonts(path, probe);
        QPsdFontMapper::instance()->clearCache();
    }
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);

    const QSize canvasSize = model.size();
    QPsdView view;
    view.resize(canvasSize);
    view.setModel(&model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    const auto items = view.scene()->items();
    for (auto *graphicsItem : items) {
        auto *item = static_cast<QPsdAbstractItem *>(graphicsItem);
        if (item->abstractLayer()->type() != QPsdAbstractLayerItem::Text)
            continue;
        QStyleOptionGraphicsItem option;
        painter.save();
        painter.translate(item->scenePos());
        item->paint(&painter, &option, nullptr);
        painter.restore();
        break;
    }
    painter.end();
    return rendered;
}

// One box paragraph, "Justify Last Right" (Justification 4) in a 178 px
// wide box at x 11. Every wrapped line is justified, so it spans the box
// from its left to its right edge; the last line is flush right. Where the
// lines wrap depends on the font, so only the extents are compared with
// the reference, not the line count.
void tst_TextParagraph::justifyLastRight()
{
    const QString file = u"read/text-paragraph-align/src.psd"_s;
    const QImage ref = reference(file);
    QVERIFY(!ref.isNull());
    const QImage img = renderTextLayer(file);
    QCOMPARE(img.size(), ref.size());

    const auto refLines = lineBands(ref);
    const auto lines = lineBands(img);
    const QString info = u"reference lines: %1\nrendered lines: %2"_s.arg(describe(refLines), describe(lines));
    QVERIFY2(refLines.size() >= 3, qPrintable(info));
    QVERIFY2(lines.size() >= 3, qPrintable(info));

    // Box edges as Photoshop's ink shows them
    int refLeft = INT_MAX, refRight = INT_MIN;
    for (const auto &r : refLines) {
        refLeft = qMin(refLeft, r.left());
        refRight = qMax(refRight, r.right());
    }
    // All reference lines reach the right edge, all but the last the left
    for (qsizetype i = 0; i < refLines.size(); ++i) {
        QVERIFY2(qAbs(refLines.at(i).right() - refRight) <= 3, qPrintable(info));
        if (i + 1 < refLines.size())
            QVERIFY2(qAbs(refLines.at(i).left() - refLeft) <= 3, qPrintable(info));
    }
    QVERIFY2(refLines.last().left() > refLeft + 20, qPrintable(info));

    for (qsizetype i = 0; i < lines.size(); ++i) {
        const QString lineInfo = u"line %1\n%2"_s.arg(i).arg(info);
        QVERIFY2(qAbs(lines.at(i).right() - refRight) <= 3, qPrintable(lineInfo));
        if (i + 1 < lines.size())
            QVERIFY2(qAbs(lines.at(i).left() - refLeft) <= 3, qPrintable(lineInfo));
    }
    // The last line is short and flush right, not left
    QVERIFY2(lines.last().left() > refLeft + 20, qPrintable(info));
}

// "some text" on a two-segment curve whose text range ends a third into
// the first segment: only "so" fits, the rest is overflow. The glyphs sit
// on the rising start of the curve, so the "s" is lower than the "o" and
// both are rotated.
void tst_TextParagraph::textOnPath()
{
    const QString file = u"read/text-path/src.psd"_s;
    const QImage ref = reference(file);
    QVERIFY(!ref.isNull());
    const QImage img = renderTextLayer(file);
    QCOMPARE(img.size(), ref.size());

    const QRect refInk = inkBounds(ref);
    const QRect ink = inkBounds(img);
    const QString info = u"reference ink %1, rendered ink %2"_s.arg(describe(refInk), describe(ink));
    QVERIFY2(!refInk.isEmpty() && !ink.isEmpty(), qPrintable(info));
    QVERIFY2(qAbs(ink.left() - refInk.left()) <= 3, qPrintable(info));
    QVERIFY2(qAbs(ink.top() - refInk.top()) <= 3, qPrintable(info));
    QVERIFY2(qAbs(ink.bottom() - refInk.bottom()) <= 3, qPrintable(info));
    // Overflow is hidden: nothing beyond the end of the text range. The
    // test font is wider than Calibri, so "so" ends a few pixels later;
    // a third glyph ("m", about 25 px) would end far beyond.
    QVERIFY2(ink.right() - refInk.right() <= 8, qPrintable(info));
    QVERIFY2(ink.right() - refInk.right() >= -3, qPrintable(info));

    // Glyph positions along the path: the ink centroids of the left and
    // right halves of the reference ink box ("s" and "o")
    const int mid = refInk.center().x();
    const QPointF refS = inkCentroid(ref, refInk.left(), mid);
    const QPointF refO = inkCentroid(ref, mid + 1, refInk.right());
    const QPointF s = inkCentroid(img, refInk.left(), mid);
    const QPointF o = inkCentroid(img, mid + 1, refInk.right());
    const QString glyphInfo = u"reference s (%1,%2) o (%3,%4), rendered s (%5,%6) o (%7,%8)"_s
                                  .arg(refS.x()).arg(refS.y()).arg(refO.x()).arg(refO.y())
                                  .arg(s.x()).arg(s.y()).arg(o.x()).arg(o.y());
    QVERIFY2(QLineF(s, refS).length() <= 3, qPrintable(glyphInfo));
    QVERIFY2(QLineF(o, refO).length() <= 3, qPrintable(glyphInfo));
    // The path rises: the second glyph sits higher than the first
    QVERIFY2(refS.y() - refO.y() > 2, qPrintable(glyphInfo));
    QVERIFY2(s.y() - o.y() > 2, qPrintable(glyphInfo));
}

QTEST_MAIN(tst_TextParagraph)
#include "tst_textparagraph.moc"
