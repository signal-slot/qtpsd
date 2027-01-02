// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtPsdCore/QPsdTypeToolObjectSetting>

#include <QtGui/QFontMetricsF>
#include <QtGui/QRawFont>
#include <QtGui/QTextLayout>

#include <cmath>

QT_BEGIN_NAMESPACE

namespace SlintExport {

// Numeric font-weight for a text run: 700 for faux bold, otherwise the font's
// own weight unless it is 400 (Regular) or unset (0).
// Returns 0 when no font-weight should be written.
static int slintFontWeight(const QPsdTextLayerItem::Run &run)
{
    if (run.fauxBold)
        return 700;
    const int w = run.font.weight();
    if (w <= 0)
        return run.font.bold() ? 700 : 0;
    return w != 400 ? w : 0;
}

std::optional<SlintTextRotation> slintTextRotation(const QPsdTextLayerItem *text)
{
    const QTransform t = text->transform();
    if (qAbs(t.m12()) <= 0.001 && qAbs(t.m21()) <= 0.001)
        return std::nullopt;
    // Rotation and uniform scale only: m11 == m22, m12 == -m21
    const qreal scale = std::hypot(t.m11(), t.m12());
    if (scale <= 0 || qAbs(t.m11() - t.m22()) > 0.001 * scale
        || qAbs(t.m12() + t.m21()) > 0.001 * scale)
        return std::nullopt;
    const QRectF bounds = text->bounds();
    if (bounds.isEmpty())
        return std::nullopt;
    const QRectF mapped = t.mapRect(bounds);
    const QRectF rect(text->rect()); // QRectF: right() is left() + width()
    constexpr qreal tolerance = 1.5; // rect() is whole pixels
    if (qAbs(mapped.left() - rect.left()) > tolerance || qAbs(mapped.top() - rect.top()) > tolerance
        || qAbs(mapped.right() - rect.right()) > tolerance
        || qAbs(mapped.bottom() - rect.bottom()) > tolerance)
        return std::nullopt;
    return SlintTextRotation { t.map(bounds.topLeft()), bounds.size() * scale, text->rotationAngle() };
}

// Letter spacing of a run in document pixels
static qreal slintLetterSpacing(const QPsdTextLayerItem::Run &run)
{
    const qreal ls = run.font.letterSpacing();
    if (run.font.letterSpacingType() == QFont::AbsoluteSpacing)
        return ls;
    // The Figma importer stores 100 + value; Qt's default is 0
    if (ls > 0.01 && qAbs(ls - 100.0) > 0.01)
        return (ls - 100.0) / 100.0 * run.font.pointSizeF();
    return 0;
}

// The text of a run as it is written: All Caps in capitals
static QString slintRunText(const QPsdTextLayerItem::Run &run, const QString &text)
{
    return run.fontCaps == 2 ? text.toUpper() : text;
}

// Texts are measured this much larger, so that the advances are the font's own
constexpr qreal slintMeasureScale = 32;

// The face Slint draws a run with (setRunProperties() in outputText()), at
// slintMeasureScale times its size
static QFont slintMeasureFont(const QPsdTextLayerItem::Run &run)
{
    QFont font = run.font;
    font.setPixelSize(qMax(1, qRound(run.font.pointSizeF() * slintMeasureScale)));
    font.setHintingPreference(QFont::PreferNoHinting);
    font.setCapitalization(QFont::MixedCase);
    if (const int w = slintFontWeight(run); w > 0)
        font.setWeight(QFont::Weight(w));
    font.setItalic(run.font.italic() || run.fauxItalic);
    font.setLetterSpacing(QFont::AbsoluteSpacing, slintLetterSpacing(run) * slintMeasureScale);
    return font;
}

// The height of a line of a Slint Text, which has no line height property
static qreal slintNaturalLeading(const QPsdTextLayerItem::Run &run)
{
    return QFontMetricsF(slintMeasureFont(run)).height() / slintMeasureScale;
}

// Photoshop's line advance of a run
static qreal slintLeading(const QPsdTextLayerItem::Run &run)
{
    if (run.lineHeight > 0)
        return run.lineHeight;
    if (run.autoLeading > 0)
        return run.autoLeading * run.font.pointSizeF();
    return slintNaturalLeading(run);
}

// Photoshop puts the first baseline of paragraph (box) text this far below the
// top of the box: the height of the "d", or of the capitals without one
static qreal slintAscenderHeight(const QPsdTextLayerItem::Run &run)
{
    QRawFont raw = QRawFont::fromFont(run.font);
    if (!raw.isValid() || raw.unitsPerEm() <= 0)
        return run.font.pointSizeF() * 0.75;
    raw.setPixelSize(raw.unitsPerEm()); // no grid fitting
    const QList<quint32> glyphs = raw.glyphIndexesForString(u"d"_s);
    qreal height = 0;
    if (glyphs.size() == 1 && glyphs.first() != 0)
        height = -raw.boundingRect(glyphs.first()).top();
    if (height <= 0)
        height = raw.capHeight();
    return height * run.font.pointSizeF() / raw.unitsPerEm();
}

// Text of Photoshop's type tool, whose lines slintLayoutText() places: its
// textOrigin() is the first baseline of point text and textFrame() the box of
// paragraph text. Texts of the Figma importer have no TySh data and other
// conventions, and a rotated text box is turned as a whole.
static bool slintPlacesLines(const QPsdTextLayerItem *text)
{
    const auto tysh = text->record().additionalLayerInformation().value("TySh").value<QPsdTypeToolObjectSetting>();
    return tysh.transform().size() >= 6 && !slintTextRotation(text);
}

// Canvas pixels per document pixel, and what the font is drawn with: the glyphs,
// and all that follows them (advances, line pitch, spacing), take the font's
struct SlintTextScale {
    qreal x = 1;
    qreal y = 1;
    qreal font = 1;
    bool isUniform() const { return qFuzzyCompare(x, font) && qFuzzyCompare(y, font); }
};

// One Text element: the part of a run in one line, or a paragraph that Slint
// wraps itself. Canvas pixels.
struct SlintTextPiece {
    qsizetype run = 0;  // index into runs()
    QString text;
    qreal baseline = 0; // of its first line
    // The only run of its line is aligned between boxLeft and boxLeft +
    // boxWidth; the runs of a mixed line start at left
    bool aligned = false;
    qreal boxLeft = 0;
    qreal boxWidth = 0;
    bool wrap = false;
    // Where the glyphs start and how far they advance (for what is drawn along
    // a run, like decoration); not set for a Text of several lines
    qreal left = 0;
    qreal advance = 0;
};

struct SlintTextLayout {
    QRectF box; // document pixels: the bounds, or the frame of paragraph text
    QList<SlintTextPiece> pieces;
    bool leading = false;          // the line pitch inside a piece is not Photoshop's
    bool paragraphSpacing = false; // the paragraphs of a piece are not set apart
    bool clip = false;             // a wrapping Text ends at the bottom of the box
};

struct SlintTextLine {
    struct Part { qsizetype run; QString text; };
    QList<Part> parts;
    qreal leading = 0;
    qreal ascender = 0;
    qreal spaceBefore = 0;
    qreal spaceAfter = 0;
    bool startsParagraph = true;

