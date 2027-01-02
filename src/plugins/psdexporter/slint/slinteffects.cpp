// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/qpsdbevleffect.h>
#include <QtPsdCore/qpsdiglweffect.h>
#include <QtPsdCore/qpsdoglweffect.h>
#include <QtPsdCore/qpsdshadoweffect.h>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdPatternFill>

#include <cctype>
#include <utility>

QT_BEGIN_NAMESPACE

namespace SlintExport {

QString slintEffectName(SlintEffect effect)
{
    switch (effect) {
    case SlintEffect::DropShadow: return u"drop shadow effect"_s;
    case SlintEffect::InnerShadow: return u"inner shadow effect"_s;
    case SlintEffect::OuterGlow: return u"outer glow effect"_s;
    case SlintEffect::InnerGlow: return u"inner glow effect"_s;
    case SlintEffect::BevelEmboss: return u"bevel and emboss effect"_s;
    case SlintEffect::Satin: return u"satin effect"_s;
    case SlintEffect::ColorOverlay: return u"color overlay effect"_s;
    case SlintEffect::GradientOverlay: return u"gradient overlay effect"_s;
    case SlintEffect::PatternOverlay: return u"pattern overlay effect"_s;
    case SlintEffect::Stroke: return u"stroke effect"_s;
    }
    return {};
}

// The enabled layer effects (lmfx, lfx2 or the legacy lrFX), each kind once,
// in Photoshop's panel order. The parsed effect values of the layer item are
// added too, for layers that do not come from a PSD file.
QList<SlintEffect> slintLayerEffects(const QPsdAbstractLayerItem *item)
{
    QList<SlintEffect> ret;
    if (!item)
        return ret;
    const auto add = [&ret](SlintEffect e) {
        if (!ret.contains(e))
            ret.append(e);
    };
    const auto info = item->record().additionalLayerInformation();
    QByteArray key;
    if (info.contains("lmfx"))
        key = "lmfx";
    else if (info.contains("lfx2"))
        key = "lfx2";
    bool effectsVisible = true;
    if (!key.isEmpty()) {
        const QVariant v = info.value(key);
        const auto fx = v.canConvert<QPsdDescriptor>() ? v.value<QPsdDescriptor>().data()
                                                       : QHash<QByteArray, QVariant>();
        effectsVisible = fx.value("masterFXSwitch", true).toBool();
        if (key == "lmfx"_ba && info.contains("lfx2")) {
            const QVariant l = info.value("lfx2");
            if (l.canConvert<QPsdDescriptor>()
                && !l.value<QPsdDescriptor>().data().value("masterFXSwitch", true).toBool())
                effectsVisible = false;
        }
        struct Kind {
            const char *single;
            const char *multi;
            SlintEffect effect;
            bool enabledByDefault;
        };
        static const Kind kinds[] = {
            { "DrSh", "dropShadowMulti", SlintEffect::DropShadow, true },
            { "IrSh", "innerShadowMulti", SlintEffect::InnerShadow, false },
            { "OrGl", nullptr, SlintEffect::OuterGlow, false },
            { "IrGl", nullptr, SlintEffect::InnerGlow, false },
            { "ebbl", nullptr, SlintEffect::BevelEmboss, false },
            { "ChFX", nullptr, SlintEffect::Satin, false },
            { "SoFi", "solidFillMulti", SlintEffect::ColorOverlay, false },
            { "GrFl", "gradientFillMulti", SlintEffect::GradientOverlay, false },
            { "patternFill", nullptr, SlintEffect::PatternOverlay, false },
            { "FrFX", "frameFXMulti", SlintEffect::Stroke, false },
        };
        if (effectsVisible) {
            for (const auto &kind : kinds) {
                QList<QHash<QByteArray, QVariant>> descriptors;
                if (kind.multi && fx.contains(kind.multi)) {
                    for (const auto &d : fx.value(kind.multi).toList()) {
                        if (d.canConvert<QPsdDescriptor>())
                            descriptors.append(d.value<QPsdDescriptor>().data());
                    }
                }
                if (descriptors.isEmpty() && fx.contains(kind.single)) {
                    const QVariant d = fx.value(kind.single);
                    if (d.canConvert<QPsdDescriptor>())
                        descriptors.append(d.value<QPsdDescriptor>().data());
                }
                for (const auto &data : descriptors) {
                    if (data.value("enab", kind.enabledByDefault).toBool())
                        add(kind.effect);
                }
            }
        }
    }
    if (!effectsVisible)
        return ret;
    // The legacy lrFX effects count only without lfx2/lmfx, which supersede them
    if (key.isEmpty()) for (const QVariant &v : item->effects()) {
        if (v.metaType() == QMetaType::fromType<QPsdShadowEffect>()) {
            const auto e = v.value<QPsdShadowEffect>();
            if (e.isEnabled())
                add(e.type() == QPsdAbstractEffect::InnerShadow ? SlintEffect::InnerShadow : SlintEffect::DropShadow);
        } else if (v.metaType() == QMetaType::fromType<QPsdIglwEffect>()) {
            if (v.value<QPsdIglwEffect>().isEnabled())
                add(SlintEffect::InnerGlow);
        } else if (v.metaType() == QMetaType::fromType<QPsdOglwEffect>()) {
            if (v.value<QPsdOglwEffect>().isEnabled())
                add(SlintEffect::OuterGlow);
        } else if (v.metaType() == QMetaType::fromType<QPsdBevlEffect>()) {
            if (v.value<QPsdBevlEffect>().isEnabled())
                add(SlintEffect::BevelEmboss);
        } else if (v.metaType() == QMetaType::fromType<QPsdSofiEffect>()) {
            if (v.value<QPsdSofiEffect>().isEnabled())
                add(SlintEffect::ColorOverlay);
        }
    }
    if (!item->dropShadow().isEmpty())
        add(SlintEffect::DropShadow);
    if (!item->innerShadow().isEmpty())
        add(SlintEffect::InnerShadow);
    if (!item->innerGlow().isEmpty())
        add(SlintEffect::InnerGlow);
    if (!item->satin().isEmpty())
        add(SlintEffect::Satin);
    if (item->hasGradientOverlay())
        add(SlintEffect::GradientOverlay);
    if (item->patternFill())
        add(SlintEffect::PatternOverlay);
    if (!item->borders().isEmpty())
        add(SlintEffect::Stroke);
    return ret;
}

bool slintHasOverlay(const QPsdAbstractLayerItem *item)
{
    const auto effects = slintLayerEffects(item);
    return effects.contains(SlintEffect::ColorOverlay) || effects.contains(SlintEffect::GradientOverlay);
}

QColor slintMixColor(const QColor &under, const QColor &color, qreal alpha)
{
    const auto mix = [alpha](int u, int c) { return qBound(0, qRound(u + (c - u) * alpha), 255); };
    return QColor(mix(under.red(), color.red()), mix(under.green(), color.green()),
                  mix(under.blue(), color.blue()), under.alpha());
}

// The number of hex digits of the colour whose # is at position at: 6, or 8
// with an alpha (colorToSlint)
static int slintColorDigits(const QString &brush, qsizetype at)
{
    int digits = 0;
    while (at + 1 + digits < brush.size() && std::isxdigit(uchar(brush.at(at + 1 + digits).toLatin1())))
        ++digits;
    return digits;
}

// Is a written colour or gradient there, without a transparent part
static bool slintBrushIsOpaque(const QString &brush)
{
    if (!brush.contains(u'#'))
        return false; // no brush, or "transparent"
    for (qsizetype at = brush.indexOf(u'#'); at >= 0; at = brush.indexOf(u'#', at + 1)) {
        if (slintColorDigits(brush, at) != 6)
            return false;
    }
    return true;
}

// The colour of a written brush that is one opaque colour
static std::optional<QColor> slintBrushColor(const QString &brush)
{
    if (!brush.startsWith(u'#') || !slintBrushIsOpaque(brush))
        return std::nullopt;
    return QColor(brush);
}

// A written brush with a colour drawn over all of it. The mix is linear, so it
// holds between the stops of a gradient too
static QString slintMixBrush(QString brush, const QColor &color, qreal alpha)
{
    for (qsizetype at = brush.indexOf(u'#'); at >= 0; at = brush.indexOf(u'#', at + 1))
        brush.replace(at, 7, slintMixColor(QColor(brush.mid(at, 7)), color, alpha).name());
    return brush;
}

} // namespace SlintExport

