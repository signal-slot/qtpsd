// Copyright (C) 2027 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtCore/QtMath>
#include <QtGui/QLinearGradient>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <cmath>

QT_BEGIN_NAMESPACE

// ---- Bevel and emboss of image layers ----------------------------------------
// The technique Smooth raises the layer along its edge. Pixel i from the edge of
// an opaque rectangle has the slope p = 1 - (i + 0.5) / r, r being the size of an
// inner bevel and the half inside the layer of an emboss or pillow emboss. The
// light shades it by n = (p * towards + up) / sqrt(1 + p^2), with "towards" the
// part of the light that comes from the side of the edge and "up" the sine of
// its altitude. A flat pixel has n = up: a brighter one gets the highlight and a
// darker one the shadow, each in proportion to its distance from "up".
// The merged images of psd-zoo bevel/ follow this law along the edges; all of
// them have the light at 90 degrees, altitude 30 degrees and depth 100%.
//
// Each edge is a Rectangle with a linear gradient, one stop per pixel centre.
// Where two edges meet Photoshop rounds the slope; the strips just abut there,
// which is reported.
//
// Only outputImageShadows() uses this; it checks that the layer is an opaque
// rectangle.

namespace SlintExport {

static QByteArray slintBevelEnum(const QHash<QByteArray, QVariant> &data, const QByteArray &key)
{
    return data.value(key).value<QPsdEnum>().value();
}

// Is the highlight or shadow the same as its colour drawn with Normal blending,
// whatever lies beneath: white with Screen, black with Multiply
static bool slintBevelBlendsNormally(const QHash<QByteArray, QVariant> &data, const QByteArray &colorKey,
                                     const QByteArray &modeKey, const QColor &color, QPsdBlend::Mode mode)
{
    const auto value = slintEffectColor(data.value(colorKey));
    if (!value || value->rgb() != color.rgb())
        return false;
    const auto blend = QPsdBlend::from(slintBevelEnum(data, modeKey));
    return blend == mode || blend == QPsdBlend::Normal;
}

} // namespace SlintExport

using namespace SlintExport;

// The four strips, in the coordinates of the layer's rect; none when the effect
// has no native form, then it stays reported as a whole. What the strips leave
// out or only approximate goes into omitted.
QList<QPsdExporterSlintPlugin::Element> QPsdExporterSlintPlugin::bevelElements(
    const QPsdAbstractLayerItem *item, QStringList *omitted) const
{
    const auto info = item->record().additionalLayerInformation();
    const QVariant block = info.contains("lmfx") ? info.value("lmfx") : info.value("lfx2");
    const auto data = block.value<QPsdDescriptor>().data().value("ebbl").value<QPsdDescriptor>().data();

    const QByteArray style = slintBevelEnum(data, "bvlS");
    const bool halfInside = style == "Embs" || style == "PlEb";
    if (!data.value("enab", false).toBool() || (style != "InrB" && !halfInside)
        || slintBevelEnum(data, "bvlT") != "SfBL" || slintBevelEnum(data, "bvlD") != "In  "
        || slintEffectNumber(data, "Sftn", 0) > 0 || !slintLinearContour(data.value("TrnS"))
        || data.value("useShape", false).toBool() || data.value("useTexture", false).toBool()
        || !slintBevelBlendsNormally(data, "hglC", "hglM", Qt::white, QPsdBlend::Screen)
        || !slintBevelBlendsNormally(data, "sdwC", "sdwM", Qt::black, QPsdBlend::Multiply)) {
        return {};
    }
    const qreal size = qBound(0.0, slintEffectNumber(data, "blur", 0), 250.0);
    const int strip = qCeil(halfInside ? size / 2 : size);
    // The slopes of opposite edges must not meet
    if (strip < 1 || item->rect().width() < 2 * strip || item->rect().height() < 2 * strip)
        return {};

    const auto *gui = model()->guiLayerTreeItemModel();
    const bool global = data.value("uglg", false).toBool();
    const qreal angle = global ? gui->globalLightAngle() : slintEffectNumber(data, "lagl", 120);
    const qreal altitude = qBound(0.0, global ? gui->globalLightAltitude() : slintEffectNumber(data, "Lald", 30), 90.0);
    const qreal depth = qBound(0.0, slintEffectNumber(data, "srgR", 100) / 100, 10.0);
    const qreal highlight = qBound(0.0, slintEffectNumber(data, "hglO", 75) / 100, 1.0);
    const qreal shadow = qBound(0.0, slintEffectNumber(data, "sdwO", 75) / 100, 1.0);

    omitted->append(u"corners"_s);
    if (halfInside)
        omitted->append(u"outer half"_s);
    // Drawn by the same law, which no composite of Photoshop confirms for these
    if (!qFuzzyCompare(angle, 90.0))
        omitted->append(u"angle"_s);
    if (!qFuzzyCompare(altitude, 30.0))
        omitted->append(u"altitude"_s);
    if (!qFuzzyCompare(depth, 1.0))
        omitted->append(u"depth"_s);

    const qreal a = qDegreesToRadians(angle);
    const qreal up = std::sin(qDegreesToRadians(altitude));
    const qreal side = std::cos(qDegreesToRadians(altitude));
    // The gradient of an edge whose outward normal is (x, y), y upwards
    const auto gradient = [&](int x, int y) {
        const qreal towards = side * (x * std::cos(a) + y * std::sin(a));
        QLinearGradient linear(QPointF(), x != 0 ? QPointF(1, 0) : QPointF(0, 1));
        QGradientStops stops;
        for (int i = 0; i < strip; ++i) {
            // Pixels are counted from the outer end for the left and top edges
            const int fromEdge = x > 0 || y < 0 ? strip - 1 - i : i;
            const qreal slope = depth * (1 - (fromEdge + 0.5) / strip);
            const qreal light = qMax(0.0, (slope * towards + up) / std::sqrt(1 + slope * slope));
            QColor color = light > up ? Qt::white : Qt::black;
            qreal alpha = 0;
            if (light > up)
                alpha = highlight * (light - up) / (1 - up);
            else if (light < up)
                alpha = shadow * (up - light) / up;
            color.setAlphaF(qBound(0.0, alpha, 1.0));
            stops.append({ (i + 0.5) / strip, color });
        }
        if (strip == 1)
            return colorToSlint(stops.constFirst().second);
        linear.setStops(stops);
        return slintGradientBrush(&linear, SlintGradientTarget::Background);
    };

    const auto horizontal = [this](qreal pixels) { return slintLength(pixels * horizontalScale); };
    const auto vertical = [this](qreal pixels) { return slintLength(pixels * verticalScale); };
    const auto rectangle = [](const QString &x, const QString &y, const QString &width, const QString &height,
                              const QString &background) {
        Element e;
        e.type = "Rectangle";
        e.properties.insert("x", x);
        e.properties.insert("y", y);
        e.properties.insert("width", width);
        e.properties.insert("height", height);
        e.properties.insert("background", background);
        return e;
    };
    const QString zero = horizontal(0);
    const QString fullWidth = u"parent.width"_s;
    const QString between = "parent.height - "_L1 + vertical(2 * strip);
    return {
        rectangle(zero, zero, fullWidth, vertical(strip), gradient(0, 1)),
        rectangle(zero, "parent.height - "_L1 + vertical(strip), fullWidth, vertical(strip), gradient(0, -1)),
        rectangle(zero, vertical(strip), horizontal(strip), between, gradient(-1, 0)),
        rectangle("parent.width - "_L1 + horizontal(strip), vertical(strip), horizontal(strip), between, gradient(1, 0)),
    };
}

QT_END_NAMESPACE
