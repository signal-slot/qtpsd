// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdtextlayeritem.h"
#include "qpsdfontmapper.h"
#include "qpsdlistmarker.h"

#include <QtCore/QCborArray>
#include <QtCore/QCborMap>
#include <QtGui/QFontInfo>
#include <QtGui/QFontDatabase>

#include <QtPsdCore/QPsdTypeToolObjectSetting>
#include <QtPsdCore/QPsdEngineDataParser>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdUnitFloat>

#include <algorithm>
#include <cmath>
#include <cmath>

QT_BEGIN_NAMESPACE

namespace {
// Thread-local storage for current PSD path context
Q_CONSTINIT static thread_local QString s_currentPsdPath;
}

class QPsdTextLayerItem::Private
{
public:
    QList<Run> runs;
    QRectF bounds;
    QRectF textFrame;
    TextType textType = TextType::PointText;
    QPointF textOrigin; // Text baseline anchor (tx, ty from transform)
    QList<qsizetype> softLineBreaks;
    bool warped = false;
    QPsdTextWarp textWarp;
    bool antialiased = true;
    QPsdTextLayerItem::AntiAliasMethod antiAliasMethod = QPsdTextLayerItem::AntiAliasMethod::Other;
    bool fractionalWidths = true;
    bool systemLayout = false;
    Qt::Orientation orientation = Qt::Horizontal;
    // Type on a path
    QTransform transform; // text space -> document
    int textIndex = -1;   // TextIndex of the type tool data, -1 if absent
    QPainterPath textPath;
    qreal textPathStart = 0;
    qreal textPathEnd = 0;

    // Stores the transform and the values derived from it: the baseline
    // anchor (dx, dy) and the rotation-free scales along (h) and across (v)
    // the baseline. Shared by the TySh path and setTransform().
    struct Scales { qreal h; qreal v; };
    Scales applyTransform(const QTransform &t, bool setOrigin = true)
    {
        transform = t;
        if (setOrigin)
            textOrigin = QPointF(t.dx(), t.dy());
        return { std::hypot(t.m11(), t.m12()), std::hypot(t.m21(), t.m22()) };
    }
};

namespace {
// The untransformed 'bounds' rectangle of the TySh text descriptor (the
// advance width, ascent to descent, in text space): the box a text warp
// maps. Falls back to the rectangle stored after the warp descriptor.
QRectF textWarpBox(const QPsdTypeToolObjectSetting &tysh)
{
    const auto textData = tysh.textData().data();
    if (!textData.contains("bounds"))
        return tysh.rectF();
    const auto bounds = textData.value("bounds").value<QPsdDescriptor>().data();
    auto number = [&](const char *key) {
        const QVariant value = bounds.value(key);
        if (value.metaType() == QMetaType::fromType<QPsdUnitFloat>())
            return value.value<QPsdUnitFloat>().value();
        return value.toDouble();
    };
    return QRectF(QPointF(number("Left"), number("Top ")), QPointF(number("Rght"), number("Btom")));
}
} // namespace

