// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include "qpsdabstractitem.h"
#include "qpsdwidgettreeitemmodel.h"
#include "qpsdcustomblend_p.h"
#include "qpsdstrokeeffect_p.h"

#include <QtCore/QtMath>
#include <QtGui/QPainter>
#include <QtWidgets/QGraphicsEffect>
#include <QtPsdCore/QPsdBevlEffect>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdOglwEffect>
#include <QtPsdCore/QPsdShadowEffect>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdWidget/QPsdScene>
#include <QtPsdGui/private/qpsdeffectraster_p.h>

#include <cmath>
#include <limits>

QT_BEGIN_NAMESPACE

namespace {

// One layer effect, in Photoshop's terms (pixels, degrees, 0-1 opacities)
struct LayerEffect
{
    enum Kind { DropShadow, InnerShadow, OuterGlow, Bevel };
    enum BevelStyle { OuterBevel, InnerBevel, Emboss, PillowEmboss, StrokeEmboss };
    Kind kind = DropShadow;
    QColor color = Qt::black;
    QPsdBlend::Mode blendMode = QPsdBlend::Mode::Normal;
    qreal opacity = 1.0;
    qreal angle = 120.0;        // light angle, counter-clockwise from +x
    qreal distance = 0.0;
    qreal size = 0.0;
    qreal spread = 0.0;         // spread / choke, 0-1
    qreal range = 1.0;          // glow contour range, 0-1
    bool knockout = true;       // drop shadow: "Layer Knocks Out Drop Shadow"
    // Bevel and emboss
    QColor shadowColor = Qt::black;
    QPsdBlend::Mode shadowBlendMode = QPsdBlend::Mode::Multiply;
    qreal shadowOpacity = 0.75;
    qreal altitude = 30.0;
    qreal depth = 1.0;
    qreal soften = 0.0;
    bool up = true;
    bool smooth = true;
    bool useGlobalLight = false;
    BevelStyle bevelStyle = InnerBevel;
};

qreal unitValue(const QHash<QByteArray, QVariant> &data, const QByteArray &key, qreal defaultValue = 0.0)
{
    const auto it = data.constFind(key);
    if (it == data.constEnd())
        return defaultValue;
    if (it->metaType() == QMetaType::fromType<QPsdUnitFloat>())
        return it->value<QPsdUnitFloat>().value();
    bool ok = false;
    const qreal v = it->toDouble(&ok);
    return ok ? v : defaultValue;
}

QByteArray enumValue(const QHash<QByteArray, QVariant> &data, const QByteArray &key)
{
    const auto it = data.constFind(key);
    if (it == data.constEnd() || it->metaType() != QMetaType::fromType<QPsdEnum>())
        return {};
    return it->value<QPsdEnum>().value();
}

QColor descriptorColor(const QHash<QByteArray, QVariant> &data, const QByteArray &key, const QColor &defaultColor)
{
    const auto it = data.constFind(key);
    if (it == data.constEnd() || it->metaType() != QMetaType::fromType<QPsdDescriptor>())
        return defaultColor;
    const auto color = it->value<QPsdDescriptor>();
    const auto c = color.data();
    if (color.classID() == "Grsc") {
        const qreal k = qBound(0.0, unitValue(c, "Gry ") / 100.0, 1.0);
        return QColor::fromRgbF(1.0 - k, 1.0 - k, 1.0 - k);
    }
    if (color.classID() == "CMYC") {
        return QColor::fromCmykF(qBound(0.0, unitValue(c, "Cyn ") / 100.0, 1.0),
                                 qBound(0.0, unitValue(c, "Mgnt") / 100.0, 1.0),
                                 qBound(0.0, unitValue(c, "Ylw ") / 100.0, 1.0),
                                 qBound(0.0, unitValue(c, "Blck") / 100.0, 1.0)).toRgb();
    }
    if (color.classID() == "HSBC") {
        return QColor::fromHsvF(qBound(0.0, unitValue(c, "H   ") / 360.0, 1.0),
                                qBound(0.0, unitValue(c, "Strt") / 100.0, 1.0),
                                qBound(0.0, unitValue(c, "Brgh") / 100.0, 1.0)).toRgb();
    }
    return QColor::fromRgbF(qBound(0.0, unitValue(c, "Rd  ") / 255.0, 1.0),
                            qBound(0.0, unitValue(c, "Grn ") / 255.0, 1.0),
                            qBound(0.0, unitValue(c, "Bl  ") / 255.0, 1.0));
}

QPsdBlend::Mode descriptorBlendMode(const QHash<QByteArray, QVariant> &data, const QByteArray &key, QPsdBlend::Mode defaultMode)
{
    const auto mode = enumValue(data, key);
    return mode.isEmpty() ? defaultMode : QPsdBlend::from(mode);
}

LayerEffect parseDescriptorEffect(LayerEffect::Kind kind, const QHash<QByteArray, QVariant> &fx)
{
    LayerEffect e;
    e.kind = kind;
    e.opacity = unitValue(fx, "Opct", 100.0) / 100.0;
    e.size = unitValue(fx, "blur");
    e.angle = unitValue(fx, "lagl", 120.0);
    e.useGlobalLight = fx.value("uglg", false).toBool();
    if (kind == LayerEffect::Bevel) {
        e.color = descriptorColor(fx, "hglC", Qt::white);
        e.blendMode = descriptorBlendMode(fx, "hglM", QPsdBlend::Mode::Screen);
        e.opacity = unitValue(fx, "hglO", 75.0) / 100.0;
        e.shadowColor = descriptorColor(fx, "sdwC", Qt::black);
        e.shadowBlendMode = descriptorBlendMode(fx, "sdwM", QPsdBlend::Mode::Multiply);
        e.shadowOpacity = unitValue(fx, "sdwO", 75.0) / 100.0;
        e.altitude = unitValue(fx, "Lald", 30.0);
        e.depth = unitValue(fx, "srgR", 100.0) / 100.0;
        e.soften = unitValue(fx, "Sftn");
        e.up = enumValue(fx, "bvlD") != "Out ";
        const auto style = enumValue(fx, "bvlS");
        if (style == "OtrB")
            e.bevelStyle = LayerEffect::OuterBevel;
        else if (style == "Embs")
            e.bevelStyle = LayerEffect::Emboss;
        else if (style == "PlEb")
            e.bevelStyle = LayerEffect::PillowEmboss;
        else if (style == "strokeEmboss")
            e.bevelStyle = LayerEffect::StrokeEmboss;
        e.smooth = enumValue(fx, "bvlT") != "PrBL" && enumValue(fx, "bvlT") != "Slmt";
        return e;
    }
    e.color = descriptorColor(fx, "Clr ", kind == LayerEffect::OuterGlow ? QColor(255, 255, 190) : QColor(Qt::black));
    e.blendMode = descriptorBlendMode(fx, "Md  ", kind == LayerEffect::OuterGlow ? QPsdBlend::Mode::Screen : QPsdBlend::Mode::Multiply);
    e.distance = unitValue(fx, "Dstn");
    // Spread / choke is a percentage of the size (stored with a pixel unit)
    e.spread = qBound(0.0, unitValue(fx, "Ckmt") / 100.0, 1.0);
    e.knockout = fx.value("layerConceals", true).toBool();
    if (kind == LayerEffect::OuterGlow)
        e.range = qBound(0.01, unitValue(fx, "Inpr", 50.0) / 100.0, 1.0);
    return e;
}

// Legacy lrFX values are plain integers, or 16.16 fixed point in some writers
qreal legacyValue(qint64 v)
{
    return qAbs(v) > 0xFFFF ? v / 65536.0 : qreal(v);
}

// Effect parameters come from an untrusted file and size the effect buffers:
// replace non-finite values by the defaults and clamp to Photoshop's ranges
qreal boundedValue(qreal v, qreal lo, qreal hi, qreal fallback)
{
    return qIsFinite(v) ? qBound(lo, v, hi) : fallback;
}

constexpr qreal MaxEffectSize = 250.0;      // Photoshop's size / blur limit
constexpr qreal MaxEffectDistance = 1000.0; // drives the buffer margins

void sanitizeEffect(LayerEffect &e)
{
    const LayerEffect defaults;
    e.opacity = boundedValue(e.opacity, 0.0, 1.0, defaults.opacity);
    e.shadowOpacity = boundedValue(e.shadowOpacity, 0.0, 1.0, defaults.shadowOpacity);
    e.angle = qIsFinite(e.angle) ? std::fmod(e.angle, 360.0) : defaults.angle;
    e.distance = boundedValue(e.distance, 0.0, MaxEffectDistance, defaults.distance);
    e.size = boundedValue(e.size, 0.0, MaxEffectSize, defaults.size);
    e.spread = boundedValue(e.spread, 0.0, 1.0, defaults.spread);
    e.range = boundedValue(e.range, 0.01, 1.0, defaults.range);
    e.altitude = boundedValue(e.altitude, 0.0, 90.0, defaults.altitude);
    e.depth = boundedValue(e.depth, 0.01, 10.0, defaults.depth); // 1% - 1000%
    e.soften = boundedValue(e.soften, 0.0, 16.0, defaults.soften);
}

QList<LayerEffect> parseLayerEffectsRaw(const QPsdAbstractLayerItem *layer)
{
    QList<LayerEffect> effects;
    const auto ali = layer->record().additionalLayerInformation();

    QByteArray key;
    for (const char *candidate : {"lmfx", "lfx2", "lfxs"}) {
        if (ali.contains(candidate) && ali.value(candidate).canConvert<QPsdDescriptor>()) {
            key = candidate;
            break;
        }
    }

    if (!key.isEmpty()) {
        const auto fx = ali.value(key).value<QPsdDescriptor>().data();
        if (!fx.value("masterFXSwitch", true).toBool())
            return effects;
        const struct {
            LayerEffect::Kind kind;
            QByteArray single;
            QByteArray multi;
        } kinds[] = {
            { LayerEffect::DropShadow, "DrSh", "dropShadowMulti" },
            { LayerEffect::InnerShadow, "IrSh", "innerShadowMulti" },
            { LayerEffect::OuterGlow, "OrGl", "" },
            { LayerEffect::Bevel, "ebbl", "" },
        };
        for (const auto &k : kinds) {
            QVariantList entries;
            if (!k.multi.isEmpty() && fx.contains(k.multi))
                entries = fx.value(k.multi).toList();
            else if (fx.contains(k.single))
                entries.append(fx.value(k.single));
            for (const auto &entry : entries) {
                if (!entry.canConvert<QPsdDescriptor>())
                    continue;
                const auto data = entry.value<QPsdDescriptor>().data();
                if (!data.value("enab", true).toBool())
                    continue;
                effects.append(parseDescriptorEffect(k.kind, data));
            }
        }
        return effects;
    }

    // Legacy effects block (Photoshop 5)
    for (const auto &effect : layer->effects()) {
        if (effect.metaType() == QMetaType::fromType<QPsdShadowEffect>()) {
            const auto shadow = effect.value<QPsdShadowEffect>();
            LayerEffect e;
            e.kind = shadow.type() == QPsdAbstractEffect::InnerShadow ? LayerEffect::InnerShadow : LayerEffect::DropShadow;
            e.color = QColor(shadow.nativeColor());
            e.blendMode = shadow.blendMode();
            e.opacity = shadow.opacity();
            e.angle = legacyValue(qint32(shadow.angle()));
            e.distance = legacyValue(qint32(shadow.distance()));
            e.size = legacyValue(qint32(shadow.blur()));
            e.useGlobalLight = shadow.useAngleInAllEffects();
            effects.append(e);
        } else if (effect.metaType() == QMetaType::fromType<QPsdOglwEffect>()) {
            const auto glow = effect.value<QPsdOglwEffect>();
            LayerEffect e;
            e.kind = LayerEffect::OuterGlow;
            e.color = QColor(glow.nativeColor());
            e.blendMode = glow.blendMode();
            e.opacity = glow.opacity();
            e.size = legacyValue(qint32(glow.blur()));
            effects.append(e);
        } else if (effect.metaType() == QMetaType::fromType<QPsdBevlEffect>()) {
            const auto bevel = effect.value<QPsdBevlEffect>();
            LayerEffect e;
            e.kind = LayerEffect::Bevel;
            e.color = QColor(bevel.highlightColor());
            e.blendMode = bevel.highlightBlendMode();
            e.opacity = bevel.highlightOpacity();
            e.shadowColor = QColor(bevel.shadowColor());
            e.shadowBlendMode = bevel.shadowBlendMode();
            e.shadowOpacity = bevel.shadowOpacity();
            e.angle = legacyValue(qint32(bevel.angle()));
            e.size = legacyValue(qint32(bevel.blur()));
            e.depth = qMax(0.01, legacyValue(qint32(bevel.strength())) / 100.0);
            e.up = !bevel.upOrDown();
            e.useGlobalLight = bevel.useGlobalAngle();
            switch (bevel.bevelStyle()) {
            case 1: e.bevelStyle = LayerEffect::OuterBevel; break;
            case 3: e.bevelStyle = LayerEffect::Emboss; break;
            case 4: e.bevelStyle = LayerEffect::PillowEmboss; break;
            case 5: e.bevelStyle = LayerEffect::StrokeEmboss; break;
            default: e.bevelStyle = LayerEffect::InnerBevel; break;
            }
            effects.append(e);
        }
    }
    return effects;
}

QList<LayerEffect> parseLayerEffects(const QPsdAbstractLayerItem *layer, const QAbstractItemModel *model)
{
    auto effects = parseLayerEffectsRaw(layer);
    const auto *psdModel = qobject_cast<const QPsdWidgetTreeItemModel *>(model);
    if (!psdModel) {
        for (auto &e : effects)
            sanitizeEffect(e);
        return effects;
    }
    // Effects that follow the document's global light
    for (auto &e : effects) {
        if (!e.useGlobalLight)
            continue;
        e.angle = psdModel->globalLightAngle();
        if (e.kind == LayerEffect::Bevel)
            e.altitude = psdModel->globalLightAltitude();
    }
    for (auto &e : effects)
        sanitizeEffect(e);
    return effects;
}

// Float coverage plane (0-1) with helpers for the effect masks
struct Field
{
    int w = 0;
    int h = 0;
    QVector<float> v;

