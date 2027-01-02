// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtCore/QtMath>
#include <QtGui/QBrush>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdCore/QPsdVectorStrokeData>

#include <algorithm>
#include <cmath>
#include <utility>

QT_BEGIN_NAMESPACE

// ---- Gradient strokes ---------------------------------------------------------
// Slint draws a gradient as the border-color of a Rectangle and as the stroke of
// a Path. Photoshop's gradient spans the outer bounds of the stroke (measured in
// the merged images of psd-zoo shape/stroke_gradient_perceptual.psd, 23 to 177
// for a 14px stroke centred on 30 to 170, and effect/stroke_gradient_smooth.psd).
// With slint-viewer 1.19.1 and FemtoVG
//  - a border-color gradient spans the Rectangle, which is those outer bounds;
//  - a stroke gradient spans a box of the size of the Path element that starts
//    half a stroke width right of and below the element's corner (strokeElement
//    allows for it).
// The software renderer (MCUs) draws a gradient border in its first colour only.

namespace SlintExport {

// A stroke that is an element of its own. Lengths are layer pixels, relative to
// the layer's rect
struct SlintStroke {
    QRectF outline;      // the outer bounds
    qreal width = 0;
    qreal radius = 0;    // of the outer corners, for a Rectangle
    QPainterPath path;   // the centre line of a Path; empty: a Rectangle's border
    QColor color;
    std::optional<SlintOverlay> gradient; // in place of color
    QRectF gradientBox;  // the reference box of gradient
    QPen pen;            // dashes, caps and joins of a Path
};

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

static bool slintIsRect(const QPsdShapeLayerItem *shape)
{
    const auto type = shape->pathInfo().type;
    return type == QPsdAbstractLayerItem::PathInfo::Rectangle
        || type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle;
}

static bool slintDashed(const QPen &pen)
{
    return pen.style() != Qt::NoPen && pen.style() != Qt::SolidLine && !pen.dashPattern().isEmpty();
}

// stroke-dash-array and stroke-dash-offset; a QPen counts both in stroke widths
static void slintInsertDashes(const QPen &pen, qreal strokeWidth, QVariantHash *properties)
{
    QStringList lengths;
    for (const qreal length : pen.dashPattern())
        lengths.append(slintLength(length * strokeWidth));
    if (lengths.size() % 2)
        lengths += lengths; // as SVG repeats an odd list
    properties->insert("stroke-dash-array", u"[%1]"_s.arg(lengths.join(u", "_s)));
    if (!qFuzzyIsNull(pen.dashOffset()))
        properties->insert("stroke-dash-offset", slintLength(pen.dashOffset() * strokeWidth));
}

// Path caps and joins are native; Slint's defaults (butt, miter) are left
// implicit so that such output is unchanged
static void slintInsertCapAndJoin(const QPen &pen, QVariantHash *properties)
{
    if (pen.capStyle() == Qt::RoundCap)
        properties->insert("stroke-line-cap", "round");
    else if (pen.capStyle() == Qt::SquareCap)
        properties->insert("stroke-line-cap", "square");
    if (pen.joinStyle() == Qt::RoundJoin)
        properties->insert("stroke-line-join", "round");
    else if (pen.joinStyle() == Qt::BevelJoin)
        properties->insert("stroke-line-join", "bevel");
}

// The gradient of a pen in the terms of slintOverlayGradient(): relative to a
// box, here the one of the given size that the pen's brush was made for
static std::optional<SlintOverlay> slintPenGradient(const QPen &pen, const QSizeF &size)
{
    const QBrush brush = pen.brush();
    const QGradient *gradient = brush.gradient();
    if (pen.style() == Qt::NoPen || !gradient || gradient->stops().isEmpty() || size.isEmpty())
        return std::nullopt;

    SlintOverlay ret;
    ret.effect = SlintEffect::GradientOverlay;
    ret.drawable = true;
    QPointF center;
    bool backwards = false;
    switch (gradient->type()) {
    case QGradient::LinearGradient: {
        const auto *linear = static_cast<const QLinearGradient *>(gradient);
        const QPointF line = linear->finalStop() - linear->start();
        const qreal length = std::hypot(line.x(), line.y());
        if (length < 1e-6)
            return std::nullopt;
        ret.type = "Lnr ";
        ret.angle = qRadiansToDegrees(std::atan2(-line.y(), line.x()));
        ret.scale = length * length / (qAbs(size.width() * line.x()) + qAbs(size.height() * line.y()));
        center = (linear->start() + linear->finalStop()) / 2;
        break; }
    case QGradient::RadialGradient: {
        const auto *radial = static_cast<const QRadialGradient *>(gradient);
        if (radial->radius() < 1e-6)
            return std::nullopt;
        // The radius is half the longer side times the scale
        ret.type = "Rdl ";
        ret.angle = size.width() >= size.height() ? 0 : 90;
        ret.scale = 2 * radial->radius() / qMax(size.width(), size.height());
        center = radial->center();
        break; }
    case QGradient::ConicalGradient: {
        // A QConicalGradient runs counterclockwise, Photoshop's clockwise
        const auto *conical = static_cast<const QConicalGradient *>(gradient);
        ret.type = "Angl";
        ret.angle = conical->angle();
        center = conical->center();
        backwards = true;
        break; }
    default:
        return std::nullopt;
    }
    ret.offset = QPointF(center.x() / size.width() - 0.5, center.y() / size.height() - 0.5);

    auto stops = gradient->stops();
    if (backwards)
        std::reverse(stops.begin(), stops.end());
    for (const auto &[at, color] : std::as_const(stops)) {
        const double position = backwards ? 1 - at : at;
        ret.spec.colorStops.append({ position, QColor(color.rgb()), 0.5 });
        ret.spec.alphaStops.append({ position, color.alphaF(), 0.5 });
    }
    return ret;
}

static std::optional<SlintOverlay> slintPenGradient(const QPsdShapeLayerItem *shape)
{
    return slintPenGradient(shape->pen(), QSizeF(shape->rect().size()));
}

static bool slintIsOpaque(const SlintOverlay &gradient)
{
    return gradient.opacity >= 1
        && std::all_of(gradient.spec.alphaStops.cbegin(), gradient.spec.alphaStops.cend(),
                       [](const auto &stop) { return stop.opacity >= 1; });
}

// How the vector stroke of a shape is drawn
enum class SlintStrokeForm {
    None,    // not at all
    Plain,   // the border of the shape's Rectangle, the plain stroke of its Path
    Element, // outputVectorStroke()
};

static SlintStrokeForm slintStrokeForm(const QPsdShapeLayerItem *shape)
{
    const QPen pen = shape->pen();
    // The pen of a pattern stroke is a plain one
    if (pen.style() == Qt::NoPen || !shape->strokePatternId().isEmpty())
        return SlintStrokeForm::None;
    const bool plain = slintPlainPen(pen);
    const auto gradient = slintPenGradient(shape);
    if (!plain && !gradient)
        return SlintStrokeForm::None;
    // An overlay covers the vector stroke: outputShapeOverlays() draws it into
    // a border, not over an element of its own
    const bool overlay = slintHasOverlay(shape) || shape->patternFill();
    const auto path = shape->pathInfo();

    if (path.type == QPsdAbstractLayerItem::PathInfo::Path) {
        if (plain && !shape->gradient() && !shape->brush().gradient())
            return SlintStrokeForm::Plain;
        return overlay ? SlintStrokeForm::None : SlintStrokeForm::Element;
    }
    if (!slintIsRect(shape))
        return SlintStrokeForm::None;

    // A border belongs to the element of the fill: that would stretch a
    // gradient fill to the outer bounds of the stroke, and show the fill below
    // all of a translucent stroke. It has no dashes and mitred corners only
    bool element = shape->gradient() || slintDashed(pen);
    if (gradient) {
        // A diamond or pattern fill is drawn by elements below the border
        element = element || shape->brush().gradient() || !slintIsOpaque(*gradient)
            || slintDrawsDiamond(shape) || !shape->vscgPatternId().isEmpty()
            || (path.type == QPsdAbstractLayerItem::PathInfo::Rectangle && pen.joinStyle() != Qt::MiterJoin);
    }
    return element && !overlay ? SlintStrokeForm::Element : SlintStrokeForm::Plain;
}

// How far a stroke of the given width reaches out of the outline
static qreal slintOutset(QPsdShapeLayerItem::StrokeAlignment alignment, qreal width)
{
    switch (alignment) {
    case QPsdShapeLayerItem::StrokeInside: return 0;
    case QPsdShapeLayerItem::StrokeOutside: return width;
    case QPsdShapeLayerItem::StrokeCenter: break;
    }
    return width / 2;
}

static QRectF slintGrown(const QRectF &rect, qreal by)
{
    return rect.adjusted(-by, -by, by, by);
}

// The reference box of a pen's gradient. A PSD layer's rect is the stroke's
// outer bounds in whole pixels, with a margin; only a PSD has a vstk
static QRectF slintPenGradientBox(const QPsdShapeLayerItem *shape, const QRectF &outline)
{
    if (shape->record().additionalLayerInformation().contains("vstk"))
        return outline;
    return QRectF(QPointF(), QSizeF(shape->rect().size()));
}

// What a vector stroke of this file lacks: a border has no dashes and mitred
// corners only, and Slint blends nothing but normally
static QStringList slintStrokeOmissions(const QPsdShapeLayerItem *shape, bool isBorder)
{
    QStringList ret;
    const QPen pen = shape->pen();
    if (isBorder && slintDashed(pen))
        ret.append(u"stroke dash"_s);
    if (isBorder && shape->pathInfo().type == QPsdAbstractLayerItem::PathInfo::Rectangle) {
        if (pen.joinStyle() == Qt::RoundJoin)
            ret.append(u"stroke join Round"_s);
        else if (pen.joinStyle() == Qt::BevelJoin)
            ret.append(u"stroke join Bevel"_s);
    }
    const auto info = shape->record().additionalLayerInformation();
    if (info.contains("vstk")) {
        const auto data = info.value("vstk").value<QPsdVectorStrokeData>().descriptor().data();
        const QByteArray name = data.value("strokeStyleBlendMode").value<QPsdEnum>().value();
        const auto mode = name.isEmpty() ? QPsdBlend::Normal : QPsdBlend::from(name);
        if (!slintIsPlainBlend(mode))
            ret.append(u"stroke blend mode %1"_s.arg(slintBlendName(mode)));
    }
    return ret;
}

// One closed ellipse that fills its bounds, made of four quarter arcs
static bool slintIsEllipse(const QPainterPath &path)
{
    const QRectF box = path.boundingRect();
    if (box.isEmpty() || path.elementCount() < 13 || path.elementCount() > 14)
        return false;
    const qreal rx = box.width() / 2;
    const qreal ry = box.height() / 2;
    // 1 on the ellipse
    const auto radius = [&](const QPointF &p) {
        return std::hypot((p.x() - box.center().x()) / rx, (p.y() - box.center().y()) / ry);
    };
    if (path.elementAt(0).type != QPainterPath::MoveToElement)
        return false;
    QPointF from = path.elementAt(0);
    for (int i = 1; i < 13; i += 3) {
        if (path.elementAt(i).type != QPainterPath::CurveToElement)
            return false;
        const QPointF c1 = path.elementAt(i);
        const QPointF c2 = path.elementAt(i + 1);
        const QPointF to = path.elementAt(i + 2);
        // The ends on the axes, the middle on the ellipse
        const QPointF end = to - box.center();
        if (qMin(qAbs(end.x()) / rx, qAbs(end.y()) / ry) > 0.01 || qAbs(radius(to) - 1) > 0.01
            || qAbs(radius((from + 3 * c1 + 3 * c2 + to) / 8) - 1) > 0.01) {
            return false;
        }
        from = to;
    }
    const auto closes = [&path](int i) {
        const QPointF d = QPointF(path.elementAt(i)) - QPointF(path.elementAt(0));
        return qAbs(d.x()) < 0.01 && qAbs(d.y()) < 0.01;
    };
    return closes(12) && (path.elementCount() == 13 || closes(13));
}

// path, stretched so that its bounds grow by the given length on each side
static QPainterPath slintStretched(const QPainterPath &path, qreal by)
{
    const QRectF from = path.boundingRect();
    const QRectF to = slintGrown(from, by);
    QTransform transform;
    transform.translate(to.x(), to.y());
    transform.scale(to.width() / from.width(), to.height() / from.height());
    transform.translate(-from.x(), -from.y());
    return transform.map(path);
}

// The enabled stroke effect entry of a layer
static QHash<QByteArray, QVariant> slintStrokeDescriptor(const QPsdAbstractLayerItem *item)
{
    const auto info = item->record().additionalLayerInformation();
    for (const char *block : { "lmfx", "lfx2" }) {
        const auto fx = info.value(block).value<QPsdDescriptor>().data();
        QVariantList list = fx.value("frameFXMulti").toList();
        if (list.isEmpty() && fx.contains("FrFX"))
            list.append(fx.value("FrFX"));
        for (const QVariant &entry : std::as_const(list)) {
            const auto data = entry.value<QPsdDescriptor>().data();
            if (data.value("enab").toBool())
                return data;
        }
    }
    return {};
}

// Photoshop eases each segment of a gradient towards smoothstep by the
// smoothness: half way for Linear and Perceptual, 0.2 for Smooth, as
// QPsdShapeLayerItem does for fills and vector strokes. The shared sampler does
// so for Classic gradients only: the others get the eased colours as stops.
static void slintEaseGradient(QtPsdGui::GradientSpec *spec, qreal smoothness)
{
    using QtPsdGui::GradientMethod;
    if (spec->method == GradientMethod::Classic || spec->method == GradientMethod::Stripes || spec->colorStops.size() < 2)
        return;
    const qreal ease = qBound<qreal>(0, smoothness, 1) * (spec->method == GradientMethod::Smooth ? 0.2 : 0.5);
    QtPsdGui::GradientSpec colors = *spec;
    colors.alphaStops.clear();
    colors.reverse = false;
    constexpr int LutSize = 4096;
    const QList<QRgb> lut = QtPsdGui::sampleGradientLut(colors, LutSize);
    constexpr int Steps = 64;
    QList<QtPsdGui::GradientColorStop> stops { spec->colorStops.constFirst() };
    for (qsizetype i = 1; i < spec->colorStops.size(); ++i) {
        const qreal from = spec->colorStops.at(i - 1).position;
        const qreal length = spec->colorStops.at(i).position - from;
        for (int step = 1; step <= Steps; ++step) {
            const qreal f = qreal(step) / Steps;
            const qreal eased = f + ease * (f * f * (3 - 2 * f) - f);
            const int at = qBound(0, qRound((from + eased * length) * (LutSize - 1)), LutSize - 1);
            stops.append({ from + f * length, QColor(lut.at(at)), 0.5 });
        }
    }
    stops.first().midpoint = 0.5;
    spec->colorStops = stops;
    // Close enough for the linear mix between them
    spec->method = GradientMethod::Classic;
    spec->easeWeight = 0;
}

// The gradient of a stroke effect, whose offset and "Align with Layer" only the
// descriptor has
static SlintOverlay slintEffectGradient(const QPsdBorder *border, const QHash<QByteArray, QVariant> &data)
{
    SlintOverlay ret;
    ret.effect = SlintEffect::GradientOverlay;
    ret.spec = QtPsdGui::gradientSpecFromDescriptor(border->gradient(), border->gradientMethod(),
                                                    border->isGradientReversed());
    const auto grad = border->gradient().value<QPsdDescriptor>().data();
    const qreal smoothness = slintEffectNumber(grad, "Intr", 4096);
    ret.spec.easeWeight = QtPsdGui::gradientEaseWeight(ret.spec.method, smoothness);
    slintEaseGradient(&ret.spec, smoothness / 4096);
    ret.type = border->gradientType();
    ret.angle = border->gradientAngle();
    ret.scale = border->gradientScale();
    ret.opacity = qBound(0.0, border->opacity(), 1.0);
    const auto offset = data.value("Ofst").value<QPsdDescriptor>().data();
    ret.offset = QPointF(slintEffectNumber(offset, "Hrzn", 0), slintEffectNumber(offset, "Vrtc", 0)) / 100;
    ret.alignWithLayer = data.value("Algn", true).toBool();
    // Slint has no diamond gradient
    ret.drawable = !ret.spec.colorStops.isEmpty()
        && (ret.type == "Lnr " || ret.type == "Rflc" || ret.type == "Rdl " || ret.type == "Angl");
    return ret;
}

const QPsdBorder *slintShapeStrokeEffect(const QPsdShapeLayerItem *shape)
{
    const auto borders = shape->borders();
    if (borders.size() != 1 || !slintLayerEffects(shape).contains(SlintEffect::Stroke))
        return nullptr;
    const QPsdBorder *border = borders.constFirst();
    if (!border->isEnable() || border->fillType() != QPsdBorder::Gradient || border->size() <= 0
        || !slintIsPlainBlend(border->blendMode())) {
        return nullptr;
    }
    // Around the vector stroke when there is no fill
    if (shape->brush().style() == Qt::NoBrush && shape->vscgPatternId().isEmpty())
        return nullptr;
    const SlintOverlay gradient = slintEffectGradient(border, slintStrokeDescriptor(shape));
    if (!gradient.drawable)
        return nullptr;
    // Photoshop leaves the layer out below a translucent stroke unless it is
    // set to overprint; a stroke outside of the layer has nothing below it
    if (!slintIsOpaque(gradient) && border->position() != QPsdBorder::Outer && !border->isOverPrint())
        return nullptr;

    if (slintIsRect(shape))
        return border;
    if (shape->pathInfo().type != QPsdAbstractLayerItem::PathInfo::Path)
        return nullptr;
    // Slint centres the stroke of a Path. Only an ellipse has the line of an
    // inner or outer stroke by its size; with a vector stroke on top of the
    // path, the effect follows that stroke's outline
    const bool ellipse = slintIsEllipse(shape->pathInfo().path);
    const bool stroked = shape->pen().style() != Qt::NoPen
        && shape->strokeAlignment() != QPsdShapeLayerItem::StrokeInside;
    return ellipse || (border->position() == QPsdBorder::Center && !stroked) ? border : nullptr;
}

} // namespace SlintExport