namespace {
// Photoshop's gap between the widest marker of a list and the item text,
// in text units: 18 at every font size in psd-zoo text/list_* (24, 20 and
// 18 px text), measured on the Photoshop-merged composites.
constexpr qreal listMarkerGap = 18.0;

// Length of the first t (0..1) of the cubic p0 c1 c2 p1 (de Casteljau split)
qreal partialCubicLength(const QPointF &p0, const QPointF &c1, const QPointF &c2,
                         const QPointF &p1, qreal t)
{
    if (t <= 0)
        return 0;
    t = qMin<qreal>(t, 1);
    const QPointF a = p0 + (c1 - p0) * t;
    const QPointF b = c1 + (c2 - c1) * t;
    const QPointF c = c2 + (p1 - c2) * t;
    const QPointF ab = a + (b - a) * t;
    const QPointF bc = b + (c - b) * t;
    const QPointF abc = ab + (bc - ab) * t;
    QPainterPath part(p0);
    part.cubicTo(a, ab, abc);
    return part.length();
}

// List data of one paragraph, derived from QPsdTextListInfo.
struct ListParagraph {
    int level = -1;     // -1 = not a list item
    int id = -1;
    int parentId = -1;
    bool bullet = false;
    QString marker;
};

QtPsdGui::ListMarkerStyle markerStyle(const QPsdTextListInfo::ListStyle &style, int level)
{
    QtPsdGui::ListMarkerStyle ret;
    switch (style.kind) {
    case QPsdTextListInfo::Kind::Decimal: ret.kind = QtPsdGui::ListMarkerKind::Decimal; break;
    case QPsdTextListInfo::Kind::UpperAlpha: ret.kind = QtPsdGui::ListMarkerKind::UpperAlpha; break;
    case QPsdTextListInfo::Kind::LowerAlpha: ret.kind = QtPsdGui::ListMarkerKind::LowerAlpha; break;
    case QPsdTextListInfo::Kind::UpperRoman: ret.kind = QtPsdGui::ListMarkerKind::UpperRoman; break;
    case QPsdTextListInfo::Kind::LowerRoman: ret.kind = QtPsdGui::ListMarkerKind::LowerRoman; break;
    default: ret.kind = QtPsdGui::ListMarkerKind::Bullet; break;
    }
    ret.bullet = style.bullet.isEmpty() ? QChar(u'\u2022') : style.bullet.at(0);
    // The default bullet list draws deeper tiers with other glyphs
    // (psd-zoo text/list_nested, list_bullet_three_tiers).
    if (ret.kind == QtPsdGui::ListMarkerKind::Bullet && ret.bullet == QChar(u'\u2022')) {
        static const QChar tiers[] = { QChar(u'\u2022'), QChar(u'\u25AA'), QChar(u'\u25E6') };
        ret.bullet = tiers[level % 3];
    }
    ret.start = style.startValue;
    ret.prefix = style.prefix;
    ret.suffix = style.suffix;
    ret.minDigits = style.minimumDigits > 1 ? style.minimumDigits : 0;
    return ret;
}

QList<ListParagraph> listParagraphs(const QPsdTextListInfo &listInfo)
{
    QList<ListParagraph> ret;
    if (!listInfo.isValid() || !listInfo.hasListItems())
        return ret;
    constexpr int maxLevel = 10;
    int currentId[maxLevel];
    std::fill(std::begin(currentId), std::end(currentId), -1);
    int nextId = 0;
    const auto paragraphs = listInfo.paragraphs();
    for (const auto &paragraph : paragraphs) {
        ListParagraph lp;
        const auto style = listInfo.listStyle(paragraph);
        if (paragraph.isListItem && paragraph.itemIndex >= 0
            && style.kind != QPsdTextListInfo::Kind::None) {
            const int level = qBound(0, paragraph.level, maxLevel - 1);
            // Item 0 starts a list; later items continue the open list of
            // their level. Starting or continuing a list closes deeper ones.
            if (paragraph.itemIndex == 0 || currentId[level] < 0)
                currentId[level] = nextId++;
            for (int l = level + 1; l < maxLevel; ++l)
                currentId[l] = -1;
            lp.level = level;
            lp.id = currentId[level];
            lp.parentId = level > 0 ? currentId[level - 1] : -1;
            lp.bullet = style.kind == QPsdTextListInfo::Kind::Bullet;
            lp.marker = QtPsdGui::markerText(markerStyle(style, level), paragraph.itemIndex);
        } else {
            // A plain paragraph ends all open lists
            std::fill(std::begin(currentId), std::end(currentId), -1);
        }
        ret.append(lp);
    }
    return ret;
}
} // namespace

QPsdTextLayerItem::ParagraphAlignment QPsdTextLayerItem::paragraphAlignment(int justification)
{
    ParagraphAlignment ret;
    switch (justification) {
    case 0: ret.alignment = Qt::AlignLeft; break;
    case 1: ret.alignment = Qt::AlignRight; break;
    case 2: ret.alignment = Qt::AlignHCenter; break;
    case 4: ret.alignment = Qt::AlignJustify; ret.lastLineAlignment = Qt::AlignRight; break;
    case 5: ret.alignment = Qt::AlignJustify; ret.lastLineAlignment = Qt::AlignHCenter; break;
    case 6: ret.alignment = Qt::AlignJustify; ret.justifyAll = true; break;
    default: ret.alignment = Qt::AlignJustify; break; // 3 and unknown values
    }
    return ret;
}

QPsdTextLayerItem::JustifiedSpacing QPsdTextLayerItem::justifiedSpacing(qreal extra, qreal spaceWidth, int gaps,
                                                                        qreal maxWordSpacing)
{
    JustifiedSpacing ret;
    if (!(extra > 0) || !std::isfinite(extra))
        return ret;
    // psd-zoo text/align_justify and text/justify_all (WordSpacing
    // [.8 1.0 1.33], LetterSpacing [0 0 0]) need more than 133% word
    // spacing on every line. In the Photoshop composite the spaces then keep
    // their natural width and all glyphs move apart by the same amount,
    // across spaces too (a least-squares fit of the glyph positions on the
    // last line of justify_all gives 6.29 px per gap and -0.03 px per
    // space). A line that fits within the word spacing limit is stretched
    // at its spaces only.
    qreal wordExtra = 0;
    if (spaceWidth > 0) {
        const qreal limit = spaceWidth * qMax<qreal>(0, maxWordSpacing - 1.0);
        wordExtra = (gaps <= 0 || extra <= limit) ? extra : 0;
        ret.wordSpacing = wordExtra / spaceWidth;
    }
    if (gaps > 0)
        ret.letterSpacing = (extra - wordExtra) / gaps;
    return ret;
}

QPsdTextLayerItem::QPsdTextLayerItem(const QPsdLayerRecord &record)
    :QPsdTextLayerItem(record, QPsdTextListInfo())
{}

