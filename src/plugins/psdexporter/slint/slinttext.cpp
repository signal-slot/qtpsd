// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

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
    if (runs.size() == 1) {
        const auto run = runs.first();
        QRect rect = computeTextBounds(text);
        QString displayText = run.text.trimmed();
        if (run.fontCaps == 2)
            displayText = displayText.toUpper();
        displayText.replace("\n"_L1, "\\n"_L1);

        auto setTextProperties = [&](Element *e) {
            e->type = "Text";
            e->properties.insert("text", formatText(displayText));
            e->properties.insert("font-family", u"\"%1\""_s.arg(run.font.family()));
            e->properties.insert("font-size", u"%1px"_s.ARGF(run.font.pointSizeF() * fontScaleFactor));
            if (const int w = slintFontWeight(run); w > 0)
                e->properties.insert("font-weight", w);
            if (run.font.italic() || run.fauxItalic)
                e->properties.insert("font-italic", true);
            if (run.font.letterSpacingType() == QFont::AbsoluteSpacing) {
                const qreal ls = run.font.letterSpacing();
                if (qAbs(ls) > 0.01)
                    e->properties.insert("letter-spacing", u"%1px"_s.ARGF(ls * fontScaleFactor));
            } else if (run.font.letterSpacingType() == QFont::PercentageSpacing) {
                const qreal ls = run.font.letterSpacing();
                if (ls > 0.01 && qAbs(ls - 100.0) > 0.01)
                    e->properties.insert("letter-spacing", u"%1px"_s.ARGF((ls - 100.0) / 100.0 * run.font.pointSizeF() * fontScaleFactor));
            }
            e->properties.insert("horizontal-alignment",
                horizontalAlignmentString(run.alignment, {"left"_L1, "right"_L1, "center"_L1, "left"_L1}));
            {
                const auto vAlign = verticalAlignmentString(run.alignment, {"top"_L1, "bottom"_L1, "center"_L1});
                if (!vAlign.isEmpty())
                    e->properties.insert("vertical-alignment", vAlign);
            }
            if (text->textType() == QPsdTextLayerItem::TextType::ParagraphText) {
                e->properties.insert("overflow", "clip");
                e->properties.insert("wrap", "word-wrap");
            }
        };

        if (shadow) {
            element->type = "Rectangle";
            if (!outputBase(textIndex, element, imports, rect))
                return false;
            element->properties.insert("background", "transparent");

            Element shadowText;
            setTextProperties(&shadowText);
            shadowText.properties.insert("color", colorToSlint(shadow->color));
            const auto offset = dropShadowOffset(*shadow, true);
            shadowText.properties.insert("x", u"%1px"_s.ARGF(offset.x()));
            shadowText.properties.insert("y", u"%1px"_s.ARGF(offset.y()));
            shadowText.properties.insert("width", "100%");
            shadowText.properties.insert("height", "100%");
            element->children.append(shadowText);

            Element mainText;
            setTextProperties(&mainText);
            mainText.properties.insert("color", colorToSlint(run.color));
            mainText.properties.insert("width", "100%");
            mainText.properties.insert("height", "100%");
            element->children.append(mainText);
        } else {
            setTextProperties(element);
            if (!outputBase(textIndex, element, imports, rect))
                return false;
            element->properties.insert("color", colorToSlint(run.color));
        }
    } else {
        element->type = "Rectangle";
        if (text->textType() == QPsdTextLayerItem::TextType::ParagraphText)
            element->properties.insert("clip", true);
        QRect multiRect = computeTextBounds(text);
        if (!outputBase(textIndex, element, imports, multiRect))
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
            bool first = true;
            for (const auto &text : texts) {
                if (first) {
                    first = false;
                } else {
                    verticalLayout.children.append(horizontalLayout);
                    horizontalLayout.children.clear();
                }
                Element textElement;
                textElement.type = "Text";
                QString displayText = text;
                if (run.fontCaps == 2)
                    displayText = displayText.toUpper();
                textElement.properties.insert("text", formatText(displayText));
                textElement.properties.insert("font-family", u"\"%1\""_s.arg(run.font.family()));
                textElement.properties.insert("font-size", u"%1px"_s.ARGF(run.font.pointSizeF() * fontScaleFactor));
                if (const int w = slintFontWeight(run); w > 0)
                    textElement.properties.insert("font-weight", w);
                if (run.font.italic() || run.fauxItalic)
                    textElement.properties.insert("font-italic", true);
                if (run.font.letterSpacingType() == QFont::AbsoluteSpacing) {
                    const qreal ls = run.font.letterSpacing();
                    if (qAbs(ls) > 0.01)
                        textElement.properties.insert("letter-spacing", u"%1px"_s.ARGF(ls * fontScaleFactor));
                } else if (run.font.letterSpacingType() == QFont::PercentageSpacing) {
                    const qreal ls = run.font.letterSpacing();
                    if (ls > 0.01 && qAbs(ls - 100.0) > 0.01)
                        textElement.properties.insert("letter-spacing", u"%1px"_s.ARGF((ls - 100.0) / 100.0 * run.font.pointSizeF() * fontScaleFactor));
                }
                textElement.properties.insert("color", colorToSlint(run.color));
                textElement.properties.insert("horizontal-alignment",
                    horizontalAlignmentString(run.alignment, {"left"_L1, "right"_L1, "center"_L1, "left"_L1}));
                {
                    const auto vAlign = verticalAlignmentString(run.alignment, {"top"_L1, "bottom"_L1, "center"_L1});
                    if (!vAlign.isEmpty())
                        textElement.properties.insert("vertical-alignment", vAlign);
                }
                if (shadow) {
                    // slint doesn't support dropshadow for text
                    textElement.properties.insert("stroke-width", slintLength(2 * unitScale));
                    textElement.properties.insert("stroke", shadow->color.name(QColor::HexArgb));
                }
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
    for (const auto &run : runs) {
        if (run.fontCaps == 1)
            omit(u"small caps"_s);
        // A Slint Text has no text decoration, line height, justification,
        // paragraph indents or paragraph spacing
        if (run.underline)
            omit(u"underline"_s);
        if (run.strikethrough)
            omit(u"strikethrough"_s);
        if (multiLine && run.lineHeight > 0)
            omit(u"leading"_s);
        if ((run.alignment & Qt::AlignHorizontal_Mask) == Qt::AlignJustify)
            omit(u"text justification"_s);
        if (qAbs(run.firstLineIndent) > 0.001 || qAbs(run.startIndent) > 0.001
            || qAbs(run.endIndent) > 0.001)
            omit(u"paragraph indent"_s);
        if (multiLine && (qAbs(run.spaceBefore) > 0.001 || qAbs(run.spaceAfter) > 0.001))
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