    Field() = default;
    // Negative or oversized dimensions give an empty field; indices stay in int
    Field(int width, int height, float fill = 0.0f)
    {
        const qsizetype n = qsizetype(width) * qsizetype(height);
        if (width <= 0 || height <= 0 || n > std::numeric_limits<int>::max())
            return;
        w = width;
        h = height;
        v = QVector<float>(n, fill);
    }
    bool isEmpty() const { return v.isEmpty(); }
    float at(int x, int y) const { return v[y * w + x]; }
    float &at(int x, int y) { return v[y * w + x]; }
    // Sample with an out-of-range default
    float sample(int x, int y, float outside) const
    {
        return (x < 0 || y < 0 || x >= w || y >= h) ? outside : v[y * w + x];
    }
};

// Coverage of `image`, placed `margin` pixels inside a field padded with `pad`
Field alphaField(const QImage &image, int margin, float pad = 0.0f)
{
    const QImage img = image.convertToFormat(QImage::Format_ARGB32);
    if (img.isNull() || margin < 0)
        return {};
    Field f(img.width() + 2 * margin, img.height() + 2 * margin, pad);
    if (f.isEmpty())
        return {};
    for (int y = 0; y < img.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x)
            f.at(x + margin, y + margin) = qAlpha(line[x]) / 255.0f;
    }
    return f;
}