QPsdTextLayerItem::QPsdTextLayerItem(const QPsdLayerRecord &record, const QPsdTextListInfo &listInfo)
    : QPsdAbstractLayerItem(record)
    , d(new Private)
{
    auto appendFallbackRun = [&](const QString &text = QString()) {
        Run run;
        run.text = text;
        run.font = QFont();
        run.color = Qt::black;
        run.alignment = Qt::AlignLeft | Qt::AlignVCenter;
        d->runs.append(run);
    };

    const auto additionalLayerInformation = record.additionalLayerInformation();
    const auto tysh = additionalLayerInformation.value("TySh").value<QPsdTypeToolObjectSetting>();
    const auto warpDescriptor = tysh.warpData().data();
    if (warpDescriptor.contains("warpStyle")) {
        const auto warpStyle = warpDescriptor.value("warpStyle").value<QPsdEnum>().value();
        d->warped = !warpStyle.isEmpty() && warpStyle != "warpNone";
        // The warp maps the untransformed 'bounds' of the text descriptor
        d->textWarp = QPsdTextWarp(tysh.warpData(), textWarpBox(tysh));
    }
    const auto textData = tysh.textData();
    const auto antialias = textData.data().value("AntA");
    if (antialias.canConvert<QPsdEnum>()) {
        const auto method = antialias.value<QPsdEnum>().value();
        d->antialiased = method != "Anno";
        if (method == "Anno")
            d->antiAliasMethod = AntiAliasMethod::None;
        else if (method == "antiAliasSharp")
            d->antiAliasMethod = AntiAliasMethod::Sharp;
        else if (method == "AnCr")
            d->antiAliasMethod = AntiAliasMethod::Crisp;
        else if (method == "AnSt")
            d->antiAliasMethod = AntiAliasMethod::Strong;
        else if (method == "AnSm")
            d->antiAliasMethod = AntiAliasMethod::Smooth;
    }
    const auto gridding = textData.data().value("textGridding");
    if (gridding.canConvert<QPsdEnum>()) {
        const auto value = gridding.value<QPsdEnum>().value();
        d->systemLayout = !value.isEmpty() && value != "None";
    }
    const auto ornt = textData.data().value("Ornt");
    if (ornt.canConvert<QPsdEnum>() && ornt.value<QPsdEnum>().value() == "Vrtc")
        d->orientation = Qt::Vertical;
    const auto transformParam = tysh.transform();
    // Use identity matrix as default if transform parameters are missing or incomplete
    const QTransform transform = (transformParam.size() >= 6)
        ? QTransform(
            transformParam[0], transformParam[1],
            transformParam[2], transformParam[3],
            transformParam[4], transformParam[5])
        : QTransform();
    // Rotation-free scales: along (h) and across (v) the baseline
    const auto scales = d->applyTransform(transform, transformParam.size() >= 6);
    const qreal hScale = scales.h;
    const qreal vScale = scales.v;
    bool hasTextIndex = false;
    const int textIndex = textData.data().value("TextIndex").toInt(&hasTextIndex);
    if (hasTextIndex)
        d->textIndex = textIndex;

    const auto engineDataData = textData.data().value("EngineData").toByteArray();
    if (engineDataData.isEmpty()) {
        // No EngineData (e.g. Figma imports) — caller will use setRuns() directly
        appendFallbackRun();
        d->bounds = tysh.bounds();
        return;
    }
    QPsdEngineDataParser::ParseError parseError;
    const auto engineData = QPsdEngineDataParser::parseEngineData(engineDataData, &parseError);
    if (parseError) {
        qWarning() << "QPsdTextLayerItem: failed to parse EngineData:" << parseError.errorMessage;
        appendFallbackRun();
        d->bounds = tysh.bounds();
        return;
    }
    // qDebug().noquote() << QJsonDocument(engineData.toJsonObject()).toJson();

    const auto documentResources = engineData.value("DocumentResources"_L1).toMap();
    const auto fontSet = documentResources.value("FontSet"_L1).toArray();
    const auto styleSheetSet = documentResources.value("StyleSheetSet"_L1).toArray();

    const auto engineDict = engineData.value("EngineDict"_L1).toMap();
    const auto editor = engineDict.value("Editor"_L1).toMap();
    if (engineDict.contains("UseFractionalGlyphWidths"_L1))
        d->fractionalWidths = engineDict.value("UseFractionalGlyphWidths"_L1).toBool();
    // '\r' ends a paragraph, ETX (0x03) is a forced line break inside a
    // paragraph (Shift+Enter). Both become '\n' in the runs; the ETX
    // positions are kept in softLineBreaks so the renderer applies
    // paragraph spacing only at real paragraph ends.
    const auto rawText = editor.value("Text"_L1).toString();
    for (qsizetype i = 0; i < rawText.size(); ++i) {
        if (rawText.at(i) == QChar(0x03))
            d->softLineBreaks.append(i);
    }
    const auto text = QString(rawText).replace("\r"_L1, "\n"_L1);

    // Paragraphs of the text ('\r'-separated) in order; the list info's
    // paragraphs are matched by index (the Txt2 text may differ from it).
    QList<int> textParagraphStarts { 0 };
    for (qsizetype i = 0; i < rawText.size(); ++i) {
        if (rawText.at(i) == u'\r')
            textParagraphStarts.append(int(i + 1));
    }
    const QList<ListParagraph> listParas = listParagraphs(listInfo);
    const auto styleRun = engineDict.value("StyleRun"_L1).toMap();
    const auto runArray = styleRun.value("RunArray"_L1).toArray();
    const auto runLengthArray = styleRun.value("RunLengthArray"_L1).toArray();

    // Parse paragraph-level properties (alignment, indents, spacing, auto-leading)
    const auto paragraphRun = engineDict.value("ParagraphRun"_L1).toMap();
    const auto paragraphRunArray = paragraphRun.value("RunArray"_L1).toArray();
    const auto paragraphRunLengthArray = paragraphRun.value("RunLengthArray"_L1).toArray();

    struct ParagraphProps {
        Qt::Alignment alignment = Qt::AlignLeft;
        bool justifyAll = false;
        Qt::Alignment lastLineAlignment = Qt::AlignLeft;
        qreal maxWordSpacing = 1.33;
        qreal autoLeadingRatio = 1.2;
        qreal firstLineIndent = 0;
        qreal startIndent = 0;
        qreal endIndent = 0;
        qreal spaceBefore = 0;
        qreal spaceAfter = 0;
    };
    QList<ParagraphProps> paragraphPropsList;
    QList<int> paragraphStartPositions;
    {
        int pos = 0;
        const int paraCount = qMin(paragraphRunLengthArray.size(), paragraphRunArray.size());
        for (int pi = 0; pi < paraCount; pi++) {
            ParagraphProps pp;
            const auto para = paragraphRunArray.at(pi).toMap();
            const auto paragraphSheet = para.value("ParagraphSheet"_L1).toMap();
            const auto props = paragraphSheet.value("Properties"_L1).toMap();

            if (props.contains("Justification"_L1)) {
                const auto mode = QPsdTextLayerItem::paragraphAlignment(
                    int(qBound(qint64(-1), props.value("Justification"_L1).toInteger(), qint64(7))));
                pp.alignment = mode.alignment;
                pp.lastLineAlignment = mode.lastLineAlignment;
                pp.justifyAll = mode.justifyAll;
            }
            {
                const auto wordSpacing = props.value("WordSpacing"_L1).toArray();
                if (wordSpacing.size() == 3) {
                    const qreal maxWordSpacing = wordSpacing.at(2).toDouble();
                    if (std::isfinite(maxWordSpacing) && maxWordSpacing > 0 && maxWordSpacing < 100)
                        pp.maxWordSpacing = maxWordSpacing;
                }
            }
            if (props.contains("AutoLeading"_L1))
                pp.autoLeadingRatio = props.value("AutoLeading"_L1).toDouble();
            pp.firstLineIndent = props.value("FirstLineIndent"_L1).toDouble() * hScale;
            pp.startIndent = props.value("StartIndent"_L1).toDouble() * hScale;
            pp.endIndent = props.value("EndIndent"_L1).toDouble() * hScale;
            pp.spaceBefore = props.value("SpaceBefore"_L1).toDouble() * vScale;
            pp.spaceAfter = props.value("SpaceAfter"_L1).toDouble() * vScale;

            paragraphStartPositions.append(pos);
            paragraphPropsList.append(pp);
            pos += qMax(0, paragraphRunLengthArray.at(pi).toInteger());
        }
    }

    auto findParagraphProps = [&](int textPosition) -> const ParagraphProps& {
        for (int i = paragraphStartPositions.size() - 1; i >= 0; i--) {
            if (textPosition >= paragraphStartPositions.at(i))
                return paragraphPropsList.at(i);
        }
        static const ParagraphProps defaultProps;
        return paragraphPropsList.isEmpty() ? defaultProps : paragraphPropsList.first();
    };

    const QCborMap baseStyleSheetData =
        styleSheetSet.isEmpty()
            ? QCborMap()
            : styleSheetSet.first().toMap().value("StyleSheetData"_L1).toMap();

    // A style run may span several paragraphs; split it at paragraph
    // boundaries so each piece carries its own paragraph's properties.
    struct Piece { int styleIndex; int length; };
    QList<Piece> pieces;
    {
        int pos = 0;
        const int runCount = qMin(runLengthArray.size(), runArray.size());
        for (int i = 0; i < runCount; i++) {
            // Run lengths come from the file: add them in 64 bit and clamp
            // to the remaining text before narrowing, so huge values cannot
            // overflow the position.
            const qint64 remaining = qMax<qint64>(0, text.size() - pos);
            const qint64 length = qBound<qint64>(0, runLengthArray.at(i).toInteger(), remaining);
            const int runEnd = pos + int(length);
            while (pos < runEnd) {
                int pieceEnd = runEnd;
                for (int paraStart : std::as_const(paragraphStartPositions)) {
                    if (paraStart > pos && paraStart < pieceEnd)
                        pieceEnd = paraStart;
                }
                if (!listParas.isEmpty()) {
                    // Every list paragraph needs its own first run for its marker
                    for (int paraStart : std::as_const(textParagraphStarts)) {
                        if (paraStart > pos && paraStart < pieceEnd)
                            pieceEnd = paraStart;
                    }
                }
                pieces.append({i, pieceEnd - pos});
                pos = pieceEnd;
            }
        }
    }

    int start = 0;
    for (const auto &piece : std::as_const(pieces)) {
        const int i = piece.styleIndex;
        Run run;
        const auto map = runArray.at(i).toMap();
        const auto styleSheet = map.value("StyleSheet"_L1).toMap();
        const auto styleSheetDataOverride = styleSheet.value("StyleSheetData"_L1).toMap();

        auto styleSheetData = baseStyleSheetData;
        // override base values with styleSheetData
        for (const auto &key : styleSheetDataOverride.keys()) {
            styleSheetData[key] = styleSheetDataOverride[key];
        }

        const auto autoKerning = styleSheetData.value("AutoKerning"_L1).toBool();
        const auto fillColor = styleSheetData.value("FillColor"_L1).toMap();
        const auto colorType = fillColor.value("Type"_L1).toInteger();
        switch (colorType) {
        case 1: { // ARGB probably
            const auto values = fillColor.value("Values"_L1).toArray();
            if (values.size() >= 4) {
                run.color.setRgbF(values.at(1).toDouble(), values.at(2).toDouble(), values.at(3).toDouble(), values.at(0).toDouble());
            } else {
                qWarning() << "QPsdTextLayerItem: invalid FillColor.Values size" << values.size();
                run.color = Qt::black;
            }
            break; }
        default:
            qWarning() << "Unknown color type" << colorType;
            break;
        }
        const auto fontIndex = styleSheetData.value("Font"_L1).toInteger();
        if (fontIndex >= 0 && fontIndex < fontSet.size()) {
            const auto fontInfo = fontSet.at(fontIndex).toMap();
            run.originalFontName = fontInfo.value("Name"_L1).toString();
            run.font = QPsdFontMapper::instance()->resolveFont(run.originalFontName, s_currentPsdPath);
        } else {
            qWarning() << "QPsdTextLayerItem: invalid font index" << fontIndex << "fontSet.size=" << fontSet.size();
            run.font = QFont();
        }
        run.font.setKerning(autoKerning);
        const auto fontSize = styleSheetData.value("FontSize"_L1).toDouble();
        const auto scaledFontSize = vScale * fontSize;
        run.font.setPointSizeF(scaledFontSize);
        // Photoshop's Tracking is in 1/1000 em.
        const auto tracking = styleSheetData.value("Tracking"_L1).toDouble();
        if (!qFuzzyIsNull(tracking))
            run.font.setLetterSpacing(QFont::AbsoluteSpacing, tracking / 1000.0 * scaledFontSize);

        // Character-level properties
        run.fauxBold = styleSheetData.value("FauxBold"_L1).toBool();
        run.fauxItalic = styleSheetData.value("FauxItalic"_L1).toBool();
        run.underline = styleSheetData.value("Underline"_L1).toBool();
        run.strikethrough = styleSheetData.value("Strikethrough"_L1).toBool();
        run.ligatures = styleSheetData.value("Ligatures"_L1).toBool(true);
        run.discretionaryLigatures = styleSheetData.value("DiscretionaryLigatures"_L1).toBool(false);
        // Features are set only away from Qt's defaults so that the common
        // case (Ligatures true) renders as before. The false case is
        // unmeasured against Photoshop.
        if (!run.ligatures) {
            run.font.setFeature(QFont::Tag("liga"), 0);
            run.font.setFeature(QFont::Tag("clig"), 0);
        }
        if (run.discretionaryLigatures)
            run.font.setFeature(QFont::Tag("dlig"), 1);
        run.fontCaps = styleSheetData.value("FontCaps"_L1).toInteger();
        run.baselineShift = styleSheetData.value("BaselineShift"_L1).toDouble() * vScale;
        run.horizontalScale = styleSheetData.value("HorizontalScale"_L1).toDouble(1.0);
        run.verticalScale = styleSheetData.value("VerticalScale"_L1).toDouble(1.0);

        // Paragraph lookup and leading
        const auto &paraProps = findParagraphProps(start);
        const auto autoLeadingBool = styleSheetData.value("AutoLeading"_L1).toBool();
        if (!autoLeadingBool && styleSheetData.contains("Leading"_L1)) {
            run.lineHeight = styleSheetData.value("Leading"_L1).toDouble() * vScale;
        }
        // With auto leading, lineHeight stays -1 and the renderer uses
        // the paragraph's auto-leading ratio times the font size, as
        // Photoshop does, independent of the fallback font's metrics.
        run.autoLeading = paraProps.autoLeadingRatio > 0 ? paraProps.autoLeadingRatio : 1.2;

        // List item of the run's paragraph
        if (!listParas.isEmpty()) {
            const auto it = std::upper_bound(textParagraphStarts.cbegin(), textParagraphStarts.cend(), start);
            const int paragraphIndex = int(it - textParagraphStarts.cbegin()) - 1;
            if (paragraphIndex >= 0 && paragraphIndex < listParas.size()
                && listParas.at(paragraphIndex).level >= 0) {
                const auto &lp = listParas.at(paragraphIndex);
                run.listLevel = lp.level;
                run.listId = lp.id;
                run.listParentId = lp.parentId;
                run.listBullet = lp.bullet;
                run.listGap = listMarkerGap * hScale;
                if (start == textParagraphStarts.at(paragraphIndex))
                    run.listMarker = lp.marker;
                if (lp.bullet) {
                    // Photoshop draws bullets in Times New Roman
                    run.listMarkerFont = QPsdFontMapper::instance()->resolveFont("TimesNewRomanPSMT"_L1, s_currentPsdPath);
                    run.listMarkerFont.setPointSizeF(run.font.pointSizeF());
                } else {
                    run.listMarkerFont = run.font;
                }
            }
        }

        const int runLength = piece.length;
        // replace 0x03 (ETX) to newline for Shift+Enter in Photoshop
        // https://community.adobe.com/t5/photoshop-ecosystem-discussions/replacing-quot-shift-enter-quot-aka-etx-aka-lt-0x03-gt-aka-end-of-transmission-character-within-text/td-p/12517124
        run.text = text.mid(start, runLength).replace('\x03'_L1, '\n'_L1);
        start += runLength;

        // Set alignment and paragraph properties
        run.alignment = paraProps.alignment;
        run.justifyAll = paraProps.justifyAll;
        run.lastLineAlignment = paraProps.lastLineAlignment;
        run.maxWordSpacing = paraProps.maxWordSpacing;
        run.firstLineIndent = paraProps.firstLineIndent;
        run.startIndent = paraProps.startIndent;
        run.endIndent = paraProps.endIndent;
        run.spaceBefore = paraProps.spaceBefore;
        run.spaceAfter = paraProps.spaceAfter;

        // Parse vertical alignment from StyleRunAlignment
        if (styleSheetData.contains("StyleRunAlignment"_L1)) {
            // https://documentation.help/Illustrator-CS6/pe_StyleRunAlignmentType.html
            const auto styleRunAlignment = styleSheetData.value("StyleRunAlignment"_L1).toInteger();
            // Qt doesn't support icf
            // https://learn.microsoft.com/en-us/typography/opentype/spec/baselinetags#icfbox
            switch (styleRunAlignment) {
            case 0: // bottom
                run.alignment |= Qt::AlignBottom;
                break;
            case 1: // icf bottom
                run.alignment |= Qt::AlignBottom;
                break;
            case 2: // roman baseline
                run.alignment |= Qt::AlignBottom;
                break;
            case 3: // center
                run.alignment |= Qt::AlignVCenter;
                break;
            case 4: // icf top
                run.alignment |= Qt::AlignTop;
                break;
            case 5: // top
                run.alignment |= Qt::AlignTop;
                break;
            default:
                qWarning() << "Unknown styleRunAlignment" << styleRunAlignment;
            }
        }
        d->runs.append(run);
    }

    if (d->runs.isEmpty() && !text.isEmpty()) {
        appendFallbackRun(text);
        d->runs.last().alignment = findParagraphProps(0).alignment | Qt::AlignVCenter;
        d->runs.last().justifyAll = findParagraphProps(0).justifyAll;
        d->runs.last().lastLineAlignment = findParagraphProps(0).lastLineAlignment;
        d->runs.last().maxWordSpacing = findParagraphProps(0).maxWordSpacing;
        d->runs.last().autoLeading = findParagraphProps(0).autoLeadingRatio;
    }

    if (d->runs.isEmpty())
        appendFallbackRun();

    if (d->runs.length() > 1) {
        // merge runs with the same font and color
        QList<Run> runs;
        Run previousRun;
        for (const auto &run : d->runs) {
            if (previousRun.text.isEmpty()) {
                previousRun = run;
                continue;
            }
            if (previousRun.font.toString() == run.font.toString() && previousRun.color == run.color && previousRun.alignment == run.alignment && previousRun.justifyAll == run.justifyAll
                && previousRun.lastLineAlignment == run.lastLineAlignment
                && previousRun.maxWordSpacing == run.maxWordSpacing
                && previousRun.lineHeight == run.lineHeight && previousRun.autoLeading == run.autoLeading
                && previousRun.fauxBold == run.fauxBold && previousRun.fauxItalic == run.fauxItalic
                && previousRun.underline == run.underline && previousRun.strikethrough == run.strikethrough
                && previousRun.fontCaps == run.fontCaps
                && previousRun.baselineShift == run.baselineShift
                && previousRun.horizontalScale == run.horizontalScale && previousRun.verticalScale == run.verticalScale
                && previousRun.firstLineIndent == run.firstLineIndent && previousRun.startIndent == run.startIndent
                && previousRun.endIndent == run.endIndent
                && previousRun.spaceBefore == run.spaceBefore && previousRun.spaceAfter == run.spaceAfter
                && run.listMarker.isEmpty() && previousRun.listLevel == run.listLevel
                && previousRun.listId == run.listId && previousRun.listParentId == run.listParentId
                && previousRun.listBullet == run.listBullet && previousRun.listGap == run.listGap
                && previousRun.listMarkerFont == run.listMarkerFont) {
                previousRun.text += run.text;
            } else {
                runs.append(previousRun);
                previousRun = run;
            }
        }
        if (!previousRun.text.isEmpty()) {
            runs.append(previousRun);
        }
        d->runs = runs;
    }

    d->bounds = tysh.bounds();

    const auto rendered = engineDict.value("Rendered"_L1).toMap();
    const auto shapes = rendered.value("Shapes"_L1).toMap();
    if (shapes.value("WritingDirection"_L1).toInteger() == 2)
        d->orientation = Qt::Vertical;
    const auto childrenArray = shapes.value("Children"_L1).toArray();
    if (!childrenArray.isEmpty()) {
        const auto child = childrenArray.at(0).toMap();
        const auto shapeType = child.value("ShapeType"_L1).toInteger();
        d->textType = shapeType == 1 ? TextType::ParagraphText : TextType::PointText;

        // Parse text frame from BoxBounds for ParagraphText
        if (d->textType == TextType::ParagraphText) {
            const auto cookie = child.value("Cookie"_L1).toMap();
            const auto photoshop = cookie.value("Photoshop"_L1).toMap();
            const auto boxBounds = photoshop.value("BoxBounds"_L1).toArray();
            if (boxBounds.size() == 4) {
                const auto left = boxBounds.at(0).toDouble();
                const auto top = boxBounds.at(1).toDouble();
                const auto right = boxBounds.at(2).toDouble();
                const auto bottom = boxBounds.at(3).toDouble();
                // Transform from local to document coordinates using the TySh transform
                const QPolygonF poly = transform.map(QPolygonF(QRectF(QPointF(left, top), QPointF(right, bottom))));
                const QRectF frame = poly.boundingRect().normalized();
                if (std::isfinite(frame.x()) && std::isfinite(frame.y())
                    && std::isfinite(frame.width()) && std::isfinite(frame.height()))
                    d->textFrame = frame;
            }
        }
    }
}

