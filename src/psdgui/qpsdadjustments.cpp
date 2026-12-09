// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdadjustments.h"
#include "qpsdadjustmentlayeritem.h"
#include "qpsdcolorlookup.h"
#include "qpsdgradientsampler.h"
#include "qpsdimagelayeritem.h"
#include "qpsdshapelayeritem.h"

#include <QtPsdCore/qpsddescriptor.h>

#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

#include <QtCore/QtMath>
#include <QtGui/QColor>

#include <algorithm>
#include <array>
#include <functional>
#include <numeric>
#include <vector>

QT_BEGIN_NAMESPACE

using namespace Qt::Literals::StringLiterals;

namespace {

struct Rgb {
    qreal r, g, b;
};

qreal lum(const Rgb &c)
{
    return 0.299 * c.r + 0.587 * c.g + 0.114 * c.b;
}

struct Hsl {
    qreal h, s, l;
};

Hsl rgb2hsl(const Rgb &c)
{
    const qreal mx = qMax(c.r, qMax(c.g, c.b));
    const qreal mn = qMin(c.r, qMin(c.g, c.b));
    const qreal l = (mx + mn) * 0.5;
    if (qFuzzyCompare(mx, mn))
        return {0.0, 0.0, l};
    const qreal d = mx - mn;
    const qreal s = l > 0.5 ? d / (2.0 - mx - mn) : d / (mx + mn);
    qreal h;
    if (mx == c.r)
        h = (c.g - c.b) / d + (c.g < c.b ? 6.0 : 0.0);
    else if (mx == c.g)
        h = (c.b - c.r) / d + 2.0;
    else
        h = (c.r - c.g) / d + 4.0;
    return {h / 6.0, s, l};
}

qreal hue2rgb(qreal p, qreal q, qreal t)
{
    if (t < 0.0) t += 1.0;
    if (t > 1.0) t -= 1.0;
    if (t < 1.0 / 6.0) return p + (q - p) * 6.0 * t;
    if (t < 1.0 / 2.0) return q;
    if (t < 2.0 / 3.0) return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
    return p;
}

Rgb hsl2rgb(const Hsl &hsl)
{
    if (hsl.s <= 0.0)
        return {hsl.l, hsl.l, hsl.l};
    const qreal q = hsl.l < 0.5 ? hsl.l * (1.0 + hsl.s) : hsl.l + hsl.s - hsl.l * hsl.s;
    const qreal p = 2.0 * hsl.l - q;
    return {hue2rgb(p, q, hsl.h + 1.0 / 3.0), hue2rgb(p, q, hsl.h), hue2rgb(p, q, hsl.h - 1.0 / 3.0)};
}

// The midtone is stored as gamma * 100 (Photoshop allows 0.10-9.99, i.e. raw
// 10-999). Values below that (e.g. ag-psd writes 1 for "no change") are not
// valid gammas and Photoshop treats them as neutral.
qreal levelsMidtone(const QVariantMap &ch)
{
    const qreal raw = ch.value(u"midtoneInput"_s, 100).toDouble();
    return raw < 10.0 ? 1.0 : raw / 100.0;
}

qreal applyLevels(qreal v, qreal sIn, qreal hIn, qreal sOut, qreal hOut, qreal mid)
{
    qreal range = hIn - sIn;
    if (range <= 0.0)
        range = 1.0 / 255.0;
    v = qBound(0.0, (v - sIn) / range, 1.0);
    if (mid > 0.0 && !qFuzzyCompare(mid, 1.0))
        v = qPow(v, 1.0 / mid);
    return sOut + (hOut - sOut) * v;
}

// Box mean of a plane with a (2r+1)^2 window clipped at the borders
QList<float> boxMean(const QList<float> &src, int w, int h, int r)
{
    QList<float> tmp(src.size()), out(src.size());
    for (int y = 0; y < h; ++y) {
        const float *s = src.constData() + y * w;
        for (int x = 0; x < w; ++x) {
            const int x0 = qMax(0, x - r), x1 = qMin(w - 1, x + r);
            double sum = 0.0;
            for (int i = x0; i <= x1; ++i)
                sum += s[i];
            tmp[y * w + x] = float(sum / (x1 - x0 + 1));
        }
    }
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y) {
            const int y0 = qMax(0, y - r), y1 = qMin(h - 1, y + r);
            double sum = 0.0;
            for (int i = y0; i <= y1; ++i)
                sum += tmp[i * w + x];
            out[y * w + x] = float(sum / (y1 - y0 + 1));
        }
    }
    return out;
}

// Minimum over a (2r+1)^2 window clipped at the borders
QList<float> minFilter(const QList<float> &src, int w, int h, int r)
{
    QList<float> tmp(src.size()), out(src.size());
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float m = src[y * w + x];
            for (int i = qMax(0, x - r); i <= qMin(w - 1, x + r); ++i)
                m = qMin(m, src[y * w + i]);
            tmp[y * w + x] = m;
        }
    }
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float m = tmp[y * w + x];
            for (int i = qMax(0, y - r); i <= qMin(h - 1, y + r); ++i)
                m = qMin(m, tmp[i * w + x]);
            out[y * w + x] = m;
        }
    }
    return out;
}

// Edge-preserving guided filter (He et al.) of p guided by I
QList<float> guidedFilter(const QList<float> &I, const QList<float> &p, int w, int h, int r, float eps)
{
    const qsizetype n = I.size();
    QList<float> ip(n), ii(n);
    for (qsizetype i = 0; i < n; ++i) {
        ip[i] = I[i] * p[i];
        ii[i] = I[i] * I[i];
    }
    const auto meanI = boxMean(I, w, h, r);
    const auto meanP = boxMean(p, w, h, r);
    const auto meanIp = boxMean(ip, w, h, r);
    const auto meanII = boxMean(ii, w, h, r);
    QList<float> a(n), b(n);
    for (qsizetype i = 0; i < n; ++i) {
        const float var = meanII[i] - meanI[i] * meanI[i];
        const float cov = meanIp[i] - meanI[i] * meanP[i];
        a[i] = cov / (var + eps);
        b[i] = meanP[i] - a[i] * meanI[i];
    }
    const auto meanA = boxMean(a, w, h, r);
    const auto meanB = boxMean(b, w, h, r);
    QList<float> q(n);
    for (qsizetype i = 0; i < n; ++i)
        q[i] = meanA[i] * I[i] + meanB[i];
    return q;
}

// Mean over a (2r+1)-wide window along rows, then columns, with the borders
// extended by replicating the edge pixels (running sums, O(1) per pixel)
QList<float> boxMeanClamped(const QList<float> &src, int w, int h, int r)
{
    QList<float> tmp(src.size()), out(src.size());
    std::vector<double> prefix;
    const double norm = 1.0 / (2 * r + 1);
    auto filterLine = [&](auto get, auto set, int n) {
        prefix.assign(size_t(n) + 2 * r + 1, 0.0);
        for (int i = -r; i < n + r; ++i)
            prefix[i + r + 1] = prefix[i + r] + get(qBound(0, i, n - 1));
        for (int i = 0; i < n; ++i)
            set(i, float((prefix[i + 2 * r + 1] - prefix[i]) * norm));
    };
    for (int y = 0; y < h; ++y) {
        const qsizetype row = qsizetype(y) * w;
        filterLine([&](int x) { return src[row + x]; },
                   [&](int x, float v) { tmp[row + x] = v; }, w);
    }
    for (int x = 0; x < w; ++x) {
        filterLine([&](int y) { return tmp[qsizetype(y) * w + x]; },
                   [&](int y, float v) { out[qsizetype(y) * w + x] = v; }, h);
    }
    return out;
}

