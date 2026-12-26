// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdshapelayeritem.h"
#include "qpsdvectorstrokecontentsetting.h"
#include "qpsdgradientsampler.h"
#include "qpsddescriptorcolor_p.h"

#include <QtCore/QtMath>
#include <QtGui/QColor>
#include <QtGui/QColorSpace>
#include <QtGui/QConicalGradient>
#include <QtGui/QImage>
#include <QtGui/QTransform>
#include <QtGui/QLinearGradient>
#include <QtGui/QPen>
#include <QtGui/QRadialGradient>

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdCore/QPsdVectorStrokeData>

#include <algorithm>

QT_BEGIN_NAMESPACE

using namespace Qt::StringLiterals;

namespace {
QColor colorFromDescriptor(const QPsdDescriptor &clrDescriptor)
{
    const QColor color = QtPsdGui::descriptorColor(clrDescriptor);
    // Unknown colour classes used to fall through to an RGB read of absent
    // keys, i.e. black.
    return color.isValid() ? color : QColor(0, 0, 0);
}
Qt::PenCapStyle strokeStyleLineCapTypeToQt(const QPsdEnum &data)
{
    const auto type = data.type();
    Q_ASSERT(type == "strokeStyleLineCapType");
    const auto value = data.value();
    if (value == "strokeStyleButtCap") {
        return Qt::FlatCap;
    } else if (value == "strokeStyleRoundCap") {
        return Qt::RoundCap;
    } else if (value == "strokeStyleSquareCap") {
        return Qt::SquareCap;
    }
    qFatal() << value << "not implemented";
    return Qt::FlatCap;
}
double interpolateOpacity(const QList<QPair<double, double>> &transparencies, double position)
{
    if (transparencies.isEmpty())
        return 100.0;
    if (position <= transparencies.first().first)
        return transparencies.first().second;
    if (position >= transparencies.last().first)
        return transparencies.last().second;
    for (int i = 0; i < transparencies.size() - 1; ++i) {
        const auto &a = transparencies.at(i);
        const auto &b = transparencies.at(i + 1);
        if (position >= a.first && position <= b.first) {
            const double range = b.first - a.first;
            if (range <= 0)
                return a.second;
            const double t = (position - a.first) / range;
            return a.second + t * (b.second - a.second);
        }
    }
    return transparencies.last().second;
}

// Gradients that carry an interpolation method (Photoshop 2022 and later:
// "gradientsInterpolationMethod" in GdFl or in a vstk strokeStyleContent) are
// rendered through the shared sampler, so that the colours are mixed in the
// colour space of the method. Measured against Photoshop's composites:
// - the midpoint (Mdpn) stored on stop i shapes the segment from stop i-1 to i;
// - smoothness (Intr, 4096 = 100%) eases every segment towards smoothstep:
//   f + 0.5 * (smoothstep(f) - f) at 100% for Classic, Linear and Perceptual,
//   and with a weight of about 0.2 for Smooth;
// - Stripes ("GIMs") keep the colour and opacity of a stop up to the next stop.
constexpr QByteArrayView GradientMethodKey = "gradientsInterpolationMethod";

struct SampledGradient
{
    QList<QRgb> lut; // straight alpha, positions 0..1 inclusive
    bool stripes = false;
    QList<double> breaks; // stripes: positions where the colour changes
};

double gradientMidpoint(double f, double midpoint)
{
    if (midpoint <= 0.0 || midpoint >= 1.0 || midpoint == 0.5)
        return f;
    return f <= midpoint ? 0.5 * f / midpoint : 0.5 + 0.5 * (f - midpoint) / (1.0 - midpoint);
}

SampledGradient sampleGradient(const QHash<QByteArray, QVariant> &content, qreal opacity, int size)
{
    using namespace QtPsdGui;
    SampledGradient result;
    const QString methodCode = QString::fromLatin1(content.value(GradientMethodKey.toByteArray()).value<QPsdEnum>().value());
    result.stripes = (methodCode == "GIMs"_L1 || methodCode == "Strp"_L1);
    const QVariant grad = content.value("Grad");
    // GIMs is not known to the sampler; stripes never mix, so the method of
    // the sampler does not matter for them
    GradientSpec spec = gradientSpecFromDescriptor(grad, result.stripes ? u"Gcls"_s : methodCode);
    if (spec.colorStops.isEmpty())
        return result;
    const auto gradData = grad.value<QPsdDescriptor>().data();
    const double smoothness = gradData.contains("Intr")
            ? qBound(0.0, gradData.value("Intr").toDouble() / 4096.0, 1.0) : 1.0;
    const double ease = smoothness * (spec.method == GradientMethod::Smooth ? 0.2 : 0.5);
    const bool reverse = content.value("Rvrs").toBool();

    // Colours are mixed by the sampler; positions inside each segment are
    // remapped here (midpoint, then smoothness), so the sampler runs with
    // neutral midpoints and without opacity
    const auto colorStops = spec.colorStops;
    const auto alphaStops = spec.alphaStops;
    GradientSpec colorSpec = spec;
    colorSpec.alphaStops.clear();
    colorSpec.reverse = false;
    for (auto &stop : colorSpec.colorStops)
        stop.midpoint = 0.5;
    constexpr int ColorLutSize = 4096;
    const QList<QRgb> colorLut = sampleGradientLut(colorSpec, ColorLutSize);

    // Classic gradients are eased by the shared Hermite spline across all
    // stops (colour midpoints are not applied); the other methods ease
    // each segment on its own
    const bool hermiteEase = !result.stripes && spec.method == GradientMethod::Classic && ease > 0.0;
    const double easeWeight = gradientEaseWeight(spec.method, smoothness * 4096.0);

    auto remap = [&](double f, double midpoint) {
        f = gradientMidpoint(qBound(0.0, f, 1.0), midpoint);
        return f + ease * (f * f * (3.0 - 2.0 * f) - f);
    };

    auto colorAt = [&](double t) -> QRgb {
        if (t <= colorStops.first().position)
            return colorStops.first().color.rgb();
        for (int i = 0; i < colorStops.size() - 1; ++i) {
            const double p0 = colorStops.at(i).position;
            const double p1 = colorStops.at(i + 1).position;
            if (t > p1)
                continue;
            if (result.stripes || p1 <= p0)
                return (t < p1 || p1 <= p0) ? colorStops.at(i).color.rgb() : colorStops.at(i + 1).color.rgb();
            if (hermiteEase)
                return easedClassicGradientColor(colorStops, t, easeWeight).rgb();
            const double f = remap((t - p0) / (p1 - p0), colorStops.at(i + 1).midpoint);
            const double pos = p0 + f * (p1 - p0);
            return colorLut.at(qBound(0, qRound(pos * (ColorLutSize - 1)), ColorLutSize - 1));
        }
        return colorStops.last().color.rgb();
    };

    auto alphaAt = [&](double t) -> double {
        if (alphaStops.isEmpty())
            return 1.0;
        if (t <= alphaStops.first().position)
            return alphaStops.first().opacity;
        for (int i = 0; i < alphaStops.size() - 1; ++i) {
            const auto &a0 = alphaStops.at(i);
            const auto &a1 = alphaStops.at(i + 1);
            if (t > a1.position)
                continue;
            if (result.stripes || a1.position <= a0.position)
                return (t < a1.position || a1.position <= a0.position) ? a0.opacity : a1.opacity;
            const double f = remap((t - a0.position) / (a1.position - a0.position), a1.midpoint);
            // Photoshop's Smooth ramp is quadratic in the distance from the
            // more transparent stop (measured: 0.08 at 30%, 0.235 at 48%,
            // 0.55 at 72%, 0.85 at 90%); the other methods are linear
            if (spec.method == GradientMethod::Smooth) {
                const double u = a0.opacity <= a1.opacity ? f : 1.0 - f;
                const double lo = qMin(a0.opacity, a1.opacity);
                const double hi = qMax(a0.opacity, a1.opacity);
                return lo + (hi - lo) * u * u;
            }
            return a0.opacity + f * (a1.opacity - a0.opacity);
        }
        return alphaStops.last().opacity;
    };

    result.lut.resize(size);
    for (int i = 0; i < size; ++i) {
        double t = i / double(size - 1);
        if (reverse)
            t = 1.0 - t;
        const QRgb c = colorAt(t);
        const int a = qBound(0, qRound(alphaAt(t) * opacity * 255.0), 255);
        result.lut[i] = qRgba(qRed(c), qGreen(c), qBlue(c), a);
    }

    if (result.stripes) {
        for (const auto &stop : colorStops)
            result.breaks.append(reverse ? 1.0 - stop.position : stop.position);
        for (const auto &stop : alphaStops)
            result.breaks.append(reverse ? 1.0 - stop.position : stop.position);
        std::sort(result.breaks.begin(), result.breaks.end());
        result.breaks.erase(std::unique(result.breaks.begin(), result.breaks.end()), result.breaks.end());
    }
    return result;
}

QColor lutColorAt(const QList<QRgb> &lut, double t)
{
    const int index = qBound(0, qRound(qBound(0.0, t, 1.0) * (lut.size() - 1)), int(lut.size()) - 1);
    return QColor::fromRgba(lut.at(index));
}

// QGradient stops for positions u in 0..1 that map to gradient positions
// `toT(u)`. Smooth methods get evenly spaced stops; stripes get hard steps.
template <typename ToT>
QGradientStops stopsFromSampled(const SampledGradient &g, ToT toT, const QList<double> &uBreaks)
{
    QGradientStops stops;
    if (!g.stripes) {
        constexpr int StopCount = 64;
        for (int i = 0; i < StopCount; ++i) {
            const double u = i / double(StopCount - 1);
            stops.append({u, lutColorAt(g.lut, toT(u))});
        }
        return stops;
    }
    // Constant colour between consecutive breaks; tiny gaps make the steps
    // hard. The ends carry the colour at exactly 0 and 1, which the padding
    // beyond the gradient repeats (e.g. the last stop outside a radial one).
    constexpr double Epsilon = 1e-5;
    QList<double> bounds = uBreaks;
    bounds.prepend(0.0);
    bounds.append(1.0);
    std::sort(bounds.begin(), bounds.end());
    stops.append({0.0, lutColorAt(g.lut, toT(0.0))});
    for (int i = 0; i < bounds.size() - 1; ++i) {
        const double u0 = qMax(bounds.at(i), Epsilon);
        const double u1 = qMin(bounds.at(i + 1), 1.0 - Epsilon);
        if (u1 - u0 <= 2 * Epsilon)
            continue;
        const QColor c = lutColorAt(g.lut, toT((u0 + u1) / 2));
        stops.append({u0 + Epsilon, c});
        stops.append({u1 - Epsilon, c});
    }
    stops.append({1.0, lutColorAt(g.lut, toT(1.0))});
    return stops;
}

// Geometry of a sampled gradient in a rect: the centre (with the offset),
// the angle and the distance from position 0 to 1 (see
// QPsdShapeLayerItem::FillGradient::extent)
struct SampledGradientGeometry
{
    QByteArray type;
    QPointF center;
    double angleDegrees = 0;
    double scale = 1.0;
    double extent = 0;
};

SampledGradientGeometry sampledGradientGeometry(const QHash<QByteArray, QVariant> &content, const QRectF &rect)
{
    SampledGradientGeometry geo;
    const double w = rect.width();
    const double h = rect.height();
    geo.angleDegrees = content.value("Angl").value<QPsdUnitFloat>().value();
    const double angle = qDegreesToRadians(geo.angleDegrees);
    if (content.contains("Scl ")) {
        const auto scl = content.value("Scl ").value<QPsdUnitFloat>();
        if (scl.value() > 0)
            geo.scale = scl.value() / 100.0;
    }
    geo.center = QPointF(w / 2, h / 2);
    if (content.contains("Ofst")) {
        const auto ofst = content.value("Ofst").value<QPsdDescriptor>().data();
        geo.center += QPointF(ofst.value("Hrzn").value<QPsdUnitFloat>().value() * w / 100.0,
                              ofst.value("Vrtc").value<QPsdUnitFloat>().value() * h / 100.0);
    }
    geo.type = content.value("Type").value<QPsdEnum>().value();
    if (geo.type == "Lnr " || geo.type == "Rflc") {
        // The gradient line spans the bounding box along the angle
        geo.extent = (std::abs(std::cos(angle)) * w / 2 + std::abs(std::sin(angle)) * h / 2) * geo.scale;
    } else {
        geo.extent = qMax(w, h) / 2 * geo.scale;
    }
    return geo;
}

// Brush for a GdFl descriptor or a gradient strokeStyleContent that carries
// an interpolation method. Returns Qt::NoBrush when the gradient has no
// usable colour stops (e.g. noise gradients).
QBrush brushFromSampledGradient(const QHash<QByteArray, QVariant> &content, const QRectF &rect, qreal opacity = 1.0)
{
    const auto g = sampleGradient(content, opacity, 1024);
    if (g.lut.isEmpty())
        return Qt::NoBrush;

    const double w = rect.width();
    const double h = rect.height();
    const SampledGradientGeometry geo = sampledGradientGeometry(content, rect);
    const double angleDegrees = geo.angleDegrees;
    const double angle = qDegreesToRadians(angleDegrees);
    const double cosA = std::cos(angle);
    const double sinA = std::sin(angle);
    const double scale = geo.scale;
    const QPointF center = geo.center;

    const auto typeValue = geo.type;
    auto identity = [](double u) { return u; };

    if (typeValue == "Lnr " || typeValue == "Rflc") {
        // The gradient line spans the bounding box along the angle
        // (0 degrees = left to right, 90 degrees = bottom to top)
        const double half = geo.extent;
        const QPointF direction(cosA, -sinA);
        QLinearGradient gradient(center - direction * half, center + direction * half);
        if (typeValue == "Lnr ") {
            gradient.setStops(stopsFromSampled(g, identity, g.breaks));
        } else {
            // Reflected: position 0 at the centre, 1 at both ends
            QList<double> breaks;
            for (double b : g.breaks) {
                breaks.append(0.5 - b / 2);
                breaks.append(0.5 + b / 2);
            }
            gradient.setStops(stopsFromSampled(g, [](double u) { return std::abs(2 * u - 1); }, breaks));
        }
        return QBrush(gradient);
    }
    if (typeValue == "Rdl ") {
        const double radius = qMax(w, h) / 2 * scale;
        QRadialGradient gradient(center, radius, center);
        gradient.setStops(stopsFromSampled(g, identity, g.breaks));
        return QBrush(gradient);
    }
    if (typeValue == "Angl") {
        // Photoshop sweeps clockwise from the angle, Qt counter-clockwise
        QConicalGradient gradient(center, angleDegrees);
        QList<double> breaks;
        for (double b : g.breaks)
            breaks.append(1.0 - b);
        gradient.setStops(stopsFromSampled(g, [](double u) { return 1.0 - u; }, breaks));
        return QBrush(gradient);
    }
    if (typeValue == "Dmnd") {
        // No QGradient equivalent: render the diamond (L1 distance from the
        // centre, rotated by the angle) into a texture covering the rect
        // The texture is capped so that a huge layer rectangle (the size
        // comes from the file) cannot force a huge allocation; the brush
        // transform scales it back up to the rect.
        // Photoshop samples the diamond at the integer pixel coordinates,
        // not at the pixel centres: in psd-zoo fill/gradient_diamond.psd and
        // gradient_interp_perceptual_diamond.psd (200x200) the Image Data
        // holds the first stop's colour exactly at pixel (100, 100) and is
        // symmetric around column/row 100 (e.g. (99, 100) == (101, 100)).
        if (!(w >= 1.0 && h >= 1.0))
            return Qt::NoBrush;
        constexpr int MaxTextureSide = 4096;
        const QSize size(qMin(qCeil(w), MaxTextureSide), qMin(qCeil(h), MaxTextureSide));
        const double sx = w / size.width();
        const double sy = h / size.height();
        const double radius = qMax(qMax(w, h) / 2 * scale, 1e-6);
        QImage image(size, QImage::Format_ARGB32);
        if (image.isNull())
            return Qt::NoBrush;
        for (int y = 0; y < size.height(); ++y) {
            auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < size.width(); ++x) {
                const double dx = x * sx - center.x();
                const double dy = y * sy - center.y();
                const double rx = dx * cosA - dy * sinA;
                const double ry = dx * sinA + dy * cosA;
                const double t = (std::abs(rx) + std::abs(ry)) / radius;
                line[x] = lutColorAt(g.lut, t).rgba();
            }
        }
        QBrush brush(image);
        if (sx != 1.0 || sy != 1.0)
            brush.setTransform(QTransform::fromScale(sx, sy));
        return brush;
    }
    qWarning() << "gradient type" << typeValue << "not supported";
    return Qt::NoBrush;
}