    // White space at the end of a line is not drawn and does not count for
    // the alignment
    void trimEnd()
    {
        while (!parts.isEmpty()) {
            QString &last = parts.last().text;
            while (!last.isEmpty() && last.back().isSpace())
                last.chop(1);
            if (!last.isEmpty())
                break;
            parts.removeLast();
        }
    }
};

// The text up to each line break, without empty lines at the end
static QList<SlintTextLine> slintTextLines(const QPsdTextLayerItem *text)
{
    const auto runs = text->runs();
    QList<SlintTextLine> lines(1);
    const auto softBreaks = text->softLineBreaks();
    qsizetype position = 0;
    for (qsizetype r = 0; r < runs.size(); ++r) {
        const auto &run = runs.at(r);
        const QStringList texts = run.text.split(u'\n');
        for (qsizetype i = 0; i < texts.size(); ++i) {
            if (i > 0) {
                SlintTextLine next;
                next.startsParagraph = !softBreaks.contains(position++);
                lines.append(next);
            }
            SlintTextLine &line = lines.last();
            // A run that only starts with the line break before it, or ends
            // with the text, has no part in the line
            if (texts.at(i).isEmpty() && i + 1 == texts.size())
                continue;
            if (line.leading <= 0) {
                line.spaceBefore = run.spaceBefore;
                line.spaceAfter = run.spaceAfter;
            }
            line.leading = qMax(line.leading, slintLeading(run));
            if (!texts.at(i).isEmpty()) {
                line.ascender = qMax(line.ascender, slintAscenderHeight(run));
                line.parts.append({ r, slintRunText(run, texts.at(i)) });
                position += texts.at(i).size();
            }
        }
    }
    for (SlintTextLine &line : lines)
        line.trimEnd();
    while (lines.size() > 1 && lines.last().parts.isEmpty())
        lines.removeLast();
    if (lines.first().ascender <= 0)
        lines.first().ascender = slintAscenderHeight(runs.first());
    return lines;
}

// Places the lines and runs of a type tool text on Photoshop's baselines.
// oneText: the lines of a single run stay in one Text at Slint's line pitch.
static SlintTextLayout slintLayoutText(const QPsdTextLayerItem *text, bool oneText, const SlintTextScale &scale)
{
    SlintTextLayout ret;
    const auto runs = text->runs();
    const bool paragraph = text->textType() == QPsdTextLayerItem::TextType::ParagraphText;
    ret.box = paragraph && text->textFrame().isValid() ? text->textFrame() : QRectF(text->bounds().toRect());

    QList<SlintTextLine> lines = slintTextLines(text);
    oneText = oneText && runs.size() == 1;
    if (oneText) {
        // The property needs a single Text; empty lines count as well
        QStringList texts;
        for (qsizetype l = 0; l < lines.size(); ++l) {
            const SlintTextLine &line = lines.at(l);
            texts.append(line.parts.isEmpty() ? QString() : line.parts.first().text);
            if (l > 0 && line.startsParagraph && qAbs(lines.at(l - 1).spaceAfter + line.spaceBefore) > 0.001)
                ret.paragraphSpacing = true;
        }
        lines.first().parts = { { 0, texts.join(u'\n') } };
        lines.resize(1);
    }

    // Measures a line, or a paragraph wrapped at width (canvas pixels)
    const auto layOut = [&](QTextLayout *layout, const SlintTextLine &line, qreal width, qreal fontScale) {
        QString content;
        QList<QTextLayout::FormatRange> formats;
        for (const auto &part : line.parts) {
            QTextLayout::FormatRange range;
            range.start = content.size();
            range.length = part.text.size();
            range.format.setFont(slintMeasureFont(runs.at(part.run)));
            formats.append(range);
            content += part.text;
        }
        content.replace(u'\n', QChar::LineSeparator); // oneText
        layout->setText(content);
        layout->setFont(formats.first().format.font());
        QTextOption option;
        option.setWrapMode(paragraph ? QTextOption::WordWrap : QTextOption::ManualWrap);
        option.setUseDesignMetrics(true);
        layout->setTextOption(option);
        layout->setFormats(formats);
        layout->beginLayout();
        for (QTextLine l = layout->createLine(); l.isValid(); l = layout->createLine())
            l.setLineWidth(paragraph ? width / fontScale * slintMeasureScale : 8e6);
        layout->endLayout();
    };
    // From the baseline of the line before to that of line l
    const auto pitch = [&lines](qsizetype l) {
        const SlintTextLine &line = lines.at(l);
        return line.leading + (line.startsParagraph ? lines.at(l - 1).spaceAfter + line.spaceBefore : 0);
    };
    // Whether one Text draws a laid out line or paragraph: Slint's own pitch
    // stays on Photoshop's baselines
    const auto offPitch = [&](const QTextLayout &layout, const SlintTextLine &line, qreal fontScale) {
        const qreal natural = slintNaturalLeading(runs.at(line.parts.first().run));
        return qAbs((layout.lineCount() - 1) * (line.leading - natural)) * fontScale >= 0.5;
    };

    // Photoshop hides the lines that do not fit into the box. What it shows is
    // found at the document's own size: a font scaled on its own may wrap
    // into more lines and leave the box, but loses no text.
    if (paragraph) {
        qreal baseline = ret.box.top() + lines.first().ascender;
        bool first = true;
        bool hides = false;
        for (qsizetype l = 0; l < lines.size() && !hides; ++l) {
            SlintTextLine &line = lines[l];
            if (l > 0)
                baseline += pitch(l);
            if (line.parts.isEmpty())
                continue;
            QTextLayout layout;
            layOut(&layout, line, ret.box.width(), 1);
            for (int v = 0; v < layout.lineCount(); ++v) {
                if (v > 0)
                    baseline += line.leading;
                if (first || baseline <= ret.box.bottom()) {
                    first = false;
                    continue;
                }
                hides = true;
                if (oneText)
                    break; // the property keeps the whole text
                if (v > 0 && scale.isUniform() && line.parts.size() == 1 && !offPitch(layout, line, 1)) {
                    lines.resize(l + 1); // one Text, which the box cuts off
                    break;
                }
                qsizetype keep = layout.lineAt(v).textStart();
                for (auto &part : line.parts) {
                    const qsizetype length = qMin(keep, part.text.size());
                    part.text.truncate(length);
                    keep -= length;
                }
                line.trimEnd();
                lines.resize(line.parts.isEmpty() ? qMax(l, qsizetype(1)) : l + 1);
                break;
            }
        }
        ret.clip = scale.isUniform() || (oneText && hides);
    }

    const qreal boxLeft = ret.box.left() * scale.x;
    const qreal boxRight = ret.box.right() * scale.x;
    // Where a width lies that is aligned in the box
    const auto alignedLeft = [&](qreal width, const QPsdTextLayerItem::Run &run) {
        const auto align = Qt::Alignment(run.alignment & Qt::AlignHorizontal_Mask);
        if (align & Qt::AlignRight)
            return boxRight - width;
        if (align & Qt::AlignHCenter)
            return (boxLeft + boxRight - width) / 2;
        return boxLeft;
    };
    // Slint cuts a Text off at its width: that of point text grows with the
    // font, and a word may be wider than the frame of a paragraph
    const auto setBox = [&](SlintTextPiece *piece, const QPsdTextLayerItem::Run &run) {
        piece->boxWidth = ret.box.width() * (paragraph ? scale.x : scale.font);
        if (paragraph && !piece->wrap && piece->advance > piece->boxWidth)
            piece->boxWidth = std::ceil(piece->advance);
        piece->boxLeft = alignedLeft(piece->boxWidth, run);
    };

    qreal baseline = paragraph ? ret.box.top() * scale.y + lines.first().ascender * scale.font
                               : text->textOrigin().y() * scale.y;
    for (qsizetype l = 0; l < lines.size(); ++l) {
        const SlintTextLine &line = lines.at(l);
        if (l > 0)
            baseline += pitch(l) * scale.font;
        if (line.parts.isEmpty())
            continue;
        QTextLayout layout;
        layOut(&layout, line, ret.box.width() * scale.x, scale.font);
        const QString content = layout.text();
        const auto formats = layout.formats();
        const qreal measured = scale.font / slintMeasureScale;

        // One Text for the line or paragraph, unless Slint would wrap it at a
        // pitch that leaves Photoshop's baselines
        const auto &firstRun = runs.at(line.parts.first().run);
        const int wraps = layout.lineCount() - 1;
        const bool leavesBaselines = offPitch(layout, line, scale.font);
        if (line.parts.size() == 1 && (oneText || !leavesBaselines)) {
            SlintTextPiece piece;
            piece.run = line.parts.first().run;
            piece.text = line.parts.first().text;
            piece.baseline = baseline;
            piece.aligned = true;
            piece.wrap = paragraph;
            if (wraps == 0) {
                piece.advance = layout.lineAt(0).naturalTextWidth() * measured;
                piece.left = alignedLeft(piece.advance, firstRun);
            }
            setBox(&piece, firstRun);
            ret.pieces.append(piece);
            ret.leading = ret.leading || leavesBaselines;
            baseline += wraps * line.leading * scale.font;
            continue;
        }
        for (int v = 0; v < layout.lineCount(); ++v) {
            const QTextLine textLine = layout.lineAt(v);
            if (v > 0)
                baseline += line.leading * scale.font;
            const qreal left = alignedLeft(textLine.naturalTextWidth() * measured, firstRun);
            const int lineEnd = textLine.textStart() + textLine.textLength();
            for (qsizetype p = 0; p < line.parts.size(); ++p) {
                const int start = qMax(formats.at(p).start, textLine.textStart());
                const int end = qMin(formats.at(p).start + formats.at(p).length, lineEnd);
                if (start >= end)
                    continue;
                SlintTextPiece piece;
                piece.run = line.parts.at(p).run;
                piece.text = content.mid(start, end - start);
                if (piece.text.trimmed().isEmpty())
                    continue;
                if (end == lineEnd) {
                    while (piece.text.back().isSpace())
                        piece.text.chop(1);
                }
                piece.baseline = baseline;
                piece.aligned = line.parts.size() == 1;
                const qreal x1 = textLine.cursorToX(start) * measured;
                const qreal x2 = textLine.cursorToX(end) * measured;
                piece.left = left + qMin(x1, x2);
                piece.advance = piece.aligned ? textLine.naturalTextWidth() * measured : qAbs(x2 - x1);
                setBox(&piece, runs.at(piece.run));
                ret.pieces.append(piece);
            }
        }
    }
    if (ret.pieces.isEmpty()) {
        // A blank text stays an (empty) Text
        SlintTextPiece piece;
        piece.baseline = baseline;
        piece.aligned = true;
        setBox(&piece, runs.first());
        ret.pieces.append(piece);
    }
    return ret;
}

// An exported text or color property belongs to one Text element, and a
// translatable text is one message
static bool slintNeedsOneText(const QPsdExporterTreeItemModel::ExportHint &hint)
{
    if (hint.properties.contains("translatable"_L1))
        return true;
    return !hint.id.isEmpty() && (hint.properties.contains("text"_L1) || hint.properties.contains("color"_L1));
}

// The y of a Text whose first line has this baseline (relative to its parent)
static QString slintBaselineY(qreal baseline)
{
    return u"%1 - self.font-metrics.ascent"_s.arg(slintLength(baseline));
}

} // namespace SlintExport

