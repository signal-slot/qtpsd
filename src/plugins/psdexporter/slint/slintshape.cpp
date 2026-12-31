// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtCore/QtMath>
#include <QtGui/QPolygonF>
#include <algorithm>
#include <cmath>

QT_BEGIN_NAMESPACE

namespace SlintExport {

// The diamond is the same after a quarter turn
static bool slintIsQuarterTurn(qreal degrees)
{
    return std::abs(std::remainder(degrees, 90.0)) < 1e-6;
}

bool slintDrawsDiamond(const QPsdShapeLayerItem *shape)
{
    if (shape->brush().style() != Qt::TexturePattern)
        return false;
    const auto fill = shape->fillGradient();
    if (fill.type != "Dmnd" || fill.lut.isEmpty() || !(fill.extent > 0))
        return false;
    switch (shape->pathInfo().type) {
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
    case QPsdAbstractLayerItem::PathInfo::None:
        break;
    default:
        return false;
    }
    // The slanted edges of turned quadrants are anti-aliased: without a seam
    // only when they overlap, which shows through translucent colours
    return slintIsQuarterTurn(fill.angle)
        || std::all_of(fill.lut.cbegin(), fill.lut.cend(), [](QRgb c) { return qAlpha(c) == 255; });
}

// Appends the positions between the entries from and to of lut that linear
// interpolation needs to stay within one level of it
static void slintRampPositions(const QList<QRgb> &lut, qsizetype from, qsizetype to, QList<qreal> *positions)
{
    qreal worst = 1;
    qsizetype split = -1;
    const QRgb a = lut.at(from);
    const QRgb b = lut.at(to);
    for (qsizetype i = from + 1; i < to; ++i) {
        const qreal f = qreal(i - from) / (to - from);
        const QRgb c = lut.at(i);
        const auto off = [f](int c0, int c1, int value) { return std::abs(c0 + (c1 - c0) * f - value); };
        const qreal d = qMax(qMax(off(qRed(a), qRed(b), qRed(c)), off(qGreen(a), qGreen(b), qGreen(c))),
                             qMax(off(qBlue(a), qBlue(b), qBlue(c)), off(qAlpha(a), qAlpha(b), qAlpha(c))));
        if (d > worst) {
            worst = d;
            split = i;
        }
    }
    // Whether translucent colours are mixed premultiplied is up to the
    // renderer: short steps make no difference
    if (split < 0 && qAlpha(a) != qAlpha(b) && to - from > lut.size() / 64)
        split = (from + to) / 2;
    if (split < 0)
        return;
    slintRampPositions(lut, from, split, positions);
    positions->append(qreal(split) / (lut.size() - 1));
    slintRampPositions(lut, split, to, positions);
}

// The stops of a @linear-gradient whose line runs from position t0 to
// position t1 (t0 < t1) of the sampled gradient, which pads outside 0..1
static QString slintRampStops(const QPsdShapeLayerItem::FillGradient &fill, qreal t0, qreal t1)
{
    const auto &lut = fill.lut;
    const qsizetype last = lut.size() - 1;
    const auto colorAt = [&](qreal t) {
        return colorToSlint(QColor::fromRgba(lut.at(qRound64(qBound<qreal>(0, t, 1) * last))));
    };
    QStringList stops;
    const auto add = [&](qreal t, qreal colorT) {
        stops.append(colorAt(colorT) + " "_L1 + slintPathNumber((t - t0) / (t1 - t0) * 100) + "%"_L1);
    };
    QList<qreal> positions;
    if (fill.stripes) {
        positions = fill.breaks;
        std::sort(positions.begin(), positions.end());
    } else {
        positions.append(0);
        if (last > 0)
            slintRampPositions(lut, 0, last, &positions);
        positions.append(1);
    }
    const qreal step = fill.stripes && last > 0 ? 1.0 / last : 0;
    add(t0, t0);
    for (qreal t : std::as_const(positions)) {
        if (t <= t0 || t >= t1)
            continue;
        if (fill.stripes)
            add(t, t - step); // a hard edge: both colours at one position
        add(t, t + step);
    }
    add(t1, t1);
    return stops.join(", "_L1);
}

// The part of polygon where normal . p >= offset
static QPolygonF slintHalfPlane(const QPolygonF &polygon, const QPointF &normal, qreal offset)
{
    QPolygonF ret;
    for (qsizetype i = 0; i < polygon.size(); ++i) {
        const QPointF a = polygon.at(i);
        const QPointF b = polygon.at((i + 1) % polygon.size());
        const qreal da = QPointF::dotProduct(normal, a) - offset;
        const qreal db = QPointF::dotProduct(normal, b) - offset;
        if (da >= 0)
            ret.append(a);
        if ((da >= 0) != (db >= 0))
            ret.append(a + (b - a) * (da / (da - db)));
    }
    return ret;
}

QRectF slintFilledRect(const QPsdShapeLayerItem *shape)
{
    const auto path = shape->pathInfo();
    return path.type == QPsdAbstractLayerItem::PathInfo::None
        ? QRectF(QPointF(), QSizeF(shape->rect().size())) : path.rect;
}

} // namespace SlintExport