QPsdTextLayerItem::QPsdTextLayerItem()
    : QPsdAbstractLayerItem()
    , d(new Private)
{}

QPsdTextLayerItem::~QPsdTextLayerItem() = default;

QList<QPsdTextLayerItem::Run> QPsdTextLayerItem::runs() const
{
    return d->runs;
}

QRectF QPsdTextLayerItem::bounds() const {
    return d->bounds;
}

QPsdTextLayerItem::TextType QPsdTextLayerItem::textType() const {
    return d->textType;
}

QPsdTextWarp QPsdTextLayerItem::textWarp() const
{
    return d->textWarp;
}

bool QPsdTextLayerItem::isWarped() const {
    return d->warped;
}

bool QPsdTextLayerItem::isAntialiased() const {
    return d->antialiased;
}

QPsdTextLayerItem::AntiAliasMethod QPsdTextLayerItem::antiAliasMethod() const
{
    return d->antiAliasMethod;
}

bool QPsdTextLayerItem::fractionalWidths() const
{
    return d->fractionalWidths;
}

bool QPsdTextLayerItem::systemLayout() const
{
    return d->systemLayout;
}

Qt::Orientation QPsdTextLayerItem::orientation() const
{
    return d->orientation;
}

QPointF QPsdTextLayerItem::textOrigin() const {
    return d->textOrigin;
}