// Separable Gaussian blur
void gaussianBlur(Field &f, qreal sigma)
{
    if (!qIsFinite(sigma) || sigma < 0.3 || f.v.isEmpty())
        return;
    const int radius = qMax(1, int(std::ceil(sigma * 3.0)));
    QVector<float> kernel(2 * radius + 1);
    float sum = 0.0f;
    for (int i = -radius; i <= radius; ++i) {
        kernel[i + radius] = float(std::exp(-(i * i) / (2.0 * sigma * sigma)));
        sum += kernel[i + radius];
    }
    for (auto &k : kernel)
        k /= sum;

    QVector<float> tmp(f.v.size());
    for (int y = 0; y < f.h; ++y) {
        const float *row = f.v.constData() + y * f.w;
        for (int x = 0; x < f.w; ++x) {
            float acc = 0.0f;
            for (int i = -radius; i <= radius; ++i)
                acc += kernel[i + radius] * row[qBound(0, x + i, f.w - 1)];
            tmp[y * f.w + x] = acc;
        }
    }
    for (int x = 0; x < f.w; ++x) {
        for (int y = 0; y < f.h; ++y) {
            float acc = 0.0f;
            for (int i = -radius; i <= radius; ++i)
                acc += kernel[i + radius] * tmp[qBound(0, y + i, f.h - 1) * f.w + x];
            f.v[y * f.w + x] = acc;
        }
    }
}

// Separable box blur of `width` pixels, `passes` times. A width that is not
// an odd number of pixels weighs the two end pixels by the part of them the
// box covers.
void boxBlur(Field &f, qreal width, int passes)
{
    if (!qIsFinite(width) || width <= 1.0 || f.v.isEmpty())
        return;
    const qreal half = width / 2.0;
    const int radius = int(std::ceil(half - 0.5));
    QVector<float> kernel(2 * radius + 1);
    float sum = 0.0f;
    for (int i = -radius; i <= radius; ++i) {
        kernel[i + radius] = float(qBound(0.0, qMin(i + 0.5, half) - qMax(i - 0.5, -half), 1.0));
        sum += kernel[i + radius];
    }
    for (auto &k : kernel)
        k /= sum;

    QVector<float> tmp(f.v.size());
    for (int pass = 0; pass < passes; ++pass) {
        for (int y = 0; y < f.h; ++y) {
            const float *row = f.v.constData() + y * f.w;
            for (int x = 0; x < f.w; ++x) {
                float acc = 0.0f;
                for (int i = -radius; i <= radius; ++i)
                    acc += kernel[i + radius] * row[qBound(0, x + i, f.w - 1)];
                tmp[y * f.w + x] = acc;
            }
        }
        for (int x = 0; x < f.w; ++x) {
            for (int y = 0; y < f.h; ++y) {
                float acc = 0.0f;
                for (int i = -radius; i <= radius; ++i)
                    acc += kernel[i + radius] * tmp[qBound(0, y + i, f.h - 1) * f.w + x];
                f.v[y * f.w + x] = acc;
            }
        }
    }
}

// Softens the mask of a drop shadow of `size` pixels (the size less the
// spread) the way Photoshop does: with a box as wide as the size, twice,
// i.e. a tent that ends `size` pixels from the edge; not a Gaussian.
// Fitted to the shadow in the Image Data of psd-zoo, outside the layer, over
// the widths of a box applied once, twice or three times and of a Gaussian
// (RMS of the residual in levels, and the width that fits best):
//   effect/drop_shadow, an image layer, size 5   twice 5.0 px: 0.12
//                                                Gaussian, sigma 2.13: 0.60
//   text/with_effect, size 5                     twice 5.0 px: 0.37
//                                                Gaussian, sigma 2.06: 0.59
//   text/list_bullet_with_effect, size 3         twice 3.0 px: 0.45
//                                                Gaussian, sigma 1.24: 0.51
//   psb/text_and_effects, size 4                 twice 3.8 px: 0.32
//                                                Gaussian, sigma 1.65: 0.40
// A Gaussian of a third of the size, as used before, is narrower than any
// of these (sigma 1.67, 1.67, 1 and 1.33). With the tent QPsdView draws
// effect/drop_shadow, multiple_effects, multiple_styled_layers and scaled
// pixel for pixel as the Image Data has them.
// The inner shadow is softened the same way. Fitted to the Image Data of
// psd-zoo inside the layer (the pixels whose 3x3 neighbourhood the layer
// covers fully), with the offset of the best fit:
//   effect/inner_shadow, size 5, 75 %            twice 5.0 px: 0.08
//                                                Gaussian, sigma 1.67: 1.60
//                                                Gaussian, sigma 2.09: 0.33
//   effect/combined_3, size 5, 50 %              twice 5.0 px: 0.07
//                                                Gaussian, sigma 1.67: 0.93
//                                                Gaussian, sigma 2.11: 0.22
// (best widths 4.98 and 5.03 px; a box applied once or three times fits
// worse: 0.91 / 0.25 and 0.53 / 0.18).
// Not measured: a drop shadow with a spread and an inner shadow with a
// choke (psd-zoo has no visible one; they are softened like this over what
// the spread or choke leaves of the size), and the outer glow, which keeps
// its Gaussian: in psd-zoo it shows only in effect/combined_3, through the
// drop shadow below it, where a Gaussian of sigma 6.5 (0.21) fits as well
// as the box twice (0.23); in effect/outer_glow it is a Screen glow over
// white and leaves no trace.
void softenShadow(Field &mask, qreal size)
{
    boxBlur(mask, size, 2);
}

// How much of a drop shadow that the layer knocks out stays visible at a
// pixel the layer covers by `coverage`, when the layer's content is drawn
// over it at `contentOpacity` (the fill opacity).
// Knocked out means the shadow does not show through the layer's own
// shape: of a pixel covered by `coverage`, that part shows the layer (or,
// for the share the fill opacity leaves open, the backdrop without the
// shadow) and the rest shows the backdrop with the shadow at full strength,
//   coverage * (fill * layer + (1 - fill) * backdrop)
//     + (1 - coverage) * shadowed backdrop.
// Drawing the content over the shadow at coverage * fill already hides that
// much of the shadow, so the shadow is drawn at
//   (1 - coverage) / (1 - coverage * fill)
// of its strength to end up there: untouched under opaque content (fill 1)
// and at 1 - coverage only when the fill is fully open. Taking it down to
// 1 - coverage whatever the fill hides the shadow twice at the partly
// covered pixels of an edge. Measured on the anti-aliased glyph edges of
// psd-zoo text with a drop shadow, as the mean of the rendering minus the
// Image Data over the partly covered pixels (levels; fill 1 in all of them,
// the text blended with the text gamma in both): text/with_effect 14.1 with
// 1 - coverage and 1.9 with this, text/list_bullet_with_effect 7.6 and
// -0.9, psb/text_and_effects 9.2 and -1.3. psd-zoo has no drop shadow under
// a layer with an open fill, so only fill 1 is measured.
float knockoutFactor(float coverage, qreal contentOpacity)
{
    const float open = 1.0f - coverage * float(qBound(0.0, contentOpacity, 1.0));
    return open > 0.0f ? qBound(0.0f, (1.0f - coverage) / open, 1.0f) : 0.0f;
}

// Two-pass chamfer (3-4) distance, in pixels, from every pixel to the
// nearest pixel whose coverage is at least one half
QVector<float> distanceToCovered(const Field &f)
{
    const int INF = 1 << 29;
    QVector<int> d(f.v.size());
    for (int i = 0; i < f.v.size(); ++i)
        d[i] = f.v[i] >= 0.5f ? 0 : INF;
    auto relax = [&](int i, int n, int cost) {
        if (d[n] + cost < d[i])
            d[i] = d[n] + cost;
    };
    for (int y = 0; y < f.h; ++y) {
        for (int x = 0; x < f.w; ++x) {
            const int i = y * f.w + x;
            if (x > 0) relax(i, i - 1, 3);
            if (y > 0) relax(i, i - f.w, 3);
            if (x > 0 && y > 0) relax(i, i - f.w - 1, 4);
            if (x < f.w - 1 && y > 0) relax(i, i - f.w + 1, 4);
        }
    }
    for (int y = f.h - 1; y >= 0; --y) {
        for (int x = f.w - 1; x >= 0; --x) {
            const int i = y * f.w + x;
            if (x < f.w - 1) relax(i, i + 1, 3);
            if (y < f.h - 1) relax(i, i + f.w, 3);
            if (x < f.w - 1 && y < f.h - 1) relax(i, i + f.w + 1, 4);
            if (x > 0 && y < f.h - 1) relax(i, i + f.w - 1, 4);
        }
    }
    QVector<float> out(d.size());
    for (int i = 0; i < d.size(); ++i)
        out[i] = d[i] >= INF ? 1e6f : d[i] / 3.0f;
    return out;
}

