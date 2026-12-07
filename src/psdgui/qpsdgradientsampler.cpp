// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdgradientsampler.h"

#include <QtPsdCore/qpsddescriptor.h>
#include <QtPsdCore/qpsdunitfloat.h>

#include <QtCore/QtMath>
#include <QtCore/QVariantMap>

#include <algorithm>
#include <cmath>

QT_BEGIN_NAMESPACE

using namespace Qt::Literals::StringLiterals;
using namespace QtPsdGui;

namespace {

struct Rgb {
    qreal r, g, b;
};

struct Oklab {
    qreal L, a, b;
};

qreal srgbToLinear(qreal c)
{
    return c <= 0.04045 ? c / 12.92 : qPow((c + 0.055) / 1.055, 2.4);
}

qreal linearToSrgb(qreal c)
{
    c = qBound(0.0, c, 1.0);
    return c <= 0.0031308 ? c * 12.92 : 1.055 * qPow(c, 1.0 / 2.4) - 0.055;
}

Oklab srgbToOklab(const Rgb &c)
{
    const qreal r = srgbToLinear(c.r), g = srgbToLinear(c.g), b = srgbToLinear(c.b);
    const qreal l = qPow(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b, 1.0 / 3.0);
    const qreal m = qPow(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b, 1.0 / 3.0);
    const qreal s = qPow(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b, 1.0 / 3.0);
    return { 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
             1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
             0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s };
}

Rgb oklabToSrgb(const Oklab &c)
{
    const qreal l_ = c.L + 0.3963377774 * c.a + 0.2158037573 * c.b;
    const qreal m_ = c.L - 0.1055613458 * c.a - 0.0638541728 * c.b;
    const qreal s_ = c.L - 0.0894841775 * c.a - 1.2914855480 * c.b;
    const qreal l = l_ * l_ * l_, m = m_ * m_ * m_, s = s_ * s_ * s_;
    return { linearToSrgb(4.0767416621 * l - 3.3077115913 * m + 0.2307590544 * s),
             linearToSrgb(-1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s),
             linearToSrgb(-0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s) };
}

// Remaps the linear segment fraction so that `midpoint` lands on 0.5.
double applyMidpoint(double f, double midpoint)
{
    // Written as a negated range test so that a NaN midpoint (which every
    // plain comparison accepts) also falls back to f instead of poisoning
    // the LUT with NaN, which qRound() would turn into UB.
    if (!(midpoint > 0.0 && midpoint < 1.0) || midpoint == 0.5)
        return f;
    return f <= midpoint ? 0.5 * f / midpoint
                         : 0.5 + 0.5 * (f - midpoint) / (1.0 - midpoint);
}

// Photoshop's "Stripes" method does not mix: the colour of a stop is held up
// to the next stop, which takes over only at its own position
Rgb mixStripes(const Rgb &c0, const Rgb &c1, double f)
{
    return f >= 1.0 ? c1 : c0;
}

Rgb mixColors(GradientMethod method, const Rgb &c0, const Rgb &c1, double f)
{
    switch (method) {
    case GradientMethod::Perceptual:
    case GradientMethod::Smooth: {
        const Oklab l0 = srgbToOklab(c0);
        const Oklab l1 = srgbToOklab(c1);
        return oklabToSrgb({ l0.L + f * (l1.L - l0.L),
                             l0.a + f * (l1.a - l0.a),
                             l0.b + f * (l1.b - l0.b) });
    }
    case GradientMethod::Linear: {
        auto lerpLin = [&](qreal a, qreal b) {
            const qreal la = srgbToLinear(a), lb = srgbToLinear(b);
            return linearToSrgb(la + f * (lb - la));
        };
        return { lerpLin(c0.r, c1.r), lerpLin(c0.g, c1.g), lerpLin(c0.b, c1.b) };
    }
    case GradientMethod::Stripes:
        return mixStripes(c0, c1, f);
    case GradientMethod::Classic:
        break;
    }
    return { c0.r + f * (c1.r - c0.r), c0.g + f * (c1.g - c0.g), c0.b + f * (c1.b - c0.b) };
}

QVariantMap hashToMap(const QHash<QByteArray, QVariant> &h)
{
    QVariantMap m;
    for (auto it = h.cbegin(); it != h.cend(); ++it)
        m.insert(QString::fromLatin1(it.key()), it.value());
    return m;
}

QVariantMap toMap(const QVariant &v)
{
    if (v.canConvert<QPsdDescriptor>() && v.metaType() == QMetaType::fromType<QPsdDescriptor>())
        return hashToMap(v.value<QPsdDescriptor>().data());
    if (v.metaType() == QMetaType::fromType<QVariantHash>())
        return v.toMap();
    return v.toMap();
}

double toOpacity(const QVariant &v)
{
    if (v.metaType() == QMetaType::fromType<QPsdUnitFloat>())
        return v.value<QPsdUnitFloat>().value() / 100.0;
    return v.toDouble() / 100.0;
}

QColor colorFromVariant(const QVariant &v)
{
    if (v.metaType() == QMetaType::fromType<QColor>())
        return v.value<QColor>();
    const bool isDescriptor = v.metaType() == QMetaType::fromType<QPsdDescriptor>();
    const QByteArray classId = isDescriptor ? v.value<QPsdDescriptor>().classID() : QByteArray();
    const QVariantMap m = toMap(v);
    if (classId == "CMYC" || m.contains(u"Cyn "_s))
        return QColor::fromCmykF(qBound(0.0, m.value(u"Cyn "_s).toDouble() / 100.0, 1.0),
                                 qBound(0.0, m.value(u"Mgnt"_s).toDouble() / 100.0, 1.0),
                                 qBound(0.0, m.value(u"Ylw "_s).toDouble() / 100.0, 1.0),
                                 qBound(0.0, m.value(u"Blck"_s).toDouble() / 100.0, 1.0));
    if (m.contains(u"Rd  "_s))
        return QColor::fromRgbF(qBound(0.0, m.value(u"Rd  "_s).toDouble() / 255.0, 1.0),
                                qBound(0.0, m.value(u"Grn "_s).toDouble() / 255.0, 1.0),
                                qBound(0.0, m.value(u"Bl  "_s).toDouble() / 255.0, 1.0));
    if (m.contains(u"Gry "_s)) {
        const double g = qBound(0.0, m.value(u"Gry "_s).toDouble() / 255.0, 1.0);
        return QColor::fromRgbF(g, g, g);
    }
    return QColor();
}

double midpointFrom(const QVariantMap &m)
{
    return m.contains(u"Mdpn"_s) ? m.value(u"Mdpn"_s).toDouble() / 100.0 : 0.5;
}

constexpr double LocationScale = 4096.0;

} // namespace

