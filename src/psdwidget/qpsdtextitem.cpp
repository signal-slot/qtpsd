// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include "qpsdtextitem.h"
#include "qpsdcustomblend_p.h"

#include <QtCore/QHash>
#include <QtCore/QtEndian>
#include <QtCore/qmath.h>
#include <algorithm>
#include <array>
#include <memory>
#include <QtGui/QFontInfo>
#include <QtGui/QGlyphRun>
#include <QtGui/QGuiApplication>
#include <QtPsdGui/qpsdlistmarker.h>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QRawFont>
#include <QtGui/QScreen>
#include <QtGui/QTextLayout>
#include <QtGui/QWindow>

QT_BEGIN_NAMESPACE

namespace {
// Glyphs of the substitute fonts may reach past the layer bounds Photoshop
// measured; the offscreen pass for layer effects keeps this much room
constexpr int TextOverflowMargin = 16;

// Justified lines: Qt spreads all of the missing width over the word gaps of
// a justified line and never stretches the last line of a paragraph.
// Photoshop widens the word gaps only within the paragraph's word spacing
// limit and otherwise spreads the width between all glyphs
// (QPsdTextLayerItem::justifiedSpacing()), and stretches the last line too
// for justification 6. Rebuild line `index` of `layout` (its characters minus
// trailing blanks) that way to `lineWidth`. The result is positioned like the
// line it replaces; the caller draws it. nullptr when there is nothing to
// stretch.
//
// The stretched line keeps the glyphs of the natural one: Photoshop spreads
// glyphs, not characters, and keeps the ligatures of the run (the "fi" of
// "justified" in psd-zoo text/justify_all and text/align_justify stays one
// glyph on the stretched first line). Qt turns standard ligatures off as soon
// as letter spacing is set, so they are requested explicitly, and the width
// is spread over the gaps between the natural line's glyphs.
std::unique_ptr<QTextLayout> justifiedLine(const QTextLayout &layout,
                                           const QList<QTextLayout::FormatRange> &formats,
                                           int index, qreal lineWidth, qreal maxWordSpacing)
{
    const QTextLine source = layout.lineAt(index);
    const QString text = layout.text();
    int start = source.textStart();
    int end = start + source.textLength();
    while (end > start && text.at(end - 1).isSpace())
        --end;
    if (end - start < 2)
        return nullptr;

    const QString sub = text.mid(start, end - start);
    auto formatAt = [&](int pos) {
        for (const auto &f : formats) {
            if (pos >= f.start && pos < f.start + f.length)
                return f.format;
        }
        return QTextCharFormat();
    };

    // Natural advance of the spaces
    qreal spaceWidth = 0;
    for (int i = 0; i < sub.size(); ++i) {
        if (sub.at(i).isSpace())
            spaceWidth += QFontMetricsF(formatAt(start + i).font()).horizontalAdvance(sub.at(i));
    }

    // Ligatures as in the natural line (HarfBuzz's defaults), unless the
    // font states them itself
    QFont baseFont = layout.font();
    for (const auto tag : { QFont::Tag("liga"), QFont::Tag("clig") }) {
        if (!baseFont.isFeatureSet(tag))
            baseFont.setFeature(tag, 1);
    }

    auto build = [&](const QPsdTextLayerItem::JustifiedSpacing &spacing) {
        auto out = std::make_unique<QTextLayout>(sub, baseFont);
        QTextOption option;
        option.setWrapMode(QTextOption::NoWrap);
        out->setTextOption(option);
        // Consecutive characters with the same format share a range, so
        // shaping (kerning) only breaks at the spaces. Letter spacing is
        // added after every glyph; after the last one it is outside the line.
        QList<QTextLayout::FormatRange> ranges;
        for (int i = 0; i < sub.size(); ++i) {
            QTextCharFormat format = formatAt(start + i);
            // Per run: a run that does not state liga/clig itself keeps its
            // ligatures when stretched (Qt drops them under letter spacing);
            // a run that states them (Ligatures false in the engine data,
            // unmeasured against Photoshop) is left alone.
            QFont runFont = format.font();
            bool forced = false;
            for (const auto tag : { QFont::Tag("liga"), QFont::Tag("clig") }) {
                if (!runFont.isFeatureSet(tag)) {
                    runFont.setFeature(tag, 1);
                    forced = true;
                }
            }
            if (forced)
                format.setFont(runFont);
            if (spacing.letterSpacing > 0) {
                format.setFontLetterSpacingType(QFont::AbsoluteSpacing);
                format.setFontLetterSpacing(spacing.letterSpacing);
            }
            if (spacing.wordSpacing > 0 && sub.at(i).isSpace())
                format.setFontWordSpacing(spacing.wordSpacing * QFontMetricsF(format.font()).horizontalAdvance(sub.at(i)));
            if (!ranges.isEmpty() && ranges.last().format == format) {
                ++ranges.last().length;
                continue;
            }
            QTextLayout::FormatRange r;
            r.start = i;
            r.length = 1;
            r.format = format;
            ranges.append(r);
        }
        out->setFormats(ranges);
        out->beginLayout();
        QTextLine line = out->createLine();
        line.setLineWidth(1e6);
        out->endLayout();
        return out;
    };

    auto natural = build({});
    // Gaps between the glyphs of the natural line (a ligature is one glyph)
    qsizetype glyphs = 0;
    for (const auto &run : natural->lineAt(0).glyphRuns())
        glyphs += run.glyphIndexes().size();
    const int gaps = int(glyphs) - 1;
    const qreal extra = lineWidth - natural->lineAt(0).naturalTextWidth();
    const auto spacing = QPsdTextLayerItem::justifiedSpacing(extra, spaceWidth, gaps, maxWordSpacing);
    if (spacing.wordSpacing <= 0 && spacing.letterSpacing <= 0)
        return nullptr;
    auto out = build(spacing);
    out->lineAt(0).setPosition(source.position());
    return out;
}

// Horizontal alignment of a line that is the last of its paragraph, as all
// lines of point text and of type on a path are: a justified paragraph
// aligns it by its last-line alignment.
Qt::Alignment lastLineAlignment(Qt::Alignment alignment, Qt::Alignment lastLine)
{
    auto align = static_cast<Qt::Alignment>(alignment & Qt::AlignHorizontal_Mask);
    if (align == Qt::AlignJustify) {
        align = static_cast<Qt::Alignment>(lastLine & Qt::AlignHorizontal_Mask);
        if (align != Qt::AlignRight && align != Qt::AlignHCenter)
            align = Qt::AlignLeft;
    }
    return align;
}

// Photoshop puts the first baseline of paragraph (box) text one ascent below
// the frame top, where the ascent is the height of the "d" glyph (as in
// Adobe's "Ascent" first-baseline offset): ascenders touch the top edge of
// the box. The glyph outline is used rather than the vertical metrics of the
// font file, which differ between versions of the same font (and from the
// file Photoshop used). Returns that height in pixels, or -1 when the font
// has no "d".
qreal ascenderHeight(const QFont &font)
{
    QRawFont raw = QRawFont::fromFont(font);
    if (!raw.isValid() || raw.unitsPerEm() <= 0)
        return -1;
    const QList<quint32> glyphs = raw.glyphIndexesForString(QStringLiteral("d"));
    if (glyphs.size() != 1 || glyphs.first() == 0)
        return -1;
    // Measured at one unit per pixel, so grid fitting does not round it
    const qreal pixelSize = raw.pixelSize();
    raw.setPixelSize(raw.unitsPerEm());
    const qreal height = -raw.boundingRect(glyphs.first()).top() * pixelSize / raw.unitsPerEm();
    return height > 0 ? height : -1;
}

// Whether the OpenType feature `tag` of `font` substitutes any glyph of
// `sample`, i.e. the font really has that feature for these characters.
bool featureSubstitutesGlyphs(const QFont &font, QFont::Tag tag, const QString &sample)
{
    auto glyphs = [&sample](const QFont &f) {
        QTextLayout layout(sample, f);
        layout.beginLayout();
        layout.createLine();
        layout.endLayout();
        QList<quint32> indexes;
        for (const auto &run : layout.glyphRuns())
            indexes += run.glyphIndexes();
        return indexes;
    };
    QFont withFeature = font;
    withFeature.setFeature(tag, 1);
    return glyphs(font) != glyphs(withFeature);
}

// Colour bitmap fonts (CBDT/CBLC without outlines, e.g. Noto Color Emoji)
// hold their glyphs as fixed-size strikes, which Qt's FreeType engine scales
// to the requested pixel size. Qt divides by the strike's line height
// (ascender + descender, 128 px for Noto Color Emoji's 109 ppem strike)
// instead of its ppem, so the glyphs, their advances and their ascent come
// out about 0.85 times too small. Photoshop sets colour emoji at the run's
// font size as the em, like any other font. Returns the factor to multiply
// the font size by so that Qt's glyph advances match the font's own hmtx
// advances at that em, i.e. 1 for fonts Qt already scales correctly.
//
// What this rests on (psd-zoo text/emoji, 36 px; reproduced at b98c2d04 with
// scripts/measure_text_glyphs.py emoji, which reads the layer's own pixels
// and the font's hmtx; Noto Color Emoji, unitsPerEm 2048):
//   - the font's hmtx advance of the emoji and of its space is 2550/2048 em
//     (1.2451 em, 44.82 px at 36 px; read from the font file);
//   - the four emoji in the layer's pixels are 39, 41, 40 and 40 px wide and
//     their ink centres 53.13, 52.91 and 53.51 px apart (mean 53.18); the
//     space is Roboto's (8.93 px), so the advance in Photoshop's pixels is
//     53.18 - 8.93 = 44.25 px = 1.229 em. That is 1.3 % under the hmtx
//     advance (1.2451 em), more than the measure's own noise (the ink of
//     each emoji sits a little differently in its advance) can say apart
//     from it; Qt's unscaled advance (109/128 of it, 1.0603 em) is 14 % under
//     and is clearly not it. So the scale is right to about 1.5 %; the
//     precise advance Photoshop used is not known from this one file.
// One face (Noto Color Emoji, the CBDT strike) and one size (36 px) only: a
// second size, or Apple Color Emoji / Segoe UI Emoji, would be needed to
// say whether Photoshop's em is the font size for every colour font. That
// is unverified. (c1b2f2b2)
qreal colorBitmapEmScale(const QFont &font)
{
    thread_local QHash<QString, qreal> cache;
    const QString key = font.key();
    if (const auto it = cache.constFind(key); it != cache.constEnd())
        return it.value();

    auto compute = [&font]() -> qreal {
        const QRawFont raw = QRawFont::fromFont(font);
        if (!raw.isValid() || raw.pixelSize() <= 0)
            return 1;
        // Only fonts whose glyphs are CBDT bitmaps (the large tables of other
        // fonts are never copied: their CBLC is absent)
        if (raw.fontTable("CBLC").isEmpty())
            return 1;
        if (!raw.fontTable("glyf").isEmpty() || !raw.fontTable("CFF ").isEmpty()
            || !raw.fontTable("CFF2").isEmpty())
            return 1;
        // QRawFont::unitsPerEm() is the strike's ppem for bitmap-only
        // fonts; hmtx is in the units of the head table
        const QByteArray head = raw.fontTable("head");
        const QByteArray hhea = raw.fontTable("hhea");
        const QByteArray hmtx = raw.fontTable("hmtx");
        if (head.size() < 20 || hhea.size() < 36)
            return 1;
        const qreal unitsPerEm = qFromBigEndian<quint16>(
                reinterpret_cast<const uchar *>(head.constData()) + 18);
        if (unitsPerEm <= 0)
            return 1;
        const auto *hheaData = reinterpret_cast<const uchar *>(hhea.constData());
        const quint32 numberOfHMetrics = qFromBigEndian<quint16>(hheaData + 34);
        const quint32 count = std::min<quint32>({ numberOfHMetrics, quint32(hmtx.size() / 4), 64u });
        QList<quint32> glyphs;
        QList<qreal> designAdvances;
        const auto *hmtxData = reinterpret_cast<const uchar *>(hmtx.constData());
        for (quint32 g = 1; g < count; ++g) {
            const quint16 advance = qFromBigEndian<quint16>(hmtxData + 4 * g);
            if (advance > 0) {
                glyphs.append(g);
                designAdvances.append(advance * raw.pixelSize() / unitsPerEm);
            }
        }
        const QList<QPointF> advances = raw.advancesForGlyphIndexes(glyphs);
        QList<qreal> ratios;
        for (qsizetype i = 0; i < glyphs.size() && i < advances.size(); ++i) {
            if (advances.at(i).x() > 0)
                ratios.append(designAdvances.at(i) / advances.at(i).x());
        }
        if (ratios.isEmpty())
            return 1;
        std::sort(ratios.begin(), ratios.end());
        const qreal ratio = ratios.at(ratios.size() / 2);
        // Within rounding of the advances: already at the em
        return qAbs(ratio - 1) < 0.01 ? 1 : ratio;
    };
    const qreal scale = compute();
    cache.insert(key, scale);
    return scale;
}

// The advance of the bullets Photoshop takes from Times New Roman, as a
// fraction of the em (its hmtx: 717 and 726 of 2048 units; the same in the
// metric-compatible Liberation Serif). 0 for other characters.
qreal timesNewRomanBulletAdvance(QChar bullet)
{
    switch (bullet.unicode()) {
    case 0x2022:
        return 717.0 / 2048.0;
    case 0x25AA:
    case 0x25E6:
        return 726.0 / 2048.0;
    default:
        return 0;
    }
}

// Photoshop's small cap size when the font has no small caps of its own
// (Type preferences, "Small Cap Size" 70%)
constexpr qreal SyntheticSmallCapRatio = 0.7;


// Photoshop's faux bold synthetically emboldens the base face by dilating
// its glyph outlines; it does not switch to a real bold face. The stroke
// width is a fit of the ink of the drawn text to the Photoshop Image Data of
// psd-zoo text/faux_bold.psd, blended with the text gamma
// (blendTextWithGamma), not a measured dilation:
//   - Reproduced from Photoshop's own pixels (scripts/measure_text_glyphs.py
//     fauxbold, at b98c2d04; the layer pixels of text/faux_bold.psd, 30 px
//     Roboto Regular, against the same glyphs without faux bold in
//     text/faux_italic.psd): the stem of the l grows by 1.019 px (1/29.4 em)
//     and its height by 0.491 px, i.e. Photoshop thickens twice as much
//     sideways as up, and the four glyphs F a u x carry 1.370 times the ink.
//     An isotropic stroke of 1/36 em (0.833 px at 30 px) is the one width
//     that keeps the ink, not what either direction grows by.
//   - The earlier claim that the ink lands within 1 % (faux_bold.psd) and
//     3.5 % (bold.psd, 36 px) of the Image Data's, and that the real bold
//     face is 24 % over, is not reproduced. tst_fauxbold (run at b98c2d04)
//     counts the pixels darker than 160 in the rendering and in the Image
//     Data: 1192 against 1102 for faux_bold.psd (+8.2 %), 1139 against 1127
//     for bold.psd (+1.1 %). The 24 % belongs to a rendering that no longer
//     exists (the real bold face is not drawn for faux bold any more), so it
//     cannot be run again; the other two were a different ink measure that
//     was not named.
//   - bold.psd (36 px) is Roboto Bold with faux bold. (The claim that the
//     corpus has no 36 px Roboto Bold without it was wrong: text/drop_shadow
//     .psd is 36 px Roboto Bold, Crisp, "Shadow", and shares the o and the d
//     with "Bold"; see below.)
// So: the factor's value is UNVERIFIED as a dilation (the sideways growth is
// 1/29 em, the vertical 1/61 em); it is kept because the ink fit holds.
// Measured again at 8eecbdd0 (sub-pixel ink edges of the rows 3..12 above the
// baseline, the layers' own pixels, each glyph against its whole-pixel or
// half-pixel origin, see FauxBoldAdvanceFactor): at 36 px the o and the d of
// bold.psd are 1.26 and 1.10 px wider than those of drop_shadow.psd and carry
// 1.21 and 1.20 times their ink; at 30 px the l of faux_bold.psd is 1.00 px
// wider than the plain Roboto Regular l (2.735 px -> 3.74 px). Against the
// em that is 1/29 to 1/36 em at 36 px and 1/30 em at 30 px, not one factor;
// 1/36 em is kept. At 30 px it leaves QPsdView's glyphs 0.1 to 0.4 px
// narrower and their ink 2 to 9 % lighter than Photoshop's.
constexpr qreal FauxBoldStrokeFactor = 1.0 / 36.0;
// Photoshop's faux bold grows the glyph to the right and downwards only: the
// emboldened glyph keeps the left edge and the top of the plain one, and
// grows half as much vertically as sideways. Measured at 8eecbdd0 from
// Photoshop's pixels alone: against the plain 36 px Roboto Bold of
// text/drop_shadow.psd (each glyph relative to its origin on the whole-pixel
// grid of 36 px Crisp text), the faux bold o and d of text/bold.psd have
// their left edges 0.12 and 0.10 px further left, their right edges 1.14 and
// 1.00 px further right, their tops 0.01 and 0.00 px lower and their bottoms
// 0.44 and 0.48 px lower. At 30 px (text/faux_bold.psd, Roboto Regular, no
// plain twin in psd-zoo) the same shows against the outlines of Roboto 2.138
// drawn by QPsdView: the flat tops of F, B, l, d lie 0.00 to 0.06 px below
// the plain glyph's top, the flat bottoms of F, x, B, l 0.39 to 0.47 px below
// the baseline (half the stroke, 0.42 px) and the left edges of F and B
// within 0.1 px of the plain glyph's. So the outlines are dilated with an
// ellipse half as tall as it is wide (FauxBoldVerticalGrowth) and moved right
// by half the stroke and down by half the vertical growth. Other faces and
// sizes are UNVERIFIED: psd-zoo has faux bold in these two files only.
constexpr qreal FauxBoldVerticalGrowth = 0.5;
// It also widens every advance by 0.0267 em, and the glyphs are then put on
// the glyph grid like any other (glyphPositionGrid()). Measured at 8eecbdd0:
// the origins of B, o, l, d of text/bold.psd (36 px, Crisp: whole pixels),
// the coverage-weighted centre of each glyph less its centre in QPsdView's
// drawing, are 50.07, 74.03, 94.99, 105.95: whole pixels to 0.07 px, where
// the font's advances plus 0.9 px per glyph would give 50, 73.87, 94.73,
// 105.58 unsnapped. Of text/faux_bold.psd (30 px, Crisp: half pixels) every
// glyph lands on the half pixel Photoshop puts it on for an extra advance
// between 0.799 and 0.812 px (0.02663 to 0.02707 em) only (the B after the
// space needs 0.799, the l 0.812), at 36 px for one between 0.875 and 1.085
// px; 0.025 em (0.75 px) puts the B, o, l and d of faux_bold.psd half a pixel
// left, 1/36 em the l half a pixel right. 0.0267 em is also what
// scripts/measure_text_glyphs.py fauxbold measures (b98c2d04: 0.80 px per
// glyph against the same glyphs without faux bold in text/faux_italic.psd,
// no grid involved).
constexpr qreal FauxBoldAdvanceFactor = 0.0267;

// Photoshop's "Strong" anti-aliasing dilates the glyph outlines as well,
// without touching the advances; Crisp and Smooth draw the plain outlines,
// and so does Sharp from 24 px up (SharpSmallTextStroke for below).
// Reproduced at b98c2d04 with scripts/measure_text_glyphs.py stroke, from
// the layers' own pixels (no Image Data, no gamma): half way up the
// x-height of the 36 px Roboto Regular of text/anti_alias_strong.psd the
// left stem of the r and of the n covers 3.502 px of a row, and the left
// stem of the m and of the h of text/anti_alias_smooth.psd 3.251 px: the
// dilation is +0.251 px in both pairs (the earlier +0.245 on 47 samples
// could not be re-run: its script was not committed). A centred stroke of a
// quarter pixel reproduces that width.
// psd-zoo has Strong text at that one size only (the file above; no other
// file has the Strong method); the dilation is taken as a fixed amount of
// document pixels, like the anti-aliasing it belongs to, not as a fraction
// of the em like faux bold. Whether Photoshop scales it with the size is
// UNVERIFIED: a psd-zoo file with Strong text at another size (12 px and
// 72 px would do) would show it. The "edges move out on both sides alike"
// and "positions do not drift" were not re-measured.
constexpr qreal StrongAntiAliasStroke = 0.25;

// Photoshop's "Sharp" anti-aliasing dilates small text too, by less: a
// centred stroke of 0.08 px below 24 px, nothing from 24 px up. Measured
// on the Sharp layers of psd-zoo (all Roboto, upright): the seven at 18 and
// 20 px, fourteen of the fifteen at 24 px (all lists; not
// list_bullet_with_effect, whose stroke effect is drawn with the layer)
// and text/anti_alias_sharp at 36 px (the 32 and 40 px ones carry effects
// or sit on an artboard and were left out), each layer's own alpha against
// QPsdView's drawing of that layer alone (composite fallbacks off), on the
// base of this rule (4b0c18a0):
//   - the ink: Photoshop's layer carries 7.5 to 7.7 % more at 18 px
//     (list_bullet_paragraph_box, list_numbered_paragraph_box), 5.3 to 7.2 %
//     at 20 px (list_bullet_three_tiers, list_mixed_with_plain, list_nested,
//     list_numbered_long, list_numbered_nested_alpha), -1.3 to +1.4 % at
//     24 px and -1.0 % at 36 px. 436 pixels at 18 px and 625 at 20 px have
//     ink in Photoshop's layer (every one of them the lowest level, 17) and
//     none in ours; 17 at 24 px, none at 36 px.
//   - the stems: the runs of ink along a row (vertical stems) or a column
//     (horizontal bars) that are solid somewhere and at most 3.5 px wide,
//     paired one to one, are 0.139 / 0.167 px wider in Photoshop's at
//     18 px (rows / columns, 1333 / 359 runs), 0.118 / 0.150 at 20 px
//     (2112 / 868), -0.029 / -0.014 at 24 px (3693 / 2219) and -0.058 /
//     -0.047 at 36 px (99 / 73). Both edges move out, by about the same
//     (median low edge -0.078 and -0.063, high edge +0.067 and +0.055 px
//     at 18 and 20 px), in both directions, for runs of every width (1.5 to
//     3.25 px): a dilation, not a rounding of the stems to whole pixels.
//   - not hinting, not the grid: Photoshop's edges are no nearer to a pixel
//     boundary than ours or than chance (14 to 20 % of them within 0.1 px
//     of one, uniform 20 %), and the glyph grid (glyphPositionGrid(), a
//     quarter pixel at 18 and 20 px) moves glyphs, it does not widen them.
//     Photoshop's Sharp coverage takes 16 levels (multiples of 17) at
//     every size, 24 and 36 px included, so the levels alone do not make the
//     gap either.
// Swept on the seven layers, Photoshop's ink over ours and the strict score
// of the layer's alpha (the metric of measure_qpsdview_similarity.sh, black
// on white) for a centred stroke of 0 / 0.08 / 0.10 / 0.12 px:
//   18 px  1.075-1.077 / 1.021 / 1.008 / 0.995-0.996   strict 94.0-94.3 /
//          97.0-97.1 / 97.1 / 97.4
//   20 px  1.053-1.072 / 1.001-1.020 / 0.989-1.008 / 0.978-0.997   strict
//          94.3-95.9 / 96.4-98.3 / 96.4-98.4 / 96.2-98.4
// 18 px would take 0.12, 20 px 0.08. On the whole document against the
// Image Data (measure_qpsdview_similarity.sh --no-composite, strict /
// tolerant score), 0.08 raises the strict score of all seven files (by 0.80
// to 2.35) and the tolerant one of all seven (by 0.07 to 1.54); 0.10 raises
// the strict score by 0.36 to 2.34 but costs list_bullet_three_tiers,
// list_mixed_with_plain and list_numbered_nested_alpha 0.11 to 0.26 of the
// tolerant one, which their edges, now darker than Photoshop's, lose. So
// 0.08: it leaves the 18 px ink 2.1 % and the 20 px ink 0.1 to 2.0 % under
// Photoshop's, the stems 0.057 / 0.071 px (rows / columns, 18 px) and 0.032
// / 0.055 px (20 px) narrower than Photoshop's, the edges within 0.05 px
// (median). Whether the stroke grows further below 18 px or ends somewhere
// between 20 and 24 px is UNVERIFIED: psd-zoo has no Sharp text at 21 to
// 23 px or below 18 px (the limit at 24 px is the glyph grid's, a choice),
// and none in another face than Roboto.
constexpr qreal SharpSmallTextStroke = 0.08;
constexpr qreal SharpSmallTextBelow = 24;

// Photoshop faux italic: shear regular glyphs by 10 degrees. Reproduced at
// b98c2d04 with scripts/measure_text_glyphs.py shear, from the layers' own
// pixels: the capital I of Roboto Regular is a plain bar, and the centre of
// its ink moves right by 0.17646 px per pixel of height over the baseline in
// text/italic (36 px, 24 rows, residual 0.031 px) and by 0.17565 in
// text/faux_italic (30 px, 20 rows, residual 0.022 px): tan(10.01 degrees)
// and tan(9.96 degrees); tan(10 degrees) is 0.17633, tan(12 degrees) 0.2126.
// The slope of a bar over 20-24 rows is good to about 0.001, so 10 degrees
// holds to a few hundredths of a degree and 12 does not. (The derivation
// this replaces, +0.037 against a render sheared by tan(12 degrees), was of
// the rendering at 9a57946e and gives the same 0.176.) Only Roboto Regular
// at 30 and 36 px has faux italic in psd-zoo.
constexpr qreal FauxItalicShear = -0.17633; // tan(10°)

// What Photoshop does to the glyphs of a run besides placing them: the
// dilation of the "Strong" anti-aliasing method and of faux bold, the wider
// advances of faux bold and the shear of faux italic. This is the one place
// that decides them; every path that puts text ink down (point text, upright,
// rotated and vertical, type on a path, paragraph text, list markers, runs
// with underline or strike-out, runs that fall back to another face) draws
// through it (appendGlyphInk(), fillGlyphInk()).
//
// Only outlines are dilated. A colour bitmap glyph (emoji) has none and is
// drawn as it is: psd-zoo has colour emoji with the Crisp method and without
// faux bold only (text/emoji), so what Photoshop does to them under Strong
// or faux bold is not known and nothing is made up for it.
struct GlyphStyle {
    QPsdTextLayerItem::AntiAliasMethod method = QPsdTextLayerItem::AntiAliasMethod::Other;
    bool fauxBold = false;
    bool fauxItalic = false;