// Gaussian blur approximated by three box passes of the same variance,
// borders extended by edge replication
QList<float> gaussianBlurClamped(const QList<float> &src, int w, int h, float sigma)
{
    const int r = qMax(1, qRound((std::sqrt(4.0f * sigma * sigma + 1.0f) - 1.0f) / 2.0f));
    return boxMeanClamped(boxMeanClamped(boxMeanClamped(src, w, h, r), w, h, r), w, h, r);
}

QList<float> lumaOf(const std::array<QList<float>, 3> &plane)
{
    const qsizetype n = plane[0].size();
    QList<float> luma(n);
    for (qsizetype i = 0; i < n; ++i)
        luma[i] = 0.2126f * plane[0][i] + 0.7152f * plane[1][i] + 0.0722f * plane[2][i];
    return luma;
}

// Scales every pixel's RGB by newLuma / luma (keeps the hue and saturation)
void scaleToLuma(std::array<QList<float>, 3> &plane, const QList<float> &luma, const QList<float> &newLuma)
{
    for (qsizetype i = 0; i < luma.size(); ++i) {
        const float ratio = luma[i] > 1e-4f ? qMax(0.0f, newLuma[i]) / luma[i] : 1.0f;
        for (auto &p : plane)
            p[i] = qBound(0.0f, p[i] * ratio, 1.0f);
    }
}

// Camera Raw "Clarity" (clrd 'clarity', -100..100), fitted against the
// Photoshop composites (Image Data) of psd-zoo adjustment/clarity_positive
// (+60), clarity_negative (-40), clarity_dehaze_both (+40) and
// clarity_dehaze_max (+100); all four are 200x200 documents.
// Positive clarity is a large-radius local contrast step on luma:
//   Y' = Y + 0.8 * amount / 100 * (Y - G(Y)) * w(Y)
// where G is a Gaussian blur with sigma = the image's larger side (borders
// extended by replication) and w a midtone weight, a Gaussian bump centred
// at Y = 0.79 (sd 0.225 below, 0.04 above): shadows and the brightest tones
// are left alone. The RGB values are scaled by Y' / Y. On clarity_positive this
// cuts the mean absolute error against the Image Data from 6.07 to 1.6 levels;
// the radius fit ran into the image size (the response there is close to a
// global midtone curve), so larger documents are not validated.
// Negative clarity left clarity_negative's composite within the rendering
// noise (about 1 level), so it is not applied.
void applyClarity(std::array<QList<float>, 3> &plane, int w, int h, qreal amount)
{
    if (amount <= 0.0)
        return;
    constexpr float Strength = 0.8f;
    constexpr float WeightCentre = 0.79f;
    constexpr float WeightSdBelow = 0.225f;
    constexpr float WeightSdAbove = 0.04f;
    const QList<float> luma = lumaOf(plane);
    const QList<float> blurred = gaussianBlurClamped(luma, w, h, float(qMax(w, h)));
    const float s = Strength * float(amount / 100.0);
    QList<float> newLuma(luma.size());
    for (qsizetype i = 0; i < luma.size(); ++i) {
        const float z = (luma[i] - WeightCentre) / (luma[i] < WeightCentre ? WeightSdBelow : WeightSdAbove);
        newLuma[i] = luma[i] + s * (luma[i] - blurred[i]) * std::exp(-z * z);
    }
    scaleToLuma(plane, luma, newLuma);
}

// Camera Raw "Dehaze" (clrd 'dehaze', -100..100), fitted against the
// Photoshop composites of psd-zoo adjustment/dehaze_* and clarity_dehaze_*:
// - positive: first a darken-only local contrast step on luma,
//   Y' = Y + 1.4 * (amount / 100)^2 * min(0, Y - G13(Y)) (G13: Gaussian,
//   sigma 13 px), RGB scaled by Y' / Y: Photoshop darkens the rim of a dark
//   area that borders a brighter one (the disc edge of clarity_dehaze_max is
//   red 142 against 178 at its centre). Then dark channel prior haze removal
//   (He et al.): atmospheric light A = mean colour of the 0.1% pixels with
//   the brightest dark channel (taken before the contrast step),
//   transmission t = 1 - omega * darkChannel(I / A) * V^k (3x3 window,
//   V = max(I / A), the pixel's brightness), refined by a guided filter
//   (radius 20, eps 0.0007) on luma, omega = min(sqrt(amount / 100), 0.97),
//   k = 1.4 * (1 - amount / 100), J = (I - A) / max(t, 0.1) + A.
//   Below full strength Photoshop removes more haze than omega = amount / 100
//   gives (the greys of dehaze_positive, amount 50, drop like omega ~0.7),
//   but spares dark tones: their drop follows I / A to a power ~1.7 rather
//   than linearly. The brightness factor V^k carries that without taking the
//   saturated red disc (dark channel 0.18, V 0.91) down with the dark greys.
//   The rim exponent was 1.5 before; at amount 50 that darkened the disc rim
//   to red 175 where Photoshop keeps 189.
//   At amount 100 this is the full-strength fit (omega 0.97, k 0), where
//   omega was capped at 0.999 before: at amount 100 that crushed every
//   grey of clarity_dehaze_max to ~0 where Photoshop keeps ~20, and the
//   wider guided filter (radius 40, eps 0.01) pulled the transmission of the
//   red disc down to its grey surround, so its green went to 0 (Photoshop: 25).
// - negative: haze is added, J = I + (A - I) * s, with a per-pixel weight
//   s = min(1, 1.08 * |amount| / 100 * (min(I) / min(A))^0.3): Photoshop
//   lifts the greys of dehaze_negative (-30) about a third of the way to A
//   but the saturated disc (dark channel 0.18) only about a fifth.
// Mean absolute error against the Image Data (8-bit levels):
// first fit: clarity_dehaze_max 6.79 -> 3.8, clarity_dehaze_both 9.93 -> 6.5
// (with Clarity), dehaze_positive 4.86 -> 5.2; mid-amount re-fit:
// dehaze_positive (50) 5.22 -> 2.95, clarity_dehaze_both (20) 6.48 -> 2.76,
// dehaze_negative (-30) 2.61 -> 1.02, clarity_dehaze_max (100) unchanged.
// Only validated on 200x200 documents (the radii are in pixels), at amounts
// -30, 20, 30, 50 and 100.
void applyDehaze(std::array<QList<float>, 3> &plane, int w, int h, qreal amount)
{
    const qsizetype n = plane[0].size();
    QList<float> pixelMin(n);
    for (qsizetype i = 0; i < n; ++i)
        pixelMin[i] = qMin(plane[0][i], qMin(plane[1][i], plane[2][i]));

    constexpr int darkRadius = 1;
    const auto dark0 = minFilter(pixelMin, w, h, darkRadius);
    std::array<float, 3> A {};
    {
        QList<qsizetype> idx(n);
        std::iota(idx.begin(), idx.end(), qsizetype(0));
        const qsizetype k = qMax<qsizetype>(1, n / 1000);
        std::partial_sort(idx.begin(), idx.begin() + k, idx.end(),
                          [&](qsizetype a, qsizetype b) { return dark0[a] > dark0[b]; });
        for (int c = 0; c < 3; ++c) {
            double sum = 0.0;
            for (qsizetype j = 0; j < k; ++j)
                sum += plane[c][idx[j]];
            A[c] = qMax(float(sum / k), 1.0f / 255.0f);
        }
    }

    if (amount > 0.0) {
        constexpr float RimStrength = 1.4f;
        constexpr float RimExponent = 2.0f;
        constexpr float RimSigma = 13.0f;
        constexpr float OmegaMax = 0.97f;
        constexpr int GuidedRadius = 20;
        constexpr float GuidedEps = 0.0007f;
        constexpr float OmegaExponent = 0.5f;
        constexpr float BrightnessExponent = 1.4f;
        const float a = float(amount / 100.0);
        {
            const QList<float> luma = lumaOf(plane);
            const QList<float> blurred = gaussianBlurClamped(luma, w, h, RimSigma);
            const float s = RimStrength * std::pow(a, RimExponent);
            QList<float> newLuma(n);
            for (qsizetype i = 0; i < n; ++i)
                newLuma[i] = luma[i] + s * qMin(0.0f, luma[i] - blurred[i]);
            scaleToLuma(plane, luma, newLuma);
        }
        const float omega = qMin(OmegaMax, std::pow(a, OmegaExponent));
        const float k = BrightnessExponent * (1.0f - a);
        QList<float> normMin(n);
        for (qsizetype i = 0; i < n; ++i)
            normMin[i] = qMin(plane[0][i] / A[0], qMin(plane[1][i] / A[1], plane[2][i] / A[2]));
        const auto dark = minFilter(normMin, w, h, darkRadius);
        QList<float> t(n);
        for (qsizetype i = 0; i < n; ++i) {
            const float v = qMax(plane[0][i] / A[0], qMax(plane[1][i] / A[1], plane[2][i] / A[2]));
            t[i] = 1.0f - omega * dark[i] * std::pow(qBound(0.0f, v, 1.0f), k);
        }
        t = guidedFilter(lumaOf(plane), t, w, h, GuidedRadius, GuidedEps);
        for (int c = 0; c < 3; ++c) {
            for (qsizetype i = 0; i < n; ++i)
                plane[c][i] = (plane[c][i] - A[c]) / qMax(t[i], 0.1f) + A[c];
        }
    } else {
        constexpr float HazeStrength = 1.08f;
        constexpr float HazeExponent = 0.3f;
        const float s = HazeStrength * float(-amount / 100.0);
        const float minA = qMin(A[0], qMin(A[1], A[2]));
        for (qsizetype i = 0; i < n; ++i) {
            const float wgt = qMin(1.0f, s * std::pow(qMax(0.0f, pixelMin[i] / minA), HazeExponent));
            for (int c = 0; c < 3; ++c)
                plane[c][i] = plane[c][i] + (A[c] - plane[c][i]) * wgt;
        }
    }
}