// The gradient fill of a GdFl descriptor as brushFromGdFl() samples it;
// empty when it has no usable colour stops
QPsdShapeLayerItem::FillGradient fillGradientFromGdFl(const QVariant &gdflVariant, const QRectF &rect)
{
    QPsdShapeLayerItem::FillGradient fill;
    const auto gdfl = gdflVariant.value<QPsdDescriptor>().data();
    const auto g = sampleGradient(gdfl, 1.0, 1024);
    if (g.lut.isEmpty())
        return fill;
    const SampledGradientGeometry geo = sampledGradientGeometry(gdfl, rect);
    if (geo.type != "Lnr " && geo.type != "Rdl " && geo.type != "Angl" && geo.type != "Rflc" && geo.type != "Dmnd")
        return fill;
    fill.type = geo.type;
    fill.lut = g.lut;
    fill.stripes = g.stripes;
    for (double b : g.breaks)
        fill.breaks.append(b);
    fill.center = geo.center;
    fill.angle = geo.angleDegrees;
    fill.extent = geo.extent;
    return fill;
}

QBrush brushFromGdFl(const QVariant &gdflVariant, const QRectF &rect)
{
    const auto gdfl = gdflVariant.value<QPsdDescriptor>().data();
    // Every gradient fill goes through the sampler, also Classic ("Gcls")
    // ones and those of files without an interpolation method (mixed in
    // gamma-encoded sRGB like Classic): Photoshop eases them by the
    // smoothness (Intr) too, which a QGradient's linear ramp cannot do.
    // Measured on psd-zoo fill/gradient_linear.psd (black to white, no
    // method, Intr 4096): Photoshop's column at 10/20/30/50/70/90% is
    // 239/216/189/128/66/16, the eased sampler gives 238/216/189/127/65/16,
    // the linear ramp gave 229/203/178/127/76/25.
    // Noise gradients have no colour stops and fall back to the code below.
    const QBrush sampled = brushFromSampledGradient(gdfl, rect);
    if (sampled.style() != Qt::NoBrush)
        return sampled;
    const auto grad = gdfl.value("Grad").value<QPsdDescriptor>().data();
    const auto intr = grad.contains("Intr") ? grad.value("Intr").toDouble() : 4096.0;

    // Parse transparency stops
    QList<QPair<double, double>> transparencies;
    const auto trns = grad.value("Trns").toList();
    for (const auto &tln : trns) {
        const auto trnS = tln.value<QPsdDescriptor>().data();
        const auto lctn = trnS.value("Lctn").toDouble();
        const auto opct = trnS.value("Opct").value<QPsdUnitFloat>();
        transparencies.append({lctn, opct.value()});
    }

    // Parse color stops
    QGradientStops stops;
    const auto clrs = grad.value("Clrs").toList();
    for (const auto &c : clrs) {
        const auto clr = c.value<QPsdDescriptor>().data();
        const auto lctn = clr.value("Lctn").toDouble();
        const auto clrDescriptor = clr.value("Clr ").value<QPsdDescriptor>();
        QColor color = colorFromDescriptor(clrDescriptor);
        // Interpolate opacity at this color stop position and apply as alpha
        const double opacityPercent = interpolateOpacity(transparencies, lctn);
        color.setAlphaF(opacityPercent / 100.0);
        stops.append({lctn / intr, color});
    }

    // Handle reverse flag
    const auto rvrs = gdfl.value("Rvrs").toBool();
    if (rvrs) {
        QGradientStops reversedStops;
        for (int i = stops.size() - 1; i >= 0; --i)
            reversedStops.append({1.0 - stops[i].first, stops[i].second});
        stops = reversedStops;
    }

    // Determine gradient type
    const auto type = gdfl.value("Type").value<QPsdEnum>();
    const auto typeValue = type.value();

    // Read angle
    const auto angl = gdfl.value("Angl").value<QPsdUnitFloat>();
    const auto angle = angl.value() * M_PI / 180.0;

    if (typeValue == "Lnr ") {
        QLinearGradient gradient;
        const QPointF center(rect.width() / 2, rect.height() / 2);
        // PSD angle is in screen coordinates (0°=right, 90°=down).
        // Position 0 is at the start (opposite end of gradient direction).
        gradient.setStart(center.x() - std::cos(angle) * rect.width() / 2,
                          center.y() + std::sin(angle) * rect.height() / 2);
        gradient.setFinalStop(center.x() + std::cos(angle) * rect.width() / 2,
                              center.y() - std::sin(angle) * rect.height() / 2);
        gradient.setStops(stops);
        return QBrush(gradient);
    } else if (typeValue == "Rdl ") {
        QRadialGradient gradient;
        const QPointF center(rect.width() / 2, rect.height() / 2);
        gradient.setCenter(center);
        gradient.setFocalPoint(center);
        gradient.setRadius(qMax(rect.width(), rect.height()) / 2);
        gradient.setStops(stops);
        return QBrush(gradient);
    } else if (typeValue == "Angl") {
        QConicalGradient gradient;
        const QPointF center(rect.width() / 2, rect.height() / 2);
        gradient.setCenter(center);
        gradient.setAngle(angl.value());
        // PSD sweeps clockwise, Qt sweeps counter-clockwise — reverse stops
        QGradientStops reversedStops;
        for (const auto &stop : stops)
            reversedStops.prepend({1.0 - stop.first, stop.second});
        gradient.setStops(reversedStops);
        return QBrush(gradient);
    } else if (typeValue == "Rflc") {
        // Reflected: linear gradient mirrored at center.
        // PSD stops define center→edge pattern. Build symmetric full-span stops:
        // First half (0→0.5): reversed stops (edge→center)
        // Second half (0.5→1.0): normal stops (center→edge)
        QGradientStops reflectedStops;
        for (int i = stops.size() - 1; i >= 0; --i)
            reflectedStops.append({(1.0 - stops[i].first) * 0.5, stops[i].second});
        for (int i = 1; i < stops.size(); ++i)
            reflectedStops.append({0.5 + stops[i].first * 0.5, stops[i].second});
        QLinearGradient gradient;
        const QPointF center(rect.width() / 2, rect.height() / 2);
        gradient.setStart(center.x() - std::cos(angle) * rect.width() / 2,
                          center.y() + std::sin(angle) * rect.height() / 2);
        gradient.setFinalStop(center.x() + std::cos(angle) * rect.width() / 2,
                              center.y() - std::sin(angle) * rect.height() / 2);
        gradient.setStops(reflectedStops);
        return QBrush(gradient);
    } else if (typeValue == "Dmnd") {
        // Diamond: approximate as radial gradient (no direct Qt equivalent)
        QRadialGradient gradient;
        const QPointF center(rect.width() / 2, rect.height() / 2);
        gradient.setCenter(center);
        gradient.setFocalPoint(center);
        gradient.setRadius(qMax(rect.width(), rect.height()) / 2);
        gradient.setStops(stops);
        return QBrush(gradient);
    } else {
        qWarning() << "GdFl gradient type" << typeValue << "not supported";
        return Qt::NoBrush;
    }
}
}