    // The style of a run of the layer drawn with `method`. `outlineFont`:
    // the run's font has outlines; a run set in a colour bitmap font takes
    // no faux bold (neither the dilation nor the advances, see above).
    static GlyphStyle forRun(QPsdTextLayerItem::AntiAliasMethod method, bool fauxBold,
                             bool fauxItalic, bool outlineFont)
    {
        GlyphStyle style;
        style.method = method;
        style.fauxBold = fauxBold && outlineFont;
        style.fauxItalic = fauxItalic;
        return style;
    }

    // Whether the outlines are dilated at all
    bool dilates() const
    {
        return fauxBold || method == QPsdTextLayerItem::AntiAliasMethod::Strong;
    }
    // The width in pixels of the stroke faux bold dilates the outlines of
    // glyphs set at `em` pixels with, sideways (FauxBoldStrokeFactor; it
    // grows them half as much vertically, see dilatedGlyphs())
    qreal fauxBoldStroke(qreal em) const
    {
        return fauxBold ? em * FauxBoldStrokeFactor : 0;
    }
    // The width in pixels of the centred stroke the anti-aliasing method
    // dilates the outlines of glyphs set at `em` pixels with, on top of faux
    // bold: StrongAntiAliasStroke for Strong, SharpSmallTextStroke for Sharp
    // below SharpSmallTextBelow. dilates() does not count the Sharp one: the
    // text it leaves to QPainter (rotated and vertical point text) is not
    // dilated for it, as nothing about those was measured.
    qreal antiAliasStroke(qreal em) const
    {
        switch (method) {
        case QPsdTextLayerItem::AntiAliasMethod::Strong:
            return StrongAntiAliasStroke;
        case QPsdTextLayerItem::AntiAliasMethod::Sharp:
            return em < SharpSmallTextBelow ? SharpSmallTextStroke : 0;
        default:
            return 0;
        }
    }
    // What faux bold adds to every advance of glyphs set at `em` pixels
    // (FauxBoldAdvanceFactor); Strong leaves the advances alone
    qreal extraAdvance(qreal em) const
    {
        return fauxBold ? em * FauxBoldAdvanceFactor : 0;
    }
    // Shears what `p` draws next for faux italic, about the baseline y = 0
    // (or `baseline`) of its coordinates
    void shear(QPainter *p, qreal baseline = 0) const
    {
        if (!fauxItalic)
            return;
        p->translate(0, baseline);
        p->shear(FauxItalicShear, 0);
        p->translate(0, -baseline);
    }
};

// `outlines` dilated by a centred stroke of `strokeWidth` pixels, the way
// Photoshop dilates Strong outlines (strokeWidth 0: the plain outlines); see
// dilatedGlyphs() for faux bold
QPainterPath dilatedOutlines(const QPainterPath &outlines, qreal strokeWidth)
{
    if (strokeWidth <= 0 || outlines.isEmpty())
        return outlines;
    QPainterPathStroker stroker;
    stroker.setWidth(strokeWidth);
    stroker.setJoinStyle(Qt::RoundJoin);
    return stroker.createStroke(outlines).united(outlines);
}

// The outlines of glyphs set at `em` pixels as `style` dilates them. Faux
// bold: dilated by an ellipse FauxBoldVerticalGrowth times as tall as it is
// wide (fauxBoldStroke()), then moved right and down by half of what it grew
// by, so that the glyph keeps the left edge and the top of its plain
// outlines (see FauxBoldVerticalGrowth). Strong: a centred stroke on top of
// that, and small Sharp text likewise (SharpSmallTextStroke). (Faux bold
// under Strong or Sharp is not in psd-zoo: UNVERIFIED.)
QPainterPath dilatedGlyphs(const QPainterPath &outlines, const GlyphStyle &style, qreal em)
{
    QPainterPath path = outlines;
    if (const qreal w = style.fauxBoldStroke(em); w > 0 && !path.isEmpty()) {
        const QTransform tall = QTransform::fromScale(1, 1 / FauxBoldVerticalGrowth);
        const QTransform back = QTransform::fromScale(1, FauxBoldVerticalGrowth);
        path = back.map(dilatedOutlines(tall.map(path), w))
                       .translated(w / 2, w * FauxBoldVerticalGrowth / 2);
    }
    return dilatedOutlines(path, style.antiAliasStroke(em));
}

// Glyph placement. Photoshop advances along the line by the fonts'
// fractional advances ("Fractional Widths", the engine data's
// UseFractionalGlyphWidths, on by default) and rasterizes each glyph's
// outline at its fractional position or on a grid of its own
// (glyphPositionGrid()). QPainter::drawText() can do neither: its glyph
// cache holds a glyph at four horizontal sub-pixel positions only, so every
// glyph lands up to a quarter pixel left of where it is asked to be, and at
// whole pixels vertically. The text is therefore filled from its glyph
// outlines, which QPainter rasterizes exactly where they are put.

// Whether the glyphs of `font` are plain outlines. Colour fonts (bitmap
// strikes, colour layers, SVG) are drawn by QPainter::drawText().
bool hasOutlineGlyphs(const QRawFont &font)
{
    if (!font.isValid())
        return false;
    // Qt's placeholder engine (the boxes it draws for a font request it
    // cannot serve, e.g. one above 0xffff px) makes a valid QRawFont without
    // a family, whose familyName() crashes: every real face has a 'head'
    // table, the placeholder has no tables
    if (font.fontTable("head").isEmpty())
        return false;
    thread_local QHash<QString, bool> cache;
    const QString key = font.familyName() + u'/' + font.styleName();
    if (const auto it = cache.constFind(key); it != cache.constEnd())
        return it.value();
    // Only the tables of colour fonts are copied: the others have none
    const bool outlines = font.fontTable("CBLC").isEmpty() && font.fontTable("COLR").isEmpty()
            && font.fontTable("sbix").isEmpty() && font.fontTable("SVG ").isEmpty();
    cache.insert(key, outlines);
    return outlines;
}

// With the anti-aliasing methods None, Sharp and Crisp, Photoshop does not
// leave a glyph at its fractional position along the line either: it moves
// the glyph's origin to the nearest point of a grid whose step depends on
// the font size. The advances stay fractional (the next glyph is placed
// from the unrounded position), so the offsets do not add up along the line.
// The steps below were first taken (9a57946e) from the distance between the
// coverage-weighted centres of each glyph in the Image Data and of the same
// glyph drawn at its unrounded position by QPsdView, whose script was not
// committed and cannot be re-run. They are reproduced, with a different
// measure that needs no rendering of ours, at b98c2d04 by
// scripts/measure_text_glyphs.py grid: a glyph that occurs more than once on
// one line of a layer has the same shape each time, so the coverage-weighted
// centre of its ink, modulo one pixel, is the same on a whole pixel grid,
// takes two values 0.5 px apart on a half pixel one, four on a quarter pixel
// one, and any on none. Per size, over every upright, undecorated, single-size
// Roboto layer of psd-zoo (a group: one glyph repeated on a line; "fits": all
// its phases within 0.06 px of one lattice; a pair fits a lattice of 1, 0.5
// and 0.25 px by chance in 12, 24 and 48 % of the cases):
//   size    groups  fit 1 px  fit 0.5 px  fit 0.25 px
//    200       1        1         1          1      (one pair of glyphs
//    100       1        1         1          1       each: all four sizes
//     72       1        1         1          1       fit 1 px by chance in
//     50       1        1         1          1       0.12^4 of the cases)
//     48       3        3         3          3
//     36      11       10        11         11      (the one that fails 1 px
//                                                    is Smooth: no grid)
//     32       1        1         1          1      (one pair: says nothing)
//     30       1        1         1          1      (one pair: says nothing)
//     28       3        1         3          3
//     24      38       17        38         38
//     20      17        2         2         17
//     18      14        4         7         13
//     16      17        6         8         15
//     14      49       11        14         45
//     12      87       23        23         63
// Per size and anti-aliasing method, as `measure_text_glyphs.py grid` prints
// them (it reads the method from the layer's TySh descriptor; groups, fit
// 1 px / 0.5 px / 0.25 px):
//    200 Crisp   1   1 /  1 /  1       28 Crisp   3   1 /  3 /  3
//    100 Crisp   1   1 /  1 /  1       24 Crisp  20   9 / 20 / 20
//     72 Crisp   1   1 /  1 /  1       24 Sharp  18   8 / 18 / 18
//     50 Crisp   1   1 /  1 /  1       20 Sharp  17   2 /  2 / 17
//     48 Crisp   3   3 /  3 /  3       18 Sharp  14   4 /  7 / 13
//     36 Crisp   9   9 /  9 /  9       16 Crisp  17   6 /  8 / 15
//     36 None    1   1 /  1 /  1       14 Crisp  49  11 / 14 / 45
//     36 Smooth  1   0 /  1 /  1       12 Crisp  87  23 / 23 / 63
//     32 Sharp   1   1 /  1 /  1
//     30 Crisp   1   1 /  1 /  1
// What that reproduces: whole pixels at 36 px for Crisp (9 groups) and None
// (1 group), at 48 px for Crisp (3 groups), and at 50, 72, 100 and 200 px for
// Crisp by one pair of glyphs each; half pixels at 28 px (Crisp, 3 groups)
// and at 24 px (Crisp 20 groups, Sharp 18); quarter pixels at 20 px (Sharp,
// 17), 18 px (Sharp, 13 of 14), 16 px (Crisp, 15 of 17) and 14 px (Crisp,
// 45 of 49). Smooth at 36 px (one pair) is not on a whole pixel grid
// (0 of 1). What it does not: 32 px (Sharp, one pair) and 30 px (Crisp, one
// pair) fit every grid, so they say nothing and are UNVERIFIED, and with
// them the limits at 32 and 24 px, which lie in the gaps between 30 and 36,
// and between 20 and 24 px, where no size was measured. 12 px (Crisp) fits
// a quarter pixel 63 times in 87 (chance: 48 %) and a whole or half pixel
// 23: a quarter pixel is the nearest of the three, not a certain grid; 8 px
// has no group. Not measured at all: Sharp at 36 px and above or at 16 px
// and below, None at any size but 36 px, Crisp at 20 and 18 px. The psd-zoo
// files that would settle it: a plain upright Crisp layer of 30 px and of
// 32 px with a letter repeated on one line, and the same for Sharp and None
// at 24, 28, 30 px and at 36 px.
// Strong and Smooth (36 px, the only size psd-zoo has them at) fit the
// unrounded positions (0.06 px) and no pixel grid; they are not moved.
// With "Fractional Widths" off (QPsdTextLayerItem::fractionalWidths()) or
// "System Layout" on (systemLayout()) Photoshop spaces the glyphs in whole
// pixels: `wholePixels` puts every glyph on a whole pixel, whatever the
// method and size. psd-zoo has no such file (all 97 files with a text
// layer, 66 of them in text/, have UseFractionalGlyphWidths true and
// textGridding None, checked at b98c2d04), so this follows
// Photoshop's description of the options and is not measured.
// Returns the grid step in document pixels, 0 for none.
//
// What the size ranges below rest on (9a57946e4, the table above; all
// Roboto, upright text, psd-zoo):
//   reproduced    whole pixels at 36 (Crisp, None), 48, 50, 72, 100 and
//                 200 px (Crisp; the last four by one pair of glyphs each);
//                 half pixels at 24 (Crisp, Sharp) and 28 px (Crisp);
//                 quarter pixels at 14, 16 (Crisp), 18 and 20 px (Sharp);
//   not decided (one pair of glyphs only, fits every grid: unverified)
//                 32 px (Sharp) and 30 px (Crisp);
//   extrapolated  - between 30 and 32 px and between 20 and 24 px no size
//                   was measured: each limit is the upper end of its gap
//                   (32 and 24), which is a choice, not a measurement
//                   (and 30 and 32 px are themselves unverified, above);
//                 - above 200 px: taken to stay on whole pixels;
//                 - below 14 px: 12 and 8 px text fits a quarter pixel and
//                   no grid equally well, so the quarter pixel there (and
//                   at any size below 8 px) is carried down from 14 px;
//                 - per method: the table above shows which method each size
//                   was measured with; Sharp and None share Crisp's steps
//                   at the sizes where only Crisp was measured (and the
//                   reverse), which no file shows: unverified;
//                 - other faces than Roboto, and text that is not upright,
//                   were not measured.
// Faux bold glyphs take the grid too (8eecbdd0): the four glyph origins of
// text/bold.psd (36 px Crisp) lie on whole pixels to 0.07 px, which the
// unsnapped positions would not (see FauxBoldAdvanceFactor). The eight of
// text/faux_bold.psd (30 px Crisp) fit half pixels only together with the
// faux bold advance fitted to them, which agrees with the one measured
// without a grid (0.0267 em): support for the half pixel at 30 px, not a
// measurement of it.
qreal glyphPositionGrid(QPsdTextLayerItem::AntiAliasMethod method, qreal em, bool wholePixels)
{
    if (wholePixels)
        return 1.0;
    switch (method) {
    case QPsdTextLayerItem::AntiAliasMethod::None:
    case QPsdTextLayerItem::AntiAliasMethod::Sharp:
    case QPsdTextLayerItem::AntiAliasMethod::Crisp:
        return em >= 32 ? 1.0 : em >= 24 ? 0.5 : 0.25;
    default:
        return 0;
    }
}

// How the glyphs of a piece of text are moved onto glyphPositionGrid().
// The grid is one of document pixels: originX is the document x (any whole
// pixel offset aside) of x = 0 of the coordinates the glyphs are placed in,
// hScale the horizontal scale between the two.
struct GlyphSnap {
    QPsdTextLayerItem::AntiAliasMethod method = QPsdTextLayerItem::AntiAliasMethod::Other;
    qreal originX = 0;
    qreal hScale = 1;
    // "Fractional Widths" off or "System Layout" on: whole pixels, see
    // glyphPositionGrid()
    bool wholePixels = false;
};

// Photoshop's "Crisp" anti-aliasing puts the vertical edges of the glyphs on
// quarter pixels: the points of every vertical straight segment of an
// outline move to the nearest multiple of CrispOutlineXGrid document pixels
// across the line (snapOutlineX()), after the glyph is on its grid
// (glyphPositionGrid()). The coverage across such an edge is then a whole
// number of quarters, which Photoshop's 16 levels write as 68, 119 and 187
// (or 255).
// Measured from each layer's own alpha against QPsdView's drawing of that
// layer alone (composite fallbacks off), on every upright Crisp layer of
// psd-zoo but the warped ones, text/emoji and the styled ones (faces
// checked: Roboto Regular and Bold 2.138). A stem edge is a transition from
// no ink to full ink across one pixel of a row that keeps its column and
// level in QPsdView's drawing for 4 rows or more (6209 rows, 12 to 100 px).
// 80 % of Photoshop's edge pixels on those rows are 68, 119, 187 or 255, at
// every size; horizontal bars, read down the columns, take all 16 levels
// (only x is quantised). The three pixels around each edge, predicted from
// QPsdView's exact edge x (levels rounded to Photoshop's multiples of 17),
// equal Photoshop's exactly:
//   face size    rows   edge x as it is  on the nearest quarter pixel
//   Bold    20     94       3.2 %          100.0 %
//   Bold    24    179      62.0 %          100.0 %
//   Bold    28    163      42.3 %          100.0 %
//   Regular 12    510      37.6 %           91.6 %
//   Regular 14    617      57.5 %           98.7 %
//   Regular 16    245      45.3 %           96.3 %
//   Regular 24   2001      23.3 %           95.7 %
//   Regular 30    249      63.5 %           93.2 %
//   Regular 36    741      39.0 %          100.0 %
//   Regular 48    447      32.7 %          100.0 %
//   Regular 50    415      13.7 %           95.7 %
//   Regular 72    447      43.6 %           94.9 %
//   Regular 100   101      25.7 %          100.0 %
//   all          6209      35.1 %           96.7 %
// Leave one out (each face and size in turn held out, the step fitted on
// the others from 1/2, 1/3, 1/4, 1/5, 1/6, 1/8 px or none, with a phase of
// -1/8 to +1/8 px in steps of 1/64): the fit is 1/4 px at phase 0 every
// time, which predicts the held-out rows as in the table. It is a rounding
// of each edge to the nearest quarter, not a snapping to some phases: the
// edges take all four quarters (238, 219, 108 and 218 of 783 stems on
// 0, 1/4, 1/2 and 3/4). The styled Crisp layers agree (as it is / on a
// quarter): baseline_shift 33 / 100 %, horizontal_scale 46 / 92 %,
// vertical_scale 58 / 100 %, underline 50 / 100 %.
// Faux bold is left alone. Photoshop's faux bold stems are on quarters too
// (text/bold, 36 px: 0 / 100 %; text/faux_bold, 30 px: 27 / 68 %), but at
// 30 px every right stem edge of QPsdView's faux bold lies 0.14 to 0.19 px
// left of Photoshop's once the plain outline is snapped (the dilation,
// FauxBoldStrokeFactor, is 0.83 px there; Photoshop's edges lie a whole
// pixel right of the snapped plain edge, six of six), so snapping takes
// text/faux_bold from 91.08 to 90.19 strict (bold.psd 98.20 -> 98.33).
// That is the dilation's to settle, with a faux bold size other than 36 px
// besides 30. Faux italic (sheared afterwards: no vertical stems) is left
// alone too.
// Only the vertical segments move: moving every outline point, curves
// included, reproduces the stems as well but takes text/anti_alias_crisp,
// small_caps and on_shape further from Photoshop's alpha (mean difference
// over the pixels of the layer's bounds that either inks, 5.5 -> 6.3,
// 6.3 -> 6.7 and 4.3 -> 5.3, against 5.6, 5.3 and 4.4 for the vertical
// segments only); how Photoshop treats curves and slanted edges was not
// measured apart. QPainter writes a half-covered pixel as 127 or 128 where
// Photoshop writes 119: the 16 levels are written by fillCrispOutline()
// (CrispCoverageLevelsUpTo). 200 px (text in resolution_600dpi: 3 stems,
// levels in 16ths) and
// other faces were not measured (UNVERIFIED: the rule is carried up to
// them). Sharp takes the same rule (SharpOutlineXGridFrom); None, Strong and
// Smooth are left alone.
// Below 12 px (CrispOutlineXGridFrom) it is not applied: the only smaller
// Crisp text of psd-zoo, text/small_font (8 px), has stems under a pixel
// wide, none of which is a stem above, and where both edges of one fall in
// one pixel Photoshop writes 187 (3/4) and the rounded edges 128 (1/2):
// the file would go from 98.86 to 98.73 strict (99.84 to 99.52).
//
// Against the Image Data (measure_qpsdview_similarity.sh --no-composite,
// strict score, base a203152e) 33 files rise, by up to 2.70 (text/
// indent_lr; the mean of 395 files 98.16 -> 98.24, the tolerant one
// 99.69 -> 99.73), and 8 fall: align_center -0.26, anti_alias_crisp
// -0.24, leading -0.21, resolution_150dpi -0.11, all_caps -0.10, dpi_300
// -0.05, resolution_600dpi -0.02, large_font -0.01 (the dpi files rise by
// 0.59 and 0.64 tolerant). Where they lose, a stem of QPsdView's lay
// about 0.14 px from Photoshop's quarter before (beyond the half-way point
// of 1/8 px: the glyph's place or outline is off, not the rule), and
// rounds to the other quarter: 2 stems of align_center (14 better), 3 of
// leading (12 better), 2 each of the dpi files (9 and 7 better), 5 of
// multiline (23 better; strict +0.40, tolerant -0.06). In
// anti_alias_crisp and all_caps it is the same 36 px C: its left straight
// segment lies 1/8 px right of a whole pixel (coverage 224), a tie that
// rounds right where Photoshop's edge is on the whole pixel (255).
constexpr qreal CrispOutlineXGrid = 0.25;
constexpr qreal CrispOutlineXGridFrom = 12;

// Photoshop's "Sharp" anti-aliasing puts the vertical edges of the glyph
// outlines on quarter pixels too, before it dilates them below 24 px
// (SharpSmallTextStroke): snapOutlineX() moves them as for Crisp.
// Measured from each layer's own alpha (Photoshop's pixels, read by
// QtPsdGui) against QPsdView's drawing of that layer alone, composite
// fallbacks off, on every upright Sharp text layer of psd-zoo (25 in *.psd
// and *.psb; faces: Roboto Regular and Bold 2.138) but the two with layer
// effects (text/list_bullet_with_effect, psb/text_and_effects: the effects
// are drawn with the layer), text/list_numbered_mixed_fonts (three faces in
// one layer: checked apart, below) and document/
// artboard_with_text_and_adjustment (40 px: QPsdView's drawing has no stem
// in the layer's bounds), the stem rows as for Crisp (an edge of QPsdView's
// drawing that keeps its side, column and level within 3 for 4 rows or
// more, end rows left out; Photoshop's edge the nearest of the same side
// within a pixel): 21 layers, 825 stems, 6080 rows. Photoshop's edge pixel
// is 68, 119, 187 or 255 at 24 and 36 px (a quarter, a half, three
// quarters, a whole pixel in its 16 levels), and 17, 85, 136 or 204 at 18
// and 20 px: the same quarters moved out by its dilation (0.06 px a side
// read from the levels; QPsdView's stroke gives 0.04). The distance of
// Photoshop's edge from QPsdView's, mean and share under 1/30 px, as drawn
// on the base (9e8c6390) and with the outline's vertical segments on the
// nearest quarter (the dilation after it):
//   face size  layers stems  rows   as drawn        on a quarter
//   Regular 18      2   183   988   0.065  34.6 %   0.023  71.8 %
//   Regular 20      5   272  1917   0.076  18.0 %   0.018  86.7 %
//   Regular 24     12   329  2805   0.069  25.4 %   0.025  96.5 %
//   Regular 36      1    11   135   0.042  30.4 %   0.025 100.0 %
//   Bold    24      1    30   235   0.053  45.1 %   0.020  97.9 %
//   all            21   825  6080   0.069  25.4 %   0.022  89.5 %
//   list_numbered_mixed_fonts (24 px, Regular, Bold and Italic):
//                   1    24   217   0.058  36.4 %   0.014 100.0 %
// (at 18 and 20 px what remains is mostly the dilation, 0.04 against
// Photoshop's 0.06 a side, which this rule does not touch.)
// Leave one out (each of the four sizes and two faces held out in turn,
// the step fitted on the others from 1/2, 1/3, 1/4, 1/5, 1/6, 1/8 px or
// none, the phase from -1/8 to +1/8 px in steps of 1/64, the mean distance
// minimized): the fit is 1/4 px at phase 0 every time, and it predicts each
// held-out group closer than as drawn, as in the table.
// Measured from 18 to 36 px. Below 18 px and above 36 px, faces other than
// Roboto Regular and Bold, faux bold and faux italic (none of them in
// psd-zoo with Sharp) are UNVERIFIED: the rule is carried from 12 px
// (SharpOutlineXGridFrom, Crisp's limit, for the same stems under a pixel
// wide) up, and left off faux bold and faux italic as for Crisp. The
// Sharp coverage is not written in the 16 levels (see crispCoverageLevel()).
//
// Against the Image Data (measure_qpsdview_similarity.sh --no-composite,
// strict score, base 9e8c6390) 22 files rise by more than 0.05, by 0.13 to
// 3.03 (text/list_roman_upper 95.53 -> 98.56; the mean of 395 files 98.19
// -> 98.24, the tolerant one 99.72 -> 99.75), and text/list_bullet_colored
// falls by 0.07 (99.20 -> 99.13): its stems come closer to the layer's
// alpha (0.065 -> 0.015 px), but one edge of "Green" that the stem rows do
// not count (8 rows of one column) rounds to the quarter away from
// Photoshop's (composite #6bb66b, drawn #8ac38a before, #a3cea3 with the
// rule), past the score's threshold on the green text.
//
// Strong and Smooth are left alone. psd-zoo has each at one size and in one
// face only (text/anti_alias_strong and anti_alias_smooth, 36 px Roboto
// Regular), so holding out the size or the face leaves nothing to fit on.
// What the one layer shows: Strong, 9 stems, 101 rows, Photoshop's edge
// pixel 64, 128 or 255, as drawn 0.071 (27.7 % under 1/30 px), with the
// dilated edge on the nearest quarter 0.001 (100 %); Smooth, 12 stems, 140
// rows, 64, 128, 191 or 255, as drawn 0.108 (37.1 %), on the nearest quarter
// 0.108 (57.1 %), the best fit 1/3 px, 0.072 (33.6 %). (UNVERIFIED: Strong
// and Smooth text at another size would settle it.)
constexpr qreal SharpOutlineXGridFrom = 12;

// Moves the points of every vertical straight segment of `path` (glyph
// outlines in the coordinates of `snap`) to the nearest multiple of
// CrispOutlineXGrid document pixels across the line
void snapOutlineX(QPainterPath *path, const GlyphSnap &snap)
{
    const int count = path->elementCount();
    QList<bool> onStem(count, false);
    for (int i = 1; i < count; ++i) {
        const QPainterPath::Element e = path->elementAt(i);
        const QPainterPath::Element previous = path->elementAt(i - 1);
        if (e.isLineTo() && qAbs(e.x - previous.x) < 1e-6 && qAbs(e.y - previous.y) > 1e-6)
            onStem[i] = onStem[i - 1] = true;
    }
    for (int i = 0; i < count; ++i) {
        if (!onStem.at(i))
            continue;
        const QPainterPath::Element e = path->elementAt(i);
        const qreal x = snap.originX + e.x * snap.hScale;
        const qreal snapped = std::floor(x / CrispOutlineXGrid + 0.5) * CrispOutlineXGrid;
        path->setElementPositionAt(i, (snapped - snap.originX) / snap.hScale, e.y);
    }
}

// Photoshop's "Crisp" anti-aliasing writes the coverage of the glyph
// outlines in 16 levels, the multiples of 17 (0, 17, ..., 238, 255). The
// coverage QPainter rasterizes (0 to 255) becomes the level
// 17 * floor((a + 7) / 17) (crispCoverageLevel()): from 17 k - 7 to
// 17 k + 9 the level is 17 k, so a half-covered pixel, 127 or 128 from
// QPainter, is 119 as Photoshop writes it, a quarter 64 is 68 and three
// quarters 191 or 192 are 187 (the stem edges of CrispOutlineXGrid).
// Measured from each layer's own alpha (Photoshop's pixels, read by
// QtPsdGui) against QPsdView's drawing of that layer alone, composite
// fallbacks off, on every upright Crisp text layer of psd-zoo but the
// warped ones, those with layer effects, faux bold or italic, underline or
// strike-out, text/emoji and the 200 px one (53 layers of 40 files;
// faces: Roboto Regular and Bold 2.138). Every one of these layers has
// only the 16 levels in its alpha. Mean |Photoshop - QPsdView| over the
// pixels QPsdView covers partly (exact share), as QPsdView drew them
// before (a203152e + 72f907eb) and with the levels:
//   size   pixels  as drawn       with the levels
//     8       248  10.18 (2.0 %)   8.57 (55.2 %)
//    12     26549   9.83 (2.3 %)   7.89 (59.1 %)
//    14     13429  10.14 (1.1 %)   8.28 (58.2 %)
//    16      3520  10.12 (1.6 %)   8.24 (57.8 %)
//    20       420  10.79 (1.2 %)   9.39 (54.0 %)
//    24      9399  10.24 (2.8 %)   8.52 (59.3 %)
//    28       959   9.39 (2.2 %)   7.32 (63.9 %)
//    36      6116   9.28 (1.9 %)   6.92 (64.8 %)
//    48      2166  10.57 (1.8 %)   8.63 (56.3 %)
//    50      1928  13.82 (2.0 %)  12.60 (53.2 %)
//    72      2891  11.49 (2.1 %)  10.07 (51.6 %)
//   100      1161  12.82 (1.6 %)  11.66 (45.0 %)
//   Bold     2150   9.99 (2.0 %)   7.85 (60.8 %)
//   Regular 66636  10.18 (2.0 %)   8.31 (58.5 %)
// (plain rounding to the nearest multiple of 17, 128 -> 136, does worse
// at every size: 9.08 at 12 px, 8.50 at 36 px, 12.31 at 100 px). Each of
// the 53 layers comes closer. Over every pixel either drawing inks, the
// mean difference goes from 15.53 to 15.11 (plain rounding: 15.83), and
// only document/high_resolution (100 px) moves away (109.75 -> 110.71):
// QPsdView draws "300" of its "300 DPI" only. The mapping was fitted as
// floor(a * 15 / 255 + 0.5 - eps), eps from -0.5 to 0.5 in steps of 0.01,
// leaving each size and each face out in turn: every time the fit was
// eps 0.03 to 0.08, which is the mapping above, and the table is its
// prediction of the held-out sizes and faces. A free monotonic step
// function (16 thresholds) fits the pixels closer still (7.18 against
// 8.30 over all), but it widens the level 119 to 100..140, the trace of
// the stem edges Photoshop and QPsdView put on different quarters
// (CrispOutlineXGrid), not of the levels: it is not taken.
// The same holds on the pixels whose 8 neighbours both drawings agree on to
// one level (32919 pixels: 8.18 -> 5.32, 2.2 -> 71.8 %, each size and
// face better).
// Not applied:
// - Sharp text. psd-zoo's 23 upright Sharp layers (Roboto, 18 to 36 px)
//   have 16 levels too, but the fit does not survive leaving one out: eps
//   comes out from -0.20 to +0.03 by the group left out (to +0.27 on the
//   pixels whose neighbours agree), and the fitted mapping predicts the
//   held-out 20 px, 24 px and Regular groups worse than plain rounding
//   (12.82 / 12.50 at 20 px, 13.23 / 12.94 at 24 px, 12.89 / 12.49 for
//   Regular). Crisp's mapping takes 16 of the 22 Sharp layers further
//   from Photoshop (all inked pixels: 17.23 -> 17.91). Strong, Smooth and
//   None were not measured.
// - Above CrispCoverageLevelsUpTo (100 px): Photoshop's 200 px Crisp
//   layer (document/resolution_600dpi) has 17 levels, multiples of 16
//   (0, 16, ..., 240, 255), and with these 16 its mean difference would go
//   from 33.07 to 34.30. Where between 100 and 200 px it changes is not
//   measured (UNVERIFIED: the 16 levels end at 100 px).
// - Faux bold: text/bold (36 px) comes closer (15.69 -> 14.62) but
//   text/faux_bold (30 px), whose stems QPsdView does not place where
//   Photoshop does (CrispOutlineXGrid), goes from 26.37 to 27.34.
// - Underlines and strike-outs (GlyphInk::Bar) and colour glyphs: their
//   pixels in Photoshop's layers are not on the 16 levels (96, 128, 192 on
//   text/underline; text/emoji).
// Faux italic outlines take the levels: text/faux_italic (30 px)
// 10.19 -> 9.29 and text/italic (36 px) 8.79 -> 7.78. Below 8 px (none in
// psd-zoo) and faces other than Roboto Regular and Bold were not measured
// (UNVERIFIED: the levels are carried to them). Only where QPainter draws
// into device pixels one to one (no rotation, a device pixel ratio of 1;
// see fillCrispOutline()).
//
// Against the Image Data (measure_qpsdview_similarity.sh --no-composite,
// base 72f907eb) the levels lower the score: 38 files fall by more than
// 0.05 strict (text/paragraph_spacing -1.00, leading -0.95,
// paragraph_indent -0.92, ... canvas/portrait -0.06), none rises, the mean
// of 395 files goes from 98.24 to 98.19 strict (99.73 -> 99.72), while the
// pixels equal to the Image Data's go from 71.97 to 75.09 %. The levels
// turn QPsdView's differences of under one level, which the score lets
// pass, into whole levels of 17, and those of 18 to 33 into 17 or 34;
// after the text gamma (blendTextWithGamma()) one level is 11 to 21 of the
// composite and two are 22 to 42, around and above the score's 0.08 (20).
// On text/paragraph_spacing 201 pixels come out worse and 73 better. What
// costs is where QPsdView's edges are not where Photoshop's are (the
// stems of CrispOutlineXGrid, the glyph positions); with them right the
// levels are Photoshop's.
constexpr qreal CrispCoverageLevelsUpTo = 100;

// The level Photoshop's Crisp anti-aliasing writes for a coverage of `a`
// (0 to 255), see above
constexpr uchar crispCoverageLevel(int a)
{
    return uchar(a <= 0 ? 0 : a >= 255 ? 255 : 17 * ((a + 7) / 17));
}

// Fills `path` with `brush` through `p`, anti-aliased, its coverage written
// in Photoshop's 16 Crisp levels (crispCoverageLevel()). The coverage is
// rasterized in device pixels, as QPainter would, quantized, and the brush
// drawn through it. Where the device pixels are not the image's own
// (rotation, a device pixel ratio other than 1) the path is filled as it is.
void fillCrispOutline(QPainter *p, const QPainterPath &path, const QBrush &brush)
{
    QPaintDevice *device = p->device();
    const QTransform xf = p->combinedTransform();
    if (!device || device->devicePixelRatio() != 1 || xf.type() > QTransform::TxShear) {
        p->fillPath(path, brush);
        return;
    }
    const QRect bounds = xf.map(path).boundingRect().toAlignedRect().adjusted(-1, -1, 1, 1)
            & QRect(0, 0, device->width(), device->height());
    if (bounds.isEmpty())
        return;
    const QTransform toBounds = xf * QTransform::fromTranslate(-bounds.x(), -bounds.y());
    QImage coverage(bounds.size(), QImage::Format_Alpha8);
    coverage.fill(0);
    {
        QPainter cp(&coverage);
        cp.setRenderHint(QPainter::Antialiasing);
        cp.setTransform(toBounds);
        cp.fillPath(path, Qt::black);
    }
    static const auto levels = [] {
        std::array<uchar, 256> t {};
        for (int a = 0; a < 256; ++a)
            t[a] = crispCoverageLevel(a);
        return t;
    }();
    for (int y = 0; y < coverage.height(); ++y) {
        uchar *line = coverage.scanLine(y);
        for (int x = 0; x < coverage.width(); ++x)
            line[x] = levels[line[x]];
    }
    QImage ink(bounds.size(), QImage::Format_ARGB32_Premultiplied);
    ink.fill(Qt::transparent);
    {
        QPainter ip(&ink);
        ip.setTransform(toBounds);
        ip.fillRect(toBounds.inverted().mapRect(QRectF(ink.rect())), brush);
        ip.resetTransform();
        ip.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        ip.drawImage(0, 0, coverage);
    }
    p->save();
    p->resetTransform();
    p->drawImage(bounds.topLeft(), ink);
    p->restore();
}

// Qt's FreeType engine keeps glyph advances in 1/64 px, cut off, so a line
// set at its own size comes out up to 1/64 px per glyph short of the font's
// advances. Text is laid out with the font up to MaxDesignLayoutScale times
// larger instead and scaled back, which leaves 1/4096 px per glyph.
constexpr qreal MaxDesignLayoutScale = 64;

// The pixel size `font` is laid out at
qreal fontPixelSize(const QFont &font)
{
    if (font.pixelSize() > 0)
        return font.pixelSize();
    return font.pointSizeF() * QFontMetricsF(font).fontDpi() / 72.0;
}

// The scale to lay text of `pixelSize` out at (designFont()): the largest
// power of two up to MaxDesignLayoutScale that Qt can lay out.
// - Qt serves a font request above 0xffff px with a placeholder engine that
//   draws boxes (QFontDatabase), so the scaled size stays at or below that:
//   64 up to 1023 px, 32 up to 2047 px (Photoshop's largest text, 1296 pt,
//   keeps 1/2048 px per glyph), and so on down to 1, the text's own size.
// - Qt's layout positions are 26.6 fixed point: `extent`, an upper bound of
//   the length in pixels of what is laid out in one line at the text's own
//   size, stays at or below 2^24 px once scaled.
qreal designLayoutScale(qreal pixelSize, qreal extent = 0)
{
    constexpr qreal MaxFontPixelSize = 0xffff;
    constexpr qreal MaxLayoutExtent = 1 << 24;
    qreal k = MaxDesignLayoutScale;
    while (k > 1 && (pixelSize * k > MaxFontPixelSize || extent * k > MaxLayoutExtent))
        k /= 2;
    return k;
}

// An upper bound of the length of `characters` characters of `font` in one
// line: no glyph is taken to be wider than two ems
qreal lineExtentBound(const QFont &font, qsizetype characters)
{
    qreal spacing = qAbs(font.wordSpacing());
    if (font.letterSpacingType() == QFont::AbsoluteSpacing)
        spacing += qAbs(font.letterSpacing());
    return (2 * fontPixelSize(font) + spacing) * characters;
}

// Vertical text: how far left of a column's centre line Photoshop puts the
// baseline of Latin glyphs set at `em` pixels in `font` (rotated 90 degrees
// clockwise, their tops facing right): half the font's cap height
// (OS/2 sCapHeight), so that the capitals are centred on the column.
//
// Measured on psd-zoo text/vertical (Roboto Regular 2.138, 24 px; the only
// psd-zoo file with vertical text), from Photoshop's own data:
//  - the layer's TySh boundingBox (Photoshop's ink box, relative to the
//    anchor, in 1/64 px) is -8.7656 .. 9.4688 across the column. The lowest
//    ink of the run is 20 font units under the baseline (e, t, c, a) and the
//    highest 1536 over it (l), so its left edge puts the baseline at
//    -8.7656 + 0.2344 = -8.5312 and its right edge at 9.4688 - 18.0000 =
//    -8.5312: sCapHeight 1456 / 2 of 2048 units at 24 px is 8.53125;
//  - the Image Data shows the baseline at 91.5 (anchor x 100): the flat
//    baseline ends of r, i and l and the cap-height end of V have the same
//    edge value, and l, 18.000 px long, has equal partial pixels at both
//    ends (columns 91 and 109).
// None of the other metrics fit: the earlier em box with the baseline 0.12 em
// above its bottom put it at -9.12 (0.59 px left), hhea ascent and descent
// centred at -8.20 and OS/2 typo or win ones at -9.32. Roboto has no vhea,
// vmtx, VORG or BASE table. Other faces and sizes are not measured.
// Without an OS/2 cap height (version < 2 or 0), Qt's cap height of the font
// (FreeType measures the H glyph) is used.
qreal verticalBaselineOffset(const QFont &font, qreal em)
{
    const QRawFont raw = QRawFont::fromFont(font);
    if (raw.isValid() && raw.unitsPerEm() > 0) {
        const QByteArray os2 = raw.fontTable("OS/2");
        if (os2.size() >= 90 && qFromBigEndian<quint16>(os2.constData()) >= 2) {
            const qint16 capHeight = qFromBigEndian<qint16>(os2.constData() + 88);
            if (capHeight > 0)
                return capHeight * em / raw.unitsPerEm() / 2;
        }
    }
    const qreal fontPixels = fontPixelSize(font);
    return fontPixels > 0 ? QFontMetricsF(font).capHeight() * em / fontPixels / 2 : 0;
}

// The scale for `text` set in `font` in one line
qreal designLayoutScale(const QFont &font, const QString &text)
{
    return designLayoutScale(fontPixelSize(font), lineExtentBound(font, text.size()));
}

// `font` for laying out at `k` times its size
QFont designFont(const QFont &font, qreal k)
{
    if (k == 1)
        return font;
    QFont f = font;
    if (font.pixelSize() > 0)
        f.setPixelSize(qRound(font.pixelSize() * k));
    else
        f.setPointSizeF(font.pointSizeF() * k);
    if (font.letterSpacingType() == QFont::AbsoluteSpacing && !qFuzzyIsNull(font.letterSpacing()))
        f.setLetterSpacing(QFont::AbsoluteSpacing, font.letterSpacing() * k);
    if (!qFuzzyIsNull(font.wordSpacing()))
        f.setWordSpacing(font.wordSpacing() * k);
    return f;
}

// The advance of `text` set in `font`, from a layout at designLayoutScale()
qreal designAdvance(const QFont &font, const QString &text)
{
    // Bitmap strikes do not scale with the layout: keep their own advances
    if (colorBitmapEmScale(font) != 1)
        return QFontMetricsF(font).horizontalAdvance(text);
    const qreal k = designLayoutScale(font, text);
    return QFontMetricsF(designFont(font, k)).horizontalAdvance(text) / k;
}

// `font`, the font of a run styled `style`, for laying out at `k` times its
// size, with the faux bold advance (GlyphStyle::extraAdvance()) exact. The
// run's font carries it in its letter spacing (where the runs are set up),
// but QFont keeps letter spacing in 1/64 px, cut towards zero: the 0.801 px
// of 30 px faux bold becomes 0.797 px there, which puts the B, o and d of
// text/faux_bold.psd on the wrong half pixel (see FauxBoldAdvanceFactor).
QFont designFont(const QFont &font, qreal k, const GlyphStyle &style)
{
    QFont f = designFont(font, k);
    const qreal extra = style.extraAdvance(fontPixelSize(font));
    if (extra <= 0 || font.letterSpacingType() != QFont::AbsoluteSpacing)
        return f;
    // The tracking the extra advance was added to is itself whole 1/64 px:
    // the one that, plus the extra advance cut like QFont cuts it, gives
    // the run's letter spacing
    const qreal held = font.letterSpacing();
    qreal tracking = held - std::floor(extra * 64) / 64;
    if (std::trunc((tracking + extra) * 64) != std::round(held * 64))
        tracking = held - std::ceil(extra * 64) / 64;
    f.setLetterSpacing(QFont::AbsoluteSpacing, (tracking + extra) * k);
    return f;
}

// designAdvance() with the faux bold advance of `style` exact
qreal designAdvance(const QFont &font, const QString &text, const GlyphStyle &style)
{
    if (colorBitmapEmScale(font) != 1)
        return QFontMetricsF(font).horizontalAdvance(text);
    const qreal k = designLayoutScale(font, text);
    return QFontMetricsF(designFont(font, k, style)).horizontalAdvance(text) / k;
}

// The ink of a piece of text: the outlines of its glyphs, dilated as its
// GlyphStyle says, its underline and strike-out, and the glyphs that have
// no outlines (colour emoji a run fell back to), which QPainter draws.
struct GlyphInk {
    // An underline or a strike-out: its centre line and its thickness, and
    // the same for a painter that does not antialias (QPainter rounds the
    // thickness of an underline to whole pixels then, see appendDecorations())
    struct Bar {
        QLineF line;
        qreal thickness = 0;
        QLineF aliasedLine;
        qreal aliasedThickness = 0;
    };
    // Characters whose glyphs have no outlines: QPainter::drawText() draws
    // `text` in `font` with its baseline starting at `pos`
    struct Bitmap {
        QPointF pos;
        QFont font;
        QString text;
    };
    // Filled one after the other: one path per glyph run
    QList<QPainterPath> outlines;
    // For each of `outlines`: written in Photoshop's 16 Crisp levels
    // (fillCrispOutline())
    QList<bool> crispLevels;
    QList<Bar> bars;
    QList<Bitmap> bitmaps;

