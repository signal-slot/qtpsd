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
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdTypeToolObjectSetting>
#include <QtPsdGui/QPsdFontMapper>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdWidget/QPsdAbstractItem>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include "../../shared/textface.h"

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
    void textFrameReference();
    void textFrameOfLayers();

private:
    QImage reference(const QString &relative) const;
    QImage renderTextLayer(const QString &relative, QString *faceProblem,
                           QPainterPath *textPath = nullptr) const;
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
            // List bullets are drawn with their own font
            mappings.insert(TextFace::bulletFontName(), m_fontFamily);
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
// faceProblem: why a run of the document does not resolve to the test font
// after all (empty when every run does); the check must then QSKIP with it
QImage tst_TextParagraph::renderTextLayer(const QString &relative, QString *faceProblem,
                                          QPainterPath *textPath) const
{
    const QString path = QDir(m_agPsdDir).filePath(relative);
    // Fonts are resolved while the model is built: find the fonts the
    // document uses, map them to the test font and build the model again.
    // load() (unlike fromParser() on its own) records the file name, which
    // the per-document font mappings are looked up by.
    {
        QPsdWidgetTreeItemModel probe;
        probe.load(path);
        pinFonts(path, probe);
        QPsdFontMapper::instance()->clearCache();
    }
    QPsdWidgetTreeItemModel model;
    model.load(path);
    // The bundled file: LINE Seed JP (App, OTF) Regular. Any font engine:
    // these checks compare layout only (ink extents within 3 px, never glyph
    // shapes), and they passed with this face on the Windows and macOS CI
    // hosts' engines too, where they have run since before the face checks
    const TextFace::FaceTable pinned{
        { u"*"_s, { m_fontFamily, u"Regular"_s, u"1.003"_s, /*anyEngine*/ true } },
    };
    *faceProblem = TextFace::modelMismatch(model, pinned);
    if (!faceProblem->isEmpty())
        return {};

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
        if (textPath)
            *textPath = static_cast<const QPsdTextLayerItem *>(item->abstractLayer())->textPath();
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
    QString faceProblem;
    const QImage img = renderTextLayer(file, &faceProblem);
    QPSD_REQUIRE_FACES(faceProblem);
    QVERIFY(!img.isNull());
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
// the first segment. With Calibri only "so" fits; the rest is overflow and
// Photoshop hides it. The glyphs sit on the rising start of the curve.
//
// The test font is wider than Calibri: how many glyphs fit depends on the
// font (with it only the "s" does), so the checks are about layout: the
// first glyph is where Photoshop put it, nothing is drawn past the end of
// Photoshop's text, and the path the text follows runs through the
// baselines of Photoshop's glyphs.
void tst_TextParagraph::textOnPath()
{
    const QString file = u"read/text-path/src.psd"_s;
    const QImage ref = reference(file);
    QVERIFY(!ref.isNull());
    QPainterPath path;
    QString faceProblem;
    const QImage img = renderTextLayer(file, &faceProblem, &path);
    QPSD_REQUIRE_FACES(faceProblem);
    QVERIFY(!img.isNull());
    QCOMPARE(img.size(), ref.size());

    const QRect refInk = inkBounds(ref);
    const QRect ink = inkBounds(img);
    const QString info = u"reference ink %1, rendered ink %2"_s.arg(describe(refInk), describe(ink));
    QVERIFY2(!refInk.isEmpty() && !ink.isEmpty(), qPrintable(info));
    // Only the baseline side is compared: the top of the ink depends on
    // the x-height of the font, which is glyph shape, not layout.
    QVERIFY2(qAbs(ink.left() - refInk.left()) <= 3, qPrintable(info));
    QVERIFY2(qAbs(ink.bottom() - refInk.bottom()) <= 3, qPrintable(info));
    // Overflow is hidden: nothing beyond the end of the text range ("some
    // text" drawn in full would end some 90 px further right)
    QVERIFY2(ink.right() <= refInk.right() + 3, qPrintable(info));

    // Photoshop's glyphs: "s" and "o" in the left and right halves of the
    // reference ink box. A glyph's position along the path is its
    // horizontal ink centroid, its baseline the lowest ink row.
    const int mid = refInk.center().x();
    auto glyphAt = [](const QImage &image, int x0, int x1) {
        const QRect bounds = inkBounds(image, QRect(x0, 0, x1 - x0 + 1, image.height()));
        return QPointF(inkCentroid(image, x0, x1).x(), bounds.isEmpty() ? -1000 : bounds.bottom());
    };
    const QPointF refS = glyphAt(ref, refInk.left(), mid);
    const QPointF refO = glyphAt(ref, mid + 1, refInk.right());
    // The first rendered glyph, cut at the same column as the reference
    const QPointF s = glyphAt(img, ink.left(), mid);
    const QString glyphInfo = u"reference s (x %1, bottom %2) o (x %3, bottom %4), rendered s (x %5, bottom %6)"_s
                                  .arg(refS.x()).arg(refS.y()).arg(refO.x()).arg(refO.y())
                                  .arg(s.x()).arg(s.y());
    QVERIFY2(qAbs(s.x() - refS.x()) <= 3, qPrintable(glyphInfo));
    QVERIFY2(qAbs(s.y() - refS.y()) <= 3, qPrintable(glyphInfo));
    // The path rises: Photoshop's second glyph sits higher than the first
    QVERIFY2(refS.y() - refO.y() > 2, qPrintable(glyphInfo));

    // The text path, in document coordinates, passes through the baselines
    // of both reference glyphs
    QVERIFY2(!path.isEmpty(), "the text layer has no text path");
    auto pathYAt = [&path](qreal x) {
        qreal bestDistance = qInf();
        qreal y = qQNaN();
        for (int i = 0; i <= 1000; ++i) {
            const QPointF pt = path.pointAtPercent(i / 1000.0);
            if (qAbs(pt.x() - x) < bestDistance) {
                bestDistance = qAbs(pt.x() - x);
                y = pt.y();
            }
        }
        return y;
    };
    const qreal pathAtS = pathYAt(refS.x());
    const qreal pathAtO = pathYAt(refO.x());
    const QString pathInfo = u"path y %1 at s, %2 at o; %3"_s.arg(pathAtS).arg(pathAtO).arg(glyphInfo);
    QVERIFY2(qAbs(pathAtS - refS.y()) <= 3, qPrintable(pathInfo));
    QVERIFY2(qAbs(pathAtO - refO.y()) <= 3, qPrintable(pathInfo));
}

namespace {
// Document text engine data (the body of a Txt2 block) with three text
// frames and three text objects. Frame 0 is a point frame, frames 1 and 2
// are paths (one cubic each, at y 10 and y 20). The text objects name
// their frames out of order: object 0 -> frame 2, 1 -> frame 0, 2 -> 1.
QByteArray syntheticTxt2()
{
    return QByteArrayLiteral(
        " /0 << /8 << /0 ["
        " << /0 << /1 << /0 [ ] >> /2 << /0 0 >> >> >>"
        " << /0 << /1 << /0 [ 0.0 10.0 10.0 10.0 20.0 10.0 30.0 10.0 ] >> /2 << /0 2 /6 [ 0.0 1.0 ] >> >> >>"
        " << /0 << /1 << /0 [ 0.0 20.0 10.0 20.0 20.0 20.0 30.0 20.0 ] >> /2 << /0 2 /6 [ 0.0 .5 ] >> >> >>"
        " ] >> >>"
        " /1 << /1 ["
        " << /0 << /0 (a) >> /1 << /0 [ << /0 2 >> ] >> >>"
        " << /0 << /0 (b) >> /1 << /0 [ << /0 0 >> ] >> >>"
        " << /0 << /0 (c) >> /1 << /0 [ << /0 1 >> ] >> >>"
        " << /0 << /0 (d) >> /1 << /0 [ << /0 7 >> ] >> >>"
        " << /0 << /0 (e) >> /1 << /0 [ ] >> >>"
        " << /0 << /0 (f) >> >>"
        " ] >>");
}
} // namespace

// A text object names its text frame explicitly; the frames are not stored
// in TextIndex order.
void tst_TextParagraph::textFrameReference()
{
    // Zero padding follows the block in a file
    const QCborMap data = QPsdTextLayerItem::parseDocumentEngineData(syntheticTxt2() + QByteArray(3, '\0'));
    QVERIFY(!data.isEmpty());
    QCOMPARE(QPsdTextLayerItem::textFrameIndex(data, 0), 2);
    QCOMPARE(QPsdTextLayerItem::textFrameIndex(data, 1), 0);
    QCOMPARE(QPsdTextLayerItem::textFrameIndex(data, 2), 1);
    // Reference out of range, no reference, no view, no such text object
    QCOMPARE(QPsdTextLayerItem::textFrameIndex(data, 3), -1);
    QCOMPARE(QPsdTextLayerItem::textFrameIndex(data, 4), -1);
    QCOMPARE(QPsdTextLayerItem::textFrameIndex(data, 5), -1);
    QCOMPARE(QPsdTextLayerItem::textFrameIndex(data, 6), -1);
    QCOMPARE(QPsdTextLayerItem::textFrameIndex(data, -1), -1);
    QCOMPARE(QPsdTextLayerItem::textFrameIndex(QCborMap(), 0), -1);
    QVERIFY(QPsdTextLayerItem::parseDocumentEngineData({}).isEmpty());
    QVERIFY(QPsdTextLayerItem::parseDocumentEngineData("<< broken").isEmpty());
}

// Three text layers of one document (psd-zoo text/multiple_text_layers,
// TextIndex 0, 1 and 2) get the frame their text object refers to: the
// layer with TextIndex 0 the path of frame 2, TextIndex 1 the point frame
// (no path), TextIndex 2 the path of frame 1. Indexing the frames with the
// TextIndex would give no path, the first path and the second path.
void tst_TextParagraph::textFrameOfLayers()
{
    const QString file = QFINDTESTDATA("../../3rdparty/psd-zoo/text/multiple_text_layers.psd");
    if (file.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    QPsdParser parser;
    parser.load(file);
    const QCborMap data = QPsdTextLayerItem::parseDocumentEngineData(syntheticTxt2());

    QSet<int> seen;
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &record : records) {
        const auto ali = record.additionalLayerInformation();
        if (!ali.contains("TySh"))
            continue;
        const auto tysh = ali.value("TySh").value<QPsdTypeToolObjectSetting>();
        const auto textData = tysh.textData().data();
        QVERIFY(textData.contains("TextIndex"));
        const int textIndex = textData.value("TextIndex").toInt();
        seen.insert(textIndex);

        QPsdTextLayerItem item(record);
        QVERIFY(item.textPath().isEmpty());
        item.setDocumentEngineData(data);

        // The control points are in text space; the type tool transform
        // maps them into the document
        const auto t = tysh.transform();
        QCOMPARE(t.size(), 6);
        const QTransform transform(t[0], t[1], t[2], t[3], t[4], t[5]);
        const QByteArray info = "TextIndex " + QByteArray::number(textIndex);
        switch (textIndex) {
        case 0:
            QVERIFY2(!item.textPath().isEmpty(), info.constData());
            QCOMPARE(item.textPath().pointAtPercent(0), transform.map(QPointF(0, 20)));
            QCOMPARE(item.textPath().pointAtPercent(1), transform.map(QPointF(30, 20)));
            // The text range is the first half of the segment
            QCOMPARE(item.textPathStart(), 0.0);
            QVERIFY2(qAbs(item.textPathEnd() - item.textPath().length() / 2) < 0.01, info.constData());
            break;
        case 1:
            QVERIFY2(item.textPath().isEmpty(), info.constData());
            break;
        case 2:
            QVERIFY2(!item.textPath().isEmpty(), info.constData());
            QCOMPARE(item.textPath().pointAtPercent(0), transform.map(QPointF(0, 10)));
            QCOMPARE(item.textPath().pointAtPercent(1), transform.map(QPointF(30, 10)));
            QCOMPARE(item.textPathStart(), 0.0);
            QVERIFY2(qAbs(item.textPathEnd() - item.textPath().length()) < 0.01, info.constData());
            break;
        default:
            QFAIL(info.constData());
        }
    }
    QCOMPARE(seen, (QSet<int>{0, 1, 2}));
}

QTEST_MAIN(tst_TextParagraph)
#include "tst_textparagraph.moc"