using namespace SlintExport;

// ---- Effects of shape layers ------------------------------------------------
// A Rectangle has drop-shadow-* and inner-shadow-*, each once: further ones are
// Rectangles of the same size and border-radius behind or on top of it. A Path
// has neither, so its shadows and glows stay reported (reportOmissions). The
// colour and gradient overlays go into the background or fill, the pattern
// overlay of a rectangle or an ellipse on top of it, and then they go on top of
// that.
//
// How size, spread and range become blur and spread is described at the shadows
// of image layers (slintimage.cpp). As there, FemtoVG and Skia draw
// inner-shadow-*; the software renderer of Slint 1.19 (MCUs) ignores it, so
// inner shadows and inner glows are missing there.

void QPsdExporterSlintPlugin::outputShapeShadow(const QPsdShapeLayerItem *shape, Element *element) const
{
    // The shadows in the effect descriptors of a PSD layer: outputShapeShadows()
    const auto info = shape->record().additionalLayerInformation();
    if (info.contains("lmfx") || info.contains("lfx2"))
        return;
    const auto shapeShadow = parseDropShadow(shape->dropShadow());
    if (shapeShadow) {
        drawn.dropShadow = true;
        element->properties.insert("drop-shadow-color", shapeShadow->color.name(QColor::HexArgb));
        const auto offset = dropShadowOffset(*shapeShadow, true);
        element->properties.insert("drop-shadow-offset-x", u"%1px"_s.ARGF(offset.x()));
        element->properties.insert("drop-shadow-offset-y", u"%1px"_s.ARGF(offset.y()));
        element->properties.insert("drop-shadow-blur", u"%1px"_s.ARGF(shapeShadow->blur));
        // Figma's spread is a length
        if (qAbs(shapeShadow->spread) > 0.001)
            element->properties.insert("drop-shadow-spread", slintLength(shapeShadow->spread));
    }
}