using namespace SlintExport;

bool QPsdExporterSlintPlugin::outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports, const QString &base) const
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    const auto path = shape->pathInfo();

    // Slint has no texture brush (a diamond gradient is drawn as four linear
    // ones, outputDiamondFill, and a pattern as a tiled Image,
    // outputPatternFill), no gradient beyond linear/radial/conical,
    // no gradient or pattern stroke and no mask on a vector element: the shape stays native, those attributes are left out
    // and reported (reportShapeOmissions)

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
        // Below an overlay these are drawn by outputShapeEffects()
        if (!g && !slintHasOverlay(shape) && !shape->patternFill()) {
            if (slintDrawsDiamond(shape))
                outputDiamondFill(shape, &element2);
            else
                outputPatternFill(shape, &element2);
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
            // A texture brush (diamond gradient) or a pattern fill is left
            // out: Slint clips to rectangles only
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
        // No gradient, solid colour or pattern: the rectangle stays without a
        // fill
        if (!g) {
            if (slintDrawsDiamond(shape))
                outputDiamondFill(shape, &element2);
            else
                outputPatternFill(shape, &element2);
        }
        if (drawn.diamondFill || drawn.patternFill) {
            // The place and the opacity are those of the outer element
            element2.properties.insert("x", "0px");
            element2.properties.insert("y", "0px");
            element2.properties.remove("opacity");
        }
        element->children.append(element2);
        break; }
    default:
        break;
    }
    return true;
}

void QPsdExporterSlintPlugin::outputFillContent(const QPsdShapeLayerItem *shape, Element *element,
                                                const std::function<void(Element *)> &add) const
{
    if (!element->properties.contains("border-width")) {
        add(element);
        return;
    }
    // The element is the outline of the stroke, which lies on the fill
    const QRectF rect = slintFilledRect(shape);
    const QRectF outline = adjustRectForStroke(rect, shape->strokeAlignment(),
                                               slintStrokeWidth(shape->pen(), unitScale, true));
    Element content;
    content.type = "Rectangle";
    outputRect(rect.translated(-outline.topLeft()), &content);
    if (element->properties.contains("border-radius"))
        content.properties.insert("border-radius", element->properties.value("border-radius"));
    add(&content);
    element->children.append(content);

    Element border;
    border.type = "Rectangle";
    border.properties.insert("width", "100%");
    border.properties.insert("height", "100%");
    for (const auto &key : { "border-width"_L1, "border-color"_L1 })
        border.properties.insert(key, element->properties.take(key));
    if (element->properties.contains("border-radius"))
        border.properties.insert("border-radius", element->properties.value("border-radius"));
    element->children.append(border);
}