// Grow the covered area by `radius` pixels (spread / choke)
void dilate(Field &f, qreal radius)
{
    if (!qIsFinite(radius) || radius <= 0.0 || f.isEmpty())
        return;
    const auto dist = distanceToCovered(f);
    for (int i = 0; i < f.v.size(); ++i)
        f.v[i] = qMax(f.v[i], qBound(0.0f, float(radius + 0.5 - dist[i]), 1.0f));
}

// Photoshop's effect "size" is the extent of the soft edge; a Gaussian whose
// sigma is about a third of it fades out over the same distance
constexpr qreal SizeToSigma = 1.0 / 3.0;

// The shadow offset: the light comes from `angle`, the shadow falls away
QPointF shadowOffset(const LayerEffect &e)
{
    const qreal a = qDegreesToRadians(e.angle);
    return QPointF(-qCos(a) * e.distance, qSin(a) * e.distance);
}

// The shadow offset in whole pixels, as Photoshop moves a shadow: each
// component rounded to the nearest pixel, a half away from zero. In the
// Image Data of psd-zoo text/list_bullet_with_effect (120 degrees, 3 px:
// 1.5 and 2.598 px) the shadow lies 2 px right and 3 px below the text, in
// psb/text_and_effects (120 degrees, 4 px: 2 and 3.464 px) 2 and 3 px; a
// shadow fitted at quarter pixels lands on these whole pixels in both.
// The cosine of 120 degrees is not exactly one half in floating point
// (0.4999999999999998), so the 1.5 px above comes out a hair short of it:
// the offset is rounded with that error taken out, or the shadow would land
// a pixel off.
QPoint shadowShift(const LayerEffect &e)
{
    auto pixels = [](qreal v) {
        // 2^-20 px: far above the error of the product, far below any
        // offset an angle and a distance can make on purpose
        constexpr qreal grain = 1048576.0;
        return int(std::lround(std::round(v * grain) / grain));
    };
    const QPointF offset = shadowOffset(e);
    return QPoint(pixels(offset.x()), pixels(offset.y()));
}

QImage colorImage(const Field &f, const QColor &color, qreal opacity)
{
    if (f.isEmpty())
        return {};
    QImage img(f.w, f.h, QImage::Format_ARGB32);
    if (img.isNull())
        return {};
    for (int y = 0; y < f.h; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < f.w; ++x) {
            const int a = qRound(qBound(0.0f, f.at(x, y), 1.0f) * opacity * 255.0);
            line[x] = qRgba(color.red(), color.green(), color.blue(), a);
        }
    }
    return img;
}

void drawBlended(QPainter *painter, const QImage &image, const QPoint &topLeft, QPsdBlend::Mode mode)
{
    if (image.isNull())
        return;
    if (QtPsdGui::isCustomBlendMode(mode)) {
        const qreal opacity = painter->opacity();
        drawCustomBlended(painter, image, QRectF(topLeft, image.size()), mode, opacity);
        return;
    }
    painter->save();
    painter->setCompositionMode(QtPsdGui::compositionMode(mode));
    painter->drawImage(topLeft, image);
    painter->restore();
}

// Blend `color` at per-pixel strength `field` into `content` (premultiplied)
void blendInto(QImage &content, const Field &field, const QColor &color, qreal opacity, QPsdBlend::Mode mode)
{
    if (field.isEmpty() || field.w != content.width() || field.h != content.height())
        return;
    const QImage fx = colorImage(field, color, opacity).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (fx.isNull())
        return;
    QtPsdGui::customBlend(content, fx, mode, 1.0);
}

} // namespace

class QPsdAbstractItem::Private
{
public:
    Private(const QModelIndex &index, const QPsdAbstractLayerItem *layer, const QPsdAbstractLayerItem *maskItem, const QMap<quint32, QString> group, QPsdAbstractItem *parent);

private:
    QPsdAbstractItem *q;
public:
    const QPsdAbstractLayerItem *layer = nullptr;
    const QPsdAbstractLayerItem *maskItem = nullptr;
    const QMap<quint32, QString> group;
    const QModelIndex index;
    QPainter::CompositionMode groupCompositionMode = QPainter::CompositionMode_SourceOver;
    QList<LayerEffect> layerEffects;
    // QPsdAbstractItem::paintEffectsBehind() for content that is drawn over
    // the effects at `contentOpacity`
    void paintEffectsBehind(QPainter *painter, const QImage &content, const QPoint &topLeft,
                            qreal contentOpacity) const;
    // Set while QPsdVectorMaskDensityEffect paints the layer outside its
    // own vector mask
    bool ignoreOwnVectorMask = false;
};

// Photoshop's vector mask density: inside the vector mask the layer is
// fully visible, outside it shows at (255 - density) / 255. The item paints
// itself clipped by the mask as usual; this effect adds the outside part,
// rendered without the layer's own vector mask. A shape (fill) layer fills
// the whole canvas, so outside its shape the fill covers the canvas.
class QPsdVectorMaskDensityEffect : public QGraphicsEffect
{
public:
    explicit QPsdVectorMaskDensityEffect(QPsdAbstractItem *item)
        : m_item(item)
    {}

    QRectF boundingRectFor(const QRectF &rect) const override
    {
        if (m_item->abstractLayer()->type() != QPsdAbstractLayerItem::Shape)
            return rect;
        return rect.united(canvasRect());
    }

protected:
    void draw(QPainter *painter) override;

private:
    // The document canvas in item coordinates
    QRectF canvasRect() const
    {
        const auto *model = dynamic_cast<const QPsdWidgetTreeItemModel *>(m_item->modelIndex().model());
        if (!model)
            return QRectF();
        return m_item->mapFromScene(QRectF(QPointF(0, 0), QSizeF(model->size()))).boundingRect();
    }

    QPsdAbstractItem *m_item;
};

// Separable Gaussian blur of a Grayscale8 image; samples beyond the image
// repeat the edge
static void blurGray(QImage &img, double sigma)
{
    if (img.isNull() || !qIsFinite(sigma) || sigma <= 0)
        return;
    // A kernel wider than the image adds nothing: keep it bounded
    const int radius = qMin(qCeil(3.0 * qMin(sigma, 1.0e6)), qMax(img.width(), img.height()));
    if (radius <= 0)
        return;
    QList<float> kernel(2 * radius + 1);
    float sum = 0;
    for (int i = -radius; i <= radius; ++i) {
        kernel[i + radius] = float(qExp(-(i * i) / (2.0 * sigma * sigma)));
        sum += kernel[i + radius];
    }
    for (auto &k : kernel)
        k /= sum;

    const int w = img.width();
    const int h = img.height();
    QList<float> tmp(qsizetype(w) * h);
    for (int y = 0; y < h; ++y) {
        const uchar *src = img.constScanLine(y);
        for (int x = 0; x < w; ++x) {
            float acc = 0;
            for (int k = -radius; k <= radius; ++k)
                acc += kernel[k + radius] * src[qBound(0, x + k, w - 1)];
            tmp[qsizetype(y) * w + x] = acc;
        }
    }
    for (int y = 0; y < h; ++y) {
        uchar *dst = img.scanLine(y);
        for (int x = 0; x < w; ++x) {
            float acc = 0;
            for (int k = -radius; k <= radius; ++k)
                acc += kernel[k + radius] * tmp[qsizetype(qBound(0, y + k, h - 1)) * w + x];
            dst[x] = uchar(qBound(0, qRound(acc), 255));
        }
    }
}