class QPsdShapeLayerItem::Private
{
public:
    QPen pen = Qt::NoPen;
    QBrush brush = Qt::NoBrush;
    QColor cmykFill; // valid when the solid fill is a CMYK colour
    QColor cmykStroke; // valid when the solid vector stroke is a CMYK colour
    QPsdShapeLayerItem::StrokeAlignment strokeAlignment = QPsdShapeLayerItem::StrokeCenter;
    QPsdAbstractLayerItem::PathInfo path;
    QPsdShapeLayerItem::FillGradient fillGradient;
    QString vscgPatternId;
    qreal vscgPatternScale = 1.0;
    qreal vscgPatternAngle = 0;
    QString strokePatternId;
    qreal strokePatternScale = 1.0;
    qreal strokePatternAngle = 0;
    QPointF strokePatternPhase;
};

QPsdShapeLayerItem::QPsdShapeLayerItem(const QPsdLayerRecord &record)
    : QPsdAbstractLayerItem(record)
    , d(new Private)
{
    const auto additionalLayerInformation = record.additionalLayerInformation();

    // A fill layer (SoCo, GdFl or PtFl) is defined by its descriptor; its
    // pixel channels are only a cached rendering. Photoshop may store such a
    // layer without that cache, with an empty layer rectangle, and still
    // fills the whole canvas (clipped by the vector mask, if any). Give the
    // layer the canvas as its rectangle so that it is painted at all, before
    // the path and the gradient geometry are derived from the rectangle.
    const bool isFillLayer = !additionalLayerInformation.contains("vscg")
            && (additionalLayerInformation.contains("SoCo")
                || additionalLayerInformation.contains("GdFl")
                || additionalLayerInformation.contains("PtFl"));
    if (isFillLayer && rect().isEmpty()) {
        const auto header = record.imageData().header();
        const QRect canvas(0, 0, int(header.width()), int(header.height()));
        if (!canvas.isEmpty()) {
            setRect(canvas);
            // The vector mask was parsed relative to the old rectangle
            if (additionalLayerInformation.contains("vmsk")) {
                const auto vmsk = additionalLayerInformation.value("vmsk").value<QPsdVectorMaskSetting>();
                if (!vmsk.disable())
                    setVectorMask(parseShape(vmsk));
            }
        }
    }

    if (additionalLayerInformation.contains("vsms")) {
        d->path = parseShape(additionalLayerInformation.value("vsms").value<QPsdVectorMaskSetting>());
    } else if (additionalLayerInformation.contains("vmsk")) {
        const auto vmsk = additionalLayerInformation.value("vmsk").value<QPsdVectorMaskSetting>();
        if (!vmsk.disable())
            d->path = parseShape(vmsk);
    }

    if (additionalLayerInformation.contains("vstk")) {
        const auto vstk = additionalLayerInformation.value("vstk").value<QPsdVectorStrokeData>();
        if (vstk.strokeEnabled()) {
            QColor color(vstk.strokeStyleContent());
            // psdcore reads only RGB stroke colours (a CMYK one comes out
            // black); keep the CMYK values for the document profile, and
            // until it is set use the plain CMYK colour
            {
                const auto content = vstk.descriptor().data().value("strokeStyleContent").value<QPsdDescriptor>().data();
                const QColor cmyk = QtPsdGui::descriptorCmykColor(content.value("Clr ").value<QPsdDescriptor>());
                if (cmyk.isValid()) {
                    d->cmykStroke = cmyk;
                    color = cmyk.toRgb();
                }
            }
            color.setAlpha(vstk.strokeStyleOpacity().value() * 255 / 100);
            d->pen = QPen(color);
            // set the width first: a percent dash offset is relative to it
            d->pen.setWidthF(vstk.strokeStyleLineWidth().value());

            d->pen.setCapStyle(strokeStyleLineCapTypeToQt(vstk.strokeStyleLineCapType()));
            if (vstk.strokeStyleLineDashOffset().unit() == QPsdUnitFloat::Points) {
                d->pen.setDashOffset(vstk.strokeStyleLineDashOffset().value());
            } else if (vstk.strokeStyleLineDashOffset().unit() == QPsdUnitFloat::Pixels) {
                // Pixels are the same as points in Qt
                d->pen.setDashOffset(vstk.strokeStyleLineDashOffset().value());
            } else if (vstk.strokeStyleLineDashOffset().unit() == QPsdUnitFloat::Percent) {
                // For percent, convert to points based on stroke width
                const auto percent = vstk.strokeStyleLineDashOffset().value();
                const auto strokeWidth = d->pen.widthF();
                d->pen.setDashOffset(strokeWidth * percent / 100.0);
            } else {
                qFatal() << vstk.strokeStyleLineDashOffset().unit() << "not implemented";
            }
            const auto strokeStyleLineDashSet = vstk.strokeStyleLineDashSet();
            if (!strokeStyleLineDashSet.isEmpty()) {
                d->pen.setDashPattern(strokeStyleLineDashSet);
            }
            const auto strokeStyleLineJoinType = vstk.strokeStyleLineJoinType();
            Q_ASSERT(strokeStyleLineJoinType.type() == "strokeStyleLineJoinType");
            const auto strokeStyleLineJoinTypeValue = strokeStyleLineJoinType.value();
            if (strokeStyleLineJoinTypeValue == "strokeStyleMiterJoin") {
                d->pen.setJoinStyle(Qt::MiterJoin);
            } else if (strokeStyleLineJoinTypeValue == "strokeStyleRoundJoin") {
                d->pen.setJoinStyle(Qt::RoundJoin);
            } else if (strokeStyleLineJoinTypeValue == "strokeStyleBevelJoin") {
                d->pen.setJoinStyle(Qt::BevelJoin);
            } else {
                qFatal() << strokeStyleLineJoinTypeValue << "not implemented";
            }
            d->pen.setMiterLimit(vstk.strokeStyleMiterLimit());

            const auto lineAlignment = vstk.strokeStyleLineAlignment().value();
            if (lineAlignment == "strokeStyleAlignInside") {
                d->strokeAlignment = StrokeInside;
            } else if (lineAlignment == "strokeStyleAlignOutside") {
                d->strokeAlignment = StrokeOutside;
            } else {
                d->strokeAlignment = StrokeCenter;
            }

            // Gradient stroke content: paint the pen with the sampled gradient
            // (classic ones too, like brushFromGdFl())
            const auto strokeContent = vstk.descriptor().data().value("strokeStyleContent").value<QPsdDescriptor>().data();
            if (strokeContent.contains("Grad")) {
                const QBrush strokeBrush = brushFromSampledGradient(strokeContent, rect(), vstk.strokeStyleOpacity().value() / 100.0);
                if (strokeBrush.style() != Qt::NoBrush)
                    d->pen.setBrush(strokeBrush);
            }

            // Pattern stroke content: the pattern image is looked up at
            // paint time; keep its id, scale, angle and phase
            if (strokeContent.contains("Ptrn")) {
                const auto ptrn = strokeContent.value("Ptrn").value<QPsdDescriptor>().data();
                d->strokePatternId = ptrn.value("Idnt").toString();
                const auto scl = strokeContent.value("Scl ").value<QPsdUnitFloat>();
                if (scl.unit() == QPsdUnitFloat::Percent)
                    d->strokePatternScale = scl.value() / 100;
                const auto angl = strokeContent.value("Angl").value<QPsdUnitFloat>();
                if (angl.unit() == QPsdUnitFloat::Angle)
                    d->strokePatternAngle = angl.value();
                if (strokeContent.contains("phase")) {
                    const auto phase = strokeContent.value("phase").value<QPsdDescriptor>().data();
                    d->strokePatternPhase = QPointF(phase.value("Hrzn").toDouble(),
                                                    phase.value("Vrtc").toDouble());
                }
            }
        }

        if (vstk.fillEnabled()) {
            if (additionalLayerInformation.contains("vscg")) {
                const auto vscg = additionalLayerInformation.value("vscg").value<QPsdVectorStrokeContentSetting>();
                switch (vscg.type()) {
                case QPsdVectorStrokeContentSetting::SolidColor:
                    d->brush = QBrush(QColor(vscg.solidColor()));
                    break;
                case QPsdVectorStrokeContentSetting::GradientFill: {
                    switch (vscg.gradientType()) {
                    case QPsdVectorStrokeContentSetting::Linear: {
                        const auto colors = vscg.colors();
                        const auto opacities = vscg.opacities();
                        const auto angle = vscg.angle() * M_PI / 180.0;
                        QLinearGradient gradient;
                        const QPointF center(rect().width() / 2, rect().height() / 2);
                        gradient.setStart(center.x() - std::cos(angle) * rect().width() / 2,
                                          center.y() + std::sin(angle) * rect().height() / 2);
                        gradient.setFinalStop(center.x() + std::cos(angle) * rect().width() / 2,
                                              center.y() - std::sin(angle) * rect().height() / 2);
                        for (int i = 0; i < colors.size(); ++i) {
                            const auto color = colors.at(i);
                            gradient.setColorAt(color.first, QColor(color.second));
                        }
                        d->brush = QBrush(gradient);
                        break; }
                    case QPsdVectorStrokeContentSetting::Radial: {
                        const auto colors = vscg.colors();
                        const auto opacities = vscg.opacities();
                        QRadialGradient gradient;
                        const QPointF center(rect().width() / 2, rect().height() / 2);
                        gradient.setCenter(center);
                        gradient.setFocalPoint(center);
                        gradient.setRadius(qMax(rect().width(), rect().height()) / 2);
                        for (int i = 0; i < colors.size(); ++i) {
                            const auto color = colors.at(i);
                            gradient.setColorAt(color.first, QColor(color.second));
                        }
                        d->brush = QBrush(gradient);
                        break; }
                    default:
                        qWarning() << "vscg gradient type" << vscg.gradientType() << "not implemented";
                    }
                    break; }
                case QPsdVectorStrokeContentSetting::PatternFill:
                    d->vscgPatternId = vscg.patternId();
                    d->vscgPatternScale = vscg.patternScale();
                    d->vscgPatternAngle = vscg.angle();
                    d->brush = Qt::NoBrush;
                    break;
                }
            } else if (additionalLayerInformation.contains("SoCo")) {
                const auto soco = additionalLayerInformation.value("SoCo").value<QPsdDescriptor>().data();
                d->brush = QBrush(colorFromDescriptor(soco.value("Clr ").value<QPsdDescriptor>()));
                d->cmykFill = QtPsdGui::descriptorCmykColor(soco.value("Clr ").value<QPsdDescriptor>());
            } else if (additionalLayerInformation.contains("PtFl")) {
                const auto ptfl = additionalLayerInformation.value("PtFl").value<QPsdDescriptor>().data();
                const auto ptrn = ptfl.value("Ptrn").value<QPsdDescriptor>().data();
                d->vscgPatternId = ptrn.value("Idnt").toString();
                const auto scl = ptfl.value("Scl ").value<QPsdUnitFloat>();
                if (scl.unit() == QPsdUnitFloat::Percent) {
                    d->vscgPatternScale = scl.value() / 100;
                }
                const auto angl = ptfl.value("Angl").value<QPsdUnitFloat>();
                if (angl.unit() == QPsdUnitFloat::Angle) {
                    d->vscgPatternAngle = angl.value();
                }
                d->brush = Qt::NoBrush;
            } else if (additionalLayerInformation.contains("GdFl")) {
                d->brush = brushFromGdFl(additionalLayerInformation.value("GdFl"), rect());
                d->fillGradient = fillGradientFromGdFl(additionalLayerInformation.value("GdFl"), rect());
            }
        }
    } else {
        if (additionalLayerInformation.contains("SoCo")) {
            const auto soco = additionalLayerInformation.value("SoCo").value<QPsdDescriptor>().data();
            d->brush = QBrush(colorFromDescriptor(soco.value("Clr ").value<QPsdDescriptor>()));
            d->cmykFill = QtPsdGui::descriptorCmykColor(soco.value("Clr ").value<QPsdDescriptor>());
        } else if (additionalLayerInformation.contains("PtFl")) {
            const auto ptfl = additionalLayerInformation.value("PtFl").value<QPsdDescriptor>().data();
            const auto ptrn = ptfl.value("Ptrn").value<QPsdDescriptor>().data();
            d->vscgPatternId = ptrn.value("Idnt").toString();
            const auto scl = ptfl.value("Scl ").value<QPsdUnitFloat>();
            if (scl.unit() == QPsdUnitFloat::Percent) {
                d->vscgPatternScale = scl.value() / 100;
            }
            const auto angl = ptfl.value("Angl").value<QPsdUnitFloat>();
            if (angl.unit() == QPsdUnitFloat::Angle) {
                d->vscgPatternAngle = angl.value();
            }
            d->brush = Qt::NoBrush;
        } else if (additionalLayerInformation.contains("GdFl")) {
            d->brush = brushFromGdFl(additionalLayerInformation.value("GdFl"), rect());
            d->fillGradient = fillGradientFromGdFl(additionalLayerInformation.value("GdFl"), rect());
        }
    }
}

