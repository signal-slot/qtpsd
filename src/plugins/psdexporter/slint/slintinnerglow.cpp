// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtCore/QtMath>
#include <QtGui/QImage>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdGui/qpsdguiglobal.h>

#include <algorithm>
#include <cmath>

QT_BEGIN_NAMESPACE

// ---- Centre inner glow and satin of image layers -----------------------------
// Both effects follow the blurred coverage of the layer. Photoshop blurs it with
// a triangle kernel of half-width "size" on each axis; Slint blurs a box shadow
// with a Gaussian of sigma = blur / 2, the closest one has the same variance:
// blur = 2 size / sqrt(6).
//
// A blurred rectangle without its source is the drop shadow of a Rectangle that
// lies outside of a clipping parent (a transparent Rectangle casts no shadow).
//
// Only outputImageShadows() uses these functions; it checks that the layer is an
// opaque rectangle.

namespace SlintExport {

// Coverage of a blurred half-plane at x pixels inside its edge
static qreal slintBlurredEdge(qreal x, qreal size)
{
    if (size <= 0)
        return x > 0 ? 1 : 0;
    const qreal t = qBound(-1.0, x / size, 1.0);
    return t >= 0 ? 1 - (1 - t) * (1 - t) / 2 : (1 + t) * (1 + t) / 2;
}

// The blend mode over one opaque colour, for the modes whose opacity mixes the
// backdrop with the blend result and whose result is known to be Photoshop's.
// Drawing the returned colour with Normal blending gives the same picture
std::optional<QColor> slintEffectBlend(QPsdBlend::Mode mode, const QColor &backdrop, const QColor &color)
{
    switch (mode) {
    case QPsdBlend::Multiply:
    case QPsdBlend::Screen:
    case QPsdBlend::Overlay:
    case QPsdBlend::HardLight:
    case QPsdBlend::PinLight:
    case QPsdBlend::Darken:
    case QPsdBlend::Lighten:
    case QPsdBlend::DarkerColor:
    case QPsdBlend::LighterColor:
    case QPsdBlend::Exclusion:
    case QPsdBlend::Subtract:
    case QPsdBlend::Divide:
        break;
    default:
        return slintIsPlainBlend(mode) ? std::make_optional(color) : std::nullopt;
    }
    QImage result(1, 1, QImage::Format_ARGB32_Premultiplied);
    result.fill(backdrop);
    QImage source(1, 1, QImage::Format_ARGB32_Premultiplied);
    source.fill(color);
    QtPsdGui::customBlend(result, source, mode, 1.0);
    return QColor(result.pixel(0, 0));
}

} // namespace SlintExport

using namespace SlintExport;

// The glow is the blurred coverage itself: half its strength on the edge, all of
// it size pixels inside. inset is how far the visible Image lies inside the
// layer's rect (an inner stroke)
QPsdExporterSlintPlugin::Element QPsdExporterSlintPlugin::centerGlowElement(const QColor &color, qreal size, qreal inset) const
{
    Element box;
    box.type = "Rectangle";
    box.properties.insert("clip", true);

    const auto parentSize = [](const char *property, qreal extra) {
        const QString size = "parent."_L1 + QLatin1StringView(property);
        return extra > 0 ? size + " + "_L1 + slintLength(extra) : size;
    };
    // The caster is as large as the layer and ends left of the box
    const qreal gap = (2 * inset + 1) * horizontalScale;
    QColor opaque = color;
    opaque.setAlpha(255);
    Element caster;
    caster.type = "Rectangle";
    caster.properties.insert("x", QString("-parent.width - "_L1 + slintLength(gap)));
    caster.properties.insert("y", slintLength(-inset * verticalScale));
    caster.properties.insert("width", parentSize("width", 2 * inset * horizontalScale));
    caster.properties.insert("height", parentSize("height", 2 * inset * verticalScale));
    caster.properties.insert("background", colorToSlint(opaque));
    caster.properties.insert("drop-shadow-color", colorToSlint(color));
    caster.properties.insert("drop-shadow-offset-x", parentSize("width", gap - inset * horizontalScale));
    caster.properties.insert("drop-shadow-blur", slintLength(slintTriangleBlur(size) * unitScale));
    box.children.append(caster);
    return box;
}