using namespace SlintExport;

void QPsdExporterSlintPlugin::reportUnsupported(const QPsdAbstractLayerItem *item, const QString &attribute) const
{
    if (drawn.vectorStroke
        && (attribute == "gradient stroke"_L1 || attribute == "stroke"_L1
            || attribute.startsWith("stroke join "_L1) || attribute.startsWith("stroke alignment "_L1))) {
        return;
    }
    if ((drawn.vectorStroke || drawn.strokeDash) && attribute == "stroke dash"_L1)
        return;
    QPsdExporterPlugin::reportUnsupported(item, attribute);
}

// The element of a stroke for a parent whose top-left corner is at origin
QPsdExporterSlintPlugin::Element QPsdExporterSlintPlugin::strokeElement(const SlintStroke &stroke, const QPointF &origin) const
{
    const auto scaled = [&](const QRectF &r) {
        return QRectF(r.x() * horizontalScale, r.y() * verticalScale, r.width() * horizontalScale, r.height() * verticalScale);
    };
    const QRectF box = scaled(stroke.outline.translated(-origin));
    const qreal width = stroke.width * unitScale;
    const bool isPath = !stroke.path.isEmpty();

    // Slint fits the viewbox of a Path into the element less the stroke width,
    // and starts the gradient's box, which has the element's size, half a
    // stroke width inside. An element that is half a stroke width larger on
    // each side than the stroke's outer bounds puts both there: a viewbox of
    // the outer bounds keeps the commands at their size, and the gradient covers
    // the bounds
    const QRectF element = isPath ? slintGrown(box, width / 2) : box;
    QString brush;
    if (stroke.gradient) {
        const QRectF reference = scaled(stroke.gradientBox.translated(-stroke.outline.topLeft()));
        brush = slintOverlayGradient(*stroke.gradient, element.size(), reference);
    } else {
        brush = colorToSlint(stroke.color);
    }

    Element ret;
    ret.properties.insert("x", slintLength(element.x()));
    ret.properties.insert("y", slintLength(element.y()));
    ret.properties.insert("width", slintLength(element.width()));
    ret.properties.insert("height", slintLength(element.height()));
    if (!isPath) {
        ret.type = "Rectangle";
        ret.properties.insert("border-width", slintLength(width));
        ret.properties.insert("border-color", brush);
        if (stroke.radius > 0)
            ret.properties.insert("border-radius", slintLength(qMin(stroke.radius * horizontalScale, qMin(box.width(), box.height()) / 2)));
        return ret;
    }

    ret.type = "Path";
    ret.properties.insert("stroke", brush);
    ret.properties.insert("stroke-width", slintLength(width));
    if (slintDashed(stroke.pen))
        slintInsertDashes(stroke.pen, width, &ret.properties);
    slintInsertCapAndJoin(stroke.pen, &ret.properties);
    const QRectF viewbox = scaled(stroke.outline);
    ret.properties.insert("viewbox-x", slintPathNumber(viewbox.x()));
    ret.properties.insert("viewbox-y", slintPathNumber(viewbox.y()));
    ret.properties.insert("viewbox-width", slintPathNumber(viewbox.width()));
    ret.properties.insert("viewbox-height", slintPathNumber(viewbox.height()));
    // One subpath at a time: a closed one ends in a join, not in two caps
    const auto closed = [&](int from, int to) {
        const QPointF d = QPointF(stroke.path.elementAt(from)) - QPointF(stroke.path.elementAt(to));
        return qAbs(d.x()) < 0.01 && qAbs(d.y()) < 0.01;
    };
    const int count = stroke.path.elementCount();
    for (int from = 0; from < count;) {
        int to = from + 1;
        while (to < count && !stroke.path.elementAt(to).isMoveTo())
            ++to;
        QPainterPath part;
        part.moveTo(stroke.path.elementAt(from));
        for (int i = from + 1; i < to; ++i) {
            const auto at = stroke.path.elementAt(i);
            if (at.isCurveTo() && i + 2 < to) {
                part.cubicTo(at, stroke.path.elementAt(i + 1), stroke.path.elementAt(i + 2));
                i += 2;
            } else {
                part.lineTo(at);
            }
        }
        if (to - from > 1) {
            outputPath(part, &ret);
            if (closed(from, to - 1))
                ret.children.append(Element { u"Close"_s, {}, {}, {} });
        }
        from = to;
    }
    ret.properties.remove("fill-rule"); // no fill
    return ret;
}

