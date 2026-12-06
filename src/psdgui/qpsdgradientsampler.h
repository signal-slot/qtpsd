// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDGRADIENTSAMPLER_H
#define QPSDGRADIENTSAMPLER_H

#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QVariant>
#include <QtGui/QColor>
#include <QtGui/QGradient>
#include <QtGui/QRgb>
#include <QtPsdGui/qpsdguiglobal.h>

QT_BEGIN_NAMESPACE

namespace QtPsdGui {

// Interpolation method of a Photoshop gradient.
enum class GradientMethod {
    Classic,    // "Gcls": gamma-encoded sRGB (also the fallback for unknown values)
    Linear,     // "Lnr ": linear light
    Perceptual, // "Perc": Oklab
    Smooth,     // "Smoo": Oklab
    Stripes     // "Strp": no mixing, each stop's colour (and opacity) is held up to
                // the next stop, the last stop is only reached at its own position
};

// Maps a 4-character method code ("Gcls", "Lnr ", "Perc", "Smoo", "Strp")
// to a GradientMethod; unknown codes yield Classic.
Q_PSDGUI_EXPORT GradientMethod gradientMethodFromString(const QString &method);

struct GradientColorStop {
    double position = 0.0;  // 0..1
    QColor color;
    double midpoint = 0.5;  // 0..1: where the 50% mix between this and the next stop lies
};

struct GradientAlphaStop {
    double position = 0.0;  // 0..1
    double opacity = 1.0;   // 0..1
    double midpoint = 0.5;  // 0..1
};

struct GradientSpec {
    QList<GradientColorStop> colorStops;
    QList<GradientAlphaStop> alphaStops; // empty = fully opaque
    GradientMethod method = GradientMethod::Classic;
    bool reverse = false;
    // Weight of the smoothness ease of Classic gradients (see
    // gradientEaseWeight()); 0 mixes linearly. When > 0, sampleGradientLut()
    // takes the colours of a Classic spec from easedClassicGradientColor()
    // (colour midpoints are then not applied). Other methods ignore it.
    double easeWeight = 0.0;
};

// Builds a GradientSpec from a 'Grad' descriptor map (Clrs / Trns lists with
// Lctn, Mdpn, Clr, Opct; locations are in 0..4096). `grad` and the nested
// stop entries may be QVariantMap or QPsdDescriptor. The method is read from
// the optional "method" key, `method` overrides it when not empty.
// Returns a spec with no color stops when nothing usable is found.
Q_PSDGUI_EXPORT GradientSpec gradientSpecFromDescriptor(const QVariant &grad,
                                                        const QString &method = QString(),
                                                        bool reverse = false);

// Weight of Photoshop's gradient smoothness ease:
// (Smooth ? 0.2 : 0.5) * interpolation / 4096, where `interpolation` is the
// 'Intr' value of the gradient (0..4096, clamped). Non-finite input yields 0.
Q_PSDGUI_EXPORT double gradientEaseWeight(GradientMethod method, double interpolation);

// Colour at `t` (0..1) of a Classic gradient (gamma-encoded sRGB, stops in
// file order), eased between the stops by a cubic Hermite spline per channel.
// The tangent at inner stop i is (P[i+1] - P[i-1]) / 2, at the end stops
// (P[1] - P[0]) / 2 and (P[n-1] - P[n-2]) / 2. `weight` (see
// gradientEaseWeight(), clamped to 0..0.5) blends the linear mix (0) with the
// spline (0.5): result = lerp + 2 * weight * (hermite - lerp). With two stops
// this is s + 2 * weight * 0.5 * s * (1 - s) * (2s - 1) for the segment
// fraction s. Colour midpoints are not applied. Returns an invalid QColor if
// `stops` is empty.
Q_PSDGUI_EXPORT QColor easedClassicGradientColor(const QList<GradientColorStop> &stops,
                                                 double t, double weight);

// Samples the gradient into `size` (>= 2) evenly spaced entries covering
// positions 0..1 inclusive. Colors are interpolated per `spec.method`
// (midpoints honoured), alpha linearly. Entries are straight alpha unless
// `premultiplied`. Returns an all-transparent-black LUT if there are no
// color stops.
Q_PSDGUI_EXPORT QList<QRgb> sampleGradientLut(const GradientSpec &spec, int size = 256,
                                              bool premultiplied = false);

// Convenience: descriptor map in, LUT out.
Q_PSDGUI_EXPORT QList<QRgb> sampleGradientLut(const QVariant &grad, int size,
                                              const QString &method = QString(),
                                              bool reverse = false,
                                              bool premultiplied = false);

// Turns a (straight alpha) LUT into a QGradient with `stopCount` (>= 2)
// evenly spaced stops, for consumers that keep using QBrush.
Q_PSDGUI_EXPORT QGradientStops gradientStopsFromLut(const QList<QRgb> &lut, int stopCount = 32);

// QGradient stops for `spec` (straight alpha). Stripes get hard steps at the
// stop positions; the other methods `stopCount` (>= 2) evenly spaced stops.
Q_PSDGUI_EXPORT QGradientStops gradientStops(const GradientSpec &spec, int stopCount = 64);

} // namespace QtPsdGui

QT_END_NAMESPACE

#endif // QPSDGRADIENTSAMPLER_H
