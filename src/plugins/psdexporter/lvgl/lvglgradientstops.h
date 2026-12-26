// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef LVGLGRADIENTSTOPS_H
#define LVGLGRADIENTSTOPS_H

// Gradient stop reduction for the LVGL exporter. LVGL's lv_grad_init_stops()
// accepts at most LV_GRADIENT_MAX_STOPS stops (8 by default); with more it
// asserts and the default assert handler loops forever. Every gradient the
// exporter emits goes through lvglCapGradientStops().
//
// Header only so tests/auto/psdexporter/lvgl_gradient_stops can check the
// resampler without a PSD file.

#include <QtCore/QList>
#include <QtCore/QtGlobal>

#include <algorithm>
#include <array>
#include <cmath>

struct LvglGradientStop {
    int offset; // 0-255
    quint32 rgb; // 0xRRGGBB
    int opa; // 0-255
};

// LVGL's default LV_GRADIENT_MAX_STOPS; user builds keep the default
inline constexpr int lvglMaxGradientStops = 8;

// Channels (r, g, b, opa) of the piecewise-linear ramp through stops at
// position x (0-255), as LVGL interpolates it. Before the first stop and
// after the last the end colours extend (pad). At a hard edge (two stops at
// the same offset) x takes the later stop.
inline std::array<double, 4> lvglGradientRampAt(const QList<LvglGradientStop> &stops, double x)
{
    const auto channels = [](const LvglGradientStop &s) {
        return std::array<double, 4>{ double((s.rgb >> 16) & 0xff), double((s.rgb >> 8) & 0xff),
                                      double(s.rgb & 0xff), double(s.opa) };
    };
    if (stops.isEmpty())
        return {};
    if (x < stops.first().offset)
        return channels(stops.first());
    for (qsizetype i = stops.size() - 1; i > 0; --i) {
        const auto &a = stops.at(i - 1);
        const auto &b = stops.at(i);
        if (x < a.offset)
            continue;
        if (x >= b.offset)
            return channels(b);
        const double t = (x - a.offset) / double(b.offset - a.offset);
        const auto ca = channels(a);
        const auto cb = channels(b);
        std::array<double, 4> ret;
        for (int c = 0; c < 4; ++c)
            ret[c] = ca[c] + (cb[c] - ca[c]) * t;
        return ret;
    }
    return channels(stops.first());
}

// Largest channel difference between two ramps over [from, to], sampled at
// every integer position and the half positions between them.
inline double lvglGradientRampError(const QList<LvglGradientStop> &original,
                                    const QList<LvglGradientStop> &reduced, int from, int to)
{
    double err = 0;
    for (int x2 = from * 2; x2 <= to * 2; ++x2) {
        const auto a = lvglGradientRampAt(original, x2 / 2.0);
        const auto b = lvglGradientRampAt(reduced, x2 / 2.0);
        for (int c = 0; c < 4; ++c)
            err = std::max(err, std::abs(a[c] - b[c]));
    }
    return err;
}

// Returns at most maxStops stops: offsets made monotonic, the first and the
// last stop kept, and interior stops removed greedily, each time the one
// whose removal changes the ramp (against the original) the least.
inline QList<LvglGradientStop> lvglCapGradientStops(QList<LvglGradientStop> stops,
                                                    int maxStops = lvglMaxGradientStops)
{
    for (qsizetype i = 0; i < stops.size(); ++i) {
        stops[i].offset = qBound(0, stops.at(i).offset, 255);
        if (i > 0)
            stops[i].offset = std::max(stops.at(i).offset, stops.at(i - 1).offset);
    }
    maxStops = std::max(maxStops, 2);
    if (stops.size() <= maxStops)
        return stops;

    const QList<LvglGradientStop> original = stops;
    while (stops.size() > maxStops) {
        qsizetype best = -1;
        double bestErr = 0;
        for (qsizetype i = 1; i + 1 < stops.size(); ++i) {
            QList<LvglGradientStop> candidate = stops;
            candidate.removeAt(i);
            // Only the span between the neighbours changes
            const double err = lvglGradientRampError(original, candidate,
                                                     stops.at(i - 1).offset, stops.at(i + 1).offset);
            if (best < 0 || err < bestErr) {
                best = i;
                bestErr = err;
            }
        }
        stops.removeAt(best);
    }
    return stops;
}

// Stops for a sampled ramp (QPsdShapeLayerItem::FillGradient): lut holds
// straight-alpha 0xAARRGGBB colours for positions 0..1. A smooth ramp is
// sampled at sampleCount evenly spaced positions (lvglCapGradientStops
// reduces them); stripes become hard steps at the breaks, each stripe the
// colour at its middle.
inline QList<LvglGradientStop> lvglGradientStopsFromLut(const QList<quint32> &lut, bool stripes,
                                                        const QList<double> &breaks, int sampleCount = 64)
{
    QList<LvglGradientStop> stops;
    if (lut.isEmpty())
        return stops;
    const auto at = [&](double t) {
        const qsizetype i = qBound<qsizetype>(0, qRound64(qBound(0.0, t, 1.0) * (lut.size() - 1)), lut.size() - 1);
        const quint32 c = lut.at(i);
        return LvglGradientStop{ qRound(qBound(0.0, t, 1.0) * 255), c & 0xffffff, int(c >> 24) };
    };
    if (!stripes) {
        sampleCount = std::max(sampleCount, 2);
        for (int i = 0; i < sampleCount; ++i)
            stops.append(at(i / double(sampleCount - 1)));
        return stops;
    }
    QList<double> bounds;
    bounds.append(0.0);
    for (double b : breaks) {
        if (b > 0.0 && b < 1.0)
            bounds.append(b);
    }
    bounds.append(1.0);
    std::sort(bounds.begin(), bounds.end());
    for (qsizetype i = 0; i + 1 < bounds.size(); ++i) {
        const double t0 = bounds.at(i);
        const double t1 = bounds.at(i + 1);
        if (qRound(t1 * 255) <= qRound(t0 * 255))
            continue;
        LvglGradientStop s0 = at((t0 + t1) / 2);
        LvglGradientStop s1 = s0;
        s0.offset = qRound(t0 * 255);
        s1.offset = qRound(t1 * 255);
        stops.append(s0);
        stops.append(s1);
    }
    if (stops.isEmpty())
        stops.append(at(0.0));
    return stops;
}

#endif // LVGLGRADIENTSTOPS_H
