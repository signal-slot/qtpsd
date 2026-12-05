// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Font-independent text layout checks against the Photoshop renderings of
// the ag-psd corpus (docs/images/psd2png/ag-psd). The test machine usually
// lacks the fonts Photoshop used, so glyph shapes are never compared; only
// layout properties are: the number of text lines, where each line starts
// vertically, the ink bounds and the text colour.
//
// Glyph widths still change the ink bounds and where box text wraps, so the
// fonts of the documents are mapped to the font that ships with the exporter
// regression test (tests/auto/psdexporter/regression/fonts). That keeps the
// results the same on every host, whatever fonts it has installed.

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtWidgets/QGraphicsScene>
#include <QtWidgets/QStyleOptionGraphicsItem>
#include <QtGui/QFontDatabase>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdFontMapper>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdWidget/QPsdAbstractItem>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

using namespace Qt::Literals::StringLiterals;

namespace {

// A pixel is ink when, composited over white, its darkest channel is below
// this value (anti-aliased fringes are ignored).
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

struct Band {
    int top;
    int bottom;
};

// Horizontal bands of rows containing ink, i.e. text lines. Bands separated
// by at most maxGap empty rows are merged, so descenders that the ink
// threshold detaches from their line do not count as lines of their own.
QList<Band> lineBands(const QImage &image, int maxGap = 2)
{
    QList<Band> bands;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        bool ink = false;
        for (int x = 0; x < image.width() && !ink; ++x)
            ink = isInk(line[x]);
        if (!ink)
            continue;
        if (!bands.isEmpty() && y - bands.last().bottom - 1 <= maxGap)
            bands.last().bottom = y;
        else
            bands.append({y, y});
    }
    return bands;
}

QString describe(const QList<Band> &bands)
{
    QStringList parts;
    for (const auto &b : bands)
        parts.append(u"%1-%2"_s.arg(b.top).arg(b.bottom));
    return parts.join(u' ');
}

QString describe(const QRect &r)
{
    return u"(%1,%2 %3x%4)"_s.arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
}

// Average colour of the fully covered text pixels (darkest quarter by value).
QColor textColor(const QImage &image)
{
    QList<QRgb> ink;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (isInk(line[x]) && qAlpha(line[x]) == 255)
                ink.append(line[x]);
        }
    }
    if (ink.isEmpty())
        return QColor();
    std::sort(ink.begin(), ink.end(), [](QRgb a, QRgb b) {
        return qMax(qMax(qRed(a), qGreen(a)), qBlue(a)) < qMax(qMax(qRed(b), qGreen(b)), qBlue(b));
    });
    const qsizetype n = qMax<qsizetype>(1, ink.size() / 4);
    qint64 r = 0, g = 0, b = 0;
    for (qsizetype i = 0; i < n; ++i) {
        r += qRed(ink.at(i));
        g += qGreen(ink.at(i));
        b += qBlue(ink.at(i));
    }
    return QColor(int(r / n), int(g / n), int(b / n));
}

} // namespace

class tst_TextLayout : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();

    void carriageReturnLineBreaks();
    void paragraphRunsFollowParagraphs();
    void multiParagraphLineSpacing();
    void boxTextBounds();
    void boxTextAutoLeading();

private:
    QString psdPath(const QString &relative) const;
    QImage reference(const QString &relative) const;
    QImage render(const QString &relative) const;
    QImage renderTextLayer(const QString &relative) const;
    void loadModel(const QString &relative, QPsdParser *parser,
                   QPsdWidgetTreeItemModel *model) const;
    void pinFonts(const QString &path, const QPsdWidgetTreeItemModel &model,
                  const QModelIndex &parent = {}) const;
    const QPsdTextLayerItem *firstTextLayer(const QPsdWidgetTreeItemModel &model,
                                            const QModelIndex &parent = {}) const;

    QString m_agPsdDir;
    QString m_referenceDir;
    QString m_fontFamily;
};

void tst_TextLayout::initTestCase()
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