// Draws the effects of a shape layer on element, the output of outputShape()
void QPsdExporterSlintPlugin::outputShapeEffects(const QModelIndex &shapeIndex, Element *element) const
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    if (!shape || SlintExport::slintLayerEffects(shape).isEmpty())
        return;
    const auto path = shape->pathInfo();
    // The element with the fill: outputShape() puts a rectangle that is smaller
    // than its layer, or that has another base element, inside element
    Element *target = element;
    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::Path:
        break;
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
        if (!isFilledRect(path, shape) || element->type != "Rectangle"_L1) {
            if (element->children.isEmpty())
                return;
            target = &element->children.first();
        }
        break;
    default:
        return;
    }

    if (slintHasOverlay(shape) || shape->patternFill()) {
        QList<Element> onTop;
        outputShapeOverlays(shape, target, &onTop);
        // The fill below, which outputShape() left to this function. No Path
        // has a diamond or a pattern that is drawn
        if (!drawn.fillHidden) {
            if (slintDrawsDiamond(shape))
                outputDiamondFill(shape, target);
            else if (path.type != QPsdAbstractLayerItem::PathInfo::Path)
                outputPatternFill(shape, target);
        }
        if (path.type == QPsdAbstractLayerItem::PathInfo::Path && !onTop.isEmpty()) {
            // A Path has no visible children. An overlay above the pattern is
            // the same Path in another brush
            Element *parent = pathStrokeParent(shape, element);
            const Element filled = parent->children.constFirst();
            for (const Element &top : std::as_const(onTop)) {
                Element child = top;
                if (top.type == "Path"_L1) {
                    child = filled;
                    child.properties.insert("fill", top.properties.value("fill"));
                }
                parent->children.append(child);
            }
            return;
        }
        for (Element &top : onTop) {
            if (target->properties.contains("border-radius"))
                top.properties.insert("border-radius", target->properties.value("border-radius"));
            target->children.append(top);
        }
    }
    if (path.type != QPsdAbstractLayerItem::PathInfo::Path)
        outputShapeShadows(shapeIndex, target);
}

// The fill opacity does not fade the effects, the stroke effect included.
// outputBase() leaves it out for layers with effects(), and reportOmissions()
// reports it
void QPsdExporterSlintPlugin::outputFillOpacity(const QPsdShapeLayerItem *shape, Element *element) const
{
    if ((drawn.colorOverlay || drawn.gradientOverlay || drawn.stroke || !drawn.imageEffects.isEmpty())
        && shape->fillOpacity() < 1.0 && !computeEffectiveOpacity(shape).hasEffects) {
        element->properties.remove("opacity");
        if (shape->opacity() < 1.0)
            element->properties.insert("opacity", shape->opacity());
        if (!drawn.fillHidden)
            reportUnsupported(shape, u"fill opacity"_s);
    }
}