// The Rectangle that holds the Path of a shape layer and its strokes: a Path has
// no visible children. The Path in it takes the place of its commands, without
// the margin of the layer's rect, which a stroke of its own would fill
QPsdExporterSlintPlugin::Element *QPsdExporterSlintPlugin::pathStrokeParent(const QPsdShapeLayerItem *shape, Element *element) const
{
    if (element->type != "Path"_L1)
        return element;
    Element parent;
    parent.type = "Rectangle";
    parent.id = std::exchange(element->id, QString());
    for (const char *key : { "x", "y", "width", "height", "opacity" }) {
        if (element->properties.contains(QLatin1StringView(key)))
            parent.properties.insert(QLatin1StringView(key), element->properties.take(QLatin1StringView(key)));
    }
    if (element->properties.value("stroke-width").isValid()) {
        // Drawn with its own stroke (outputPathStroke()): kept as it is
        element->properties.insert("width", u"parent.width"_s);
        element->properties.insert("height", u"parent.height"_s);
    } else {
        const QRectF box = shape->pathInfo().path.boundingRect();
        outputRect(box, element);
        for (const char *key : { "viewbox-x", "viewbox-y", "viewbox-width", "viewbox-height" })
            element->properties.remove(QLatin1StringView(key));
        element->properties.remove("stroke");
    }
    parent.children.append(*element);
    *element = parent;
    return element;
}