    bool isEmpty() const { return outlines.isEmpty() && bars.isEmpty() && bitmaps.isEmpty(); }
};

// What a layout is asked for, for appendGlyphInk()
constexpr QTextLayout::GlyphRunRetrievalFlags GlyphInkRuns = QTextLayout::RetrieveAll;

// Appends the glyphs of `runs` (GlyphInkRuns of a layout set 1 / `scale`
// times larger, the characters up to `textEnd` of its text), moved by
// `offset`, to `ink`: outlines on the grid `snap` names and dilated as
// `style` says for the size of their run. The characters of glyphs without
// outlines (hasOutlineGlyphs(): colour emoji of a face the run fell back
// to) are left to QPainter::drawText() in `font`, the run's font at its
// own size, neither moved onto the grid nor dilated. False when a run has
// no face to draw (Qt's placeholder engine).
bool appendGlyphInk(GlyphInk *ink, const QList<QGlyphRun> &runs, int textEnd, const QFont &font,
                    const QPointF &offset, const GlyphSnap &snap, const GlyphStyle &style,
                    qreal scale = 1)
{
    const QTransform toSize = QTransform::fromScale(scale, scale);
    for (const QGlyphRun &run : runs) {
        const QRawFont rawFont = run.rawFont();
        if (!rawFont.isValid() || rawFont.fontTable("head").isEmpty())
            return false;
        const QList<quint32> indexes = run.glyphIndexes();
        const QList<QPointF> positions = run.positions();
        if (indexes.isEmpty() || positions.size() < indexes.size())
            continue;
        const qreal em = rawFont.pixelSize() * scale;
        if (!hasOutlineGlyphs(rawFont)) {
            // The characters of this run: from its first one up to the
            // first one of what follows it in the text
            const QList<qsizetype> stringIndexes = run.stringIndexes();
            if (stringIndexes.isEmpty())
                return false;
            const auto [first, last] = std::minmax_element(stringIndexes.cbegin(), stringIndexes.cend());
            qsizetype end = textEnd;
            for (const QGlyphRun &other : runs) {
                for (const qsizetype index : other.stringIndexes()) {
                    if (index > *last && index < end)
                        end = index;
                }
            }
            GlyphInk::Bitmap bitmap;
            bitmap.pos = positions.first();
            for (qsizetype i = 1; i < indexes.size(); ++i) {
                if (positions.at(i).x() < bitmap.pos.x())
                    bitmap.pos = positions.at(i);
            }
            bitmap.pos = bitmap.pos * scale + offset;
            bitmap.font = font;
            // The decorations are drawn with the outlines (appendDecorations())
            bitmap.font.setUnderline(false);
            bitmap.font.setStrikeOut(false);
            bitmap.text = run.sourceString().mid(*first, end - *first);
            ink->bitmaps.append(bitmap);
            continue;
        }
        QPainterPath path;
        // Glyph contours may overlap (and so may neighbouring glyphs)
        path.setFillRule(Qt::WindingFill);
        const qreal grid = glyphPositionGrid(snap.method, em, snap.wholePixels);
        for (qsizetype i = 0; i < indexes.size(); ++i) {
            const QPainterPath glyph = rawFont.pathForGlyph(indexes.at(i));
            QPointF position = positions.at(i) * scale + offset;
            if (grid > 0 && snap.hScale > 0) {
                const qreal x = snap.originX + position.x() * snap.hScale;
                position.setX((std::floor(x / grid + 0.5) * grid - snap.originX) / snap.hScale);
            }
            if (!glyph.isEmpty())
                path.addPath((scale == 1 ? glyph : toSize.map(glyph)).translated(position));
        }
        if (path.isEmpty())
            continue;
        if (((snap.method == QPsdTextLayerItem::AntiAliasMethod::Crisp && em >= CrispOutlineXGridFrom)
             || (snap.method == QPsdTextLayerItem::AntiAliasMethod::Sharp && em >= SharpOutlineXGridFrom))
            && !style.fauxBold && !style.fauxItalic && snap.hScale > 0) {
            snapOutlineX(&path, snap);
        }
        ink->outlines.append(dilatedGlyphs(path, style, em));
        ink->crispLevels.append(snap.method == QPsdTextLayerItem::AntiAliasMethod::Crisp
                                && em <= CrispCoverageLevelsUpTo && !style.fauxBold);
    }
    return true;
}

// Appends the underline and the strike-out of `font` to `ink`, for text of
// `width` pixels whose baseline starts at `pos`. The text is filled from its
// outlines, which carry no decorations, so they are drawn here, exactly
// where and how QPainter::drawText() draws them for a font with
// QFont::underline() or strikeOut() (drawTextItemDecoration() in
// qpainter.cpp): a line as thick as the font's line thickness between the
// whole pixels the text starts and ends in, the underline's top at the
// font's underline position rounded up but kept inside the descent, the
// strike-out a third of the ascent over the baseline. They are not dilated
// with the glyphs. On a painter that does not antialias, QPainter draws the
// underline (not the strike-out) as thick as the line thickness rounded to
// whole pixels, at least one, and moves it down by half of that instead
// (Qt 6.10); without it an underline 1.17 px thick whose top falls on a half
// pixel covers two whole pixels where QPainter's covers one (vertical text,
// whose baseline lies on a half pixel: verticalBaselineOffset()).
//
// That is Qt's placement, not Photoshop's. In the text layers' own pixels
// of psd-zoo (scripts/measure_text_decorations.py --summary; Roboto 2.138,
// Crisp, text origin on whole pixels, baseline y = 100):
//   text/underline (36 px): rows 105 and 106 covered 0.753 and 1.000, the
//     bar from 5.247 to 7.000 px below the baseline (1.753 thick), x from
//     the origin to 151.502 px after it;
//   text/strikethrough (30 px): rows 84 and 85 covered 0.753 each, the bar
//     from 15.753 to 14.247 px above the baseline (1.506 thick), x from the
//     origin to 179.250 px after it.
// The thickness is the font's (post underlineThickness 100, OS/2
// yStrikeoutSize 102 of 2048: 1.758 and 1.494 px) and the bar spans the
// run's advance (151.30 and 179.14 px), but its place is not the font's
// position read either way: post underlinePosition -150 is 2.637 px and
// OS/2 yStrikeoutPosition 512 is 7.500 px, whether taken as the bar's top
// (the OpenType reading) or its centre (the PostScript one, Qt's). The
// measured places are close to twice those values, but the underline at
// its top edge (5.247 / 2.637 = 1.990) and the strike-out at its centre
// (15.000 / 7.500 = 2.000); with one edge for both the factors differ
// (top 1.990 / 2.100, centre 2.322 / 2.000, bottom 2.655 / 1.900). No one
// rule from the font's data explains both, and psd-zoo has nothing else
// to tell them apart (one size of one face each, Crisp only, no faux
// bold), so neither their place nor a dilation is made up here.
// (The two bars above were re-run at b98c2d04 with the script named and give
// the same figures.)
// A candidate for whoever continues, not implemented: the strike-out's centre
// measured exactly 0.5 em above the baseline (15.000 px at 30 px). Test
// "0.5 em" next to "twice the stored yStrikeoutPosition" as soon as a second
// size or face exists in psd-zoo: with one size of one face the two cannot be
// told apart (512/2048 em is 0.25 em, twice it 0.5 em).
void appendDecorations(GlyphInk *ink, const QFont &font, const QPointF &pos, qreal width)
{
    if ((!font.underline() && !font.strikeOut()) || width <= 0)
        return;
    const QFontMetricsF metrics(font);
    GlyphInk::Bar bar;
    bar.thickness = metrics.lineWidth();
    const QLineF line(std::floor(pos.x()), pos.y(), std::floor(pos.x() + width), pos.y());
    if (font.underline()) {
        const qreal offset = metrics.underlinePos();
        qreal adjusted = std::ceil(offset) + bar.thickness / 2;
        if (offset <= metrics.descent())
            adjusted = qMin(adjusted, metrics.descent() - 0.5);
        bar.line = line.translated(0, adjusted);
        bar.aliasedThickness = qMax(qreal(qRound(bar.thickness)), qreal(1));
        qreal aliasedAdjusted = std::ceil(offset) + bar.aliasedThickness / 2;
        if (offset <= metrics.descent())
            aliasedAdjusted = qMin(aliasedAdjusted, metrics.descent() - bar.aliasedThickness / 2);
        bar.aliasedLine = line.translated(0, aliasedAdjusted);
        ink->bars.append(bar);
    }
    if (font.strikeOut()) {
        bar.line = line.translated(0, -metrics.ascent() / 3);
        bar.aliasedLine = bar.line;
        bar.aliasedThickness = bar.thickness;
        ink->bars.append(bar);
    }
}

// Fills `ink` with `brush`: the outlines anti-aliased or not as the layer's
// method says, the decorations and the glyphs without outlines the way
// QPainter draws them for text.
void fillGlyphInk(QPainter *p, const GlyphInk &ink, const QBrush &brush, bool antialiased)
{
    const bool wasAntialiased = p->testRenderHint(QPainter::Antialiasing);
    p->setRenderHint(QPainter::Antialiasing, antialiased);
    for (qsizetype i = 0; i < ink.outlines.size(); ++i) {
        if (antialiased && ink.crispLevels.value(i))
            fillCrispOutline(p, ink.outlines.at(i), brush);
        else
            p->fillPath(ink.outlines.at(i), brush);
    }
    p->setRenderHint(QPainter::Antialiasing, wasAntialiased);
    if (!ink.bars.isEmpty()) {
        p->save();
        p->setBrush(Qt::NoBrush);
        for (const GlyphInk::Bar &bar : ink.bars) {
            p->setPen(QPen(brush, wasAntialiased ? bar.thickness : bar.aliasedThickness,
                           Qt::SolidLine, Qt::FlatCap));
            p->drawLine(wasAntialiased ? bar.line : bar.aliasedLine);
        }
        p->restore();
    }
    for (const GlyphInk::Bitmap &bitmap : ink.bitmaps) {
        p->setFont(bitmap.font);
        p->setPen(brush.color());
        p->drawText(bitmap.pos, bitmap.text);
    }
}

// The ink of `text` set in `font` with its baseline starting at `pos`: each
// glyph at its fractional position, moved onto the grid of `snap` and
// dilated as `style` says, with the font's underline and strike-out. False
// when the text is not drawn that way: a colour bitmap font, whose strikes
// do not scale with the layout (designAdvance()), or no face at all.
bool textInk(GlyphInk *ink, const QPointF &pos, const QFont &font, const QString &text,
             const GlyphSnap &snap, const GlyphStyle &style, bool ownSize = false)
{
    if (colorBitmapEmScale(font) != 1)
        return false;
    const qreal k = ownSize ? 1 : designLayoutScale(font, text);
    const QFont layoutFont = designFont(font, k, style);
    QTextLayout layout(text, layoutFont);
    QTextOption option;
    option.setWrapMode(QTextOption::NoWrap);
    option.setUseDesignMetrics(ownSize);
    layout.setTextOption(option);
    layout.beginLayout();
    QTextLine line = layout.createLine();
    if (line.isValid())
        line.setLineWidth(1e6);
    layout.endLayout();
    if (!line.isValid())
        return false;
    // Glyph run positions have the baseline at the line's ascent
    if (!appendGlyphInk(ink, line.glyphRuns(-1, -1, GlyphInkRuns), text.size(), font,
                        pos - QPointF(0, (line.y() + line.ascent()) / k), snap, style, 1 / k))
        return false;
    appendDecorations(ink, font, pos, line.horizontalAdvance() / k);
    return true;
}

// Faux bold and faux italic of a run, carried by the character formats of
// a paragraph's layout to where its lines are drawn (drawLineInk())
enum GlyphStyleProperty {
    FauxBoldProperty = QTextFormat::UserProperty + 1,
    FauxItalicProperty,
};

// Draws line `line` of `layout` from its glyphs, where QTextLine::draw()
// would draw it (at `line`'s position) scaled by `scale` (1 / k for a layout
// set k times larger, designLayoutScale()), in the foreground colours of the
// layout's formats, every run styled as GlyphStyle says for the layer's
// `method` and the run's faux styles (GlyphStyleProperty), with its
// underline and strike-out. False, with nothing drawn, when the line cannot
// be drawn that way (no formats, no face).
bool drawLineInk(QPainter *p, const QTextLayout &layout, const QTextLine &line, bool antialiased,
                 const GlyphSnap &snap, qreal scale)
{
    struct Part {
        GlyphInk ink;
        QBrush brush;
        GlyphStyle style;
    };
    QList<Part> parts;
    const auto formats = layout.formats();
    if (formats.isEmpty())
        return false;
    const int lineStart = line.textStart();
    const int lineEnd = lineStart + line.textLength();
    const qreal baseline = (line.y() + line.ascent()) * scale;
    for (const auto &range : formats) {
        Part part;
        part.style = GlyphStyle::forRun(snap.method, range.format.boolProperty(FauxBoldProperty),
                                        range.format.boolProperty(FauxItalicProperty), true);
        const int from = qMax(range.start, lineStart);
        const int to = qMin(range.start + range.length, lineEnd);
        if (from >= to)
            continue;
        // The format's font is the one of the enlarged layout
        const QFont font = designFont(range.format.font(), scale);
        if (!appendGlyphInk(&part.ink, line.glyphRuns(from, to - from, GlyphInkRuns), to, font,
                            QPointF(), snap, part.style, scale))
            return false;
        const qreal x1 = line.cursorToX(from) * scale;
        const qreal x2 = line.cursorToX(to) * scale;
        appendDecorations(&part.ink, font, QPointF(qMin(x1, x2), baseline), qAbs(x2 - x1));
        part.brush = range.format.foreground();
        if (!part.ink.isEmpty())
            parts.append(part);
    }
    for (const Part &part : std::as_const(parts)) {
        p->save();
        part.style.shear(p, baseline);
        fillGlyphInk(p, part.ink, part.brush, antialiased);
        p->restore();
    }
    return true;
}

// Photoshop composites text in a gamma 1.45 space of linear light (Color
// Settings, "Blend Text Colors Using Gamma: 1.45", on by default), not in the
// sRGB values QPainter blends: anti-aliased dark text on a light background
// comes out lighter, light text on a dark background heavier. Taking the text
// layer's own raster as the coverage, this reproduces the Image Data of
// psd-zoo text/long_content, with_color, anti_alias_smooth and white_on_black
// within 0.23 to 0.30 levels (RMS), against 30 to 32 levels for plain sRGB
// blending. Reproduced at b98c2d04 with scripts/measure_text_glyphs.py gamma
// (the layer's alpha against the Image Data over a flat background): the
// exponent that fits best is 1.448, 1.447, 1.446 and 1.446 (the files in
// that order; 403 to 19421 partly covered pixels each), RMS 0.001 in linear
// light, against 0.10 to 0.12 for an exponent of 1 or 2.2. A fit of the
// exponent alone is good to about 0.003, so 1.45 is right; the setting being
// "1.45" in Photoshop's Color Settings is not read from any file.
constexpr qreal TextBlendGamma = 1.45;

// Composites `text` (its alpha is the glyph coverage) at `opacity` over
// `dest` (same size) in that space.
void blendTextWithGamma(QImage &dest, const QImage &text, qreal opacity)
{
    static constexpr int BlendSteps = 1 << 14;
    struct Tables {
        float toBlend[256];            // sRGB value -> blend space
        uchar fromBlend[BlendSteps + 1]; // blend space -> sRGB value
    };
    static const auto tables = [] {
        auto t = std::make_unique<Tables>();
        for (int v = 0; v < 256; ++v) {
            const qreal s = v / 255.0;
            const qreal linear = s <= 0.04045 ? s / 12.92 : qPow((s + 0.055) / 1.055, 2.4);
            t->toBlend[v] = float(qPow(linear, 1.0 / TextBlendGamma));
        }
        for (int i = 0; i <= BlendSteps; ++i) {
            const qreal linear = qPow(qreal(i) / BlendSteps, TextBlendGamma);
            const qreal s = linear <= 0.0031308 ? linear * 12.92 : 1.055 * qPow(linear, 1.0 / 2.4) - 0.055;
            t->fromBlend[i] = uchar(qBound(0, qRound(s * 255), 255));
        }
        return t;
    }();

    if (opacity <= 0)
        return;
    dest = dest.convertToFormat(QImage::Format_ARGB32);
    const QImage src = text.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < dest.height(); ++y) {
        QRgb *d = reinterpret_cast<QRgb *>(dest.scanLine(y));
        const QRgb *s = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        for (int x = 0; x < dest.width(); ++x) {
            const int sa = qAlpha(s[x]);
            if (sa == 0)
                continue;
            const float a = sa / 255.0f * float(opacity);
            const float da = qAlpha(d[x]) / 255.0f * (1.0f - a);
            const float outA = a + da;
            auto channel = [&](int sc, int dc) {
                const float e = (a * tables->toBlend[sc] + da * tables->toBlend[dc]) / outA;
                return int(tables->fromBlend[qBound(0, qRound(e * BlendSteps), BlendSteps)]);
            };
            d[x] = qRgba(channel(qRed(s[x]), qRed(d[x])),
                         channel(qGreen(s[x]), qGreen(d[x])),
                         channel(qBlue(s[x]), qBlue(d[x])),
                         qRound(outA * 255));
        }
    }
}

