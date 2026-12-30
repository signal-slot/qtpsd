// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

QT_BEGIN_NAMESPACE

using namespace SlintExport;

bool QPsdExporterSlintPlugin::outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports, const QString &base) const
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    const auto path = shape->pathInfo();

    // Slint has no texture brush, no gradient beyond linear/radial/conical,
    // no gradient or pattern stroke and no mask on a vector element: the shape stays native, those attributes are left out
    // and reported
    reportShapeOmissions(shape);

    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle: {
        // A RoundedRectangle is a rectangle with one circular corner radius:
        // a pill when the radius reaches half the shorter side. It stays a
        // Rectangle with border-radius (clamped below), which Slint draws as
        // the same stadium. Ellipses do not arrive here: the PSD importer makes
        // a non-square ellipse a Path (QPsdAbstractLayerItem::vectorMask) and
        // the Figma importer makes every ELLIPSE a Path.
        bool filled = isFilledRect(path, shape);
        if (!filled || base != "Rectangle") {
            element->type = base;
            if (!outputBase(shapeIndex, element, imports))
                return false;
        }

        Element element2;
        element2.type = "Rectangle";
        if (filled) {
            if (!outputBase(shapeIndex, &element2, imports))
                return false;
        } else {
            outputRect(path.rect, &element2);
        }
        outputShapeShadow(shape, &element2);
        outputShapeBorder(shape, &element2);
        const auto *g = effectiveGradient(shape);
        if (g) {
            const QString brush = slintGradientBrush(g, SlintGradientTarget::Background);
            if (!brush.isEmpty())
                element2.properties.insert("background", brush);
        } else {
            if (shape->brush().style() == Qt::SolidPattern)
                element2.properties.insert("background", colorToSlint(shape->brush().color()));
        }
        if (path.radius > 0) {
            // A radius beyond half the shorter side gives the same stadium
            const qreal maxRadius = qMin(path.rect.width() * horizontalScale,
                                         path.rect.height() * verticalScale) / 2.0;
            element2.properties.insert("border-radius",
                slintLength(qMin(path.radius * horizontalScale, maxRadius)));
        }
        if (!filled || base != "Rectangle") {
            element->children.append(element2);
        } else {
            *element = element2;
        }
        break; }
    case QPsdAbstractLayerItem::PathInfo::Path: {
        element->type = "Path";
        if (!outputBase(shapeIndex, element, imports))
            return false;
        const auto *pathGrad = effectiveGradient(shape);
        if (pathGrad) {
            element->properties.insert("stroke", "transparent");
            const QString brush = slintGradientBrush(pathGrad, SlintGradientTarget::PathFill);
            if (!brush.isEmpty())
                element->properties.insert("fill", brush);
        } else {
            outputPathStroke(shape, element);
            // A texture brush (diamond gradient) or a pattern fill is left out
            if (shape->brush().style() == Qt::SolidPattern)
                element->properties.insert("fill", colorToSlint(shape->brush().color()));
            else
                element->properties.insert("fill", "transparent");
        }
        if (!outputPath(path.path, element))
            return false;
        {
            // Without a viewbox Slint stretches the bounding box of the
            // commands over the element. A path that does not fill its layer
            // rect (an arc of an ellipse, a sector) gets a viewbox of the
            // element's own size, so that the commands are drawn in element
            // coordinates. Paths that fill their rect up to the margin a PSD
            // layer rect (pixel bounds) leaves for anti-aliasing and the
            // stroke keep their output: up to 10% of the side (at least
            // 1.5px) plus the pen width on each edge. (psd-zoo
            // shape/ellipse_tall and ellipse_wide, 1px margins, score 100.00%
            // stretched against the merged composite, 99.93% and 99.99% with
            // a viewbox; the regression data simple/path_with_border has 11px
            // of a 153px side for a 17px stroke.)
            const QRect base = computeBaseRect(shapeIndex);
            const int w = qRound(base.width() * horizontalScale);
            const int h = qRound(base.height() * verticalScale);
            if (w > 0 && h > 0) {
                QPainterPath emitted; // the commands as written (slintPathNumber)
                const auto w3 = [](qreal v) { return slintPathNumber(v).toDouble(); };
                for (const auto &cmd : pathToCommands(path.path, horizontalScale, verticalScale)) {
                    switch (cmd.type) {
                    case PathCommand::MoveTo:
                        emitted.moveTo(w3(cmd.x), w3(cmd.y));
                        break;
                    case PathCommand::LineTo:
                        emitted.lineTo(w3(cmd.x), w3(cmd.y));
                        break;
                    case PathCommand::CubicTo:
                        emitted.cubicTo(w3(cmd.c1x), w3(cmd.c1y), w3(cmd.c2x),
                                        w3(cmd.c2y), w3(cmd.x), w3(cmd.y));
                        break;
                    case PathCommand::Close:
                        break;
                    }
                }
                const QRectF box(0, 0, w, h);
                const qreal pen = slintPlainPen(shape->pen()) ? shape->pen().widthF() * unitScale : 0;
                const qreal mx = qMax<qreal>(1.5, 0.1 * w) + pen;
                const qreal my = qMax<qreal>(1.5, 0.1 * h) + pen;
                const auto fills = [&](const QRectF &r) {
                    return qAbs(r.left() - box.left()) <= mx && qAbs(r.top() - box.top()) <= my
                        && qAbs(r.right() - box.right()) <= mx
                        && qAbs(r.bottom() - box.bottom()) <= my;
                };
                if (!emitted.isEmpty()
                    && !(fills(emitted.boundingRect()) && fills(emitted.controlPointRect()))) {
                    element->properties.insert("viewbox-x", 0);
                    element->properties.insert("viewbox-y", 0);
                    element->properties.insert("viewbox-width", w);
                    element->properties.insert("viewbox-height", h);
                }
            }
        }
        break; }
    case QPsdAbstractLayerItem::PathInfo::None: {
        element->type = base;
        if (!outputBase(shapeIndex, element, imports))
            return false;
        Element element2;
        element2.type = "Rectangle";
        if (!outputBase(shapeIndex, &element2, imports))
            return false;
        const auto *g = effectiveGradient(shape);
        if (g) {
            const QString brush = slintGradientBrush(g, SlintGradientTarget::Background);
            if (!brush.isEmpty())
                element2.properties.insert("background", brush);
        } else if (shape->brush().style() == Qt::SolidPattern) {
            element2.properties.insert("background", colorToSlint(shape->brush().color()));
        }
        // No gradient and no solid colour (a pattern fill, a diamond
        // gradient or no fill at all): the rectangle stays without a fill
        element->children.append(element2);
        break; }
    default:
        break;
    }
    return true;
}