void QPsdVectorMaskDensityEffect::draw(QPainter *painter)
{
    const QPsdAbstractLayerItem *layer = m_item->abstractLayer();
    const double feather = layer->vectorMaskFeather();
    const qreal outsideOpacity = (255 - layer->vectorMaskDensity()) / 255.0;
    if (feather <= 0) {
        // Inside the vector mask
        drawSource(painter);
        if (outsideOpacity <= 0)
            return;
    }

    const QTransform world = painter->worldTransform();
    QRect deviceRect = world.mapRect(boundingRectFor(m_item->boundingRect())).toAlignedRect();
    if (painter->device())
        deviceRect &= QRect(0, 0, painter->device()->width(), painter->device()->height());
    if (deviceRect.isEmpty())
        return;

    QImage outside(deviceRect.size(), QImage::Format_ARGB32_Premultiplied);
    if (outside.isNull())
        return;
    outside.fill(Qt::transparent);
    QPainter p(&outside);
    const QTransform toImage = world * QTransform::fromTranslate(-deviceRect.x(), -deviceRect.y());
    p.setTransform(toImage);
    p.save();
    if (layer->type() == QPsdAbstractLayerItem::Shape && (feather <= 0 || layer->layerMask().isNull())) {
        const auto *shape = static_cast<const QPsdShapeLayerItem *>(layer);
        const QBrush brush = layer->gradient() ? QBrush(*layer->gradient()) : shape->brush();
        if (brush.style() != Qt::NoBrush) {
            p.setOpacity(layer->opacity() * layer->fillOpacity());
            p.fillRect(canvasRect(), brush);
        }
    } else {
        m_item->d->ignoreOwnVectorMask = true;
        m_item->paint(&p, nullptr, nullptr);
        m_item->d->ignoreOwnVectorMask = false;
    }
    p.restore();

    // Keep what lies outside the vector mask. The mask is not antialiased,
    // like the clip the item paints the inside with.
    const auto vmask = layer->vectorMask();
    QPainterPath maskPath;
    switch (vmask.type) {
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
        maskPath.addRect(vmask.rect);
        break;
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
        maskPath.addRoundedRect(vmask.rect, vmask.radius, vmask.radius);
        break;
    default:
        maskPath = vmask.path;
        break;
    }
    p.setTransform(toImage);
    p.setClipping(false);
    p.setOpacity(1.0);
    if (feather > 0) {
        p.end();
        // Feathered mask: the layer shows through the mask coverage blurred
        // by the feather radius, plus the density share outside of it:
        // alpha = outside + (1 - outside) * coverage
        QImage coverage(outside.size(), QImage::Format_Grayscale8);
        coverage.fill(0);
        QPainter cp(&coverage);
        cp.setTransform(toImage);
        cp.setRenderHint(QPainter::Antialiasing, true);
        cp.fillPath(maskPath, Qt::white);
        cp.end();
        blurGray(coverage, feather * std::sqrt(qAbs(world.determinant())));
        for (int y = 0; y < outside.height(); ++y) {
            QRgb *dst = reinterpret_cast<QRgb *>(outside.scanLine(y));
            const uchar *c = coverage.constScanLine(y);
            for (int x = 0; x < outside.width(); ++x) {
                const qreal a = outsideOpacity + (1.0 - outsideOpacity) * (c[x] / 255.0);
                dst[x] = qRgba(qRound(qRed(dst[x]) * a), qRound(qGreen(dst[x]) * a),
                                            qRound(qBlue(dst[x]) * a), qRound(qAlpha(dst[x]) * a));
            }
        }
    } else {
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        p.fillPath(maskPath, Qt::black);
        p.end();
    }

    painter->save();
    painter->setWorldTransform(QTransform());
    if (feather <= 0)
        painter->setOpacity(painter->opacity() * outsideOpacity);
    painter->setCompositionMode(m_item->groupCompositionMode() != QPainter::CompositionMode_SourceOver
                                    ? m_item->groupCompositionMode()
                                    : QtPsdGui::compositionMode(layer->record().blendMode()));
    painter->drawImage(deviceRect.topLeft(), outside);
    painter->restore();
}

QPsdAbstractItem::Private::Private(const QModelIndex &index, const QPsdAbstractLayerItem *layer, const QPsdAbstractLayerItem *maskItem, const QMap<quint32, QString> group, QPsdAbstractItem *parent)
    : q(parent)
    , layer(layer), maskItem(maskItem), group(group), index(index)
{
    q->setVisible(layer->isVisible());
    layerEffects = parseLayerEffects(layer, index.model());
}

QPsdAbstractItem::QPsdAbstractItem(const QModelIndex &index, const QPsdAbstractLayerItem *layer, const QPsdAbstractLayerItem *maskItem, const QMap<quint32, QString> group, QGraphicsItem *parent)
    : QGraphicsItem(parent)
    , d(new Private(index, layer, maskItem, group, this))
{
    auto pos = d->layer->rect().topLeft();
    if (parent) {
        pos -= parent->mapToScene(QPointF(0, 0)).toPoint();
    }
    setPos(pos);
    setFlags(ItemIsSelectable);

    // A vector mask below full density leaves the layer partly visible
    // outside the mask
    const auto type = d->layer->type();
    if ((type == QPsdAbstractLayerItem::Shape || type == QPsdAbstractLayerItem::Image
         || type == QPsdAbstractLayerItem::Text)
        && (d->layer->vectorMaskDensity() < 255 || d->layer->vectorMaskFeather() > 0)
        && d->layer->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None) {
        setGraphicsEffect(new QPsdVectorMaskDensityEffect(this));
    }
}

QPsdAbstractItem::~QPsdAbstractItem() = default;

quint32 QPsdAbstractItem::id() const
{
    return d->layer->id();
}

QString QPsdAbstractItem::name() const
{
    return d->layer->name();
}

void QPsdAbstractItem::setMask(QPainter *painter) const
{
    setMask(painter, true);
}

void QPsdAbstractItem::setMask(QPainter *painter, bool ownVectorMask) const
{
    QModelIndex index = d->index;
    const auto *model = dynamic_cast<const QPsdWidgetTreeItemModel *>(index.model());
    const QPointF currentTopLeft = d->layer->rect().topLeft();
    while (index.isValid()) {
        const QPsdAbstractLayerItem *layer = model->layerItem(index);
        const auto vmask = layer->vectorMask();
        if (vmask.type != QPsdAbstractLayerItem::PathInfo::None
            && ((ownVectorMask && !d->ignoreOwnVectorMask) || index != d->index)) {
            // Transform the path from parent's local coordinates to current item's local coordinates
            const QPointF offset = layer->rect().topLeft() - currentTopLeft;
            QPainterPath clipPath;
            switch (vmask.type) {
            case QPsdAbstractLayerItem::PathInfo::Rectangle:
                clipPath.addRect(vmask.rect);
                break;
            case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
                clipPath.addRoundedRect(vmask.rect, vmask.radius, vmask.radius);
                break;
            default:
                clipPath = vmask.path;
                break;
            }
            painter->setClipPath(clipPath.translated(offset), Qt::IntersectClip);
        }
        index = model->parent(index);
    }
    if (d->layer && d->maskItem) {
        const auto maskItem = d->maskItem;
        // Get mask path - for shape layers, use pathInfo() since vectorMask() may be empty
        QPsdAbstractLayerItem::PathInfo maskInfo;
        if (maskItem->type() == QPsdAbstractLayerItem::Shape) {
            const auto *shapeItem = reinterpret_cast<const QPsdShapeLayerItem *>(maskItem);
            maskInfo = shapeItem->pathInfo();
        } else {
            maskInfo = maskItem->vectorMask();
        }
        if (maskInfo.type != QPsdAbstractLayerItem::PathInfo::None) {
            // Transform the path from mask layer's coordinates to current item's coordinates
            const QPointF offset = maskItem->rect().topLeft() - currentTopLeft;
            QPainterPath clipPath;
            switch (maskInfo.type) {
            case QPsdAbstractLayerItem::PathInfo::Rectangle:
                clipPath.addRect(maskInfo.rect);
                break;
            case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
                clipPath.addRoundedRect(maskInfo.rect, maskInfo.radius, maskInfo.radius);
                break;
            default:
                clipPath = maskInfo.path;
                break;
            }
            painter->setClipPath(clipPath.translated(offset), Qt::IntersectClip);
        } else {
            // Fall back to transparency mask (for image layers used as clipping masks)
            const QImage maskImage = maskItem->transparencyMask();
            if (!maskImage.size().isEmpty() && maskItem->rect().isValid()) {
                QPixmap pixmap(d->layer->rect().size());
                pixmap.fill(Qt::transparent);
                const auto intersected = maskItem->rect().intersected(d->layer->rect());
                QPainter p(&pixmap);
                p.drawImage(intersected.translated(-x(), -y()), maskImage, intersected.translated(-maskItem->rect().x(), -maskItem->rect().y()));
                p.end();

                painter->setClipRegion(QRegion(pixmap.createHeuristicMask()), Qt::IntersectClip);
            }
        }
    }
}