QTransform QPsdTextLayerItem::transform() const
{
    return d->transform;
}

qreal QPsdTextLayerItem::rotationAngle() const
{
    return qRadiansToDegrees(std::atan2(d->transform.m12(), d->transform.m11()));
}

QRectF QPsdTextLayerItem::textFrame() const {
    return d->textFrame;
}

QList<qsizetype> QPsdTextLayerItem::softLineBreaks() const
{
    return d->softLineBreaks;
}

QPainterPath QPsdTextLayerItem::textPath() const
{
    return d->textPath;
}

qreal QPsdTextLayerItem::textPathStart() const
{
    return d->textPathStart;
}

qreal QPsdTextLayerItem::textPathEnd() const
{
    return d->textPathEnd;
}

void QPsdTextLayerItem::setTextPath(const QPainterPath &path, qreal start, qreal end)
{
    d->textPath = path;
    d->textPathStart = start;
    d->textPathEnd = end;
}

QCborMap QPsdTextLayerItem::parseDocumentEngineData(const QByteArray &txt2)
{
    // The block is the body of a dictionary without the enclosing << >>
    // and may be followed by zero padding.
    QByteArray body = txt2;
    while (!body.isEmpty() && (body.back() == '\0' || QChar::fromLatin1(body.back()).isSpace()))
        body.chop(1);
    if (body.isEmpty())
        return {};
    QPsdEngineDataParser::ParseError error;
    const auto map = QPsdEngineDataParser::parseEngineData(QByteArrayLiteral("<<") + body + QByteArrayLiteral(">>"), &error);
    if (error)
        return {};
    return map;
}