// Maps every font used by the text layers of the document to the test font.
void tst_TextLayout::pinFonts(const QString &path, const QPsdWidgetTreeItemModel &model,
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

QString tst_TextLayout::psdPath(const QString &relative) const
{
    return QDir(m_agPsdDir).filePath(relative);
}

QImage tst_TextLayout::reference(const QString &relative) const
{
    QString png = relative;
    png.replace(".psd"_L1, ".png"_L1);
    return QImage(QDir(m_referenceDir).filePath(png)).convertToFormat(QImage::Format_ARGB32);
}

void tst_TextLayout::loadModel(const QString &relative, QPsdParser *parser,
                               QPsdWidgetTreeItemModel *model) const
{
    const QString path = psdPath(relative);
    QPsdTextLayerItem::setCurrentPsdPath(path);
    parser->load(path);

    // Fonts are resolved while the model is built: find the fonts the
    // document uses, map them to the test font and build the model again.
    {
        QPsdWidgetTreeItemModel probe;
        probe.fromParser(*parser);
        pinFonts(path, probe);
        QPsdFontMapper::instance()->clearCache();
    }
    model->fromParser(*parser);
}

QImage tst_TextLayout::render(const QString &relative) const
{
    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    loadModel(relative, &parser, &model);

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

// Renders only the first text layer of the document, as QPsdView paints it,
// without the rest of the scene. QPsdScene clips documents with a
// transparent background to the alpha of the merged image, i.e. to the
// glyphs Photoshop drew, which would hide where the text really is.
QImage tst_TextLayout::renderTextLayer(const QString &relative) const
{
    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    loadModel(relative, &parser, &model);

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
        // QPsdScene only holds QPsdAbstractItems for layered documents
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

const QPsdTextLayerItem *tst_TextLayout::firstTextLayer(const QPsdWidgetTreeItemModel &model,
                                                       const QModelIndex &parent) const
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Text)
            return static_cast<const QPsdTextLayerItem *>(item);
        if (const auto *child = firstTextLayer(model, index))
            return child;
    }
    return nullptr;
}

// "1" Shift+Enter "2" Enter "3": 14 px fixed leading, 10 px space after
// each paragraph. Lines 1 and 2 share a paragraph, so the gap 1→2 is the
// leading and the gap 2→3 is leading + space after.
void tst_TextLayout::carriageReturnLineBreaks()
{
    const QString file = u"read/text-carriage-return/src.psd"_s;
    const QImage ref = reference(file);
    QVERIFY(!ref.isNull());
    const QImage img = render(file);
    QCOMPARE(img.size(), ref.size());

    const auto refBands = lineBands(ref);
    const auto bands = lineBands(img);
    const QString info = u"reference lines: %1, rendered lines: %2"_s.arg(describe(refBands), describe(bands));
    QCOMPARE(refBands.size(), 3);
    QVERIFY2(bands.size() == refBands.size(), qPrintable(info));
    for (int i = 0; i < bands.size(); ++i)
        QVERIFY2(qAbs(bands.at(i).top - refBands.at(i).top) <= 2, qPrintable(info));

    const QRect refInk = inkBounds(ref);
    const QRect ink = inkBounds(img);
    const QString inkInfo = u"reference ink %1, rendered ink %2"_s.arg(describe(refInk), describe(ink));
    QVERIFY2(qAbs(ink.top() - refInk.top()) <= 2, qPrintable(inkInfo));
    QVERIFY2(qAbs(ink.bottom() - refInk.bottom()) <= 2, qPrintable(inkInfo));
    QVERIFY2(qAbs(ink.left() - refInk.left()) <= 3, qPrintable(inkInfo));

    const QColor refColor = textColor(ref);
    const QColor color = textColor(img);
    const QString colorInfo = u"reference %1, rendered %2"_s.arg(refColor.name(), color.name());
    QVERIFY2(qAbs(color.red() - refColor.red()) <= 40
                 && qAbs(color.green() - refColor.green()) <= 40
                 && qAbs(color.blue() - refColor.blue()) <= 40,
             qPrintable(colorInfo));
}