// Photoshop's diamond has the position t = (|u| + |v|) / extent, with u and v
// the distances from the centre along the gradient's turned axes. It samples
// at the integer pixel coordinates, half a pixel off the pixel centres (the
// Image Data of psd-zoo fill/gradient_diamond.psd and
// gradient_interp_perceptual_diamond.psd is exactly symmetric around pixel
// (100, 100)). Inside a quadrant of the axes t is linear, so that each one is
// a @linear-gradient. Slint lays its line through the centre of the bounding
// box of the Rectangle or Path, |w sin a| + |h cos a| long.
void QPsdExporterSlintPlugin::outputDiamondFill(const QPsdShapeLayerItem *shape, Element *element) const
{
    drawn.diamondFill = true;
    const auto fill = shape->fillGradient();
    const QSizeF scale(horizontalScale, verticalScale);
    const auto scaled = [&](const QPointF &p) { return QPointF(p.x() * scale.width(), p.y() * scale.height()); };

    // The filled rectangle, relative to the layer's rect
    const QRectF rect = slintFilledRect(shape);
    const QRectF area(0, 0, rect.width() * scale.width(), rect.height() * scale.height());
    if (area.isEmpty())
        return;

    const QPointF center = scaled(fill.center + QPointF(0.5, 0.5) - rect.topLeft());
    const bool upright = slintIsQuarterTurn(fill.angle);
    const qreal angle = upright ? 0 : qDegreesToRadians(fill.angle);
    // u and v per pixel of the export
    const QPointF u(std::cos(angle) / scale.width(), -std::sin(angle) / scale.height());
    const QPointF v(std::sin(angle) / scale.width(), std::cos(angle) / scale.height());

    // Upright quadrants meet between two pixels: those whose centre is left of
    // (above) the gradient's belong to the left (top) ones
    const QPointF origin = scaled(QPointF(shape->rect().topLeft()) + rect.topLeft());
    const auto edge = [](qreal origin, qreal center, qreal size) {
        return qBound<qreal>(0, std::ceil(origin + center - 0.5 - 1e-3) - origin, size);
    };
    const QPointF split(edge(origin.x(), center.x(), area.width()), edge(origin.y(), center.y(), area.height()));

    QList<Element> quadrants;
    for (int sv : { -1, 1 }) {
        for (int su : { -1, 1 }) {
            QPolygonF polygon;
            if (upright) {
                polygon = QRectF(QPointF(su < 0 ? 0 : split.x(), sv < 0 ? 0 : split.y()),
                                 QPointF(su < 0 ? split.x() : area.width(), sv < 0 ? split.y() : area.height()));
            } else {
                // One pixel further below the quadrants that are drawn later
                const auto cut = [&](const QPointF &axis, int sign) {
                    const QPointF n = axis * sign / std::hypot(axis.x(), axis.y());
                    polygon = slintHalfPlane(polygon, n, QPointF::dotProduct(n, center) - (sign < 0 ? 1 : 0));
                };
                polygon = QPolygonF({ area.topLeft(), area.topRight(), area.bottomRight(), area.bottomLeft() });
                cut(u, su);
                cut(v, sv);
            }
            const QRectF box = polygon.boundingRect();
            if (box.width() < 0.01 || box.height() < 0.01)
                continue;

            // The change of t per pixel, and along the line of the gradient
            const QPointF slope = (u * su + v * sv) / fill.extent;
            const qreal steepness = std::hypot(slope.x(), slope.y());
            const QPointF direction = slope / steepness;
            const qreal length = std::abs(box.width() * direction.x()) + std::abs(box.height() * direction.y());
            const qreal middle = QPointF::dotProduct(slope, box.center() - center);
            const qreal half = length * steepness / 2;
            qreal degrees = qRadiansToDegrees(std::atan2(direction.x(), -direction.y()));
            if (degrees < 0)
                degrees += 360;
            const QString brush = u"@linear-gradient(%1deg, %2)"_s
                .arg(slintPathNumber(degrees), slintRampStops(fill, middle - half, middle + half));

            Element quadrant;
            quadrant.properties.insert("x", slintLength(box.x()));
            quadrant.properties.insert("y", slintLength(box.y()));
            quadrant.properties.insert("width", slintLength(box.width()));
            quadrant.properties.insert("height", slintLength(box.height()));
            if (upright) {
                quadrant.type = "Rectangle";
                quadrant.properties.insert("background", brush);
            } else {
                quadrant.type = "Path";
                quadrant.properties.insert("fill", brush);
                for (qsizetype i = 0; i < polygon.size(); ++i) {
                    Element point;
                    point.type = i == 0 ? u"MoveTo"_s : u"LineTo"_s;
                    point.properties.insert("x", slintPathNumber(polygon.at(i).x() - box.x()));
                    point.properties.insert("y", slintPathNumber(polygon.at(i).y() - box.y()));
                    quadrant.children.append(point);
                }
            }
            quadrants.append(quadrant);
        }
    }

    outputFillContent(shape, element, [&](Element *parent) {
        if (parent->properties.contains("border-radius"))
            parent->properties.insert("clip", true);
        parent->children.append(quadrants);
    });
}

// Reports the fill, stroke and mask attributes of a shape layer that
// outputShape() and outputShapeEffects() left out (reportOmissions)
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
    }
    // g can be a gradient overlay, below which the fill counts too, unless a
    // drawn overlay hides it
    if (!drawn.fillHidden) {
        // Only the diamond gradient is sampled into a texture brush
        if (shape->brush().style() == Qt::TexturePattern && !drawn.diamondFill)
            reportUnsupported(shape, u"diamond gradient fill"_s);
        else if (shape->brush().style() == Qt::NoBrush && !shape->vscgPatternId().isEmpty() && !drawn.patternFill)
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