// Draws the colour, gradient and pattern overlays of a shape: in the brush of
// target, its Rectangle or Path, or as the elements onTop, which go over all of
// target: Rectangles, and for an ellipse the clipped pattern and Paths that have
// only a fill
void QPsdExporterSlintPlugin::outputShapeOverlays(const QPsdShapeLayerItem *shape, Element *target,
                                                  QList<Element> *onTop) const
{
    const bool isPath = target->type == "Path"_L1;
    const QString key = isPath ? u"fill"_s : u"background"_s;
    const QBrush brush = shape->brush();
    if (shape->gradient()) {
        // outputShape() wrote an approximation of the overlay as the fill
        QString fill;
        if (brush.gradient())
            fill = shapeGradientBrush(shape, brush.gradient(), *target,
                                      isPath ? SlintGradientTarget::PathFill : SlintGradientTarget::Background);
        else if (brush.style() == Qt::SolidPattern)
            fill = colorToSlint(brush.color());
        if (!fill.isEmpty())
            target->properties.insert(key, fill);
        else if (isPath)
            target->properties.insert(key, "transparent");
        else
            target->properties.remove(key);
    }

    // Without a fill the overlays cover the stroke only. "Blend Interior
    // Effects as Group" (infx) fades them with the fill
    if (brush.style() == Qt::NoBrush && shape->vscgPatternId().isEmpty())
        return;
    if (shape->fillOpacity() < 1.0
        && shape->record().additionalLayerInformation().value("infx").value<quint8>() != 0)
        return;
    // An overlay is as transparent as the diamond below it
    if (brush.style() == Qt::TexturePattern) {
        const auto lut = shape->fillGradient().lut;
        if (std::any_of(lut.cbegin(), lut.cend(), [](QRgb c) { return qAlpha(c) != 255; }))
            return;
    }

    const ImageOverlays overlays(shape);
    // An overlay covers the vector stroke too
    const QString strokeKey = isPath ? u"stroke"_s : u"border-color"_s;
    const bool stroked = target->properties.contains(isPath ? "stroke-width"_L1 : "border-width"_L1);
    QRectF bounds = isPath ? shape->pathInfo().path.boundingRect() : shape->pathInfo().rect;
    if (stroked && !isPath) // as outputShapeBorder()
        bounds = adjustRectForStroke(bounds, shape->strokeAlignment(), slintStrokeWidth(shape->pen(), unitScale, true));
    const QSizeF size(bounds.width() * horizontalScale, bounds.height() * verticalScale);
    const auto gradientBrush = [&](const SlintOverlay &overlay, const std::optional<QColor> &under) {
        QRectF box(QPointF(), size);
        if (!overlay.alignWithLayer && !canvasSize().isEmpty()) {
            const QPointF origin = shape->rect().topLeft() + bounds.topLeft();
            box = QRectF(-origin.x() * horizontalScale, -origin.y() * verticalScale,
                         canvasSize().width() * horizontalScale, canvasSize().height() * verticalScale);
        }
        return slintOverlayGradient(overlay, size, box, under);
    };

    // The pattern overlay lies below the others, as a Rectangle of its own. It
    // is only as opaque as what it covers. An ellipse with a stroke stays
    // reported: the outer edge of the stroke is not an ellipse
    const bool covered = std::any_of(overlays.drawn.cbegin(), overlays.drawn.cend(),
                                     [](const SlintOverlay &o) { return o.hidesPixels(); });
    const bool ellipse = isPath && !stroked && slintIsEllipse(shape->pathInfo().path);
    if ((!isPath || ellipse) && !covered
        && (brush.style() != Qt::SolidPattern || brush.color().alpha() == 255)
        && (!brush.gradient() || slintBrushIsOpaque(target->properties.value(key).toString()))) {
        bool hides = false;
        if (const auto pattern = patternOverlayElement(shape, bounds, ellipse, &hides)) {
            onTop->append(*pattern);
            drawn.imageEffects.append(SlintEffect::PatternOverlay);
            drawn.fillHidden = drawn.fillHidden || hides;
        }
    }

    bool colorMissing = false;
    bool gradientMissing = false;
    for (const SlintOverlay &overlay : overlays.drawn) {
        const bool isColor = overlay.effect == SlintEffect::ColorOverlay;
        const bool hides = overlay.hidesPixels();
        const QString fill = target->properties.value(key).toString();
        if (onTop->isEmpty()) {
            // Mixed into the brush, or in place of it
            QString mixed;
            if (isColor && fill.contains(u'#')) {
                mixed = slintMixBrush(fill, overlay.color, overlay.opacity);
            } else if (isColor && hides) {
                mixed = colorToSlint(overlay.color);
            } else if (!isColor && !stroked) {
                const auto under = slintBrushColor(fill);
                if (hides && (slintBrushIsOpaque(fill) || !fill.contains(u'#')))
                    mixed = gradientBrush(overlay, std::nullopt);
                else if (under)
                    mixed = gradientBrush(overlay, under);
            }
            if (!mixed.isEmpty()) {
                target->properties.insert(key, mixed);
                if (isColor && stroked) {
                    target->properties.insert(strokeKey, slintMixBrush(target->properties.value(strokeKey).toString(),
                                                                       overlay.color, overlay.opacity));
                }
                drawn.fillHidden = drawn.fillHidden || hides;
                continue;
            }
        }
        // On top of the element, where that has no transparent part
        if ((isPath && onTop->isEmpty()) || (fill.contains(u'#') && !slintBrushIsOpaque(fill))) {
            (isColor ? colorMissing : gradientMissing) = true;
            continue;
        }
        Element top;
        top.type = isPath ? "Path" : "Rectangle";
        if (!isPath) {
            top.properties.insert("width", u"parent.width"_s);
            top.properties.insert("height", u"parent.height"_s);
        }
        QColor color = overlay.color;
        color.setAlphaF(overlay.opacity);
        top.properties.insert(key, isColor ? colorToSlint(color) : gradientBrush(overlay, std::nullopt));
        onTop->append(top);
        drawn.fillHidden = drawn.fillHidden || hides;
    }
    // Below an overlay that hides it nothing of the pattern overlay is missing
    if (covered && drawn.fillHidden && shape->patternFill())
        drawn.imageEffects.append(SlintEffect::PatternOverlay);
    drawn.colorOverlay = overlays.color && !colorMissing;
    drawn.gradientOverlay = overlays.gradient && !gradientMissing;
}