const QPsdAbstractLayerItem *QPsdAbstractItem::abstractLayer() const
{
    return d->layer;
}

QMap<quint32, QString> QPsdAbstractItem::groupMap() const
{
    return d->group;
}

QModelIndex QPsdAbstractItem::modelIndex() const
{
    return d->index;
}

QRectF QPsdAbstractItem::boundingRect() const
{
    return QRectF{QPointF { 0, 0 }, d->layer->rect().size()};
}

void QPsdAbstractItem::setGroupCompositionMode(QPainter::CompositionMode mode)
{
    d->groupCompositionMode = mode;
}

QPainter::CompositionMode QPsdAbstractItem::groupCompositionMode() const
{
    return d->groupCompositionMode;
}

// Renders a group's subtree, adds the group's layer effects around it and
// composites the unit with the group's blend mode and opacity
class QPsdLayerEffectsGraphicsEffect : public QGraphicsEffect
{
public:
    QPsdLayerEffectsGraphicsEffect(QPsdAbstractItem *item, QPsdBlend::Mode mode, qreal opacity)
        : m_item(item), m_mode(mode), m_opacity(opacity)
    {}

    QRectF boundingRectFor(const QRectF &rect) const override
    {
        const int extent = m_item->layerEffectsExtent();
        return rect.adjusted(-extent, -extent, extent, extent);
    }

protected:
    void draw(QPainter *painter) override
    {
        QPoint offset;
        const QPixmap pixmap = sourcePixmap(Qt::DeviceCoordinates, &offset, QGraphicsEffect::NoPad);
        if (pixmap.isNull())
            return;
        QImage content = pixmap.toImage().convertToFormat(QImage::Format_ARGB32);
        if (content.isNull())
            return;
        // The group's own mask shapes the content the effects derive from
        m_item->applyGroupMask(content, offset, painter->worldTransform());
        const int extent = m_item->layerEffectsExtent();
        QImage unit(content.size() + QSize(2 * extent, 2 * extent), QImage::Format_ARGB32_Premultiplied);
        if (unit.isNull()) {
            // No room for the effects: draw the subtree alone
            drawSource(painter);
            return;
        }
        unit.fill(Qt::transparent);
        {
            QPainter up(&unit);
            // The subtree goes over its effects at full opacity
            m_item->d->paintEffectsBehind(&up, content, QPoint(extent, extent), 1.0);
            m_item->applyEffectsInside(content);
            up.drawImage(extent, extent, content);
        }
        const QPoint topLeft = offset - QPoint(extent, extent);
        painter->save();
        painter->resetTransform();
        if (QtPsdGui::isCustomBlendMode(m_mode)) {
            drawCustomBlended(painter, unit, QRectF(topLeft, unit.size()), m_mode, m_opacity);
        } else {
            painter->setCompositionMode(QtPsdGui::compositionMode(m_mode));
            psdDrawFaded(painter, topLeft, unit, m_opacity);
        }
        painter->restore();
    }

private:
    QPsdAbstractItem *m_item;
    QPsdBlend::Mode m_mode;
    qreal m_opacity;
};

QGraphicsEffect *QPsdAbstractItem::createLayerEffectsGraphicsEffect(QPsdBlend::Mode mode, qreal opacity)
{
    if (d->layerEffects.isEmpty())
        return nullptr;
    // Pass through has no meaning for the finished unit
    if (mode == QPsdBlend::PassThrough || mode == QPsdBlend::Invalid)
        mode = QPsdBlend::Normal;
    return new QPsdLayerEffectsGraphicsEffect(this, mode, opacity);
}

void QPsdAbstractItem::applyGroupMask(QImage &content, const QPoint &deviceOffset, const QTransform &worldTransform) const
{
    Q_UNUSED(content);
    Q_UNUSED(deviceOffset);
    Q_UNUSED(worldTransform);
}

bool QPsdAbstractItem::hasLayerEffects() const
{
    return !d->layerEffects.isEmpty();
}

int QPsdAbstractItem::layerEffectsExtent() const
{
    qreal extent = 0;
    for (const auto &e : d->layerEffects)
        extent = qMax(extent, e.size + e.distance);
    return qCeil(extent) + 2;
}

void QPsdAbstractItem::paintEffectsBehind(QPainter *painter, const QImage &content, const QPoint &topLeft) const
{
    // The callers draw the content over the effects at the fill opacity
    d->paintEffectsBehind(painter, content, topLeft, d->layer ? d->layer->fillOpacity() : 1.0);
}

void QPsdAbstractItem::Private::paintEffectsBehind(QPainter *painter, const QImage &content,
                                                   const QPoint &topLeft, qreal contentOpacity) const
{
    if (content.isNull())
        return;
    const auto *d = this;
    // Outer glows sit above drop shadows
    for (const auto kind : {LayerEffect::DropShadow, LayerEffect::OuterGlow}) {
        for (const auto &e : d->layerEffects) {
            if (e.kind != kind || e.opacity <= 0.0)
                continue;
            // With "Transparency Shapes Layer" off (tsly 0) the effect shape
            // is the full canvas: a knocked-out drop shadow is covered
            // everywhere on the canvas and leaves nothing visible
            // (psd-zoo layer/transparency_shapes_layer)
            if (kind == LayerEffect::DropShadow && e.knockout
                && d->layer && !d->layer->transparencyShapesLayer())
                continue;
            const QPoint shift = kind == LayerEffect::DropShadow ? shadowShift(e) : QPoint();
            const int margin = qCeil(e.size + 2);
            Field mask = alphaField(content, margin);
            if (mask.isEmpty())
                continue;
            const Field coverage = mask;
            const qreal spreadPx = e.size * e.spread;
            dilate(mask, spreadPx);
            if (kind == LayerEffect::DropShadow) {
                // Photoshop softens a drop shadow with a box as wide as the
                // size, twice: a tent that ends `size` pixels from the edge
                // (softenShadow())
                softenShadow(mask, e.size - spreadPx);
            } else {
                gaussianBlur(mask, (e.size - spreadPx) * SizeToSigma);
            }
            if (e.range < 1.0) {
                // The contour spans `range` of the glow: the inner part saturates
                for (auto &v : mask.v)
                    v = qMin(1.0f, float(v / e.range));
            }
            if (kind == LayerEffect::DropShadow && e.knockout) {
                // The layer knocks the shadow out where it covers it
                for (int y = 0; y < mask.h; ++y) {
                    for (int x = 0; x < mask.w; ++x) {
                        mask.at(x, y) *= knockoutFactor(
                                coverage.sample(x + shift.x(), y + shift.y(), 0.0f), contentOpacity);
                    }
                }
            }
            const QImage effectImage = colorImage(mask, e.color, 1.0);
            if (effectImage.isNull())
                continue;
            painter->save();
            painter->setOpacity(painter->opacity() * e.opacity);
            drawBlended(painter, effectImage,
                        topLeft + shift - QPoint(margin, margin), e.blendMode);
            painter->restore();
        }
    }
}