// Camera Raw filter adjustment (clrd): Clarity, then Dehaze, on the image
// below, mixed back by the weight mask and the layer opacity
void applyCameraRaw(QImage &image, qreal clarity, qreal dehaze, const QImage &weightMask, qreal layerOpacity)
{
    const int w = image.width();
    const int h = image.height();
    const qsizetype n = qsizetype(w) * h;
    std::array<QList<float>, 3> plane;
    for (auto &p : plane)
        p.resize(n);
    for (int y = 0; y < h; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const qsizetype i = qsizetype(y) * w + x;
            plane[0][i] = qRed(line[x]) / 255.0f;
            plane[1][i] = qGreen(line[x]) / 255.0f;
            plane[2][i] = qBlue(line[x]) / 255.0f;
        }
    }

    std::array<QList<float>, 3> out = plane;
    applyClarity(out, w, h, clarity);
    if (dehaze != 0.0)
        applyDehaze(out, w, h, dehaze);

    const bool hasMask = !weightMask.isNull();
    for (int y = 0; y < h; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        const uchar *maskLine = hasMask && y < weightMask.height() ? weightMask.constScanLine(y) : nullptr;
        for (int x = 0; x < w; ++x) {
            qreal wgt = layerOpacity;
            if (maskLine && x < weightMask.width())
                wgt *= maskLine[x] / 255.0;
            if (wgt <= 0.0)
                continue;
            const qsizetype i = qsizetype(y) * w + x;
            auto mix = [&](int c) {
                const float v = qBound(0.0f, out[c][i], 1.0f);
                return qBound(0, qRound((plane[c][i] + (v - plane[c][i]) * wgt) * 255.0), 255);
            };
            line[x] = qRgba(mix(0), mix(1), mix(2), qAlpha(line[x]));
        }
    }
}

} // namespace