// Reports the fill, stroke and mask attributes of a shape layer that
// outputShape() leaves out
void QPsdExporterSlintPlugin::reportShapeOmissions(const QPsdShapeLayerItem *shape) const
{
    const auto path = shape->pathInfo();
    const auto gradientName = [](const QGradient *g) {
        switch (g->type()) {
        case QGradient::LinearGradient: return u"linear gradient fill"_s;
        case QGradient::RadialGradient: return u"radial gradient fill"_s;
        case QGradient::ConicalGradient: return u"angle gradient fill"_s;
        default: break;
        }
        return u"gradient fill"_s;
    };

    const QGradient *g = effectiveGradient(shape);
    if (g) {
        const bool supported = g->type() == QGradient::LinearGradient
            || g->type() == QGradient::RadialGradient
            || g->type() == QGradient::ConicalGradient;
        if (!supported)
            reportUnsupported(shape, gradientName(g));
    } else if (shape->brush().style() == Qt::TexturePattern) {
        // Only the diamond gradient is sampled into a texture brush
        reportUnsupported(shape, u"diamond gradient fill"_s);
    } else if (shape->brush().style() == Qt::NoBrush && !shape->vscgPatternId().isEmpty()) {
        reportUnsupported(shape, u"pattern fill"_s);
    }

    const QPen pen = shape->pen();
    if (pen.style() != Qt::NoPen) {
        // The pen of a pattern stroke is a plain (black) one: the pattern is
        // only known by its id
        if (!shape->strokePatternId().isEmpty()) {
            reportUnsupported(shape, u"pattern stroke"_s);
        } else if (pen.brush().gradient()) {
            reportUnsupported(shape, u"gradient stroke"_s);
        } else if (pen.brush().style() == Qt::TexturePattern) {
            reportUnsupported(shape, u"diamond gradient stroke"_s);
        } else {
            // outputShape() draws no stroke on a gradient-filled rectangle or
            // path, nor on a shape without a path
            bool omitted = false;
            switch (path.type) {
            case QPsdAbstractLayerItem::PathInfo::Rectangle:
            case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
                omitted = shape->gradient();
                break;
            case QPsdAbstractLayerItem::PathInfo::Path:
                omitted = g;
                break;
            default:
                omitted = true;
                break;
            }
            if (omitted) {
                reportUnsupported(shape, u"stroke"_s);
            } else {
                // The stroke is drawn as a solid line. A Path writes its caps
                // and joins (stroke-line-cap, stroke-line-join); a
                // Rectangle's border has mitred corners only. A Path centres
                // the stroke on the outline; a Rectangle's border and a
                // Path's stroke take the colour with its alpha
                const bool isPath = path.type == QPsdAbstractLayerItem::PathInfo::Path;
                if (pen.style() != Qt::SolidLine)
                    reportUnsupported(shape, u"stroke dash"_s);
                if (path.type == QPsdAbstractLayerItem::PathInfo::Rectangle) {
                    if (pen.joinStyle() == Qt::RoundJoin)
                        reportUnsupported(shape, u"stroke join Round"_s);
                    else if (pen.joinStyle() == Qt::BevelJoin)
                        reportUnsupported(shape, u"stroke join Bevel"_s);
                }
                if (isPath) {
                    if (shape->strokeAlignment() == QPsdShapeLayerItem::StrokeInside)
                        reportUnsupported(shape, u"stroke alignment Inside"_s);
                    else if (shape->strokeAlignment() == QPsdShapeLayerItem::StrokeOutside)
                        reportUnsupported(shape, u"stroke alignment Outside"_s);
                }
            }
        }
    }

    if (shape->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None) {
        if (shape->vectorMaskDensity() < 255)
            reportUnsupported(shape, u"vector mask density"_s);
        if (shape->vectorMaskFeather() > 0)
            reportUnsupported(shape, u"vector mask feather"_s);
    }
}