void QPsdAbstractItem::applyEffectsInside(QImage &content) const
{
    if (content.isNull())
        return;
    bool any = false;
    for (const auto &e : d->layerEffects)
        any = any || e.kind == LayerEffect::InnerShadow || e.kind == LayerEffect::Bevel;
    if (!any)
        return;

    QImage work = content.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const Field coverage = alphaField(work, 0);
    if (work.isNull() || coverage.isEmpty())
        return;
    const int w = coverage.w;
    const int h = coverage.h;

    for (const auto &e : d->layerEffects) {
        if (e.kind == LayerEffect::InnerShadow) {
            // The area outside the layer, shifted along the light direction,
            // choked and blurred, seen through the layer's coverage
            const QPoint shift = shadowShift(e);
            const int margin = qCeil(e.size + qAbs(shift.x()) + qAbs(shift.y()) + 2);
            Field outside(w + 2 * margin, h + 2 * margin, 1.0f);
            if (outside.isEmpty())
                continue;
            // The whole field, margin included: the shifted layer also
            // covers the margin on the side it moves to, and an "outside"
            // left there would show along that edge as far as the
            // softening reaches (effect/inner_shadow: the 5 px above its
            // bottom edge, which the Image Data leaves unshadowed)
            for (int y = 0; y < outside.h; ++y)
                for (int x = 0; x < outside.w; ++x)
                    outside.at(x, y) = 1.0f - coverage.sample(x - margin - shift.x(), y - margin - shift.y(), 0.0f);
            const qreal chokePx = e.size * e.spread;
            dilate(outside, chokePx);
            // Softened like a drop shadow: a box as wide as the size, twice
            // (softenShadow())
            softenShadow(outside, e.size - chokePx);
            Field fx(w, h);
            if (fx.isEmpty())
                continue;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    fx.at(x, y) = outside.at(x + margin, y + margin) * coverage.at(x, y);
            blendInto(work, fx, e.color, e.opacity, e.blendMode);
        } else if (e.kind == LayerEffect::Bevel) {
            // Height map rising from the edge over `size` pixels, lit from
            // the light angle and altitude
            // Only the inner bevel and the inner half of an emboss are drawn
            if (e.bevelStyle == LayerEffect::OuterBevel || e.bevelStyle == LayerEffect::StrokeEmboss)
                continue;
            const bool centred = e.bevelStyle == LayerEffect::Emboss || e.bevelStyle == LayerEffect::PillowEmboss;
            const qreal size = qMax(1.0, centred ? e.size / 2 : e.size);
            QImage coverageImage(w, h, QImage::Format_Alpha8);
            for (int y = 0; y < h; ++y) {
                uchar *line = coverageImage.scanLine(y);
                for (int x = 0; x < w; ++x)
                    line[x] = uchar(int(coverage.at(x, y) * 255.0f));
            }
            const auto dist = QtPsdGui::effectDistanceFromEdge(coverageImage);
            Field height(w, h);
            if (height.isEmpty() || dist.size() != height.v.size())
                continue;
            for (int i = 0; i < dist.size(); ++i) {
                const qreal t = qMin(1.0, dist[i] / size);
                height.v[i] = float(size * (e.smooth ? 1.0 - (1.0 - t) * (1.0 - t) : t));
            }
            gaussianBlur(height, e.smooth ? 1.0 : 0.5);
            const qreal a = qDegreesToRadians(e.angle);
            const qreal alt = qDegreesToRadians(e.altitude);
            const qreal lx = qCos(alt) * qCos(a);
            const qreal ly = -qCos(alt) * qSin(a);
            const qreal lz = qSin(alt);
            const qreal slope = e.depth * (e.up ? 1.0 : -1.0);
            Field highlight(w, h);
            Field shadow(w, h);
            if (highlight.isEmpty() || shadow.isEmpty())
                continue;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const qreal gx = (height.sample(x + 1, y, 0.0f) - height.sample(x - 1, y, 0.0f)) / 2.0;
                    const qreal gy = (height.sample(x, y + 1, 0.0f) - height.sample(x, y - 1, 0.0f)) / 2.0;
                    const qreal nx = -gx * slope;
                    const qreal ny = -gy * slope;
                    const qreal len = std::sqrt(nx * nx + ny * ny + 1.0);
                    const qreal shade = (nx * lx + ny * ly + lz) / len;
                    if (shade > lz)
                        highlight.at(x, y) = float((shade - lz) / (1.0 - lz + 1e-6));
                    else
                        shadow.at(x, y) = float((lz - shade) / (lz + 1e-6));
                }
            }
            gaussianBlur(highlight, e.soften * SizeToSigma);
            gaussianBlur(shadow, e.soften * SizeToSigma);
            for (int i = 0; i < coverage.v.size(); ++i) {
                highlight.v[i] = qMin(1.0f, highlight.v[i]) * coverage.v[i];
                shadow.v[i] = qMin(1.0f, shadow.v[i]) * coverage.v[i];
            }
            blendInto(work, shadow, e.shadowColor, e.shadowOpacity, e.shadowBlendMode);
            blendInto(work, highlight, e.color, e.opacity, e.blendMode);
        }
    }
    content = work.convertToFormat(QImage::Format_ARGB32);
}


bool QPsdAbstractItem::hasContentEffects() const
{
    const auto *layer = d->layer;
    if (!layer)
        return false;
    if (!layer->satin().isEmpty() || !layer->innerGlow().isEmpty() || layer->patternFill()
        || layer->hasGradientOverlay() || layer->gradient() || !layer->borders().isEmpty())
        return true;
    const auto effects = layer->effects();
    return std::any_of(effects.cbegin(), effects.cend(), [](const QVariant &effect) {
        return effect.canConvert<QPsdSofiEffect>() && !effect.canConvert<QPsdOglwEffect>();
    });
}

int QPsdAbstractItem::strokeEffectsExtent() const
{
    int extent = 0;
    if (d->layer) {
        for (const auto *border : d->layer->borders())
            extent = qMax(extent, QPsdStrokeEffect::margin(*border));
    }
    return extent;
}

void QPsdAbstractItem::applySatinAndInnerGlow(QImage &content) const
{
    const auto *layer = d->layer;
    if (!layer || content.isNull())
        return;
    const QCborMap satinParams = layer->satin();
    const QCborMap glowParams = layer->innerGlow();
    if (!satinParams.isEmpty() || !glowParams.isEmpty())
        content = QtPsdGui::applyInnerEffects(content, satinParams, glowParams);
}