// Draws the drop shadows, outer glow, inner glow and inner shadows on target,
// the Rectangle of a shape. Does nothing when that does not have the outline
// Photoshop takes the effects from.
void QPsdExporterSlintPlugin::outputShapeShadows(const QModelIndex &shapeIndex, Element *target) const
{
    const auto *shape = static_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    const auto *gui = model()->guiLayerTreeItemModel();
    const auto effects = SlintExport::slintLayerEffects(shape);
    const auto shadows = slintShadows(shape, gui->globalLightAngle());
    if (shadows.isEmpty() || !effects.contains(shadows.constFirst().effect))
        return; // no effects, or all of them switched off

    if (!shape->layerMask().isNull() || shape->vectorMaskDensity() < 255 || shape->vectorMaskFeather() > 0
        || shape->record().clipping() == QPsdLayerRecord::NonBase || !shape->transparencyShapesLayer()) {
        return;
    }
    // A Slint shadow is as transparent as the background, and seen through it
    const QString background = target->properties.value("background").toString();
    if (!slintBrushIsOpaque(background))
        return;
    // A stroke outside the fill is part of the outline
    const bool bordered = target->properties.contains("border-width");
    if (shape->pen().style() != Qt::NoPen && shape->strokeAlignment() != QPsdShapeLayerItem::StrokeInside
        && !(bordered && slintBrushIsOpaque(target->properties.value("border-color").toString()))) {
        return;
    }

    const bool rgb = gui->colorMode() == QPsdFileHeader::RGB;
    // What an inner effect blends with: the fill, unless something covers it
    std::optional<QColor> inside;
    if (rgb && !bordered && target->children.isEmpty() && !effects.contains(SlintEffect::PatternOverlay)
        && !effects.contains(SlintEffect::Satin)
        && (drawn.colorOverlay || !effects.contains(SlintEffect::ColorOverlay))
        && (drawn.gradientOverlay || !effects.contains(SlintEffect::GradientOverlay))
        && shape->fillOpacity() >= 1.0) {
        inside = slintBrushColor(background);
    }
    const auto hint = model()->layerHint(shapeIndex);
    const bool movable = !hint.id.isEmpty() && (hint.interactive || !hint.properties.isEmpty());
    const QRectF outline = shape->pathInfo().rect.translated(shape->rect().topLeft());
    const auto outerColor = [&](const SlintShadow &s, bool covered) -> std::optional<QColor> {
        if (covered || !rgb || movable)
            return slintNormalColor(s, std::nullopt);
        const qreal reach = s.size + (bordered ? shape->pen().widthF() : 0)
            + (slintShapeStrokeEffect(shape) ? slintShapeStrokeEffect(shape)->size() : 0);
        const QRect area = outline.translated(s.offset).adjusted(-reach, -reach, reach, reach).toAlignedRect()
                               .intersected(QRect(QPoint(0, 0), gui->size()));
        const SlintBackdrop below = blendBackdrop(shapeIndex, area);
        if (below.kind == SlintBackdrop::Nothing)
            return s.color; // nothing to blend with
        return slintNormalColor(s, below.isColor() ? std::make_optional(QColor(below.color)) : std::nullopt);
    };

    // The colours to draw with; an effect kind is drawn whole or not at all
    QList<QColor> colors;
    QList<SlintEffect> undrawn;
    bool covered[2] = { false, false }; // [inner]: an effect below changes the backdrop
    for (const SlintShadow &s : shadows) {
        std::optional<QColor> color;
        if (s.drawable && !s.center)
            color = s.inner() ? slintNormalColor(s, covered[1] ? std::nullopt : inside) : outerColor(s, covered[0]);
        covered[s.inner()] = true;
        if (!color && !undrawn.contains(s.effect))
            undrawn.append(s.effect);
        colors.append(color.value_or(QColor()));
    }

    // A Rectangle of the size of target
    Element same;
    same.type = "Rectangle";
    same.properties.insert("width", u"parent.width"_s);
    same.properties.insert("height", u"parent.height"_s);
    if (target->properties.contains("border-radius"))
        same.properties.insert("border-radius", target->properties.value("border-radius"));

    // The stroke effect is part of the outline that casts the outer shadows, as
    // for image layers
    const auto *border = slintShapeStrokeEffect(shape);
    const qreal outset = !border || border->position() == QPsdBorder::Inner ? 0
        : border->position() == QPsdBorder::Outer ? border->size() : border->size() / 2.0;

    QList<Element> behind; // bottom-most first
    for (qsizetype i = 0; i < shadows.size(); ++i) {
        const SlintShadow &s = shadows.at(i);
        if (undrawn.contains(s.effect))
            continue;
        if (!drawn.imageEffects.contains(s.effect))
            drawn.imageEffects.append(s.effect);
        for (const QString &attribute : s.omitted)
            reportUnsupported(shape, slintEffectName(s.effect) + u' ' + attribute);

        QColor color = colors.at(i);
        color.setAlphaF(s.opacity);
        Element rect = same;
        const QString prefix = s.inner() ? u"inner-shadow-"_s : u"drop-shadow-"_s;
        rect.properties.insert(prefix + "color"_L1, colorToSlint(color));
        rect.properties.insert(prefix + "offset-x"_L1, slintLength(s.offset.x() * horizontalScale));
        rect.properties.insert(prefix + "offset-y"_L1, slintLength(s.offset.y() * verticalScale));
        rect.properties.insert(prefix + "blur"_L1, slintLength(s.blur() * unitScale));
        rect.properties.insert(prefix + "spread"_L1, slintLength((s.grow() + (s.inner() ? 0 : outset)) * unitScale));
        if (s.inner()) {
            rect.properties.insert("background", "transparent");
            target->children.append(rect);
        } else {
            // Slint draws a drop shadow only of a background; target hides it
            rect.properties.insert("background", colorToSlint(colors.at(i)));
            behind.append(rect);
        }
    }
    if (behind.isEmpty())
        return;

    // The top-most one is the drop shadow of target itself
    const Element nearest = behind.takeLast();
    for (auto it = nearest.properties.cbegin(); it != nearest.properties.cend(); ++it) {
        if (it.key().startsWith("drop-shadow-"_L1))
            target->properties.insert(it.key(), it.value());
    }
    if (behind.isEmpty())
        return;
    // The group takes the place, the opacity and the exported id
    Element group;
    group.type = "Rectangle";
    group.id = std::exchange(target->id, QString());
    for (const char *key : { "x", "y", "width", "height", "opacity" }) {
        if (target->properties.contains(QLatin1StringView(key)))
            group.properties.insert(QLatin1StringView(key), target->properties.take(QLatin1StringView(key)));
    }
    target->properties.insert("width", u"parent.width"_s);
    target->properties.insert("height", u"parent.height"_s);
    group.children = behind;
    group.children.append(*target);
    *target = group;
}

QT_END_NAMESPACE