using namespace SlintExport;

bool QPsdExporterSlintPlugin::outputText(const QModelIndex &textIndex, Element *element, ImportData *imports) const
{
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));
    if (!text) {
        qWarning() << "Invalid text layer item for index" << textIndex;
        return false;
    }
    // Warped, transformed or list text and run features a Slint Text cannot
    // draw stay a native Text: the attributes are left out and reported
    reportTextOmissions(text);

    const bool translatable = model()->layerHint(textIndex).properties.contains("translatable"_L1);
    auto formatText = [translatable](const QString &literal) {
        return translatable ? u"@tr(\"%1\")"_s.arg(literal) : u"\"%1\""_s.arg(literal);
    };
    // A rotated text box: the element (a Text, or the Rectangle holding the
    // shadow or the runs) is the unrotated box, turned about its top-left
    // corner. Its position is relative to the parent element, as in
    // computeBaseRect().
    const auto rotation = slintTextRotation(text);
    const auto applyRotation = [&]() {
        if (!rotation)
            return;
        QPointF topLeft = rotation->topLeft;
        if (textIndex.parent().isValid()) {
            if (const auto *parentItem = model()->layerItem(textIndex.parent()))
                topLeft -= parentItem->rect().topLeft();
        }
        outputRect(QRectF(topLeft, rotation->size), element);
        element->properties.insert("transform-rotation",
                                   u"%1deg"_s.arg(QString::number(rotation->angle, 'f', 2)));
        element->properties.insert("transform-origin", u"{ x: 0px, y: 0px }"_s);
    };
    const auto shadow = parseDropShadow(text->dropShadow());
    const auto runs = text->runs();
    if (runs.isEmpty()) {
        element->type = "Text";
        if (!outputBase(textIndex, element, imports, text->bounds().toRect()))
            return false;
        element->properties.insert("text", formatText(QString()));
        element->properties.insert("color", "#000000");
        applyRotation();
        return true;
    }
    // One run: a shadow Text, offset but not blurred or spread. Several
    // runs: a stroke is drawn instead, which is no drop shadow, so the
    // effect counts as left out (reportOmissions)
    drawn.dropShadow = shadow.has_value() && runs.size() == 1;
    if (drawn.dropShadow) {
        if (shadow->blur > 0)
            reportUnsupported(text, u"drop shadow blur"_s);
        if (shadow->spread > 0.001)
            reportUnsupported(text, u"drop shadow spread"_s);
    }
    // What every Text of a run has, whatever its place
    const auto setRunProperties = [&](Element *e, const QPsdTextLayerItem::Run &run, QString displayText) {
        e->type = "Text";
        displayText.replace("\n"_L1, "\\n"_L1);
        e->properties.insert("text", formatText(displayText));
        e->properties.insert("font-family", u"\"%1\""_s.arg(run.font.family()));
        e->properties.insert("font-size", slintLength(run.font.pointSizeF() * fontScaleFactor));
        if (const int w = slintFontWeight(run); w > 0)
            e->properties.insert("font-weight", w);
        if (run.font.italic() || run.fauxItalic)
            e->properties.insert("font-italic", true);
        if (const qreal ls = slintLetterSpacing(run); qAbs(ls) > 0.01)
            e->properties.insert("letter-spacing", slintLength(ls * fontScaleFactor));
        e->properties.insert("color", colorToSlint(run.color));
        e->properties.insert("horizontal-alignment",
            horizontalAlignmentString(run.alignment, {"left"_L1, "right"_L1, "center"_L1, "left"_L1}));
    };
    const auto setVerticalAlignment = [](Element *e, const QPsdTextLayerItem::Run &run) {
        const auto vAlign = verticalAlignmentString(run.alignment, {"top"_L1, "bottom"_L1, "center"_L1});
        if (!vAlign.isEmpty())
            e->properties.insert("vertical-alignment", vAlign);
    };
    // The drop shadow of a single run: a copy of its Text below it
    const auto shadowOf = [&](Element shadowText) {
        const auto offset = dropShadowOffset(*shadow, true);
        shadowText.properties.insert("color", colorToSlint(shadow->color));
        const auto move = [&shadowText](const QString &key, int by) {
            const QString at = shadowText.properties.value(key).toString();
            shadowText.properties.insert(key, at.isEmpty() ? u"%1px"_s.arg(by) : u"%1px + %2"_s.arg(by).arg(at));
        };
        move(u"x"_s, qRound(offset.x()));
        move(u"y"_s, qRound(offset.y()));
        return shadowText;
    };
    // slint doesn't support dropshadow for text
    const auto setShadowStroke = [&](Element *e) {
        e->properties.insert("stroke-width", slintLength(2 * unitScale));
        e->properties.insert("stroke", shadow->color.name(QColor::HexArgb));
    };

    if (slintPlacesLines(text)) {
        const auto hint = model()->layerHint(textIndex);
        const auto layout = slintLayoutText(text, slintNeedsOneText(hint),
                                            { horizontalScale, verticalScale, fontScaleFactor });
        if (layout.leading)
            reportUnsupported(text, u"leading"_s);
        if (layout.paragraphSpacing)
            reportUnsupported(text, u"paragraph spacing"_s);
        // origin: where the parent element of the Text is, in canvas pixels
        const auto textElement = [&](const SlintTextPiece &piece, const QPointF &origin) {
            const auto &run = runs.at(piece.run);
            Element e;
            setRunProperties(&e, run, piece.text);
            // Measured positions in tenths of a pixel: font engines differ by less
            const qreal x = piece.aligned ? piece.boxLeft : std::round(piece.left * 10) / 10;
            e.properties.insert("x", slintLength(x - origin.x()));
            // FemtoVG draws glyphs on whole pixels: the baseline is a whole one
            e.properties.insert("y", slintBaselineY(qRound(piece.baseline) - origin.y()));
            if (!piece.aligned)
                e.properties.insert("horizontal-alignment", "left");
            else if (piece.boxWidth > 0)
                e.properties.insert("width", slintLength(piece.boxWidth));
            if (piece.wrap) {
                e.properties.insert("wrap", "word-wrap");
                e.properties.insert("overflow", "clip");
                if (layout.clip)
                    e.properties.insert("height", u"%1 - self.y"_s.arg(slintLength(layout.box.bottom() * verticalScale - origin.y())));
            }
            return e;
        };

        // A clip or a TouchArea around the layer moves the element
        // (traverseTree): its position has to be a plain length then. The
        // instance of a component has neither and takes over the position.
        const bool embedded = hint.type == QPsdExporterTreeItemModel::ExportHint::Embed;
        const bool touchable = embedded && hint.interactive && !hint.id.isEmpty();
        const bool moved = touchable || (embedded && (slintMaskClip(text) || drawnLayerClip(textIndex)));
        if (layout.pieces.size() == 1 && !shadow && !moved) {
            const QRect rect = computeBaseRect(textIndex, layout.box.toAlignedRect());
            // Zero but for a layer merged into another one
            const QPoint origin = layout.box.toAlignedRect().topLeft() - rect.topLeft();
            if (!outputBase(textIndex, element, imports, rect))
                return false;
            const Element e = textElement(layout.pieces.first(),
                                          QPointF(origin.x() * horizontalScale, origin.y() * verticalScale));
            element->type = e.type;
            element->properties.remove("height"_L1);
            element->properties.insert(e.properties);
            return true;
        }

        // Several lines or runs: absolutely placed Texts in one Rectangle
        element->type = "Rectangle";
        // The TouchArea is the layer's rect, with the element in its corner
        const QRect rect = touchable && !text->rect().isEmpty() ? text->rect() : layout.box.toAlignedRect();
        if (!outputBase(textIndex, element, imports, rect))
            return false;
        const QPointF origin(rect.x() * horizontalScale, rect.y() * verticalScale);
        QList<Element> elements;
        for (const auto &piece : layout.pieces) {
            elements.append(textElement(piece, origin));
            if (drawn.dropShadow)
                element->children.append(shadowOf(elements.last()));
            else if (shadow)
                setShadowStroke(&elements.last());
        }
        element->children += elements;
        return true;
    }

    // Texts of the Figma importer keep the box Figma gives them
    const QRect rect = computeTextBounds(text);
    if (runs.size() == 1) {
        const auto &run = runs.first();
        Element e;
        setRunProperties(&e, run, slintRunText(run, run.text.trimmed()));
        setVerticalAlignment(&e, run);
        if (text->textType() == QPsdTextLayerItem::TextType::ParagraphText) {
            e.properties.insert("overflow", "clip");
            e.properties.insert("wrap", "word-wrap");
        }
        if (!outputBase(textIndex, element, imports, rect))
            return false;
        if (shadow) {
            element->type = "Rectangle";
            element->properties.insert("background", "transparent");
            e.properties.insert("width", "100%");
            e.properties.insert("height", "100%");
            element->children.append(shadowOf(e));
            element->children.append(e);
        } else {
            element->type = e.type;
            element->properties.insert(e.properties);
        }
    } else {
        element->type = "Rectangle";
        if (text->textType() == QPsdTextLayerItem::TextType::ParagraphText)
            element->properties.insert("clip", true);
        if (!outputBase(textIndex, element, imports, rect))
            return false;

        Element verticalLayout;
        verticalLayout.type = "VerticalLayout";
        verticalLayout.properties.insert("padding", 0);

        Element horizontalLayout;
        horizontalLayout.type = "HorizontalLayout";
        horizontalLayout.properties.insert("padding", 0);
        horizontalLayout.properties.insert("spacing", 0);

        for (const auto &run : runs) {
            const auto texts = run.text.trimmed().split("\n");
            for (qsizetype i = 0; i < texts.size(); ++i) {
                if (i > 0) {
                    verticalLayout.children.append(horizontalLayout);
                    horizontalLayout.children.clear();
                }
                Element textElement;
                setRunProperties(&textElement, run, slintRunText(run, texts.at(i)));
                setVerticalAlignment(&textElement, run);
                if (shadow)
                    setShadowStroke(&textElement);
                horizontalLayout.children.append(textElement);
            }
        }
        verticalLayout.children.append(horizontalLayout);
        element->children.append(verticalLayout);
    }
    applyRotation();
    return true;
}