// A pattern fill and a rounded diamond are clipped by the shape's Rectangle. The
// clip moves into it, so that a stroke can reach out of the shape
void QPsdExporterSlintPlugin::unclipContent(Element *element)
{
    if (!element->properties.contains("clip"))
        return;
    Element content;
    content.type = "Rectangle";
    content.properties.insert("width", u"parent.width"_s);
    content.properties.insert("height", u"parent.height"_s);
    content.properties.insert("clip", element->properties.take("clip"));
    if (element->properties.contains("border-radius"))
        content.properties.insert("border-radius", element->properties.value("border-radius"));
    content.children = std::exchange(element->children, {});
    element->children.append(content);
}

void QPsdExporterSlintPlugin::outputShapeBorder(const QPsdShapeLayerItem *shape, Element *element) const
{
    // A pattern stroke is left out (reportShapeOmissions), not drawn solid
    if (slintStrokeForm(shape) != SlintStrokeForm::Plain)
        return;
    const QPen pen = shape->pen();
    const qreal dw = slintStrokeWidth(pen, unitScale, true);
    const QRectF outline = adjustRectForStroke(shape->pathInfo().rect, shape->strokeAlignment(), dw);
    outputRect(outline, element);
    element->properties.insert("border-width", slintLength(dw));
    const auto gradient = slintPenGradient(shape);
    if (gradient) {
        SlintStroke stroke;
        stroke.outline = outline;
        stroke.gradient = gradient;
        stroke.gradientBox = slintPenGradientBox(shape, outline);
        element->properties.insert("border-color", strokeElement(stroke, {}).properties.value("border-color"));
    } else {
        element->properties.insert("border-color", colorToSlint(pen.color()));
    }
    // reportShapeOmissions() takes both a gradient stroke and the stroke below a
    // gradient overlay for left out
    if (gradient || shape->gradient()) {
        for (const QString &attribute : slintStrokeOmissions(shape, true))
            QPsdExporterPlugin::reportUnsupported(shape, attribute);
        drawn.vectorStroke = true;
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
        if (slintDashed(pen)) {
            slintInsertDashes(pen, strokeWidth, &element->properties);
            drawn.strokeDash = true;
        }
        slintInsertCapAndJoin(pen, &element->properties);
    }
}

