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
};

// Builds a GradientSpec from a 'Grad' descriptor map (Clrs / Trns lists with
// Lctn, Mdpn, Clr, Opct; locations are in 0..4096). `grad` and the nested
// stop entries may be QVariantMap or QPsdDescriptor. The method is read from
// the optional "method" key, `method` overrides it when not empty.
// Returns a spec with no color stops when nothing usable is found.
Q_PSDGUI_EXPORT GradientSpec gradientSpecFromDescriptor(const QVariant &grad,
                                                        const QString &method = QString(),
                                                        bool reverse = false);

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