void QPsdAbstractItem::applyColorAndPatternOverlays(QImage &content, const QPoint &originInDocument) const
{
    const auto *layer = d->layer;
    if (!layer || content.isNull())
        return;

    // Colour overlay (SoFi)
    const auto effects = layer->effects();
    for (const auto &effect : effects) {
        if (!effect.canConvert<QPsdSofiEffect>() || effect.canConvert<QPsdOglwEffect>())
            continue;
        const auto sofi = effect.value<QPsdSofiEffect>();
        QColor color(sofi.nativeColor());
        color.setAlphaF(sofi.opacity());
        // Blend the overlay color onto the content, masked by its
        // coverage. Normal mode goes through the same path: the
        // opacity must mix with the underlying pixels, which a
        // SourceIn fill does not do.
        QImage work = content.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QImage fx(work.size(), QImage::Format_ARGB32);
        for (int y = 0; y < work.height(); ++y) {
            const QRgb *src = reinterpret_cast<const QRgb *>(work.constScanLine(y));
            QRgb *out = reinterpret_cast<QRgb *>(fx.scanLine(y));
            for (int x = 0; x < work.width(); ++x)
                out[x] = qRgba(color.red(), color.green(), color.blue(),
                               qAlpha(src[x]) * color.alpha() / 255);
        }
        QtPsdGui::customBlend(work, fx.convertToFormat(QImage::Format_ARGB32_Premultiplied),
                              sofi.blendMode(), 1.0);
        content = work.convertToFormat(QImage::Format_ARGB32);
    }

    // Pattern overlay (from the lfx2 patternFill effect)
    const auto *patternFillData = layer->patternFill();
    if (!patternFillData)
        return;
    auto *psdScene = qobject_cast<QPsdScene *>(scene());
    if (!psdScene)
        return;
    QImage patternImage = psdScene->patternImage(patternFillData->patternID());
    if (patternImage.isNull())
        return;
    qreal sc = patternFillData->scale() / 100.0;
    if (sc != 1.0 && sc > 0) {
        patternImage = patternImage.scaled(
            qRound(patternImage.width() * sc),
            qRound(patternImage.height() * sc),
            Qt::IgnoreAspectRatio,
            Qt::SmoothTransformation);
    }

    // Build the tiled pattern: align to document origin
    QBrush brush(patternImage);
    // Offset so pattern tiles from document origin, not the content's origin
    const QTransform transform = patternFillData->brushTransform(-QPointF(originInDocument));
    brush.setTransform(transform);

    // Render pattern with the original layer's alpha mask
    // Use explicit pixel manipulation to avoid premultiplication artifacts
    QImage patternSrc(content.size(), QImage::Format_ARGB32);
    patternSrc.fill(Qt::transparent);
    {
        QPainter pp(&patternSrc);
        pp.setCompositionMode(QPainter::CompositionMode_Source);
        pp.fillRect(patternSrc.rect(), brush);
        pp.end();
    }

    content = content.convertToFormat(QImage::Format_ARGB32);
    const qreal patternOpacity = patternFillData->opacity();
    for (int y = 0; y < content.height(); ++y) {
        const QRgb *origLine = reinterpret_cast<const QRgb *>(content.constScanLine(y));
        const QRgb *patLine = reinterpret_cast<const QRgb *>(patternSrc.constScanLine(y));
        QRgb *resultLine = reinterpret_cast<QRgb *>(content.scanLine(y));
        for (int x = 0; x < content.width(); ++x) {
            const int a = qAlpha(origLine[x]);
            if (a > 0) {
                const int pr = qRed(patLine[x]);
                const int pg = qGreen(patLine[x]);
                const int pb = qBlue(patLine[x]);
                if (patternOpacity >= 1.0) {
                    resultLine[x] = qRgba(pr, pg, pb, a);
                } else {
                    // Blend pattern over original at given opacity
                    const int or_ = qRed(origLine[x]);
                    const int og = qGreen(origLine[x]);
                    const int ob = qBlue(origLine[x]);
                    resultLine[x] = qRgba(
                        qRound(pr * patternOpacity + or_ * (1.0 - patternOpacity)),
                        qRound(pg * patternOpacity + og * (1.0 - patternOpacity)),
                        qRound(pb * patternOpacity + ob * (1.0 - patternOpacity)),
                        a);
                }
            }
        }
    }
}

// The effects of a layer drawn by paintContentWithEffects(), in the order
// QPsdImageItem::paintLayer() draws them: satin and inner glow, the
// effects behind (drop shadow, outer glow), colour and pattern overlay,
// inner shadow and bevel, gradient overlay, the strokes behind the content,
// the content, the strokes above it.
// Of these only the drop shadow (and the effects behind it) is measured on
// text against Photoshop: psd-zoo has no text layer with any other effect
// enabled (the lfx2 of its four text layers with a drop shadow keeps every
// other effect, but disabled). The others are drawn on text as on other
// layers, unmeasured on text:
//   - satin, inner glow, colour overlay, pattern overlay: QtPsdGui's blends,
//     shared with QPsdImageItem, measured on image layers (effect/satin,
//     inner_glow, color_overlay, pattern_overlay_angle);
//   - inner shadow, outer glow, bevel: applyEffectsInside() and
//     paintEffectsBehind();
//   - gradient overlay: QPsdAbstractLayerItem::applyGradient() over the
//     layer's rect, blended into the content as QPsdShapeItem blends its
//     gradient overlay into its fill;
//   - strokes: QPsdStrokeEffect, as QPsdImageItem and QPsdShapeItem.
// These blends composite with Porter-Duff over inside the content, so at a
// partly covered pixel (every anti-aliased glyph edge) they raise the
// coverage as on any other layer: no Photoshop-authored text shows whether
// Photoshop does.
void QPsdAbstractItem::paintContentWithEffects(QPainter *painter, QImage content, const QPoint &topLeft,
                                               const ContentDrawer &drawContent) const
{
    if (content.isNull())
        return;
    const auto *layer = d->layer;
    const bool inGroupMode = groupCompositionMode() != QPainter::CompositionMode_SourceOver;
    const auto blendMode = inGroupMode ? QPsdBlend::Normal : layer->record().blendMode();
    const auto &blendingRanges = layer->record().layerBlendingRangesData();

    // Draw `image` at `at` with the layer's blend mode, Blend If ranges and
    // `opacity` (on top of the painter's)
    // `exactFade` fades to Photoshop's rounded levels instead of QPainter's
    // (psdFaded())
    auto drawLayerBlended = [&](const QImage &image, const QPoint &at, qreal opacity, bool exactFade) {
        if (!inGroupMode && psdNeedsCustomBlend(blendMode, blendingRanges)) {
            drawCustomBlended(painter, image, QRectF(at, image.size()), blendMode,
                              painter->opacity() * opacity, &blendingRanges);
            return;
        }
        painter->save();
        painter->setCompositionMode(inGroupMode ? groupCompositionMode()
                                                : QtPsdGui::compositionMode(blendMode));
        if (exactFade) {
            psdDrawFaded(painter, at, image, opacity);
        } else {
            painter->setOpacity(painter->opacity() * opacity);
            painter->drawImage(at, image);
        }
        painter->restore();
    };

    // Everything but the content goes onto `p`, the content at `at` is put
    // down by `put`
    auto paintWithEffects = [&](QPainter *p, const QPoint &at, const std::function<void(const QImage &)> &put) {
        applySatinAndInnerGlow(content);
        // Effects keep their own blend modes against the backdrop
        paintEffectsBehind(p, content, at);
        const QPoint layerOrigin = layer->rect().topLeft();
        applyColorAndPatternOverlays(content, layerOrigin + topLeft);
        applyEffectsInside(content);
        if (layer->hasGradientOverlay() || layer->gradient()) {
            // The gradient spans the layer's rect, which lies at the item's
            // origin; the content may reach past it
            const QRect area = QRect(-topLeft, layer->rect().size()).intersected(content.rect());
            if (!area.isEmpty()) {
                content = content.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                const QImage overlaid = layer->applyGradient(content.copy(area));
                QPainter cp(&content);
                cp.setCompositionMode(QPainter::CompositionMode_Source);
                cp.drawImage(area.topLeft(), overlaid);
            }
        }
        const QPsdStrokeEffect::Strokes strokes(content, QRect(at, content.size()), layer->borders(),
                                                layer->fillOpacity(),
                                                qobject_cast<QPsdScene *>(scene()),
                                                layerOrigin + topLeft - at);
        strokes.paintBehind(p, 1.0);
        put(content);
        strokes.paintAbove(p, 1.0);
    };

    if (layer->opacity() >= 1.0) {
        paintWithEffects(painter, topLeft, [&](const QImage &finished) {
            if (drawContent)
                drawContent(finished, topLeft);
            else
                drawLayerBlended(finished, topLeft, layer->fillOpacity(), false);
        });
        return;
    }

    // Composite the layer with its effects at full opacity, then fade the
    // unit with the layer opacity, as Photoshop does
    const int extent = layerEffectsExtent() + strokeEffectsExtent();
    QImage unit(content.size() + QSize(2 * extent, 2 * extent), QImage::Format_ARGB32_Premultiplied);
    if (unit.isNull()) {
        drawLayerBlended(content, topLeft, layer->opacity() * layer->fillOpacity(), false);
        return;
    }
    unit.fill(Qt::transparent);
    {
        QPainter up(&unit);
        paintWithEffects(&up, QPoint(extent, extent), [&](const QImage &finished) {
            up.save();
            up.setOpacity(layer->fillOpacity());
            up.drawImage(extent, extent, finished);
            up.restore();
        });
    }
    drawLayerBlended(unit, topLeft - QPoint(extent, extent), layer->opacity(), true);
}

QT_END_NAMESPACE