QPsdShapeLayerItem::QPsdShapeLayerItem()
    : QPsdAbstractLayerItem()
    , d(new Private)
{}

QPsdShapeLayerItem::~QPsdShapeLayerItem() = default;

void QPsdShapeLayerItem::setPen(const QPen &pen)
{
    d->pen = pen;
}

void QPsdShapeLayerItem::setIccProfile(const QByteArray &iccProfile)
{
    QPsdAbstractLayerItem::setIccProfile(iccProfile);
    if ((!d->cmykFill.isValid() && !d->cmykStroke.isValid()) || iccProfile.isEmpty())
        return;
    const QColorSpace cmykSpace = QColorSpace::fromIccProfile(iccProfile);
    if (!cmykSpace.isValid())
        return;
    // Same path as the layer raster: a CMYK8888 pixel through the profile
    if (d->cmykFill.isValid() && d->brush.style() == Qt::SolidPattern) {
        QColor c = QtPsdGui::cmykColorThroughProfile(d->cmykFill, cmykSpace);
        if (c.isValid()) {
            c.setAlphaF(d->brush.color().alphaF());
            d->brush.setColor(c);
        }
    }
    d->cmykFill = QColor();
    // A gradient or pattern stroke keeps its own brush
    if (d->cmykStroke.isValid() && d->pen.style() != Qt::NoPen
        && d->pen.brush().style() == Qt::SolidPattern) {
        QColor c = QtPsdGui::cmykColorThroughProfile(d->cmykStroke, cmykSpace);
        if (c.isValid()) {
            c.setAlphaF(d->pen.color().alphaF());
            d->pen.setColor(c);
        }
    }
    d->cmykStroke = QColor();
}

