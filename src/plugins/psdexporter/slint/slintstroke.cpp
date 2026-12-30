// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

QT_BEGIN_NAMESPACE

namespace SlintExport {

// A stroke width from the pen's real width (QPen::width() is an int, so a
// 1.5px stroke became 2px). minimumOne keeps the 1px floor that the
// Rectangle border and the elliptic Path had through computeStrokeWidth();
// the shared helper is left alone because LVGL uses it too.
qreal slintStrokeWidth(const QPen &pen, qreal unitScale, bool minimumOne)
{
    const qreal w = pen.widthF() * unitScale;
    return minimumOne ? qMax<qreal>(1.0, w) : w;
}

// A pen Slint can draw: a plain colour (no gradient, no texture)
bool slintPlainPen(const QPen &pen)
{
    return pen.style() != Qt::NoPen && !pen.brush().gradient()
        && pen.brush().style() != Qt::TexturePattern;
}

} // namespace SlintExport

using namespace SlintExport;

void QPsdExporterSlintPlugin::outputShapeBorder(const QPsdShapeLayerItem *shape, Element *element) const
{
    // A pattern stroke is left out (reportShapeOmissions), not drawn solid
    if (!shape->gradient() && shape->strokePatternId().isEmpty()) {
        if (slintPlainPen(shape->pen())) {
            const qreal dw = slintStrokeWidth(shape->pen(), unitScale, true);
            outputRect(adjustRectForStroke(shape->pathInfo().rect, shape->strokeAlignment(), dw), element);
            element->properties.insert("border-width", slintLength(dw));
            element->properties.insert("border-color", colorToSlint(shape->pen().color()));
        }
    }
}

void QPsdExporterSlintPlugin::outputPathStroke(const QPsdShapeLayerItem *shape, Element *element) const
{
    const QPen pen = shape->pen();
    // Only a visible stroke is written. stroke-width on a fill-only
    // Path (even with a transparent stroke) makes FemtoVG fit the
    // viewbox into (width - stroke-width), shrinking the shape.
    const qreal strokeWidth = slintStrokeWidth(pen, unitScale, false);
    if (slintPlainPen(pen) && shape->strokePatternId().isEmpty() && strokeWidth > 0
        && pen.color().alpha() > 0) {
        element->properties.insert("stroke-width", slintLength(strokeWidth));
        element->properties.insert("stroke", colorToSlint(pen.color()));
        // Path caps and joins are native; Slint's defaults (butt,
        // miter) are left implicit so that such output is unchanged
        if (pen.capStyle() == Qt::RoundCap)
            element->properties.insert("stroke-line-cap", "round");
        else if (pen.capStyle() == Qt::SquareCap)
            element->properties.insert("stroke-line-cap", "square");
        if (pen.joinStyle() == Qt::RoundJoin)
            element->properties.insert("stroke-line-join", "round");
        else if (pen.joinStyle() == Qt::BevelJoin)
            element->properties.insert("stroke-line-join", "bevel");
    }
}

QT_END_NAMESPACE