// Satin has the strength f = |B(p + d) - B(p - d)|, B the blurred coverage and d
// the light offset, or 1 - f when it is inverted. The merged image of psd-zoo
// effect/satin follows this law within one level.
//
// On a layer of one colour every pixel is a mix of two colours, known at export
// time. Along the edges f depends on one axis: a linear gradient. In the corners
// it depends on both; there two casters draw B1 (1 - B2) for B1 - B2, B1 being
// the larger one, which is approximate where B2 > 0 and B1 < 1. Without a form:
// layers of several colours, and layers smaller than two strips.
std::optional<QPsdExporterSlintPlugin::Element> QPsdExporterSlintPlugin::satinElement(
    const QPsdAbstractLayerItem *item, const std::optional<QColor> &pixels, qreal inset, bool *corners) const
{
    *corners = false;
    const auto info = item->record().additionalLayerInformation();
    const QVariant block = info.contains("lmfx") ? info.value("lmfx") : info.value("lfx2");
    const auto data = block.value<QPsdDescriptor>().data().value("ChFX").value<QPsdDescriptor>().data();
    const auto color = slintEffectColor(data.value("Clr "));
    if (!pixels || !color || !data.value("enab", false).toBool() || !slintLinearContour(data.value("MpgS")))
        return std::nullopt;
    const auto blended = slintEffectBlend(QPsdBlend::from(data.value("Md  ").value<QPsdEnum>().value()), *pixels, *color);
    if (!blended)
        return std::nullopt;

    const qreal opacity = qBound(0.0, slintEffectNumber(data, "Opct", 50) / 100, 1.0);
    const qreal angle = qDegreesToRadians(slintEffectNumber(data, "lagl", 19));
    const qreal distance = qBound(0.0, slintEffectNumber(data, "Dstn", 11), 30000.0);
    const qreal size = qBound(0.0, slintEffectNumber(data, "blur", 14), 250.0);
    const int dx = qRound(std::cos(angle) * distance);
    const int dy = -qRound(std::sin(angle) * distance);
    const int stripX = qAbs(dx) + qCeil(size);
    const int stripY = qAbs(dy) + qCeil(size);
    const bool shifted = dx != 0 || dy != 0; // else f is 0 everywhere
    if (shifted && (item->rect().width() < 2 * stripX || item->rect().height() < 2 * stripY))
        return std::nullopt;

    // The colours for f = 0 and f = 1
    const bool invert = data.value("Invr", false).toBool();
    const auto at = [&](qreal f) {
        const qreal alpha = opacity * (invert ? 1 - f : f);
        const auto mix = [alpha](int from, int to) { return qRound(from + (to - from) * alpha); };
        return QColor(mix(pixels->red(), blended->red()), mix(pixels->green(), blended->green()),
                      mix(pixels->blue(), blended->blue()));
    };
    const QColor zero = at(0);
    const QColor one = at(1);

    Element area;
    area.type = "Rectangle";
    area.properties.insert("background", colorToSlint(zero));
    const auto rectangle = [&](const QString &x, const QString &y, const QString &width, const QString &height) {
        Element e;
        e.type = "Rectangle";
        e.properties.insert("x", x);
        e.properties.insert("y", y);
        e.properties.insert("width", width);
        e.properties.insert("height", height);
        return e;
    };
    const auto horizontal = [this](qreal pixels) { return slintLength(pixels * horizontalScale); };
    const auto vertical = [this](qreal pixels) { return slintLength(pixels * verticalScale); };

    // The gradient from the edge of the layer inwards, or to the edge (reverse)
    const auto gradient = [&](int strip, int shift, const QPointF &direction, bool reverse) {
        QList<QColor> colors;
        for (int i = 0; i < strip; ++i) {
            const qreal x = (reverse ? strip - 1 - i : i) + 0.5;
            colors.append(at(qAbs(slintBlurredEdge(x + shift, size) - slintBlurredEdge(x - shift, size))));
        }
        QGradientStops stops;
        for (int i = 0; i < strip; ++i) {
            // One stop per pixel centre, without those inside a run of one colour
            if (i > 0 && i + 1 < strip && colors.at(i) == colors.at(i - 1) && colors.at(i) == colors.at(i + 1))
                continue;
            stops.append({ (i + 0.5) / strip, colors.at(i) });
        }
        QLinearGradient linear(QPointF(), direction);
        linear.setStops(stops);
        return slintGradientBrush(&linear, SlintGradientTarget::Background);
    };
    for (const bool far : { false, true }) {
        if (dx != 0) {
            Element strip = rectangle(far ? "parent.width - "_L1 + horizontal(stripX) : horizontal(0), vertical(stripY),
                                      horizontal(stripX), "parent.height - "_L1 + vertical(2 * stripY));
            strip.properties.insert("background", gradient(stripX, dx, QPointF(1, 0), far));
            area.children.append(strip);
        }
        if (dy != 0) {
            Element strip = rectangle(horizontal(stripX), far ? "parent.height - "_L1 + vertical(stripY) : vertical(0),
                                      "parent.width - "_L1 + horizontal(2 * stripX), vertical(stripY));
            strip.properties.insert("background", gradient(stripY, dy, QPointF(0, 1), far));
            area.children.append(strip);
        }
    }

    // One cell of a corner; cell is relative to the strips' crossing
    const auto corner = [&](bool right, bool bottom, const QRectF &cell) {
        Element clip = rectangle(right ? "parent.width - "_L1 + horizontal(stripX - cell.x()) : horizontal(cell.x()),
                                 bottom ? "parent.height - "_L1 + vertical(stripY - cell.y()) : vertical(cell.y()),
                                 horizontal(cell.width()), vertical(cell.height()));
        clip.properties.insert("clip", true);
        const auto coverage = [&](int sign) { // B(p + sign * d) in the middle of the cell
            const QPointF p = cell.center() + sign * QPointF(dx, dy);
            return slintBlurredEdge(right ? stripX - p.x() : p.x(), size)
                * slintBlurredEdge(bottom ? stripY - p.y() : p.y(), size);
        };
        const int larger = coverage(1) >= coverage(-1) ? 1 : -1;
        const auto cast = [&](int sign, const QColor &color) {
            // Two strips long: the far edges of the caster stay out of the cell
            const qreal x = (right ? -stripX : 0) - sign * dx - cell.x();
            const qreal y = (bottom ? -stripY : 0) - sign * dy - cell.y();
            const qreal away = 5 * stripX;
            Element caster = rectangle(horizontal(x - away), vertical(y), horizontal(2 * stripX), vertical(2 * stripY));
            caster.properties.insert("background", colorToSlint(color));
            caster.properties.insert("drop-shadow-color", colorToSlint(color));
            caster.properties.insert("drop-shadow-offset-x", horizontal(away));
            caster.properties.insert("drop-shadow-blur", slintLength(slintTriangleBlur(size) * unitScale));
            clip.children.append(caster);
        };
        cast(larger, one);
        cast(-larger, zero);
        area.children.append(clip);
    };
    for (const bool bottom : { false, true }) {
        for (const bool right : { false, true }) {
            if (!shifted)
                continue;
            *corners = true;
            // Where one shift covers more along x and the other along y, each
            // quarter has an order of its own
            const int towards = (right ? -dx : dx) * (bottom ? -dy : dy);
            if (towards >= 0) {
                corner(right, bottom, QRectF(0, 0, stripX, stripY));
                continue;
            }
            const int halfX = stripX / 2;
            const int halfY = stripY / 2;
            corner(right, bottom, QRectF(0, 0, halfX, halfY));
            corner(right, bottom, QRectF(halfX, 0, stripX - halfX, halfY));
            corner(right, bottom, QRectF(0, halfY, halfX, stripY - halfY));
            corner(right, bottom, QRectF(halfX, halfY, stripX - halfX, stripY - halfY));
        }
    }
    if (inset <= 0)
        return area;

    // Only the part inside the inner stroke shows
    area.properties.insert("x", horizontal(-inset));
    area.properties.insert("y", vertical(-inset));
    area.properties.insert("width", QString("parent.width + "_L1 + horizontal(2 * inset)));
    area.properties.insert("height", QString("parent.height + "_L1 + vertical(2 * inset)));
    Element box;
    box.type = "Rectangle";
    box.properties.insert("clip", true);
    box.children.append(area);
    return box;
}

QT_END_NAMESPACE
