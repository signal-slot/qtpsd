// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDLISTMARKER_H
#define QPSDLISTMARKER_H

#include <QtCore/QChar>
#include <QtCore/QString>
#include <QtPsdGui/qpsdguiglobal.h>

QT_BEGIN_NAMESPACE

namespace QtPsdGui {

// Marker format of a Photoshop list paragraph (text layers with lists).
// The list kind is stored in the Txt2 engine data as a predefined list style
// tag (kPredefinedNumericListStyleTag, kPredefinedUppercaseAlphaListStyleTag,
// ... ) or as a custom list definition; reading that is the caller's job.
enum class ListMarkerKind {
    Bullet,     // fixed glyph (default "•"; "-", "○", "▪" ... for the other
                // predefined bullet styles and custom lists)
    Decimal,    // 1, 2, 3 ...
    UpperAlpha, // A, B, ... Z, AA, ...
    LowerAlpha, // a, b, ... z, aa, ...
    UpperRoman, // I, II, III, ...
    LowerRoman  // i, ii, iii, ...
};

// Everything needed to format the marker of one list. Markers of nested
// levels are just different styles; layout and indentation are not part of
// this helper.
struct ListMarkerStyle
{
    ListMarkerKind kind = ListMarkerKind::Bullet;
    QChar bullet = QChar(u'•'); // used when kind is Bullet
    int start = 1;              // value of the first item (index 0), lists
                                // whose numbering does not begin at 1
    QString prefix;             // put before the marker body, e.g. "("
    QString suffix;             // put after the marker body, e.g. "."
    int minDigits = 0;          // zero-pad decimal values to at least this
                                // many digits (Photoshop's "0-prefixed"
                                // numeric styles use 2 and 3); 0 = no padding
};

// Returns the marker text of the item at `index` (0 = first item) as
// prefix + body + suffix, where the body is the bullet character or the
// formatted number. The bullet kind ignores `index` and `start`. For a
// negative `index` an empty string is returned.
//
// Alpha markers overflow like Photoshop: 26 -> "z", 27 -> "aa". Values below
// 1 (possible with a zero or negative `start`) fall back to decimal digits.
// Roman markers cover 1..3999 (MMMCMXCIX); values outside that range fall
// back to decimal digits.
Q_PSDGUI_EXPORT QString markerText(const ListMarkerStyle &style, int index);

// Photoshop draws the bullets of its predefined bullet lists as small
// shapes whose size follows the text size but not the font (the marker font
// of a fallback differs much), so they are painted as vector shapes.
enum class BulletShapeKind {
    None,   // not a bullet with a vector shape; draw the glyph
    Dot,    // filled circle, U+2022
    Square, // filled square, U+25AA
    Ring    // circle outline, U+25E6 and U+25CB
};

struct BulletShape
{
    BulletShapeKind kind = BulletShapeKind::None;
    qreal size = 0;   // diameter of the dot / ring (outer), side of the square
    qreal stroke = 0; // line width of the ring (inside the outer diameter)
    // Centre of the shape relative to the marker's origin on the baseline:
    // dx is added to the middle of the marker column (half of the advance of
    // "•"), dy is the offset from the baseline (negative = above).
    qreal dx = 0;
    qreal dy = 0;
};

// Geometry of the bullet `bullet` for text of em size `emSize` (px, the font
// size of the list item). Bold text gets a slightly larger dot. Independent
// of any installed font.
Q_PSDGUI_EXPORT BulletShape bulletShape(QChar bullet, qreal emSize, bool bold = false);

} // namespace QtPsdGui

QT_END_NAMESPACE

#endif // QPSDLISTMARKER_H