int QPsdTextLayerItem::textFrameIndex(const QCborMap &documentEngineData, int textIndex)
{
    // Text object /1 /1 [textIndex] names its frames in its view (/1):
    // /0 is an array of << /0 frameIndex >>, indices into the text frame
    // set /0 /8 /0. The frames are not stored in TextIndex order.
    if (textIndex < 0)
        return -1;
    const auto textObjects = documentEngineData.value("1"_L1).toMap().value("1"_L1).toArray();
    if (textIndex >= textObjects.size())
        return -1;
    const auto frameRefs = textObjects.at(textIndex).toMap()
                               .value("1"_L1).toMap()
                               .value("0"_L1).toArray();
    if (frameRefs.isEmpty())
        return -1;
    const auto ref = frameRefs.at(0).toMap().value("0"_L1);
    if (!ref.isInteger())
        return -1;
    const qint64 frameIndex = ref.toInteger();
    const auto frames = documentEngineData.value("0"_L1).toMap()
                            .value("8"_L1).toMap()
                            .value("0"_L1).toArray();
    if (frameIndex < 0 || frameIndex >= frames.size())
        return -1;
    return int(frameIndex);
}

void QPsdTextLayerItem::setDocumentEngineData(const QCborMap &documentEngineData)
{
    // ResourceDict (/0) -> TextFrameSet (/8) -> frames (/0). A frame's /0
    // is its path: /1 /0 the control points (p0 c1 c2 p1 per cubic
    // segment, 8 numbers, in text space) and /2 the frame data: /0 type
    // (0 point, 1 box, 2 path) and /6 the text range in segment
    // parameters (segment index + t).
    const int frameIndex = textFrameIndex(documentEngineData, d->textIndex);
    if (frameIndex < 0)
        return;
    const auto frames = documentEngineData.value("0"_L1).toMap()
                            .value("8"_L1).toMap()
                            .value("0"_L1).toArray();
    const auto path = frames.at(frameIndex).toMap().value("0"_L1).toMap();
    const auto data = path.value("2"_L1).toMap();
    if (data.value("0"_L1).toInteger() != 2)
        return;
    const auto values = path.value("1"_L1).toMap().value("0"_L1).toArray();
    // The data is untrusted: bound the work a huge array would cause
    constexpr qsizetype maxSegments = 4096;
    const qsizetype segmentCount = values.size() / 8;
    if (segmentCount < 1 || segmentCount > maxSegments)
        return;

    QList<QPointF> points;
    points.reserve(segmentCount * 4);
    for (qsizetype i = 0; i < segmentCount * 8; i += 2) {
        const QPointF pt = d->transform.map(QPointF(values.at(i).toDouble(), values.at(i + 1).toDouble()));
        if (!qIsFinite(pt.x()) || !qIsFinite(pt.y()))
            return;
        points.append(pt);
    }

    QPainterPath painterPath(points.at(0));
    QList<qreal> segmentLengths;
    for (qsizetype s = 0; s < segmentCount; ++s) {
        const auto *p = points.constData() + s * 4;
        if (s > 0 && p[0] != painterPath.currentPosition())
            painterPath.lineTo(p[0]);
        painterPath.cubicTo(p[1], p[2], p[3]);
        segmentLengths.append(partialCubicLength(p[0], p[1], p[2], p[3], 1));
    }

    // Distance along the path at the segment parameter u; joins between
    // segments that do not meet count as well
    auto lengthAt = [&](qreal u) -> qreal {
        u = qBound<qreal>(0, u, segmentCount);
        qreal length = 0;
        qsizetype s = 0;
        for (; s < segmentCount && u >= s + 1; ++s) {
            length += segmentLengths.at(s);
            if (s + 1 < segmentCount)
                length += QLineF(points.at(s * 4 + 3), points.at(s * 4 + 4)).length();
        }
        if (s < segmentCount) {
            const auto *p = points.constData() + s * 4;
            length += partialCubicLength(p[0], p[1], p[2], p[3], u - s);
        }
        return length;
    };

    qreal start = 0;
    qreal end = painterPath.length();
    const auto range = data.value("6"_L1).toArray();
    if (range.size() >= 2) {
        const qreal from = range.at(0).toDouble();
        const qreal to = range.at(1).toDouble();
        if (qIsFinite(from) && qIsFinite(to) && from >= 0 && to > from) {
            start = lengthAt(from);
            end = lengthAt(to);
        }
    }
    setTextPath(painterPath, start, end);
}

void QPsdTextLayerItem::setRuns(const QList<Run> &runs)
{
    d->runs = runs;
    d->softLineBreaks.clear();
}

void QPsdTextLayerItem::setBounds(const QRectF &bounds)
{
    d->bounds = bounds;
}

void QPsdTextLayerItem::setTextType(TextType type)
{
    d->textType = type;
}

void QPsdTextLayerItem::setTransform(const QTransform &transform)
{
    d->applyTransform(transform);
}

void QPsdTextLayerItem::setTextOrigin(const QPointF &origin)
{
    d->textOrigin = origin;
}

void QPsdTextLayerItem::setTextFrame(const QRectF &frame)
{
    d->textFrame = frame;
}

void QPsdTextLayerItem::setCurrentPsdPath(const QString &path)
{
    s_currentPsdPath = path;
}

QString QPsdTextLayerItem::currentPsdPath()
{
    return s_currentPsdPath;
}

QT_END_NAMESPACE