void QPsdExporterSlintPlugin::outputVectorStroke(const QPsdShapeLayerItem *shape, Element *element) const
{
    const auto path = shape->pathInfo();
    const QPen pen = shape->pen();
    const auto form = slintStrokeForm(shape);
    const auto alignment = shape->strokeAlignment();
    const bool isRect = slintIsRect(shape);
    Element *target = isRect && (!isFilledRect(path, shape) || element->type != "Rectangle"_L1) && !element->children.isEmpty()
        ? &element->children.first() : element;

    const auto gradient = slintPenGradient(shape);
    if (form == SlintStrokeForm::Plain && isRect && gradient && path.radius > 0) {
        // outputShape() wrote the radius of the fill
        const qreal radius = path.radius + slintOutset(alignment, pen.widthF());
        const QRectF outline = slintGrown(path.rect, slintOutset(alignment, pen.widthF()));
        target->properties.insert("border-radius", slintLength(qMin(radius * horizontalScale,
            qMin(outline.width() * horizontalScale, outline.height() * verticalScale) / 2)));
    }
    if (form != SlintStrokeForm::Element || pen.widthF() <= 0)
        return;

    SlintStroke stroke;
    stroke.width = pen.widthF();
    stroke.pen = pen;
    stroke.color = pen.color();
    stroke.gradient = gradient;
    qreal outset = slintOutset(alignment, stroke.width);
    QPointF origin;
    if (isRect) {
        const qreal middle = outset - stroke.width / 2; // from the outline to the centre line
        stroke.outline = slintGrown(path.rect, outset);
        stroke.radius = path.radius > 0 ? path.radius + outset : 0;
        const bool joined = path.radius <= 0 && pen.joinStyle() != Qt::MiterJoin;
        if (slintDashed(pen) || joined) {
            const QRectF line = slintGrown(path.rect, middle);
            if (line.isEmpty()) {
                // Wider than the shape: nothing of the stroke is drawn
                QPsdExporterPlugin::reportUnsupported(shape, gradient ? u"gradient stroke"_s : u"stroke"_s);
                drawn.vectorStroke = true;
                return;
            }
            // A round join of an outer stroke turns about the shape's corner
            const qreal radius = path.radius > 0 ? path.radius + middle
                : pen.joinStyle() == Qt::RoundJoin ? qMax<qreal>(0, middle) : 0;
            if (radius > 0)
                stroke.path.addRoundedRect(line, radius, radius);
            else
                stroke.path.addRect(line);
        }
        origin = path.rect.topLeft();
    } else {
        stroke.path = path.path;
        if (alignment != QPsdShapeLayerItem::StrokeCenter) {
            const QRectF box = path.path.boundingRect();
            if (slintIsEllipse(path.path) && qMin(box.width(), box.height()) > stroke.width) {
                stroke.path = slintStretched(path.path, outset - stroke.width / 2);
            } else {
                // Slint centres the stroke on the path
                outset = stroke.width / 2;
                QPsdExporterPlugin::reportUnsupported(shape, alignment == QPsdShapeLayerItem::StrokeInside
                                                                 ? u"stroke alignment Inside"_s
                                                                 : u"stroke alignment Outside"_s);
            }
        }
        stroke.outline = slintGrown(path.path.boundingRect(), outset);
        target = pathStrokeParent(shape, element);
    }
    stroke.gradientBox = slintPenGradientBox(shape, stroke.outline);
    for (const QString &attribute : slintStrokeOmissions(shape, false))
        QPsdExporterPlugin::reportUnsupported(shape, attribute);
    drawn.vectorStroke = true;
    unclipContent(target);
    target->children.append(strokeElement(stroke, origin));
}