// Reports what a Slint Text cannot draw of a text layer. Faux bold and faux
// italic are drawn as a bold weight and an italic style, so they are not
// reported.
void QPsdExporterSlintPlugin::reportTextOmissions(const QPsdTextLayerItem *text) const
{
    QStringList omitted;
    const auto omit = [&omitted](const QString &attribute) {
        if (!omitted.contains(attribute))
            omitted.append(attribute);
    };
    if (text->isWarped())
        omit(u"text warp"_s);
    if (!text->textPath().isEmpty())
        omit(u"text on path"_s);
    if (text->orientation() == Qt::Vertical)
        omit(u"vertical text"_s);
    {
        const auto aa = text->antiAliasMethod();
        if (aa == QPsdTextLayerItem::AntiAliasMethod::None)
            omit(u"anti-aliasing None"_s);
        else if (aa == QPsdTextLayerItem::AntiAliasMethod::Strong)
            omit(u"anti-aliasing Strong"_s);
    }
    {
        // A uniform scale is folded into the font size
        const QTransform t = text->transform();
        // and a rotation of a text box in text space into transform-rotation
        if ((qAbs(t.m12()) > 0.001 || qAbs(t.m21()) > 0.001
             || qAbs(t.m11() - t.m22()) > 0.001 * qMax(qAbs(t.m11()), qAbs(t.m22())))
            && !slintTextRotation(text))
            omit(u"text transform"_s);
    }
    const auto isEmoji = [](char32_t c) {
        return (c >= 0x1F000 && c <= 0x1FAFF) || (c >= 0x2600 && c <= 0x27BF);
    };
    const auto runs = text->runs();
    QString fullText;
    for (const auto &run : runs)
        fullText += run.text;
    const bool multiLine = fullText.trimmed().contains(u'\n');
    const bool placed = slintPlacesLines(text);
    for (const auto &run : runs) {
        if (run.fontCaps == 1)
            omit(u"small caps"_s);
        // A Slint Text has no text decoration, line height, justification,
        // paragraph indents or paragraph spacing. outputText() places the
        // lines of type tool text itself and reports the leading and the
        // paragraph spacing it cannot follow.
        if (run.underline)
            omit(u"underline"_s);
        if (run.strikethrough)
            omit(u"strikethrough"_s);
        if (multiLine && !placed && run.lineHeight > 0)
            omit(u"leading"_s);
        if ((run.alignment & Qt::AlignHorizontal_Mask) == Qt::AlignJustify)
            omit(u"text justification"_s);
        if (qAbs(run.firstLineIndent) > 0.001 || qAbs(run.startIndent) > 0.001
            || qAbs(run.endIndent) > 0.001)
            omit(u"paragraph indent"_s);
        if (multiLine && !placed && (qAbs(run.spaceBefore) > 0.001 || qAbs(run.spaceAfter) > 0.001))
            omit(u"paragraph spacing"_s);
        if (qAbs(run.horizontalScale - 1.0) > 0.001 || qAbs(run.verticalScale - 1.0) > 0.001)
            omit(u"glyph scale"_s);
        if (qAbs(run.baselineShift) > 0.001)
            omit(u"baseline shift"_s);
        // Slint Text draws neither the bullet / number markers nor their indent
        if (run.listLevel >= 0)
            omit(u"list marker"_s);
        for (const char32_t c : run.text.toUcs4()) {
            if (isEmoji(c)) {
                omit(u"color emoji glyphs"_s);
                break;
            }
        }
    }
    for (const QString &attribute : std::as_const(omitted))
        reportUnsupported(text, attribute);
}

QT_END_NAMESPACE