bool QPsdExporterSlintPlugin::outputPath(const QPainterPath &path, Element *element) const
{
    switch (path.fillRule()) {
    case Qt::OddEvenFill:
        element->properties.insert("fill-rule", "evenodd");
        break;
    case Qt::WindingFill:
        element->properties.insert("fill-rule", "nonzero");
        break;
    }

    const auto commands = pathToCommands(path, horizontalScale, verticalScale);
    for (const auto &cmd : commands) {
        switch (cmd.type) {
        case PathCommand::MoveTo: {
            Element moveTo;
            moveTo.type = "MoveTo";
            moveTo.properties.insert("x", slintPathNumber(cmd.x));
            moveTo.properties.insert("y", slintPathNumber(cmd.y));
            element->children.append(moveTo);
            break; }
        case PathCommand::LineTo: {
            Element lineTo;
            lineTo.type = "LineTo";
            lineTo.properties.insert("x", slintPathNumber(cmd.x));
            lineTo.properties.insert("y", slintPathNumber(cmd.y));
            element->children.append(lineTo);
            break; }
        case PathCommand::CubicTo: {
            Element cubicTo;
            cubicTo.type = "CubicTo";
            cubicTo.properties.insert("control-1-x", slintPathNumber(cmd.c1x));
            cubicTo.properties.insert("control-1-y", slintPathNumber(cmd.c1y));
            cubicTo.properties.insert("control-2-x", slintPathNumber(cmd.c2x));
            cubicTo.properties.insert("control-2-y", slintPathNumber(cmd.c2y));
            cubicTo.properties.insert("x", slintPathNumber(cmd.x));
            cubicTo.properties.insert("y", slintPathNumber(cmd.y));
            element->children.append(cubicTo);
            break; }
        case PathCommand::Close:
            break;
        }
    }
    return true;
}

QT_END_NAMESPACE