namespace QtPsdGui {

bool applyAdjustmentToImage(QImage &image, const QPsdAdjustmentLayerItem *layer,
                            const QImage &weightMask)
{
    if (!layer || image.isNull())
        return false;

    const QByteArray key = layer->adjustmentKey();
    const auto ali = layer->record().additionalLayerInformation();
    // ALI data may be a QVariantMap (custom plugins) or QPsdDescriptor (v16descriptor plugin)
    QVariantMap data = ali.value(key).toMap();
    if (data.isEmpty() && ali.value(key).canConvert<QPsdDescriptor>()) {
        const auto desc = ali.value(key).value<QPsdDescriptor>();
        const auto hash = desc.data();
        for (auto it = hash.cbegin(); it != hash.cend(); ++it)
            data.insert(QString::fromLatin1(it.key()), it.value());
    }

    // Neighbourhood filters (not expressible as a per-pixel transform)
    if (key == "clrd") {
        const qreal clarity = qBound(-100.0, data.value(u"clarity"_s).toDouble(), 100.0);
        const qreal dehaze = qBound(-100.0, data.value(u"dehaze"_s).toDouble(), 100.0);
        // Negative clarity is not applied (see applyClarity)
        if (clarity <= 0.0 && dehaze == 0.0)
            return clarity < 0.0;
        image = image.convertToFormat(QImage::Format_ARGB32);
        applyCameraRaw(image, clarity, dehaze, weightMask, layer->opacity());
        return true;
    }

    std::function<Rgb(const Rgb &)> transform;

    if (key == "clrL") {
        // Color Lookup: map every color through the decoded 3D LUT. The ALI
        // may be a descriptor or a map; fromLayerInformation unwraps both.
        const ColorLookup lookup = ColorLookup::fromLayerInformation(ali.value(key));
        if (lookup.status() == ColorLookup::Status::NoTable)
            return true; // layer without a selected table: identity
        if (lookup.status() != ColorLookup::Status::Ok)
            return false; // .look / .csp data, ICC profiles: not decoded
        transform = [lookup](const Rgb &in) -> Rgb {
            float rgb[3] = { float(in.r), float(in.g), float(in.b) };
            lookup.apply(rgb);
            return { qBound(0.0, double(rgb[0]), 1.0),
                     qBound(0.0, double(rgb[1]), 1.0),
                     qBound(0.0, double(rgb[2]), 1.0) };
        };
    } else if (key == "brit") {
        // Legacy brightness adds the raw value; modern (non-legacy) parameters
        // live in the CgEd descriptor and apply contrast before brightness
        qreal brightness = data.value(u"brightness"_s).toDouble() / 255.0;
        qreal contrast = data.value(u"contrast"_s).toDouble() / 100.0;
        qreal pivot = 0.5;
        bool modern = false;
        const QVariant cged = ali.value("CgEd");
        if (cged.canConvert<QPsdDescriptor>()) {
            const auto hash = cged.value<QPsdDescriptor>().data();
            if (hash.contains("Brgh") && !hash.value("useLegacy").toBool()) {
                modern = true;
                brightness = hash.value("Brgh").toDouble() / 255.0;
                contrast = hash.value("Cntr").toDouble() / 100.0;
                pivot = hash.value("means", 127.5).toDouble() / 255.0;
            }
        }
        transform = [=](const Rgb &in) -> Rgb {
            auto applyContrast = [&](qreal v) {
                if (contrast > 0.0)
                    return qBound(0.0, (v - pivot) / (1.0 - qMin(contrast, 0.999)) + pivot, 1.0);
                if (contrast < 0.0)
                    return qBound(0.0, (v - pivot) * (1.0 + contrast) + pivot, 1.0);
                return v;
            };
            auto applyBrightness = [&](qreal v) {
                return qBound(0.0, v + brightness, 1.0);
            };
            auto apply = [&](qreal v) {
                return modern ? applyBrightness(applyContrast(v))
                              : applyContrast(applyBrightness(v));
            };
            return {apply(in.r), apply(in.g), apply(in.b)};
        };
    } else if (key == "levl") {
        struct Ch { qreal sIn, hIn, sOut, hOut, mid; };
        auto channel = [&](const QString &name) -> Ch {
            const auto ch = data.value(name).toMap();
            return { ch.value(u"shadowInput"_s).toDouble() / 255.0,
                     ch.value(u"highlightInput"_s).toDouble() / 255.0,
                     ch.value(u"shadowOutput"_s).toDouble() / 255.0,
                     ch.value(u"highlightOutput"_s).toDouble() / 255.0,
                     levelsMidtone(ch) };
        };
        const Ch master = channel(u"rgb"_s);
        const Ch red = channel(u"red"_s);
        const Ch green = channel(u"green"_s);
        const Ch blue = channel(u"blue"_s);
        transform = [=](const Rgb &in) -> Rgb {
            Rgb c { applyLevels(in.r, red.sIn, red.hIn, red.sOut, red.hOut, red.mid),
                    applyLevels(in.g, green.sIn, green.hIn, green.sOut, green.hOut, green.mid),
                    applyLevels(in.b, blue.sIn, blue.hIn, blue.sOut, blue.hOut, blue.mid) };
            return { applyLevels(c.r, master.sIn, master.hIn, master.sOut, master.hOut, master.mid),
                     applyLevels(c.g, master.sIn, master.hIn, master.sOut, master.hOut, master.mid),
                     applyLevels(c.b, master.sIn, master.hIn, master.sOut, master.hOut, master.mid) };
        };
    } else if (key == "curv") {
        const auto rgbCurve = curveLut(data.value(u"rgb"_s).toList());
        const auto redCurve = curveLut(data.value(u"red"_s).toList());
        const auto greenCurve = curveLut(data.value(u"green"_s).toList());
        const auto blueCurve = curveLut(data.value(u"blue"_s).toList());
        transform = [=](const Rgb &in) -> Rgb {
            auto idx = [](qreal v) { return qBound(0, qRound(v * 255.0), 255); };
            return { redCurve[rgbCurve[idx(in.r)]] / 255.0,
                     greenCurve[rgbCurve[idx(in.g)]] / 255.0,
                     blueCurve[rgbCurve[idx(in.b)]] / 255.0 };
        };
    } else if (key == "expA") {
        // Exposure operates in linear light, not in the sRGB-encoded values
        const qreal exposure = data.value(u"exposure"_s).toDouble();
        const qreal offset = data.value(u"offset"_s).toDouble();
        const qreal gamma = data.value(u"gamma"_s, 1.0).toDouble();
        transform = [=](const Rgb &in) -> Rgb {
            const qreal mul = qPow(2.0, exposure);
            auto srgb2lin = [](qreal c) {
                return c <= 0.04045 ? c / 12.92 : qPow((c + 0.055) / 1.055, 2.4);
            };
            auto lin2srgb = [](qreal c) {
                return c <= 0.0031308 ? c * 12.92 : 1.055 * qPow(c, 1.0 / 2.4) - 0.055;
            };
            auto apply = [&](qreal v) {
                qreal lin = srgb2lin(v) * mul + offset;
                lin = qPow(qMax(0.0, lin), 1.0 / (gamma > 0.0 ? gamma : 1.0));
                return qBound(0.0, lin2srgb(lin), 1.0);
            };
            return {apply(in.r), apply(in.g), apply(in.b)};
        };
    } else if (key == "hue2") {
        const auto master = data.value(u"master"_s).toMap();
        const qreal hueShift = master.value(u"hue"_s).toDouble();
        const qreal satShift = master.value(u"saturation"_s).toDouble();
        const qreal lightShift = master.value(u"lightness"_s).toDouble();
        transform = [=](const Rgb &in) -> Rgb {
            Hsl hsl = rgb2hsl(in);
            hsl.h = hsl.h + hueShift / 360.0;
            hsl.h -= qFloor(hsl.h);
            hsl.s = qBound(0.0, hsl.s + satShift / 100.0, 1.0);
            hsl.l = qBound(0.0, hsl.l + lightShift / 100.0, 1.0);
            return hsl2rgb(hsl);
        };
    } else if (key == "blnc") {
        const auto shadows = data.value(u"shadows"_s).toMap();
        const auto midtones = data.value(u"midtones"_s).toMap();
        const auto highlights = data.value(u"highlights"_s).toMap();
        auto triple = [](const QVariantMap &m) -> Rgb {
            return { m.value(u"cyanRed"_s).toDouble() / 100.0,
                     m.value(u"magentaGreen"_s).toDouble() / 100.0,
                     m.value(u"yellowBlue"_s).toDouble() / 100.0 };
        };
        const Rgb sh = triple(shadows);
        const Rgb mid = triple(midtones);
        const Rgb hi = triple(highlights);
        const bool preserveLum = data.value(u"preserveLuminosity"_s).toBool();
        transform = [=](const Rgb &in) -> Rgb {
            const qreal l = lum(in);
            const qreal shadowW = qBound(0.0, 1.0 - l / 0.5, 1.0);
            const qreal highW = qBound(0.0, (l - 0.5) / 0.5, 1.0);
            const qreal midW = 1.0 - shadowW - highW;
            Rgb c { qBound(0.0, in.r + shadowW * sh.r + midW * mid.r + highW * hi.r, 1.0),
                    qBound(0.0, in.g + shadowW * sh.g + midW * mid.g + highW * hi.g, 1.0),
                    qBound(0.0, in.b + shadowW * sh.b + midW * mid.b + highW * hi.b, 1.0) };
            if (preserveLum) {
                const qreal newL = lum(c);
                if (newL > 0.0) {
                    const qreal f = l / newL;
                    c = { qBound(0.0, c.r * f, 1.0), qBound(0.0, c.g * f, 1.0), qBound(0.0, c.b * f, 1.0) };
                }
            }
            return c;
        };
    } else if (key == "phfl") {
        QColor filterColor = data.value(u"color"_s).value<QColor>();
        if (!filterColor.isValid())
            filterColor = QColor(236, 138, 0); // Warming Filter (85)
        const qreal density = data.value(u"density"_s).toDouble() / 100.0;
        const bool preserveLum = data.value(u"preserveLuminosity"_s).toBool();
        auto srgb2lin = [](qreal c) {
            return c <= 0.04045 ? c / 12.92 : qPow((c + 0.055) / 1.055, 2.4);
        };
        auto lin2srgb = [](qreal c) {
            c = qBound(0.0, c, 1.0);
            return c <= 0.0031308 ? c * 12.92 : 1.055 * qPow(c, 1.0 / 2.4) - 0.055;
        };
        const Rgb fl { srgb2lin(filterColor.redF()), srgb2lin(filterColor.greenF()),
                       srgb2lin(filterColor.blueF()) };
        // Multiply with the filter color in linear light, mix at density,
        // then restore the original luminosity (calibrated against
        // Photoshop output)
        transform = [=](const Rgb &in) -> Rgb {
            auto apply = [&](qreal v, qreal f) {
                const qreal lin = srgb2lin(v);
                return lin2srgb(lin + (lin * f - lin) * density);
            };
            Rgb c { apply(in.r, fl.r), apply(in.g, fl.g), apply(in.b, fl.b) };
            if (preserveLum) {
                const qreal newLum = lum(c);
                if (newLum > 0.0) {
                    const qreal f = lum(in) / newLum;
                    c = {c.r * f, c.g * f, c.b * f};
                }
            }
            return { qBound(0.0, c.r, 1.0), qBound(0.0, c.g, 1.0), qBound(0.0, c.b, 1.0) };
        };
    } else if (key == "nvrt") {
        transform = [](const Rgb &in) -> Rgb {
            return {1.0 - in.r, 1.0 - in.g, 1.0 - in.b};
        };
    } else if (key == "post") {
        const int postLevels = ali.value(key).toInt();
        const qreal levels = qMax(2.0, qreal(postLevels > 1 ? postLevels : 4));
        transform = [=](const Rgb &in) -> Rgb {
            auto apply = [&](qreal v) {
                return qBound(0.0, qFloor(v * levels) / (levels - 1.0), 1.0);
            };
            return {apply(in.r), apply(in.g), apply(in.b)};
        };
    } else if (key == "thrs") {
        const int level = ali.value(key).toInt();
        const qreal threshold = (level > 0 ? level : 128) / 255.0;
        transform = [=](const Rgb &in) -> Rgb {
            const qreal v = lum(in) >= threshold - 0.5 / 255.0 ? 1.0 : 0.0;
            return {v, v, v};
        };
    } else if (key == "vibA") {
        const qreal vibrance = data.value(u"vibrance"_s).toDouble() / 100.0;
        const qreal vibranceSat = data.value(u"Strt"_s).toDouble() / 100.0;
        // Calibrated against Photoshop output: push each channel away from
        // the max channel by the squared distance (protects already-saturated
        // colors less aggressively than a linear model), then apply the
        // saturation slider as a gentle spread around the channel average
        transform = [=](const Rgb &in) -> Rgb {
            const qreal mx = qMax(in.r, qMax(in.g, in.b));
            auto push = [&](qreal v) {
                const qreal d = mx - v;
                return v - d * d * 1.5 * vibrance;
            };
            const Rgb c { push(in.r), push(in.g), push(in.b) };
            const qreal avg = (c.r + c.g + c.b) / 3.0;
            auto spread = [&](qreal v) {
                return qBound(0.0, avg + (v - avg) * (1.0 + 0.5 * vibranceSat), 1.0);
            };
            return { spread(c.r), spread(c.g), spread(c.b) };
        };
    } else if (key == "mixr") {
        const bool mono = data.value(u"monochrome"_s).toBool();
        const auto red = data.value(u"red"_s).toMap();
        const auto green = data.value(u"green"_s).toMap();
        const auto blue = data.value(u"blue"_s).toMap();
        const auto src = mono ? data.value(u"gray"_s).toMap() : red;
        auto coeffs = [](const QVariantMap &m) -> std::array<qreal, 4> {
            return { m.value(u"red"_s).toDouble() / 100.0,
                     m.value(u"green"_s).toDouble() / 100.0,
                     m.value(u"blue"_s).toDouble() / 100.0,
                     m.value(u"constant"_s).toDouble() / 100.0 };
        };
        const auto cr = coeffs(src);
        const auto cg = coeffs(green);
        const auto cb = coeffs(blue);
        transform = [=](const Rgb &in) -> Rgb {
            auto mix = [&](const std::array<qreal, 4> &c) {
                return qBound(0.0, c[0] * in.r + c[1] * in.g + c[2] * in.b + c[3], 1.0);
            };
            if (mono) {
                const qreal g = mix(cr);
                return {g, g, g};
            }
            return {mix(cr), mix(cg), mix(cb)};
        };
    } else if (key == "blwh") {
        const qreal wr = data.value(u"Rd  "_s).toDouble();
        const qreal wy = data.value(u"Yllw"_s).toDouble();
        const qreal wg = data.value(u"Grn "_s).toDouble();
        const qreal wc = data.value(u"Cyn "_s).toDouble();
        const qreal wb = data.value(u"Bl  "_s).toDouble();
        const qreal wm = data.value(u"Mgnt"_s).toDouble();
        transform = [=](const Rgb &in) -> Rgb {
            const Hsl hsl = rgb2hsl(in);
            const qreal h = hsl.h * 360.0;
            const qreal rW = qMax(0.0, 1.0 - qMin(qAbs(h), qAbs(h - 360.0)) / 60.0);
            const qreal yW = qMax(0.0, 1.0 - qAbs(h - 60.0) / 60.0);
            const qreal gW = qMax(0.0, 1.0 - qAbs(h - 120.0) / 60.0);
            const qreal cW = qMax(0.0, 1.0 - qAbs(h - 180.0) / 60.0);
            const qreal bW = qMax(0.0, 1.0 - qAbs(h - 240.0) / 60.0);
            const qreal mW = qMax(0.0, 1.0 - qAbs(h - 300.0) / 60.0);
            const qreal totalW = rW + yW + gW + cW + bW + mW;
            // The neutral point is the channel average, not Rec.601 luma
            // (calibrated against Photoshop output)
            const qreal avg = (in.r + in.g + in.b) / 3.0;
            qreal gray = avg;
            if (totalW > 0.0) {
                const qreal mixFactor = (rW * wr + yW * wy + gW * wg + cW * wc + bW * wb + mW * wm)
                    / (totalW * 100.0);
                gray = qBound(0.0, avg + (mixFactor - 0.5) * hsl.s, 1.0);
            }
            return {gray, gray, gray};
        };
    } else if (key == "selc") {
        // Selective color: each of the nine ranges contributes a CMYK delta
        // weighted by how much of the pixel belongs to it. Chromatic ranges
        // are weighted by the channel spread (primary: max-mid, secondary:
        // mid-min), whites by min, blacks by 1-max, neutrals by closeness
        // of max/min to mid grey.
        const bool absolute = data.value(u"mode"_s).toString() == u"absolute"_s;
        struct Range { qreal c = 0, m = 0, y = 0, k = 0; };
        auto readRange = [&](const QString &name) {
            const auto m = data.value(name).toMap();
            return Range { m.value(u"c"_s).toDouble() / 100.0, m.value(u"m"_s).toDouble() / 100.0,
                           m.value(u"y"_s).toDouble() / 100.0, m.value(u"k"_s).toDouble() / 100.0 };
        };
        const std::array<Range, 9> ranges = {
            readRange(u"reds"_s), readRange(u"yellows"_s), readRange(u"greens"_s),
            readRange(u"cyans"_s), readRange(u"blues"_s), readRange(u"magentas"_s),
            readRange(u"whites"_s), readRange(u"neutrals"_s), readRange(u"blacks"_s)
        };
        transform = [=](const Rgb &in) -> Rgb {
            const qreal ch[3] = { in.r, in.g, in.b };
            int hi = 0, lo = 0;
            for (int i = 1; i < 3; ++i) {
                if (ch[i] > ch[hi]) hi = i;
                if (ch[i] < ch[lo]) lo = i;
            }
            if (hi == lo) // grey: no chromatic component
                hi = 0, lo = 2;
            const int mid = 3 - hi - lo;
            const qreal mx = ch[hi], mn = ch[lo], md = ch[mid];
            // range indices: 0 R, 1 Y, 2 G, 3 C, 4 B, 5 M
            static const int primary[3] = { 0, 2, 4 };
            // secondary colour made of channels (i, j): RG=Y, GB=C, RB=M
            auto secondary = [](int i, int j) {
                const int a = qMin(i, j), b = qMax(i, j);
                return a == 0 ? (b == 1 ? 1 : 5) : 3;
            };
            qreal weights[9] = {};
            weights[primary[hi]] = mx - md;
            weights[secondary(hi, mid)] = md - mn;
            weights[6] = mn;
            weights[7] = 1.0 - (qAbs(mx - 0.5) + qAbs(mn - 0.5));
            weights[8] = 1.0 - mx;
            qreal cmy[3] = { 1.0 - in.r, 1.0 - in.g, 1.0 - in.b };
            qreal delta[3] = {};
            for (int r = 0; r < 9; ++r) {
                const qreal w = qMax(0.0, weights[r]);
                if (w <= 0.0)
                    continue;
                const qreal adj[3] = { ranges[r].c + ranges[r].k, ranges[r].m + ranges[r].k,
                                       ranges[r].y + ranges[r].k };
                for (int i = 0; i < 3; ++i)
                    delta[i] += w * adj[i] * (absolute ? 1.0 : cmy[i]);
            }
            return { qBound(0.0, 1.0 - (cmy[0] + delta[0]), 1.0),
                     qBound(0.0, 1.0 - (cmy[1] + delta[1]), 1.0),
                     qBound(0.0, 1.0 - (cmy[2] + delta[2]), 1.0) };
        };
    } else if (key == "grdm") {
        const QList<QRgb> rgbLut = gradientMapLut(data);
        QVector<Rgb> lut(256);
        for (int i = 0; i < 256; ++i)
            lut[i] = { qRed(rgbLut[i]) / 255.0, qGreen(rgbLut[i]) / 255.0, qBlue(rgbLut[i]) / 255.0 };
        transform = [lut](const Rgb &in) -> Rgb {
            return lut[qBound(0, qRound(lum(in) * 255.0), 255)];
        };
    }

    if (!transform)
        return false;

    image = image.convertToFormat(QImage::Format_ARGB32);
    const qreal layerOpacity = layer->opacity();
    const bool hasMask = !weightMask.isNull();

    for (int y = 0; y < image.height(); ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        const uchar *maskLine = hasMask && y < weightMask.height() ? weightMask.constScanLine(y) : nullptr;
        for (int x = 0; x < image.width(); ++x) {
            qreal w = layerOpacity;
            if (maskLine && x < weightMask.width())
                w *= maskLine[x] / 255.0;
            if (w <= 0.0)
                continue;
            const QRgb p = line[x];
            const Rgb in { qRed(p) / 255.0, qGreen(p) / 255.0, qBlue(p) / 255.0 };
            const Rgb out = transform(in);
            const Rgb mixed { in.r + (out.r - in.r) * w,
                              in.g + (out.g - in.g) * w,
                              in.b + (out.b - in.b) * w };
            line[x] = qRgba(qBound(0, qRound(mixed.r * 255.0), 255),
                            qBound(0, qRound(mixed.g * 255.0), 255),
                            qBound(0, qRound(mixed.b * 255.0), 255),
                            qAlpha(p));
        }
    }
    return true;
}

namespace {

QImage buildDocumentWeightMask(const QPsdAdjustmentLayerItem *layer, const QSize &canvasSize)
{
    const QImage mask = layer->layerMask();
    const QRect maskRect = layer->layerMaskRect();
    const quint8 defaultColor = layer->layerMaskDefaultColor();
    const qreal density = layer->layerMaskDensity() / 255.0;
    const bool hasMaskImage = !mask.isNull() && maskRect.isValid() && !maskRect.isEmpty();

    if (!hasMaskImage && defaultColor == 255)
        return QImage(); // full weight everywhere

    QImage doc(canvasSize, QImage::Format_Grayscale8);
    doc.fill(defaultColor);
    if (hasMaskImage) {
        QPainter p(&doc);
        p.drawImage(maskRect.topLeft(), mask.convertToFormat(QImage::Format_Grayscale8));
    }
    if (density < 1.0) {
        // Reduced mask density fades the mask toward "no mask" (full weight)
        for (int y = 0; y < doc.height(); ++y) {
            uchar *line = doc.scanLine(y);
            for (int x = 0; x < doc.width(); ++x)
                line[x] = 255 - qRound(density * (255 - line[x]));
        }
    }
    return doc;
}

// Coverage of the clipping-mask base layer (the layer the adjustment is
// clipped to): the adjustment only affects pixels the base covers
QImage clipBaseCoverage(const QPsdAbstractLayerItem *base, const QSize &canvasSize)
{
    QImage doc(canvasSize, QImage::Format_Grayscale8);
    doc.fill(0);
    QPainter p(&doc);
    const QRect rect = base->rect();

    QPsdAbstractLayerItem::PathInfo pathInfo;
    if (base->type() == QPsdAbstractLayerItem::Shape)
        pathInfo = reinterpret_cast<const QPsdShapeLayerItem *>(base)->pathInfo();
    else
        pathInfo = base->vectorMask();

    if (pathInfo.type != QPsdAbstractLayerItem::PathInfo::None) {
        QPainterPath path;
        switch (pathInfo.type) {
        case QPsdAbstractLayerItem::PathInfo::Rectangle:
            path.addRect(pathInfo.rect);
            break;
        case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
            path.addRoundedRect(pathInfo.rect, pathInfo.radius, pathInfo.radius);
            break;
        default:
            path = pathInfo.path;
            break;
        }
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(rect.topLeft());
        p.fillPath(path, Qt::white);
        return doc;
    }

    const QImage transparency = base->transparencyMask();
    if (!transparency.isNull()) {
        p.drawImage(rect.topLeft(), transparency);
        return doc;
    }

    if (base->type() == QPsdAbstractLayerItem::Image) {
        const QImage image = reinterpret_cast<const QPsdImageLayerItem *>(base)->image();
        if (!image.isNull() && image.hasAlphaChannel()) {
            const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
            QImage alpha(argb.size(), QImage::Format_Grayscale8);
            for (int y = 0; y < argb.height(); ++y) {
                const QRgb *src = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
                uchar *dst = alpha.scanLine(y);
                for (int x = 0; x < argb.width(); ++x)
                    dst[x] = qAlpha(src[x]);
            }
            p.drawImage(rect.topLeft(), alpha);
            return doc;
        }
    }

    p.fillRect(rect, Qt::white);
    return doc;
}

} // namespace

QList<quint8> curveLut(const QVariantList &points)
{
    QList<quint8> table(256);
    if (points.isEmpty()) {
        for (int i = 0; i < 256; ++i)
            table[i] = i;
        return table;
    }
    QVector<QPair<int, int>> pts;
    for (const auto &p : points) {
        const auto m = p.toMap();
        pts.append({m.value(u"input"_s).toInt(), m.value(u"output"_s).toInt()});
    }
    std::sort(pts.begin(), pts.end());
    if (pts.first().first != 0)
        pts.prepend({0, pts.first().second});
    if (pts.last().first != 255)
        pts.append({255, pts.last().second});

    const int n = pts.size();
    // Natural cubic spline through the points (matches Photoshop's Curves)
    QVector<double> m(n, 0.0); // second derivatives; natural ends stay 0
    if (n > 2) {
        QVector<double> h(n - 1), alpha(n), l(n), mu(n), z(n);
        for (int i = 0; i < n - 1; ++i)
            h[i] = qMax(1, pts[i + 1].first - pts[i].first);
        for (int i = 1; i < n - 1; ++i)
            alpha[i] = 6.0 * ((pts[i + 1].second - pts[i].second) / h[i]
                              - (pts[i].second - pts[i - 1].second) / h[i - 1]);
        l[0] = 1.0; mu[0] = 0.0; z[0] = 0.0;
        for (int i = 1; i < n - 1; ++i) {
            l[i] = 2.0 * (pts[i + 1].first - pts[i - 1].first) - h[i - 1] * mu[i - 1];
            mu[i] = h[i] / l[i];
            z[i] = (alpha[i] - h[i - 1] * z[i - 1]) / l[i];
        }
        for (int i = n - 2; i >= 1; --i)
            m[i] = z[i] - mu[i] * m[i + 1];
    }

    int seg = 0;
    for (int i = 0; i < 256; ++i) {
        while (seg < n - 2 && i > pts[seg + 1].first)
            ++seg;
        const double x0 = pts[seg].first, y0 = pts[seg].second;
        const double x1 = pts[seg + 1].first, y1 = pts[seg + 1].second;
        const double h = qMax(1.0, x1 - x0);
        const double a = x1 - i, b = i - x0;
        const double v = m[seg] / (6.0 * h) * a * a * a
            + m[seg + 1] / (6.0 * h) * b * b * b
            + (y0 / h - m[seg] * h / 6.0) * a
            + (y1 / h - m[seg + 1] * h / 6.0) * b;
        table[i] = qBound(0, qRound(v), 255);
    }
    return table;
}

QPsdAdjustmentShaderParams adjustmentShaderParams(const QPsdAdjustmentLayerItem *layer)
{
    QPsdAdjustmentShaderParams params;
    if (!layer)
        return params;

    const QByteArray key = layer->adjustmentKey();
    const auto ali = layer->record().additionalLayerInformation();
    // ALI data may be a QVariantMap (custom plugins) or QPsdDescriptor (v16descriptor plugin)
    QVariantMap data = ali.value(key).toMap();
    if (data.isEmpty() && ali.value(key).canConvert<QPsdDescriptor>()) {
        const auto desc = ali.value(key).value<QPsdDescriptor>();
        const auto hash = desc.data();
        for (auto it = hash.cbegin(); it != hash.cend(); ++it)
            data.insert(QString::fromLatin1(it.key()), it.value());
    }

    auto set = [&](const QString &name, qreal value) {
        params.floats.insert(name, value);
    };

    if (key == "brit") {
        params.type = 0;
        qreal brightness = data.value(u"brightness"_s).toDouble() / 255.0;
        qreal contrast = data.value(u"contrast"_s).toDouble() / 100.0;
        qreal pivot = 0.5;
        bool modern = false;
        const QVariant cged = ali.value("CgEd");
        if (cged.canConvert<QPsdDescriptor>()) {
            const auto hash = cged.value<QPsdDescriptor>().data();
            if (hash.contains("Brgh") && !hash.value("useLegacy").toBool()) {
                modern = true;
                brightness = hash.value("Brgh").toDouble() / 255.0;
                contrast = hash.value("Cntr").toDouble() / 100.0;
                pivot = hash.value("means", 127.5).toDouble() / 255.0;
            }
        }
        set(u"brightness"_s, brightness);
        set(u"contrast"_s, contrast);
        set(u"brit_pivot"_s, pivot);
        set(u"brit_modern"_s, modern ? 1.0 : 0.0);
    } else if (key == "levl") {
        params.type = 1;
        auto setLevels = [&](const QString &prefix, const QVariantMap &ch) {
            set(prefix + u"_shadowIn"_s, ch.value(u"shadowInput"_s).toDouble() / 255.0);
            set(prefix + u"_highlightIn"_s, ch.value(u"highlightInput"_s).toDouble() / 255.0);
            set(prefix + u"_shadowOut"_s, ch.value(u"shadowOutput"_s).toDouble() / 255.0);
            set(prefix + u"_highlightOut"_s, ch.value(u"highlightOutput"_s).toDouble() / 255.0);
            set(prefix + u"_midtone"_s, levelsMidtone(ch));
        };
        setLevels(u"lvl"_s, data.value(u"rgb"_s).toMap());
        setLevels(u"lvlR"_s, data.value(u"red"_s).toMap());
        setLevels(u"lvlG"_s, data.value(u"green"_s).toMap());
        setLevels(u"lvlB"_s, data.value(u"blue"_s).toMap());
    } else if (key == "curv") {
        params.type = 2;
        const auto rgbCurve = curveLut(data.value(u"rgb"_s).toList());
        const auto redCurve = curveLut(data.value(u"red"_s).toList());
        const auto greenCurve = curveLut(data.value(u"green"_s).toList());
        const auto blueCurve = curveLut(data.value(u"blue"_s).toList());
        // The master (rgb) curve is composed into each channel; alpha stays
        // opaque because textures upload premultiplied
        QImage lut(256, 1, QImage::Format_RGBA8888);
        for (int i = 0; i < 256; ++i) {
            auto *pixel = reinterpret_cast<quint8 *>(lut.scanLine(0)) + i * 4;
            pixel[0] = redCurve[rgbCurve[i]];
            pixel[1] = greenCurve[rgbCurve[i]];
            pixel[2] = blueCurve[rgbCurve[i]];
            pixel[3] = 255;
        }
        params.lut = lut;
    } else if (key == "expA") {
        params.type = 3;
        set(u"exposure"_s, data.value(u"exposure"_s).toDouble());
        set(u"offset"_s, data.value(u"offset"_s).toDouble());
        set(u"gamma"_s, data.value(u"gamma"_s, 1.0).toDouble());
    } else if (key == "hue2") {
        params.type = 4;
        const auto master = data.value(u"master"_s).toMap();
        set(u"hueShift"_s, master.value(u"hue"_s).toDouble());
        set(u"saturationShift"_s, master.value(u"saturation"_s).toDouble());
        set(u"lightnessShift"_s, master.value(u"lightness"_s).toDouble());
    } else if (key == "blnc") {
        params.type = 5;
        const auto shadows = data.value(u"shadows"_s).toMap();
        const auto midtones = data.value(u"midtones"_s).toMap();
        const auto highlights = data.value(u"highlights"_s).toMap();
        set(u"bal_shadow_cr"_s, shadows.value(u"cyanRed"_s).toDouble());
        set(u"bal_shadow_mg"_s, shadows.value(u"magentaGreen"_s).toDouble());
        set(u"bal_shadow_yb"_s, shadows.value(u"yellowBlue"_s).toDouble());
        set(u"bal_mid_cr"_s, midtones.value(u"cyanRed"_s).toDouble());
        set(u"bal_mid_mg"_s, midtones.value(u"magentaGreen"_s).toDouble());
        set(u"bal_mid_yb"_s, midtones.value(u"yellowBlue"_s).toDouble());
        set(u"bal_hi_cr"_s, highlights.value(u"cyanRed"_s).toDouble());
        set(u"bal_hi_mg"_s, highlights.value(u"magentaGreen"_s).toDouble());
        set(u"bal_hi_yb"_s, highlights.value(u"yellowBlue"_s).toDouble());
        set(u"bal_preserveLum"_s, data.value(u"preserveLuminosity"_s).toBool() ? 1.0 : 0.0);
    } else if (key == "phfl") {
        params.type = 6;
        QColor c = data.value(u"color"_s).value<QColor>();
        if (!c.isValid())
            c = QColor(236, 138, 0); // Warming Filter (85)
        set(u"phfl_r"_s, c.redF());
        set(u"phfl_g"_s, c.greenF());
        set(u"phfl_b"_s, c.blueF());
        set(u"phfl_density"_s, data.value(u"density"_s).toDouble() / 100.0);
        set(u"phfl_preserveLum"_s, data.value(u"preserveLuminosity"_s).toBool() ? 1.0 : 0.0);
    } else if (key == "nvrt") {
        params.type = 7;
    } else if (key == "post") {
        params.type = 8;
        const int levels = ali.value(key).toInt();
        set(u"post_levels"_s, levels > 1 ? levels : 4);
    } else if (key == "thrs") {
        params.type = 9;
        const int level = ali.value(key).toInt();
        set(u"threshold"_s, (level > 0 ? level : 128) / 255.0);
    } else if (key == "vibA") {
        params.type = 10;
        set(u"vibrance"_s, data.value(u"vibrance"_s).toDouble() / 100.0);
        set(u"vibranceSat"_s, data.value(u"Strt"_s).toDouble() / 100.0);
    } else if (key == "mixr") {
        params.type = 11;
        const bool mono = data.value(u"monochrome"_s).toBool();
        const auto red = data.value(u"red"_s).toMap();
        const auto green = data.value(u"green"_s).toMap();
        const auto blue = data.value(u"blue"_s).toMap();
        const auto src = mono ? data.value(u"gray"_s).toMap() : red;
        auto setMixer = [&](const QString &prefix, const QVariantMap &ch) {
            set(prefix + u"_r"_s, ch.value(u"red"_s).toDouble());
            set(prefix + u"_g"_s, ch.value(u"green"_s).toDouble());
            set(prefix + u"_b"_s, ch.value(u"blue"_s).toDouble());
            set(prefix + u"_c"_s, ch.value(u"constant"_s).toDouble());
        };
        setMixer(u"mixr_outR"_s, src);
        setMixer(u"mixr_outG"_s, green);
        setMixer(u"mixr_outB"_s, blue);
        set(u"mixr_mono"_s, mono ? 1.0 : 0.0);
    } else if (key == "blwh") {
        params.type = 12;
        set(u"bw_red"_s, data.value(u"Rd  "_s).toDouble());
        set(u"bw_yellow"_s, data.value(u"Yllw"_s).toDouble());
        set(u"bw_green"_s, data.value(u"Grn "_s).toDouble());
        set(u"bw_cyan"_s, data.value(u"Cyn "_s).toDouble());
        set(u"bw_blue"_s, data.value(u"Bl  "_s).toDouble());
        set(u"bw_magenta"_s, data.value(u"Mgnt"_s).toDouble());
    } else if (key == "grdm") {
        params.type = 13;
        const QList<QRgb> table = gradientMapLut(data);
        QImage lut(256, 1, QImage::Format_RGBA8888);
        for (int i = 0; i < 256; ++i) {
            auto *pixel = reinterpret_cast<quint8 *>(lut.scanLine(0)) + i * 4;
            pixel[0] = qRed(table[i]);
            pixel[1] = qGreen(table[i]);
            pixel[2] = qBlue(table[i]);
            pixel[3] = 255;
        }
        params.lut = lut;
    }

    if (params.type >= 0)
        set(u"adjWeight"_s, layer->opacity());
    return params;
}

QList<QRgb> gradientMapLut(const QVariantMap &grdmData)
{
    GradientSpec spec;
    const auto stops = grdmData.value(u"colorStops"_s).toList();
    for (const auto &s : stops) {
        const auto m = s.toMap();
        const QColor c = m.value(u"color"_s).value<QColor>();
        if (c.isValid()) {
            // stored as percent; a missing or zero value means the default 50%
            const double mid = m.value(u"midpoint"_s).toDouble() / 100.0;
            spec.colorStops.append({ m.value(u"location"_s).toDouble() / 4096.0, c,
                                     (mid > 0.0 && mid < 1.0) ? mid : 0.5 });
        }
    }
    spec.method = gradientMethodFromString(grdmData.value(u"method"_s).toString());

    // Intr: smoothness, 4096 = 100%
    const double interpolation = grdmData.contains(u"interpolation"_s)
            ? grdmData.value(u"interpolation"_s).toDouble() : 4096.0;

    if (spec.method == GradientMethod::Classic) {
        // Classic: Photoshop's Hermite ease across all stops.
        const double weight = gradientEaseWeight(spec.method, interpolation);
        QList<QRgb> lut;
        lut.resize(256);
        for (int i = 0; i < 256; ++i) {
            const QColor c = easedClassicGradientColor(spec.colorStops, i / 255.0, weight);
            lut[i] = (c.isValid() ? c.rgb() : qRgb(0, 0, 0)) | 0xff000000u;
        }
        return lut;
    }

    // Colours are mixed by the sampler with neutral midpoints; the position
    // inside each segment is remapped here (midpoint, then smoothness), like
    // the shape layer path does.
    const auto colorStops = spec.colorStops;
    GradientSpec colorSpec = spec;
    for (auto &stop : colorSpec.colorStops)
        stop.midpoint = 0.5;
    constexpr int ColorLutSize = 4096;
    const QList<QRgb> colorLut = sampleGradientLut(colorSpec, ColorLutSize);

    const double smoothness = qBound(0.0, interpolation / 4096.0, 1.0);
    const double ease = smoothness * (spec.method == GradientMethod::Smooth ? 0.2 : 0.5);

    auto remap = [ease](double f, double midpoint) {
        f = qBound(0.0, f, 1.0);
        if (midpoint > 0.0 && midpoint < 1.0 && midpoint != 0.5)
            f = f <= midpoint ? 0.5 * f / midpoint : 0.5 + 0.5 * (f - midpoint) / (1.0 - midpoint);
        return f + ease * (f * f * (3.0 - 2.0 * f) - f);
    };

    QList<QRgb> lut;
    lut.resize(256);
    for (int i = 0; i < 256; ++i) {
        const double t = i / 255.0;
        double pos = t;
        for (int k = 0; k + 1 < colorStops.size(); ++k) {
            const double p0 = colorStops.at(k).position;
            const double p1 = colorStops.at(k + 1).position;
            if (t > p1 || p1 <= p0 || t <= p0)
                continue;
            pos = p0 + remap((t - p0) / (p1 - p0), colorStops.at(k).midpoint) * (p1 - p0);
            break;
        }
        lut[i] = colorLut.at(qBound(0, qRound(pos * (ColorLutSize - 1)), ColorLutSize - 1))
                | 0xff000000u; // gradient maps are opaque
    }
    return lut;
}

QImage adjustmentWeightMask(const QPsdAdjustmentLayerItem *layer,
                            const QPsdAbstractLayerItem *clipBase,
                            const QSize &canvasSize)
{
    QImage weight = buildDocumentWeightMask(layer, canvasSize);
    if (!clipBase)
        return weight;
    const QImage coverage = clipBaseCoverage(clipBase, canvasSize);
    if (weight.isNull())
        return coverage;
    for (int y = 0; y < weight.height(); ++y) {
        uchar *w = weight.scanLine(y);
        const uchar *c = coverage.constScanLine(y);
        for (int x = 0; x < weight.width(); ++x)
            w[x] = (w[x] * c[x]) / 255;
    }
    return weight;
}

} // namespace QtPsdGui

QT_END_NAMESPACE