// Composites `image`, whose top left is the device pixel `deviceTopLeft`,
// onto `backbuffer`, the image `painter` paints on, at `opacity`: with
// Photoshop's text gamma (`textGamma`, blendTextWithGamma()) or with the
// custom blend mode `mode`. The result is written through `painter`, so its
// clip still applies.
void blendOntoBackbuffer(QPainter *painter, QImage *backbuffer, const QImage &image,
                         const QPoint &deviceTopLeft, QPsdBlend::Mode mode, qreal opacity,
                         bool textGamma)
{
    const QRect deviceRect(deviceTopLeft, image.size());
    const QRect clipped = deviceRect.intersected(backbuffer->rect());
    if (clipped.isEmpty())
        return;
    QImage destRegion = backbuffer->copy(clipped).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QImage srcRegion = image.copy(clipped.x() - deviceRect.x(), clipped.y() - deviceRect.y(),
                                        clipped.width(), clipped.height())
                                     .convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (textGamma)
        blendTextWithGamma(destRegion, srcRegion, opacity);
    else
        QtPsdGui::customBlend(destRegion, srcRegion, mode, opacity);
    painter->save();
    painter->resetTransform();
    painter->setCompositionMode(QPainter::CompositionMode_Source);
    painter->setOpacity(1.0);
    painter->drawImage(clipped.topLeft(), destRegion);
    painter->restore();
}

}