namespace QtPsdGui {

GradientMethod gradientMethodFromString(const QString &method)
{
    if (method == "Lnr "_L1)
        return GradientMethod::Linear;
    if (method == "Perc"_L1)
        return GradientMethod::Perceptual;
    if (method == "Smoo"_L1)
        return GradientMethod::Smooth;
    if (method == "Strp"_L1 || method == "GIMs"_L1)
        return GradientMethod::Stripes;
    return GradientMethod::Classic;
}

GradientSpec gradientSpecFromDescriptor(const QVariant &gradVariant, const QString &method, bool reverse)
{
    GradientSpec spec;
    const QVariantMap grad = toMap(gradVariant);
    spec.method = gradientMethodFromString(method.isEmpty() ? grad.value(u"method"_s).toString() : method);
    spec.reverse = reverse;

    // Stops with non-finite locations or midpoints are skipped: they would
    // put NaN into the LUT, where qRound() is UB and yields different values
    // per architecture. (Opacity cannot: qBound() clamps NaN to a finite
    // bound.)
    for (const auto &c : grad.value(u"Clrs"_s).toList()) {
        const QVariantMap stop = toMap(c);
        const QColor color = colorFromVariant(stop.value(u"Clr "_s));
        if (!color.isValid())
            continue;
        const double position = stop.value(u"Lctn"_s).toDouble() / LocationScale;
        const double midpoint = midpointFrom(stop);
        if (!std::isfinite(position) || !std::isfinite(midpoint))
            continue;
        spec.colorStops.append({ position, color, midpoint });
    }
    for (const auto &t : grad.value(u"Trns"_s).toList()) {
        const QVariantMap stop = toMap(t);
        const double position = stop.value(u"Lctn"_s).toDouble() / LocationScale;
        const double midpoint = midpointFrom(stop);
        if (!std::isfinite(position) || !std::isfinite(midpoint))
            continue;
        spec.alphaStops.append({ position, qBound(0.0, toOpacity(stop.value(u"Opct"_s)), 1.0),
                                 midpoint });
    }
    return spec;
}

double gradientEaseWeight(GradientMethod method, double interpolation)
{
    if (!(interpolation > 0.0)) // also rejects NaN
        return 0.0;
    const double smoothness = qMin(interpolation, LocationScale) / LocationScale;
    return (method == GradientMethod::Smooth ? 0.2 : 0.5) * smoothness;
}

QColor easedClassicGradientColor(const QList<GradientColorStop> &stops, double t, double weight)
{
    const int n = int(stops.size());
    if (n == 0)
        return QColor();
    if (n == 1 || !(t > stops.first().position)) // also NaN t
        return stops.first().color;

    // Segment as in sampleGradientLut(): at a stop's own position the
    // segment ending there is used, which yields the stop's colour
    int idx = 0;
    while (idx < n - 1 && stops[idx + 1].position < t)
        ++idx;
    if (idx >= n - 1)
        return stops.last().color;

    const double t0 = stops[idx].position, t1 = stops[idx + 1].position;
    const double s = (t1 > t0) ? qBound(0.0, (t - t0) / (t1 - t0), 1.0) : 0.0;
    // Blend between the linear mix (weight 0) and the spline (weight 0.5)
    const double blend = (weight > 0.0) ? 2.0 * qMin(weight, 0.5) : 0.0;

    // Hermite basis
    const double s2 = s * s, s3 = s2 * s;
    const double h00 = 2 * s3 - 3 * s2 + 1;
    const double h10 = s3 - 2 * s2 + s;
    const double h01 = -2 * s3 + 3 * s2;
    const double h11 = s3 - s2;

    auto channel = [&](auto get) {
        auto p = [&](int i) { return get(stops[i].color); };
        auto tangent = [&](int i) {
            if (i == 0)
                return (p(1) - p(0)) / 2;
            if (i == n - 1)
                return (p(n - 1) - p(n - 2)) / 2;
            return (p(i + 1) - p(i - 1)) / 2;
        };
        const double p0 = p(idx), p1 = p(idx + 1);
        const double hermite = h00 * p0 + h10 * tangent(idx) + h01 * p1 + h11 * tangent(idx + 1);
        const double lerp = p0 + s * (p1 - p0);
        return qBound(0.0, lerp + blend * (hermite - lerp), 1.0);
    };
    return QColor::fromRgbF(float(channel([](const QColor &c) { return double(c.redF()); })),
                            float(channel([](const QColor &c) { return double(c.greenF()); })),
                            float(channel([](const QColor &c) { return double(c.blueF()); })));
}

QList<QRgb> sampleGradientLut(const GradientSpec &spec, int size, bool premultiplied)
{
    size = qMax(size, 2);
    QList<QRgb> lut(size, qRgba(0, 0, 0, 0));
    if (spec.colorStops.isEmpty())
        return lut;

    // Stops are kept in file order (as before); sorting would change how
    // unsorted input is handled.
    const auto &cs = spec.colorStops;
    const auto &as = spec.alphaStops;

    for (int i = 0; i < size; ++i) {
        double t = i / double(size - 1);
        if (spec.reverse)
            t = 1.0 - t;

        int idx = 0;
        while (idx < cs.size() - 1 && cs[idx + 1].position < t)
            ++idx;
        Rgb out;
        if (spec.method == GradientMethod::Classic && spec.easeWeight > 0.0) {
            const QColor c = easedClassicGradientColor(cs, t, spec.easeWeight);
            out = {c.redF(), c.greenF(), c.blueF()};
        } else if (idx >= cs.size() - 1) {
            const QColor &c = cs.last().color;
            out = {c.redF(), c.greenF(), c.blueF()};
        } else {
            const double t0 = cs[idx].position, t1 = cs[idx + 1].position;
            double f = (t1 > t0) ? (t - t0) / (t1 - t0) : 0.0;
            f = qBound(0.0, f, 1.0);
            f = applyMidpoint(f, cs[idx].midpoint);
            const QColor &q0 = cs[idx].color;
            const QColor &q1 = cs[idx + 1].color;
            out = mixColors(spec.method, {q0.redF(), q0.greenF(), q0.blueF()},
                            {q1.redF(), q1.greenF(), q1.blueF()}, f);
        }

        double alpha = 1.0;
        if (!as.isEmpty()) {
            int a = 0;
            while (a < as.size() - 1 && as[a + 1].position < t)
                ++a;
            if (a >= as.size() - 1 || t <= as[a].position) {
                alpha = (a >= as.size() - 1) ? as.last().opacity : as[a].opacity;
            } else if (spec.method == GradientMethod::Stripes) {
                alpha = t >= as[a + 1].position ? as[a + 1].opacity : as[a].opacity;
            } else {
                const double t0 = as[a].position, t1 = as[a + 1].position;
                double f = (t1 > t0) ? (t - t0) / (t1 - t0) : 0.0;
                f = applyMidpoint(qBound(0.0, f, 1.0), as[a].midpoint);
                alpha = as[a].opacity + f * (as[a + 1].opacity - as[a].opacity);
            }
        }

        const int r = qBound(0, qRound(out.r * 255.0), 255);
        const int g = qBound(0, qRound(out.g * 255.0), 255);
        const int b = qBound(0, qRound(out.b * 255.0), 255);
        // A GradientSpec built by hand may carry a non-finite opacity;
        // clamp before qRound(), which is UB for NaN and Inf
        alpha = qBound(0.0, alpha, 1.0);
        const int ai = qBound(0, qRound(alpha * 255.0), 255);
        lut[i] = premultiplied ? qPremultiply(qRgba(r, g, b, ai)) : qRgba(r, g, b, ai);
    }
    return lut;
}

QList<QRgb> sampleGradientLut(const QVariant &grad, int size, const QString &method,
                              bool reverse, bool premultiplied)
{
    return sampleGradientLut(gradientSpecFromDescriptor(grad, method, reverse), size, premultiplied);
}

QGradientStops gradientStopsFromLut(const QList<QRgb> &lut, int stopCount)
{
    QGradientStops stops;
    if (lut.isEmpty())
        return stops;
    stopCount = qMax(stopCount, 2);
    for (int i = 0; i < stopCount; ++i) {
        const double pos = i / double(stopCount - 1);
        const int index = qBound(0, qRound(pos * (lut.size() - 1)), int(lut.size()) - 1);
        stops.append({ pos, QColor::fromRgba(lut.at(index)) });
    }
    return stops;
}

QGradientStops gradientStops(const GradientSpec &spec, int stopCount)
{
    if (spec.method != GradientMethod::Stripes)
        return gradientStopsFromLut(sampleGradientLut(spec, 256), stopCount);
    if (spec.colorStops.isEmpty())
        return {};

    // Steps between consecutive stop positions (in output order); the
    // colour of each step is sampled in its middle, the ends carry the
    // colour at exactly 0 and 1
    QList<double> bounds { 0.0, 1.0 };
    auto addBound = [&](double position) {
        position = qBound(0.0, position, 1.0);
        bounds.append(spec.reverse ? 1.0 - position : position);
    };
    for (const auto &stop : spec.colorStops)
        addBound(stop.position);
    for (const auto &stop : spec.alphaStops)
        addBound(stop.position);
    std::sort(bounds.begin(), bounds.end());
    bounds.erase(std::unique(bounds.begin(), bounds.end()), bounds.end());

    constexpr int LutSize = 4096;
    const QList<QRgb> lut = sampleGradientLut(spec, LutSize);
    auto colorAt = [&](double t) {
        return QColor::fromRgba(lut.at(qBound(0, qRound(t * (LutSize - 1)), LutSize - 1)));
    };
    constexpr double Epsilon = 1e-5;
    QGradientStops stops;
    stops.append({ 0.0, colorAt(0.0) });
    for (int i = 0; i < bounds.size() - 1; ++i) {
        const double u0 = qMax(bounds.at(i), Epsilon);
        const double u1 = qMin(bounds.at(i + 1), 1.0 - Epsilon);
        if (u1 - u0 <= 2 * Epsilon)
            continue;
        const QColor c = colorAt((u0 + u1) / 2);
        stops.append({ u0 + Epsilon, c });
        stops.append({ u1 - Epsilon, c });
    }
    stops.append({ 1.0, colorAt(1.0) });
    return stops;
}

} // namespace QtPsdGui

QT_END_NAMESPACE