// The gradient stroke effect lies on top of the fill, the vector stroke and the
// other effects
void QPsdExporterSlintPlugin::outputStrokeEffect(const QPsdShapeLayerItem *shape, Element *element) const
{
    const QPsdBorder *border = slintShapeStrokeEffect(shape);
    if (!border)
        return;
    const auto path = shape->pathInfo();
    const bool isRect = slintIsRect(shape);
    const qreal width = border->size();
    const qreal outset = border->position() == QPsdBorder::Outer ? width
        : border->position() == QPsdBorder::Inner ? 0 : width / 2;
    // A vector stroke outside of the path belongs to the layer
    const qreal stroked = shape->pen().style() == Qt::NoPen ? 0 : slintOutset(shape->strokeAlignment(), shape->pen().widthF());

    SlintStroke stroke;
    stroke.width = width;
    // It keeps its distance from a corner: round on the outside and sharp on the
    // inside (psd-zoo effect/stroke_outside.psd)
    stroke.pen.setJoinStyle(Qt::RoundJoin);
    QRectF layer;
    QPointF origin;
    Element *target = element;
    if (isRect) {
        layer = slintGrown(path.rect, stroked);
        stroke.radius = path.radius > 0 ? path.radius + stroked + outset : outset;
        if (!isFilledRect(path, shape) || element->type != "Rectangle"_L1) {
            if (element->children.isEmpty())
                return;
            target = &element->children.first();
        }
        // With a border the element is the outer bounds of the vector stroke
        origin = slintStrokeForm(shape) == SlintStrokeForm::Plain ? layer.topLeft() : path.rect.topLeft();
    } else {
        layer = slintGrown(path.path.boundingRect(), stroked);
        stroke.path = path.path;
        const qreal middle = stroked + outset - width / 2;
        if (!qFuzzyIsNull(middle)) {
            if (qMin(layer.width(), layer.height()) <= width)
                return;
            stroke.path = slintStretched(path.path, middle);
        }
        target = pathStrokeParent(shape, element);
    }
    stroke.outline = slintGrown(layer, outset);
    stroke.gradient = slintEffectGradient(border, slintStrokeDescriptor(shape));
    stroke.gradientBox = stroke.gradient->alignWithLayer || canvasSize().isEmpty()
        ? stroke.outline : QRectF(-QPointF(shape->rect().topLeft()), QSizeF(canvasSize()));
    drawn.stroke = true;
    unclipContent(target);
    target->children.append(strokeElement(stroke, origin));
}

QT_END_NAMESPACE