QPsdTextItem::QPsdTextItem(const QModelIndex &index, const QPsdTextLayerItem *psdData, const QPsdAbstractLayerItem *maskItem, const QMap<quint32, QString> group, QGraphicsItem *parent)
    : QPsdAbstractItem(index, psdData, maskItem, group, parent)
{}

QRectF QPsdTextItem::boundingRect() const
{
    const QRectF rect = textBoundingRect();
    if (!hasLayerEffects() && !hasContentEffects())
        return rect;
    // Room for overflowing glyphs and the shadows, glows and strokes around
    // them
    const int extent = TextOverflowMargin + layerEffectsExtent() + strokeEffectsExtent();
    return rect.adjusted(-extent, -extent, extent, extent);
}

QRectF QPsdTextItem::textBoundingRect() const
{
    const auto *layer = this->layer<QPsdTextLayerItem>();
    QRectF base = QPsdAbstractItem::boundingRect();
    if (layer->textType() == QPsdTextLayerItem::TextType::ParagraphText
        && !layer->textFrame().isEmpty()) {
        const QRectF frameLocal(
            layer->textFrame().left() - layer->rect().left(),
            layer->textFrame().top() - layer->rect().top(),
            layer->textFrame().width(),
            layer->textFrame().height());
        return base.united(frameLocal);
    }
    return base;
}

void QPsdTextItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget)
{
    Q_UNUSED(option);
    Q_UNUSED(widget);

    setMask(painter);

    const auto *layer = this->layer<QPsdTextLayerItem>();

    // Layer effects derive from the rendered text, so the text goes through
    // an offscreen pass: drop shadow, outer glow, inner shadow, bevel, and
    // the ones QtPsdGui reads into the layer item (satin, inner glow, colour,
    // gradient and pattern overlay, strokes). All of them are drawn by
    // paintContentWithEffects(), as on other layers; only the drop shadow is
    // measured on text (see there).
    if (hasLayerEffects() || hasContentEffects()) {
        const QRect rect = textBoundingRect().toAlignedRect().adjusted(
            -TextOverflowMargin, -TextOverflowMargin, TextOverflowMargin, TextOverflowMargin);
        QImage content(rect.size(), QImage::Format_ARGB32_Premultiplied);
        if (content.isNull())
            return;
        // Fonts scale with the device DPI: keep the target device's
        if (const QPaintDevice *device = painter->device()) {
            content.setDotsPerMeterX(qRound(device->logicalDpiX() / 0.0254));
            content.setDotsPerMeterY(qRound(device->logicalDpiY() / 0.0254));
        }
        content.fill(Qt::transparent);
        {
            QPainter cp(&content);
            cp.setRenderHints(painter->renderHints());
            cp.translate(-rect.topLeft());
            if (layer->isWarped() && !layer->image().isNull())
                cp.drawImage(QRect(QPoint(0, 0), layer->rect().size()), layer->image());
            else
                drawText(&cp);
        }
        // The effects change nothing about how Photoshop puts the text
        // itself down: it goes over the backdrop and the effects behind it
        // (drop shadow, outer glow) with the text gamma, like text without
        // effects (blendTextWithGamma()), not with QPainter's sRGB blend.
        // Mean of the rendering minus the Image Data over the partly
        // covered pixels of the glyphs, in levels, sRGB blend / text gamma
        // (psd-zoo, the drop shadow drawn alike in both):
        //   text/list_bullet_with_effect  black on white  -19.7 / -0.9
        //   psb/text_and_effects          black on white  -20.4 / -1.3
        //   text/drop_shadow              white on grey   -17.7 /  1.6
        //   text/with_effect              red on white     -2.5 /  1.9
        // and the ink of the first two is 5.9 % and 4.7 % over the Image
        // Data's against 0.2 % and 0.3 % (text/list_bullet, the same text
        // without effects: -1.1 levels and 0.5 %).
        // Under the conditions of the gamma blend of text without effects
        // (a Normal layer drawn straight into an image), for a layer at
        // full opacity, without Blend If ranges, on whole device pixels.
        // Everything else keeps paintContentWithEffects(): a layer below
        // full opacity fades as one unit with its effects there, and no
        // Photoshop-authored sample shows what the text gamma does then.
        // Warped text is the layer's raster, not glyph coverage drawn here.
        QImage *backbuffer = dynamic_cast<QImage *>(painter->device());
        const QTransform xf = painter->combinedTransform();
        const QPointF devicePos = xf.map(QPointF(rect.topLeft()));
        const bool wholePixels = xf.type() <= QTransform::TxTranslate
                && devicePos == QPointF(devicePos.toPoint());
        const auto blendMode = layer->record().blendMode();
        const bool normal = groupCompositionMode() == QPainter::CompositionMode_SourceOver
                && !psdNeedsCustomBlend(blendMode, layer->record().layerBlendingRangesData())
                && QtPsdGui::compositionMode(blendMode) == QPainter::CompositionMode_SourceOver;
        const bool drawnHere = !(layer->isWarped() && !layer->image().isNull());
        if (backbuffer && wholePixels && normal && drawnHere && layer->opacity() >= 1.0) {
            const QPoint deviceOffset = devicePos.toPoint() - rect.topLeft();
            paintContentWithEffects(painter, content, rect.topLeft(),
                                    [&](const QImage &finished, const QPoint &at) {
                blendOntoBackbuffer(painter, backbuffer, finished, at + deviceOffset,
                                    QPsdBlend::Mode::Normal, layer->fillOpacity(), true);
            });
            return;
        }
        paintContentWithEffects(painter, content, rect.topLeft());
        return;
    }

    // Warped text: the run-based layout cannot reproduce the distortion,
    // but the layer raster already contains Photoshop's warped rendering
    if (layer->isWarped() && !layer->image().isNull()) {
        painter->drawImage(QRect(QPoint(0, 0), layer->rect().size()), layer->image());
        return;
    }

    // Determine the effective blend mode
    const auto blendMode = groupCompositionMode() != QPainter::CompositionMode_SourceOver
        ? QPsdBlend::Mode::Normal
        : layer->record().blendMode();

    const auto compositionMode = groupCompositionMode() != QPainter::CompositionMode_SourceOver
        ? groupCompositionMode()
        : QtPsdGui::compositionMode(layer->record().blendMode());
    // Apply both opacity and fill opacity for text content
    const qreal opacity = layer->opacity() * layer->fillOpacity();

    // Custom blend modes, and Normal text that is blended with Photoshop's
    // text gamma (blendTextWithGamma), draw into a temp image first
    QImage tempImage;
    QPainter tempPainter;
    QPainter *p = painter;
    QImage *backbuffer = dynamic_cast<QImage *>(painter->device());
    const bool useCustomBlend = QtPsdGui::isCustomBlendMode(blendMode);
    const bool useGammaBlend = !useCustomBlend && backbuffer
        && compositionMode == QPainter::CompositionMode_SourceOver;

    // The temp image in device coordinates. Text drawn directly is not
    // clipped to its bounds (glyphs of substitute fonts, lines overflowing
    // the box), so the gamma-blended pass covers all the painter can reach.
    const QRectF br = textBoundingRect();
    const QTransform xf = painter->combinedTransform();
    QRect deviceRect = xf.mapRect(br).toAlignedRect();
    if (useGammaBlend) {
        deviceRect = backbuffer->rect();
        if (painter->hasClipping())
            deviceRect &= xf.mapRect(painter->clipBoundingRect()).toAlignedRect();
    }

    if (useCustomBlend || useGammaBlend) {
        if (!deviceRect.isEmpty()) {
            tempImage = QImage(deviceRect.size(), QImage::Format_ARGB32_Premultiplied);
            tempImage.fill(Qt::transparent);
            tempPainter.begin(&tempImage);
            tempPainter.setRenderHints(painter->renderHints());
            if (useGammaBlend) {
                // Same device pixels as drawing into the backbuffer directly
                tempPainter.setTransform(xf * QTransform::fromTranslate(-deviceRect.x(), -deviceRect.y()));
            } else {
                // Translate so drawing at local coordinates maps to temp image
                tempPainter.translate(-br.topLeft());
            }
            p = &tempPainter;
        }
    }

    if (p == painter) {
        painter->setCompositionMode(compositionMode);
        painter->setOpacity(opacity);
    }

    drawText(p);

    // Blend temp image back to backbuffer
    if (p != painter) {
        tempPainter.end();
        if (backbuffer)
            blendOntoBackbuffer(painter, backbuffer, tempImage, deviceRect.topLeft(),
                                useCustomBlend ? blendMode : QPsdBlend::Mode::Normal, opacity,
                                !useCustomBlend);
    }
}