void QPsdShapeLayerItem::setBrush(const QBrush &brush)
{
    d->brush = brush;
    d->fillGradient = {};
}

void QPsdShapeLayerItem::setStrokeAlignment(StrokeAlignment alignment)
{
    d->strokeAlignment = alignment;
}

void QPsdShapeLayerItem::setPathInfo(const PathInfo &info)
{
    d->path = info;
}

QPen QPsdShapeLayerItem::pen() const
{
    return d->pen;
}

QBrush QPsdShapeLayerItem::brush() const
{
    return d->brush;
}

QPsdShapeLayerItem::StrokeAlignment QPsdShapeLayerItem::strokeAlignment() const
{
    return d->strokeAlignment;
}

QPsdAbstractLayerItem::PathInfo QPsdShapeLayerItem::pathInfo() const
{
    return d->path;
}

QPsdShapeLayerItem::FillGradient QPsdShapeLayerItem::fillGradient() const
{
    return d->fillGradient;
}

QString QPsdShapeLayerItem::vscgPatternId() const
{
    return d->vscgPatternId;
}

qreal QPsdShapeLayerItem::vscgPatternScale() const
{
    return d->vscgPatternScale;
}

qreal QPsdShapeLayerItem::vscgPatternAngle() const
{
    return d->vscgPatternAngle;
}

QString QPsdShapeLayerItem::strokePatternId() const
{
    return d->strokePatternId;
}

qreal QPsdShapeLayerItem::strokePatternScale() const
{
    return d->strokePatternScale;
}

qreal QPsdShapeLayerItem::strokePatternAngle() const
{
    return d->strokePatternAngle;
}

QPointF QPsdShapeLayerItem::strokePatternPhase() const
{
    return d->strokePatternPhase;
}

QT_END_NAMESPACE
