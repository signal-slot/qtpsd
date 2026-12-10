// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdlistmarker.h"

QT_BEGIN_NAMESPACE

namespace QtPsdGui {

namespace {

// Bijective base-26 letter sequence like Photoshop (and Excel columns):
// 1 -> "a" ... 26 -> "z", 27 -> "aa".
QString alphaText(qint64 value, QChar base)
{
    QString text;
    while (value > 0) {
        --value;
        text.prepend(QChar(char16_t(base.unicode() + ushort(value % 26))));
        value /= 26;
    }
    return text;
}

// Classic subtractive roman numerals, valid for 1..3999.
QString romanText(int value, bool upper)
{
    static const struct {
        int value;
        const char *numeral;
    } numerals[] = {
        { 1000, "M" }, { 900, "CM" }, { 500, "D" }, { 400, "CD" },
        { 100, "C" }, { 90, "XC" }, { 50, "L" }, { 40, "XL" },
        { 10, "X" }, { 9, "IX" }, { 5, "V" }, { 4, "IV" }, { 1, "I" }
    };

    QString text;
    int rest = value;
    for (const auto &n : numerals) {
        while (rest >= n.value) {
            text += QLatin1String(n.numeral);
            rest -= n.value;
        }
    }
    return upper ? text : text.toLower();
}

QString decimalText(qint64 value, int minDigits)
{
    const bool negative = value < 0;
    const quint64 magnitude = negative ? quint64(-(value + 1)) + 1 : quint64(value);
    QString digits = QString::number(magnitude);
    while (minDigits > 0 && digits.size() < minDigits)
        digits.prepend(QLatin1Char('0'));
    if (negative)
        digits.prepend(QLatin1Char('-'));
    return digits;
}

} // namespace

QString markerText(const ListMarkerStyle &style, int index)
{
    if (index < 0)
        return QString();

    QString body;
    switch (style.kind) {
    case ListMarkerKind::Bullet:
        // Bullets do not count: every item gets the same character.
        body = QString(style.bullet);
        break;
    case ListMarkerKind::Decimal:
        body = decimalText(qint64(style.start) + index, style.minDigits);
        break;
    case ListMarkerKind::UpperAlpha:
    case ListMarkerKind::LowerAlpha: {
        const qint64 value = qint64(style.start) + index;
        if (value < 1) { // Photoshop cannot number an alpha list below "a"
            body = decimalText(value, style.minDigits);
            break;
        }
        const QChar base = style.kind == ListMarkerKind::UpperAlpha
                               ? QChar(u'A') : QChar(u'a');
        body = alphaText(value, base);
        break;
    }
    case ListMarkerKind::UpperRoman:
    case ListMarkerKind::LowerRoman: {
        const qint64 value = qint64(style.start) + index;
        if (value < 1 || value > 3999) { // outside the roman range: decimal
            body = decimalText(value, style.minDigits);
            break;
        }
        body = romanText(int(value), style.kind == ListMarkerKind::UpperRoman);
        break;
    }
    }

    return style.prefix + body + style.suffix;
}

BulletShape bulletShape(QChar bullet, qreal emSize, bool bold)
{
    // Calibrated against the Photoshop composites of psd-zoo text/list_bullet*
    BulletShape shape;
    switch (bullet.unicode()) {
    case 0x2022:
        shape.kind = BulletShapeKind::Dot;
        shape.size = emSize * (bold ? 0.245 : 0.215);
        shape.dx = 0;
        shape.dy = -0.367 * emSize;
        break;
    case 0x25AA:
        shape.kind = BulletShapeKind::Square;
        shape.size = emSize * 0.215;
        // Centred in its column, like the ring: with the first tier's column
        // as wide as the text font's own bullet (QPsdTextItem), the square
        // and the ring of psd-zoo text/list_bullet_three_tiers and
        // text/list_nested (20 px) sit 0.60 px and 1.00 px right of the
        // -0.03 em and -0.05 em these had, i.e. at 0
        shape.dx = 0;
        shape.dy = -0.30 * emSize;
        break;
    case 0x25E6:
    case 0x25CB:
        shape.kind = BulletShapeKind::Ring;
        shape.size = emSize * 0.26;
        shape.stroke = emSize * 0.045;
        shape.dx = 0;
        shape.dy = -0.325 * emSize;
        break;
    default:
        return shape;
    }
    return shape;
}

} // namespace QtPsdGui

QT_END_NAMESPACE