// "Hello" (centered) Enter "World" (left): the style run "llo\rWo" spans
// both paragraphs and must be split so "Wo" gets the second paragraph's
// properties.
void tst_TextLayout::paragraphRunsFollowParagraphs()
{
    const QString path = psdPath(u"read/text-simple2/src.psd"_s);
    QPsdParser parser;
    parser.load(path);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const auto *text = firstTextLayer(model);
    QVERIFY(text);

    QString all;
    for (const auto &run : text->runs()) {
        const int newline = run.text.indexOf(u'\n');
        QVERIFY2(newline < 0 || newline == run.text.size() - 1,
                 qPrintable(u"run crosses a paragraph end: %1"_s.arg(run.text)));
        const auto hAlign = run.alignment & Qt::AlignHorizontal_Mask;
        if (all.size() < 6) // "Hello\n"
            QCOMPARE(hAlign, Qt::AlignHCenter);
        else
            QCOMPARE(hAlign, Qt::AlignLeft);
        all += run.text;
    }
    QVERIFY(all.startsWith("Hello\nWorld"_L1));
}

// Two 60 px lines with auto leading: baselines are 1.2 × 60 = 72 px apart,
// whatever the fallback font's own line height is.
void tst_TextLayout::multiParagraphLineSpacing()
{
    const QString file = u"read/text-simple2/src.psd"_s;
    const QImage ref = reference(file);
    QVERIFY(!ref.isNull());
    const QImage img = render(file);
    QCOMPARE(img.size(), ref.size());

    const auto refBands = lineBands(ref);
    const auto bands = lineBands(img);
    const QString info = u"reference lines: %1, rendered lines: %2"_s.arg(describe(refBands), describe(bands));
    QCOMPARE(refBands.size(), 2);
    QVERIFY2(bands.size() == 2, qPrintable(info));
    for (int i = 0; i < bands.size(); ++i) {
        QVERIFY2(qAbs(bands.at(i).top - refBands.at(i).top) <= 3, qPrintable(info));
        QVERIFY2(qAbs(bands.at(i).bottom - refBands.at(i).bottom) <= 3, qPrintable(info));
    }

    // The second line is left aligned at the text origin
    auto lineInk = [](const QImage &image, const Band &band) {
        return inkBounds(image.copy(0, band.top, image.width(), band.bottom - band.top + 1));
    };
    const QRect refLine2 = lineInk(ref, refBands.at(1));
    const QRect line2 = lineInk(img, bands.at(1));
    QVERIFY2(qAbs(line2.left() - refLine2.left()) <= 4,
             qPrintable(u"reference line 2 ink %1, rendered %2"_s.arg(describe(refLine2), describe(line2))));
}

// Paragraph (box) text: capitals start at the top of the text box. The
// height and width of the capitals depend on the font, so only the top
// edge, the horizontal centre of the centred line and the line count are
// compared.
void tst_TextLayout::boxTextBounds()
{
    const QString file = u"read-write/text-box/src.psd"_s;
    const QImage ref = reference(file);
    QVERIFY(!ref.isNull());
    const QImage img = renderTextLayer(file);
    QCOMPARE(img.size(), ref.size());

    const QRect refInk = inkBounds(ref);
    const QRect ink = inkBounds(img);
    const QString info = u"reference ink %1, rendered ink %2"_s.arg(describe(refInk), describe(ink));
    QVERIFY2(qAbs(ink.top() - refInk.top()) <= 2, qPrintable(info));
    QVERIFY2(qAbs(ink.center().x() - refInk.center().x()) <= 3, qPrintable(info));
    QCOMPARE(lineBands(img).size(), 1);
}

// Wrapped box text, 18 px with auto leading: wrapped lines are
// 1.2 × 18 = 21.6 px apart, not the fallback font's line height.
void tst_TextLayout::boxTextAutoLeading()
{
    const QString file = u"read/text-paragraph-align/src.psd"_s;
    const QImage ref = reference(file);
    QVERIFY(!ref.isNull());
    const QImage img = render(file);
    QCOMPARE(img.size(), ref.size());

    const auto refBands = lineBands(ref);
    const auto bands = lineBands(img);
    const QString info = u"reference lines: %1, rendered lines: %2"_s.arg(describe(refBands), describe(bands));
    QVERIFY2(refBands.size() >= 3 && bands.size() >= 3, qPrintable(info));
    for (int i = 0; i < 3; ++i)
        QVERIFY2(qAbs(bands.at(i).top - refBands.at(i).top) <= 2, qPrintable(info));
}

QTEST_MAIN(tst_TextLayout)
#include "tst_textlayout.moc"