void QPsdTextItem::drawText(QPainter *p) const
{
    const auto *layer = this->layer<QPsdTextLayerItem>();

    const bool isPointText = (layer->textType() == QPsdTextLayerItem::TextType::PointText);
    const bool hasParagraphFrame = !isPointText && !layer->textFrame().isEmpty();

    // A rotated point text layer: its TySh transform rotates the text about
    // the text origin, the point textOrigin() that the transform pins into
    // the document (its translation, the baseline anchor of the first line).
    // Photoshop draws the whole text block in that rotated frame — every
    // line, advancing down the rotated vertical — with the run scales still
    // applied inside it. The pivot and the angle come from the transform
    // only, never from the drawn glyphs, so a substituted face of other
    // metrics grows from the same anchor as Photoshop's.
    //
    // Only point text: type on a path is decoded in document coordinates,
    // the transform included, and the frame of paragraph text,
    // textFrame(), is the bounding box of the box already mapped by the
    // transform, so rotating it again would turn it twice and wrap the
    // lines at the width of that bounding box. (No Photoshop-authored
    // sample of rotated paragraph text exists to measure it against.)
    const qreal rotation = isPointText ? layer->rotationAngle() : 0.0;
    const bool rotated = !qFuzzyIsNull(rotation);
    const QPointF rotationOrigin = layer->textOrigin() - QPointF(layer->rect().topLeft());

    // Run font sizes are in document pixels; QFont point sizes are scaled by
    // the device DPI, so convert once here. All other run metrics (leading,
    // baseline shift, indents, spacing) are document pixels already and are
    // used as they are.
    const qreal dpiScale = QGuiApplication::primaryScreen()->logicalDotsPerInchY() / 72.0;
    // Anti-aliasing method "None" draws the glyphs (and bullets) aliased
    const bool antialiased = layer->isAntialiased();
    const auto antiAliasMethod = layer->antiAliasMethod();
    const QFont::StyleStrategy styleStrategy = antialiased
            ? QFont::PreferTypoLineMetrics
            : QFont::StyleStrategy(QFont::PreferTypoLineMetrics | QFont::NoAntialias);

    // Rotated and vertical point text keep QPainter's glyph placement (see
    // drawGlyphs)
    const bool keepsPainterText = rotated
            || (isPointText && layer->orientation() == Qt::Vertical && layer->textPath().isEmpty());

    // Where Photoshop puts the glyphs of this layer (GlyphSnap)
    const bool wholePixelGlyphs = !layer->fractionalWidths() || layer->systemLayout();
    auto glyphSnap = [&](qreal originX, qreal hScale) {
        GlyphSnap snap;
        snap.method = antiAliasMethod;
        snap.originX = originX;
        snap.hScale = hScale;
        snap.wholePixels = wholePixelGlyphs;
        return snap;
    };

    // Draws `text` with its baseline starting at `pos`, from its glyphs at
    // their fractional positions moved onto Photoshop's grid as `snap` says
    // and styled as `style` says (textInk(): dilated outlines, underline
    // and strike-out, colour glyphs of a fallback face as they are). A run
    // set in a colour bitmap font goes through QPainter::drawText().
    //
    // EXCLUDED ON PURPOSE: rotated point text. It is not filled from its
    // outlines and neither its glyphs nor its baseline are moved onto the
    // grid; QPainter::drawText() draws it, as before the glyph placement
    // (2cdd2a737). The glyph grid and the whole-pixel baseline were
    // measured on upright text, where the text's axes are the document's;
    // how Photoshop places the glyphs of a rotated line is not measured. On
    // psd-zoo text/rotated (30 px, 45 degrees) QPainter::drawText() puts
    // 6.5 % of the Image Data's ink elsewhere and the file scores 98.54
    // (strict 91.17); filled from its outlines on the grid (9a57946e4) it
    // was 9.5 % and 97.42 (85.51) (tst_textlayout rotatedTextExcluded and
    // scripts/measure_qpsdview_similarity.sh, run on each revision).
    // rotatedTextExcluded holds this. Do not route rotated text through the outline fill to
    // give it a style: GlyphStyle is not what decides for it.
    //
    // What rotated text gets instead is what it had: a run that is dilated
    // (Strong, faux bold) and has no underline or strike-out cannot be
    // drawn by QPainter, which has no way to thicken a glyph, so it is
    // filled from the outlines of its own-size layout, off the grid, as
    // QPainterPath::addText() gave them; a run with underline or strike-out
    // is drawn by QPainter and is not dilated (see where the runs' styles
    // are set). Vertical point text keeps QPainter's drawing likewise (its
    // placement from outlines is not measured either).
    auto drawGlyphs = [&](const QPointF &pos, const QFont &font, const QString &text,
                          const GlyphStyle &style, const QColor &color, const GlyphSnap &snap) {
        GlyphInk ink;
        const bool painterText = keepsPainterText && !style.dilates();
        if (painterText || !textInk(&ink, pos, font, text, keepsPainterText ? GlyphSnap() : snap,
                                    style, keepsPainterText)) {
            p->setFont(font);
            p->setPen(color);
            p->drawText(pos, text);
            return;
        }
        fillGlyphInk(p, ink, color, antialiased);
    };

    const auto runs = layer->runs();
    struct Chunk {
        QFont font;
        QColor color;
        QString text;
        Qt::Alignment alignment;
        bool justifyAll = false;
        Qt::Alignment lastLineAlignment = Qt::AlignLeft;
        qreal width;
        // The run's font size in pixels (font may be set larger, see
        // colorBitmapEmScale())
        qreal em = 0;
        qreal baselineShift = 0;
        qreal horizontalScale = 1.0;
        qreal verticalScale = 1.0;
        // Small caps drawn as scaled-down capitals (the font has no "smcp")
        bool syntheticSmallCaps = false;
        // Strong dilation, faux bold and faux italic of the run
        GlyphStyle style;
    };
    // A line ends at every '\n'. A paragraph ends at every '\n' that is not
    // a soft line break (Shift+Enter); paragraph spacing and the first-line
    // indent apply only at paragraph boundaries.
    struct Line {
        QList<Chunk> chunks;
        bool startsParagraph = true;
        bool endsParagraph = true;
        qreal leading = -1;     // distance from the previous baseline
        bool hasProps = false;  // paragraph properties below are set
        Qt::Alignment alignment = Qt::AlignLeft;
        bool justifyAll = false;
        Qt::Alignment lastLineAlignment = Qt::AlignLeft;
        qreal maxWordSpacing = 1.33;
        qreal spaceBefore = 0;
        qreal spaceAfter = 0;
        qreal firstLineIndent = 0;
        qreal startIndent = 0;
        qreal endIndent = 0;
        // List item (see QPsdTextLayerItem::Run::listLevel)
        int listId = -1;
        int listParentId = -1;
        bool listBullet = false;
        qreal listGap = 0;
        QString listMarker;     // drawn before the line; paragraph start only
        QFont listMarkerFont;
        QColor listMarkerColor;
        QtPsdGui::BulletShape listBulletShape; // kind None: draw listMarker as text
        qreal listBulletAdvance = 0;           // width of the bullet's marker column
    };

    // Faux bold glyphs are placed like any other: laid out with the extra
    // advance (FauxBoldAdvanceFactor, exact: designAdvance() with the
    // style), moved onto the glyph grid, then dilated towards the right and
    // the bottom (dilatedGlyphs()). They used to be laid out at their own
    // size, off the grid, with a centred stroke and 0.025 em more advance,
    // which left them 0.3 to 1.2 px left of the Image Data's, growing along
    // the line, and 0.25 px high (measured at 8eecbdd0: the coverage-weighted
    // centres of the glyphs of text/faux_bold.psd and text/bold.psd).
    auto chunkAdvance = [](const Chunk &chunk, const QFont &font, const QString &text) {
        return designAdvance(font, text, chunk.style);
    };
    auto drawChunk = [&](const QPointF &pos, const QFont &font, const QString &text,
                         const Chunk &chunk, const GlyphSnap &snap) {
        drawGlyphs(pos, font, text, chunk.style, chunk.color, snap);
    };

    const auto softLineBreaks = layer->softLineBreaks();
    QList<Line> lines;
    Line currentLine;
    qsizetype textPos = 0;
    for (const auto &run : runs) {
        QFont font = run.font;
        font.setPointSizeF(run.font.pointSizeF() / dpiScale);
        font.setStyleStrategy(styleStrategy);
        font.setHintingPreference(QFont::PreferNoHinting);
        // Colour bitmap (emoji) fonts: make the run size the em, not the
        // strike's line height
        if (const qreal emScale = colorBitmapEmScale(font); emScale != 1)
            font.setPointSizeF(font.pointSizeF() * emScale);
        // Strong dilation and the faux styles: GlyphStyle decides them for
        // every kind of text (point, paragraph, on a path) and every run,
        // decorated or not. Photoshop dilates the glyph outlines for faux
        // bold instead of switching to a real bold face, and it does so on
        // real Bold faces too (Roboto-Bold + Faux Bold); it also widens
        // every advance.
        GlyphStyle style = GlyphStyle::forRun(antiAliasMethod, run.fauxBold, run.fauxItalic,
                                              colorBitmapEmScale(font) == 1);
        // Rotated point text is excluded from the outline fill (see
        // drawGlyphs): a rotated run with underline or strike-out stays
        // with QPainter::drawText(), which draws its decoration, and so is
        // not dilated. It keeps what it had for faux bold, the bold weight.
        if (rotated && (run.underline || run.strikethrough)) {
            if (run.fauxBold)
                font.setWeight(QFont::Bold);
            style = GlyphStyle::forRun(QPsdTextLayerItem::AntiAliasMethod::Other, false,
                                       run.fauxItalic, true);
        }
        if (const qreal extra = style.extraAdvance(fontPixelSize(font)); extra > 0) {
            const qreal tracking = font.letterSpacingType() == QFont::AbsoluteSpacing
                    ? font.letterSpacing() : 0;
            font.setLetterSpacing(QFont::AbsoluteSpacing, tracking + extra);
        }
        if (run.underline)
            font.setUnderline(true);
        if (run.strikethrough)
            font.setStrikeOut(true);

        // Leading of this run: explicit, Photoshop auto leading (ratio of
        // the font size), or the font's natural line height.
        qreal runLeading;
        if (run.lineHeight > 0)
            runLeading = run.lineHeight;
        else if (run.autoLeading > 0)
            runLeading = run.autoLeading * run.font.pointSizeF();
        else
            runLeading = QFontMetricsF(font).height();

        auto contribute = [&](Line &line, bool runStart) {
            line.leading = qMax(line.leading, runLeading);
            if (!line.hasProps) {
                line.listId = run.listId;
                line.listParentId = run.listParentId;
                line.listBullet = run.listBullet;
                line.listGap = run.listGap;
                if (runStart && line.startsParagraph && !run.listMarker.isEmpty()) {
                    line.listMarker = run.listMarker;
                    line.listMarkerFont = run.listMarkerFont;
                    line.listMarkerFont.setPointSizeF(run.listMarkerFont.pointSizeF() / dpiScale);
                    line.listMarkerFont.setStyleStrategy(styleStrategy);
                    line.listMarkerFont.setHintingPreference(QFont::PreferNoHinting);
                    line.listMarkerColor = run.color;
                    if (run.listBullet) {
                        // Photoshop draws the deeper-tier bullets (U+25AA,
                        // U+25E6) about as wide as "•"; fallback fonts
                        // have them much wider, so scale them down. This
                        // sets the width of the marker column; the shapes
                        // themselves are drawn as vectors.
                        // A marker the text's own font has is set in that
                        // font, and its column is as wide as its advance
                        // there: in the Image Data of psd-zoo
                        // text/list_bullet, list_bullet_colored and
                        // list_bullet_centered (Roboto 24 px) the item text
                        // starts 0.30 to 0.37 px left of where Times New
                        // Roman's "•" (0.350 em) puts it and the dots sit
                        // 0.15 px left; Roboto's is 0.337 em, 0.30 px
                        // narrower. Numbered lists, whose markers are in
                        // the text font, start within 0.06 px. A marker
                        // the text font lacks (Roboto has no U+25AA and
                        // U+25E6) comes from Times New Roman and its column
                        // is as wide as its advance there
                        // (timesNewRomanBulletAdvance()): the item text of
                        // the second and third tier of psd-zoo
                        // text/list_bullet_three_tiers and text/list_nested
                        // (20 px) starts 0.09 px further right per tier
                        // than with columns as wide as "•" (0.06 to 0.20
                        // and 0.23 px measured).
                        const QChar defaultBullet(u'\u2022');
                        const QFontMetricsF mfm(line.listMarkerFont);
                        qreal bulletAdvance = mfm.horizontalAdvance(defaultBullet);
                        QFont columnFont = font;
                        columnFont.setLetterSpacing(QFont::AbsoluteSpacing, 0);
                        if (QRawFont::fromFont(columnFont).supportsCharacter(line.listMarker.at(0)))
                            bulletAdvance = designAdvance(columnFont, line.listMarker.left(1));
                        else if (const qreal times = timesNewRomanBulletAdvance(line.listMarker.at(0)); times > 0)
                            bulletAdvance = times * run.listMarkerFont.pointSizeF();
                        const bool bold = run.fauxBold || run.font.bold()
                            || run.originalFontName.contains("Bold"_L1, Qt::CaseInsensitive);
                        line.listBulletShape = QtPsdGui::bulletShape(line.listMarker.at(0),
                                                                      run.listMarkerFont.pointSizeF(), bold);
                        line.listBulletAdvance = bulletAdvance;
                        const qreal markerAdvance = mfm.horizontalAdvance(line.listMarker);
                        if (markerAdvance > bulletAdvance && bulletAdvance > 0)
                            line.listMarkerFont.setPointSizeF(line.listMarkerFont.pointSizeF() * bulletAdvance / markerAdvance);
                    }
                }
                line.hasProps = true;
                line.alignment = run.alignment;
                line.justifyAll = run.justifyAll;
                line.lastLineAlignment = run.lastLineAlignment;
                line.maxWordSpacing = run.maxWordSpacing;
                line.spaceBefore = run.spaceBefore;
                line.spaceAfter = run.spaceAfter;
                line.firstLineIndent = run.firstLineIndent;
                line.startIndent = run.startIndent;
                line.endIndent = run.endIndent;
            }
        };

        const auto parts = run.text.split('\n'_L1);
        for (qsizetype partIndex = 0; partIndex < parts.size(); ++partIndex) {
            const QString &part = parts.at(partIndex);
            if (partIndex > 0) {
                // The '\n' preceding this part ends the current line
                const bool soft = softLineBreaks.contains(textPos);
                ++textPos;
                currentLine.endsParagraph = !soft;
                lines.append(currentLine);
                currentLine = Line();
                currentLine.startsParagraph = !soft;
            }
            const bool lineBreakFollows = partIndex + 1 < parts.size();
            if (!part.isEmpty() || lineBreakFollows)
                contribute(currentLine, partIndex == 0);
            textPos += part.size();
            if (part.isEmpty())
                continue;

            Chunk chunk;
            chunk.font = font;
            chunk.em = run.font.pointSizeF();
            // Faux italic is a shear like Photoshop's, not the font's italic
            // (Photoshop shears regular glyphs; Qt italic loads different glyphs)
            chunk.style = style;
            chunk.color = run.color;
            chunk.text = part;
            chunk.alignment = run.alignment;
            chunk.justifyAll = run.justifyAll;
            chunk.lastLineAlignment = run.lastLineAlignment;

            chunk.baselineShift = run.baselineShift;
            chunk.horizontalScale = run.horizontalScale;
            chunk.verticalScale = run.verticalScale;

            // Caps, as Photoshop sets them with OpenType fonts (psd-zoo
            // text/all_caps, text/small_caps): All Caps draws the capitals
            // with the font's capital spacing ("cpsp"); Small Caps uses the
            // font's own small capitals ("smcp") and synthesizes them from
            // scaled-down capitals only when the font has none.
            if (run.fontCaps == 2) {
                chunk.text = chunk.text.toUpper();
                chunk.font.setFeature(QFont::Tag("cpsp"), 1);
            } else if (run.fontCaps == 1) {
                if (featureSubstitutesGlyphs(chunk.font, QFont::Tag("smcp"), chunk.text))
                    chunk.font.setFeature(QFont::Tag("smcp"), 1);
                else
                    chunk.syntheticSmallCaps = true;
            }

            if (chunk.syntheticSmallCaps) {
                QFont smallFont = chunk.font;
                smallFont.setPointSizeF(chunk.font.pointSizeF() * SyntheticSmallCapRatio);
                qreal width = 0;
                for (const QChar &ch : std::as_const(chunk.text)) {
                    const QString drawChar(ch.toUpper());
                    width += chunkAdvance(chunk, ch.isLower() ? smallFont : chunk.font, drawChar);
                }
                chunk.width = width * chunk.horizontalScale;
            } else {
                chunk.width = chunkAdvance(chunk, chunk.font, chunk.text) * chunk.horizontalScale;
            }
            currentLine.chunks.append(chunk);
        }
    }
    if (!currentLine.chunks.isEmpty())
        lines.append(currentLine);

    // Lines without any contributing run (should not happen) reuse the
    // previous line's leading.
    QFont primaryFont;
    for (const auto &line : std::as_const(lines)) {
        if (!line.chunks.isEmpty()) {
            primaryFont = line.chunks.first().font;
            break;
        }
    }
    const QFontMetricsF fm(primaryFont);
    {
        qreal previousLeading = fm.height();
        for (auto &line : lines) {
            if (line.leading <= 0)
                line.leading = previousLeading;
            previousLeading = line.leading;
        }
    }

    // List geometry, in Photoshop's way: the item text of a list starts at
    // the widest marker of the list plus the gap; the marker sits at the
    // paragraph start for a top-level list. A nested list's marker sits
    // where the enclosing list's text starts for bullets, one gap further
    // than the enclosing marker for numbered lists (psd-zoo
    // text/list_bullet_three_tiers, list_numbered_nested_alpha).
    struct ListGeometry {
        qreal widest = 0;
        qreal markerX = 0;   // marker offset from the paragraph start
        qreal textX = 0;     // text offset from the paragraph start
        bool bullet = false;
        bool placed = false;
    };
    QHash<int, ListGeometry> listGeometry;
    for (const auto &line : std::as_const(lines)) {
        if (line.listId < 0)
            continue;
        auto &g = listGeometry[line.listId];
        g.bullet = line.listBullet;
        // Bullets drawn as shapes: the column width, whatever the marker
        // font installed here measures
        if (line.listBulletShape.kind != QtPsdGui::BulletShapeKind::None)
            g.widest = qMax(g.widest, line.listBulletAdvance);
        else if (!line.listMarker.isEmpty())
            g.widest = qMax(g.widest, designAdvance(line.listMarkerFont, line.listMarker));
    }
    for (const auto &line : std::as_const(lines)) {
        if (line.listId < 0 || listGeometry[line.listId].placed)
            continue;
        auto &g = listGeometry[line.listId];
        const auto parent = listGeometry.constFind(line.listParentId);
        if (parent != listGeometry.constEnd() && parent->placed)
            g.markerX = parent->markerX + line.listGap + (parent->bullet ? parent->widest : 0);
        g.textX = g.markerX + g.widest + line.listGap;
        g.placed = true;
    }
    auto listTextX = [&](const Line &line) -> qreal {
        return line.listId < 0 ? 0 : listGeometry.value(line.listId).textX;
    };
    auto drawListMarker = [&](const Line &line, qreal textStartX, qreal baseline) {
        if (line.listMarker.isEmpty() || !line.startsParagraph)
            return;
        const auto g = listGeometry.value(line.listId);
        const QPointF origin(textStartX - g.textX + g.markerX, baseline);
        if (line.listBulletShape.kind != QtPsdGui::BulletShapeKind::None) {
            // Centred in the marker column, at a fixed height over the baseline
            const auto &shape = line.listBulletShape;
            const QPointF c(origin.x() + line.listBulletAdvance / 2 + shape.dx, origin.y() + shape.dy);
            p->save();
            p->setRenderHint(QPainter::Antialiasing, antialiased);
            if (shape.kind == QtPsdGui::BulletShapeKind::Ring) {
                p->setPen(QPen(line.listMarkerColor, shape.stroke));
                p->setBrush(Qt::NoBrush);
                const qreal d = shape.size - shape.stroke;
                p->drawEllipse(QRectF(c.x() - d / 2, c.y() - d / 2, d, d));
            } else {
                p->setPen(Qt::NoPen);
                p->setBrush(line.listMarkerColor);
                const QRectF r(c.x() - shape.size / 2, c.y() - shape.size / 2, shape.size, shape.size);
                if (shape.kind == QtPsdGui::BulletShapeKind::Dot)
                    p->drawEllipse(r);
                else
                    p->drawRect(r);
            }
            p->restore();
            return;
        }
        // The marker is text of the layer: its glyphs are rasterized with
        // the layer's anti-aliasing method, dilated for Strong. It is drawn
        // upright and at its own weight whatever the faux styles of the
        // item's text: psd-zoo has no list with faux bold or faux italic
        // text to tell whether Photoshop passes them on to the marker.
        // Not in rotated point text, which QPainter draws (see drawGlyphs).
        const GlyphStyle markerStyle = GlyphStyle::forRun(
                rotated ? QPsdTextLayerItem::AntiAliasMethod::Other : antiAliasMethod, false, false, true);
        // Text baselines sit on whole pixels (upright text, see drawGlyphs)
        drawGlyphs(QPointF(origin.x(), rotated ? origin.y() : std::round(origin.y())),
                   line.listMarkerFont, line.listMarker,
                   markerStyle, line.listMarkerColor, glyphSnap(0, 1));
    };

    // Vertical advance from the previous line's baseline to this line's
    // baseline: the line's leading plus paragraph spacing at paragraph
    // boundaries.
    auto advanceBefore = [&](int i) -> qreal {
        const Line &line = lines.at(i);
        qreal advance = line.leading;
        if (line.startsParagraph) {
            // Space after the previous paragraph and before this one
            advance += lines.at(i - 1).spaceAfter + line.spaceBefore;
        }
        return advance;
    };

    const QPainterPath textPath = layer->textPath();
    if (!textPath.isEmpty()) {
        // Type on a path: glyphs follow the path one by one, each centred
        // on its position along the path, baseline on the path and rotated
        // to the path's direction there. The text fills the range from
        // textPathStart() to textPathEnd(); glyphs beyond its end are
        // overflow and are not drawn.
        const QPainterPath path = textPath.translated(-QPointF(layer->rect().topLeft()));
        const qreal pathLength = path.length();
        const qreal rangeStart = qBound<qreal>(0, layer->textPathStart(), pathLength);
        const qreal rangeEnd = qBound<qreal>(rangeStart, layer->textPathEnd(), pathLength);
        const qreal rangeLength = rangeEnd - rangeStart;

        // Only the first line: text on a path does not wrap
        const Line *pathLine = nullptr;
        for (const auto &line : std::as_const(lines)) {
            if (!line.chunks.isEmpty()) {
                pathLine = &line;
                break;
            }
        }
        if (pathLine && pathLength > 0) {
            qreal lineWidth = 0;
            for (const auto &chunk : pathLine->chunks)
                lineWidth += chunk.width;
            const auto hAlign = lastLineAlignment(pathLine->chunks.first().alignment,
                                                  pathLine->chunks.first().lastLineAlignment);
            qreal x = 0;
            if (lineWidth < rangeLength) {
                if (hAlign == Qt::AlignHCenter)
                    x = (rangeLength - lineWidth) / 2;
                else if (hAlign == Qt::AlignRight)
                    x = rangeLength - lineWidth;
            }

            bool overflow = false;
            for (const auto &chunk : pathLine->chunks) {
                const QFontMetricsF metrics(chunk.font);
                p->setFont(chunk.font);
                p->setPen(chunk.color);
                // Advances from prefix widths keep the font's kerning
                qreal previousPrefix = 0;
                for (qsizetype i = 0; i < chunk.text.size(); ++i) {
                    qsizetype next = i + 1;
                    if (chunk.text.at(i).isHighSurrogate() && next < chunk.text.size())
                        ++next;
                    const QString glyph = chunk.text.mid(i, next - i);
                    const qreal prefix = metrics.horizontalAdvance(chunk.text.left(next));
                    const qreal advance = (prefix - previousPrefix) * chunk.horizontalScale;
                    previousPrefix = prefix;
                    i = next - 1;
                    if (x + advance > rangeLength + 0.5) {
                        overflow = true;
                        break;
                    }
                    const qreal centre = rangeStart + x + advance / 2;
                    x += advance;
                    if (glyph.trimmed().isEmpty())
                        continue;
                    const qreal percent = path.percentAtLength(qMin(centre, pathLength));
                    p->save();
                    p->translate(path.pointAtPercent(percent));
                    p->rotate(-path.angleAtPercent(percent));
                    p->translate(-advance / 2, -chunk.baselineShift);
                    chunk.style.shear(p);
                    if (chunk.horizontalScale != 1.0 || chunk.verticalScale != 1.0)
                        p->scale(chunk.horizontalScale, chunk.verticalScale);
                    drawGlyphs(QPointF(0, 0), chunk.font, glyph, chunk.style, chunk.color,
                               GlyphSnap());
                    p->restore();
                }
                if (overflow)
                    break;
            }
        }
    } else if (isPointText && layer->orientation() == Qt::Vertical) {
        // Vertical point text (psd-zoo text/vertical): Photoshop sets each
        // line as a column running down from the anchor, Latin glyphs
        // rotated 90 degrees clockwise (their tops face right). Across the
        // column the glyphs' cap height is centred on the column's centre
        // line, the anchor's x (verticalBaselineOffset()). Further lines are
        // further columns to the left, one leading apart.
        // The glyphs stay with QPainter::drawText() (keepsPainterText):
        // filled from their outlines at their fractional positions they
        // land as well across the column but worse along it (r and t of
        // that file run into each other, 77.0 strict instead of 92.7).
        qreal columnX = layer->textOrigin().x() - layer->rect().left();
        const qreal anchorY = layer->textOrigin().y() - layer->rect().top();
        for (int i = 0; i < lines.size(); ++i) {
            const auto &line = lines.at(i);
            if (i > 0)
                columnX -= advanceBefore(i);
            if (line.chunks.isEmpty())
                continue;

            qreal columnLength = 0;
            for (const auto &chunk : line.chunks)
                columnLength += chunk.width;
            // Left/centre/right alignment of a horizontal line is
            // top/centre/bottom alignment of a column
            const auto align = lastLineAlignment(line.chunks.first().alignment,
                                                 line.chunks.first().lastLineAlignment);
            qreal y = anchorY;
            if (align == Qt::AlignHCenter)
                y = anchorY - columnLength / 2;
            else if (align == Qt::AlignRight)
                y = anchorY - columnLength;

            for (const auto &chunk : line.chunks) {
                const qreal em = chunk.em;
                // QPainter::drawText() puts a glyph rotated by 90 degrees on
                // a quarter pixel across the column, cutting the position
                // down (see drawGlyphs): round to the nearest quarter here so
                // that it lands on the nearest one, as Photoshop's pixels do
                // (91.5 for the 91.469 of psd-zoo text/vertical; cut down,
                // 91.25, the file scores 74.8 strict instead of 92.7)
                const qreal baselineX = qRound((columnX - verticalBaselineOffset(chunk.font, em)
                                                + chunk.baselineShift) * 4) / 4.0;
                p->save();
                p->setFont(chunk.font);
                p->setPen(chunk.color);
                p->translate(baselineX, y);
                p->rotate(90);
                chunk.style.shear(p);
                if (chunk.horizontalScale != 1.0)
                    p->scale(chunk.horizontalScale, 1.0);
                drawGlyphs(QPointF(0, 0), chunk.font, chunk.text, chunk.style, chunk.color,
                           GlyphSnap());
                p->restore();
                y += chunk.width;
            }
        }
    } else if (isPointText) {
        if (rotated) {
            p->save();
            p->translate(rotationOrigin);
            p->rotate(rotation);
            p->translate(-rotationOrigin);
        }
        // Point text: textOrigin is the baseline anchor of the first line
        const qreal anchorX = layer->textOrigin().x() - layer->rect().left();
        qreal baselineY = layer->textOrigin().y() - layer->rect().top();

        for (int i = 0; i < lines.size(); ++i) {
            const auto &line = lines.at(i);
            if (i > 0)
                baselineY += advanceBefore(i);
            if (line.chunks.isEmpty())
                continue;

            // Calculate total line width
            qreal lineWidth = 0;
            for (const auto &chunk : line.chunks)
                lineWidth += chunk.width;

            // Position based on alignment. Point text never wraps, so every
            // line of a justified paragraph is aligned like its last line.
            const auto hAlign = lastLineAlignment(line.chunks.first().alignment,
                                                  line.chunks.first().lastLineAlignment);
            qreal x = anchorX;
            if (hAlign == Qt::AlignHCenter)
                x = anchorX - lineWidth / 2;
            else if (hAlign == Qt::AlignRight)
                x = anchorX - lineWidth;
            // List items: the text moves right by the marker column, also
            // for centered text (psd-zoo text/list_bullet_centered)
            x += listTextX(line);
            drawListMarker(line, x, baselineY);

            for (const auto &chunk : line.chunks) {
                p->setFont(chunk.font);
                p->setPen(chunk.color);
                // Photoshop places baselines on whole pixels (upright
                // text, see drawGlyphs)
                const qreal adjustedY = rotated ? baselineY - chunk.baselineShift
                                                : std::round(baselineY - chunk.baselineShift);

                const bool needsTransform = chunk.style.fauxItalic || chunk.horizontalScale != 1.0
                                           || chunk.verticalScale != 1.0;

                if (chunk.syntheticSmallCaps) {
                    // Synthesized small caps: draw character by character
                    qreal cx = x;
                    for (const QChar &ch : chunk.text) {
                        QFont f = chunk.font;
                        const QString drawChar = QString(ch.toUpper());
                        if (ch.isLower())
                            f.setPointSizeF(f.pointSizeF() * SyntheticSmallCapRatio);
                        p->setFont(f);
                        // The dilation follows the character's own em size
                        // (dilatedGlyphs() at the glyphs' size)
                        if (needsTransform) {
                            p->save();
                            p->translate(cx, adjustedY);
                            chunk.style.shear(p);
                            if (chunk.horizontalScale != 1.0 || chunk.verticalScale != 1.0)
                                p->scale(chunk.horizontalScale, chunk.verticalScale);
                            drawChunk(QPointF(0, 0), f, drawChar, chunk,
                                      glyphSnap(cx, chunk.horizontalScale));
                            p->restore();
                        } else {
                            drawChunk(QPointF(cx, adjustedY), f, drawChar, chunk, glyphSnap(0, 1));
                        }
                        cx += chunkAdvance(chunk, f, drawChar) * chunk.horizontalScale;
                    }
                    x = cx;
                } else if (needsTransform) {
                    p->save();
                    p->translate(x, adjustedY);
                    chunk.style.shear(p);
                    if (chunk.horizontalScale != 1.0 || chunk.verticalScale != 1.0)
                        p->scale(chunk.horizontalScale, chunk.verticalScale);
                    drawChunk(QPointF(0, 0), chunk.font, chunk.text, chunk,
                              glyphSnap(x, chunk.horizontalScale));
                    p->restore();
                    x += chunk.width;
                } else {
                    drawChunk(QPointF(x, adjustedY), chunk.font, chunk.text, chunk,
                              glyphSnap(0, 1));
                    x += chunk.width;
                }
            }
        }
        if (rotated)
            p->restore();
    } else {
        // Paragraph (box) text: lines wrap at the frame width; every wrapped
        // line advances by the leading, baseline to baseline.
        qreal drawLeft, drawTop, drawWidth;
        if (hasParagraphFrame) {
            drawLeft = layer->textFrame().left() - layer->rect().left();
            drawTop = layer->textFrame().top() - layer->rect().top();
            drawWidth = layer->textFrame().width();
        } else {
            // Use bounds offset for positioning (matches old behavior)
            const QPointF boundsOffset = layer->bounds().topLeft() - QPointF(layer->rect().topLeft());
            drawLeft = boundsOffset.x();
            drawTop = boundsOffset.y();
            drawWidth = layer->bounds().isEmpty() ? layer->rect().width() : layer->bounds().width();
        }

        // The first baseline sits one ascender height below the frame top,
        // like Photoshop's; without a "d" glyph, one cap height puts the
        // capitals at the top edge.
        const qreal ascent = ascenderHeight(primaryFont);
        qreal baselineY = drawTop + (ascent > 0 ? ascent : fm.capHeight());
        bool firstVisualLine = true;
        for (int i = 0; i < lines.size(); ++i) {
            const auto &line = lines.at(i);
            // Paragraph spacing; the leading is added per visual line below
            if (i > 0 && line.startsParagraph)
                baselineY += lines.at(i - 1).spaceAfter + line.spaceBefore;
            if (line.chunks.isEmpty()) {
                if (!firstVisualLine)
                    baselineY += line.leading;
                firstVisualLine = false;
                continue;
            }

            // Laid out larger for the fonts' own advances
            // (designLayoutScale(): one scale for the paragraph, the one of
            // its largest font); a paragraph with a run set in a colour
            // bitmap font is laid out at its own size, as the strikes do
            // not scale with the layout.
            bool designLayout = true;
            qreal largestPixelSize = 0;
            // A word wider than the box stays in one line
            qreal extent = drawWidth;
            for (const auto &chunk : line.chunks) {
                if (colorBitmapEmScale(chunk.font) != 1)
                    designLayout = false;
                largestPixelSize = qMax(largestPixelSize, fontPixelSize(chunk.font));
                extent = qMax(extent, lineExtentBound(chunk.font, chunk.text.size()));
            }
            const qreal k = designLayout ? designLayoutScale(largestPixelSize, extent) : 1;
            auto layoutFont = [k](const QFont &f, const GlyphStyle &style = {}) {
                return designFont(f, k, style);
            };

            QString lineText;
            QList<QTextLayout::FormatRange> formats;
            for (const auto &chunk : line.chunks) {
                QTextLayout::FormatRange range;
                range.start = lineText.size();
                range.length = chunk.text.size();
                QTextCharFormat fmt;
                QFont chunkFont = chunk.font;
                // Qt's synthesized small caps: capitals at 70 % of the size
                if (chunk.syntheticSmallCaps)
                    chunkFont.setCapitalization(QFont::SmallCaps);
                fmt.setFont(layoutFont(chunkFont, chunk.style));
                fmt.setForeground(chunk.color);
                // The run's faux styles, for drawLineInk()
                fmt.setProperty(FauxBoldProperty, chunk.style.fauxBold);
                fmt.setProperty(FauxItalicProperty, chunk.style.fauxItalic);
                range.format = fmt;
                formats.append(range);
                lineText += chunk.text;
            }

            const auto &firstChunk = line.chunks.first();
            const auto hAlign = static_cast<Qt::Alignment>(firstChunk.alignment & Qt::AlignHorizontal_Mask);

            QTextLayout layout(lineText, layoutFont(firstChunk.font));
            QTextOption textOption;
            textOption.setWrapMode(QTextOption::WordWrap);
            textOption.setAlignment(hAlign);
            layout.setTextOption(textOption);
            layout.setFormats(formats);

            layout.beginLayout();
            bool firstLineOfParagraph = line.startsParagraph;
            while (true) {
                QTextLine textLine = layout.createLine();
                if (!textLine.isValid())
                    break;
                qreal indentLeft = line.startIndent + listTextX(line);
                if (firstLineOfParagraph)
                    indentLeft += line.firstLineIndent;
                const qreal lineWidth = qMax<qreal>(0, drawWidth - indentLeft - line.endIndent);
                textLine.setLineWidth(lineWidth * k);
                if (!firstVisualLine)
                    baselineY += line.leading;
                // "Justify Last Right / Centered": Qt leaves the last line
                // of a justified paragraph at the left. A line that ends at
                // a soft line break is not the last of its paragraph, but
                // Qt does not justify it either, so it moves as well.
                qreal shift = 0;
                if (hAlign == Qt::AlignJustify && !line.justifyAll
                    && textLine.textStart() + textLine.textLength() >= lineText.size()) {
                    const auto lastAlign = lastLineAlignment(hAlign, line.lastLineAlignment);
                    // Trailing blanks hang over the edge of the box
                    const QString lineString = lineText.mid(textLine.textStart(), textLine.textLength());
                    qsizetype blanks = 0;
                    while (blanks < lineString.size() && lineString.at(lineString.size() - 1 - blanks).isSpace())
                        ++blanks;
                    const qreal inkWidth = (textLine.cursorToX(int(textLine.textStart() + lineString.size() - blanks))
                        - textLine.cursorToX(textLine.textStart())) / k;
                    const qreal free = qMax<qreal>(0, lineWidth - inkWidth);
                    if (lastAlign == Qt::AlignRight)
                        shift = free;
                    else if (lastAlign == Qt::AlignHCenter)
                        shift = free / 2;
                }
                // Photoshop places baselines on whole pixels
                textLine.setPosition(QPointF((indentLeft + shift) * k,
                                             std::round(baselineY) * k - textLine.ascent()));
                firstVisualLine = false;
                firstLineOfParagraph = false;
            }
            layout.endLayout();

            if (line.startsParagraph && layout.lineCount() > 0) {
                const QTextLine firstTextLine = layout.lineAt(0);
                drawListMarker(line, drawLeft + firstTextLine.naturalTextRect().left() / k,
                               (firstTextLine.y() + firstTextLine.ascent()) / k);
            }

            for (int li = 0; li < layout.lineCount(); ++li) {
                const QTextLine textLine = layout.lineAt(li);
                // Every line of a justified paragraph is stretched but the
                // last one, which only justify-all (6) stretches too
                std::unique_ptr<QTextLayout> stretched;
                if (hAlign == Qt::AlignJustify
                    && (li + 1 < layout.lineCount() || (line.justifyAll && line.endsParagraph))) {
                    stretched = justifiedLine(layout, formats, li, textLine.width(), line.maxWordSpacing);
                }
                const qreal lineBaseline = (textLine.y() + textLine.ascent()) / k;
                p->save();
                p->translate(drawLeft, 0);
                // From the glyph outlines, at their fractional positions,
                // every run in its own style (GlyphStyle)
                const QTextLayout &drawn = stretched ? *stretched : layout;
                const QTextLine drawnLine = stretched ? stretched->lineAt(0) : textLine;
                if (!drawLineInk(p, drawn, drawnLine, antialiased,
                                 glyphSnap(drawLeft, 1), 1 / k)) {
                    firstChunk.style.shear(p, lineBaseline);
                    p->scale(1 / k, 1 / k);
                    drawnLine.draw(p, QPointF(0, 0));
                }
                p->restore();
            }
        }
    }
}

QT_END_NAMESPACE
