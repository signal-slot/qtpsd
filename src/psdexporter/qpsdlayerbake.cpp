// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdlayerbake.h"
#include "qpsdexportertreeitemmodel.h"
#include "qpsdimagestore.h"

#include <QtCore/QtMath>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdCore/qpsdbevleffect.h>
#include <QtPsdCore/qpsdenum.h>
#include <QtPsdCore/qpsdiglweffect.h>
#include <QtPsdCore/qpsdoglweffect.h>
#include <QtPsdCore/qpsdshadoweffect.h>
#include <QtPsdCore/qpsdsofieffect.h>
#include <QtPsdGui/qpsdabstractlayeritem.h>

#include <algorithm>
#include <functional>

QT_BEGIN_NAMESPACE

using namespace Qt::StringLiterals;

namespace {

using Caps = QPsdLayerBake::Capabilities;

// One enabled layer effect
struct EffectEntry {
    Caps::Effect effect = Caps::NoEffect;
    QPsdBlend::Mode mode = QPsdBlend::Normal;
    // How far the effect reaches outside the layer's content (outer effects)
    qreal extent = 0;
};

constexpr Caps::Effects OuterEffects = Caps::DropShadow | Caps::OuterGlow | Caps::BevelEmboss | Caps::Stroke;
constexpr Caps::Effects OverlayEffects = Caps::ColorOverlay | Caps::GradientOverlay | Caps::PatternOverlay;

qreal number(const QVariant &value)
{
    if (value.metaType() == QMetaType::fromType<QPsdUnitFloat>())
        return value.value<QPsdUnitFloat>().value();
    return value.toDouble();
}

QPsdBlend::Mode descriptorBlendMode(const QHash<QByteArray, QVariant> &data)
{
    const QVariant md = data.value("Md  ");
    if (md.metaType() != QMetaType::fromType<QPsdEnum>())
        return QPsdBlend::Normal;
    const auto mode = QPsdBlend::from(md.value<QPsdEnum>().value());
    return mode == QPsdBlend::Invalid ? QPsdBlend::Normal : mode;
}

QList<EffectEntry> effectEntries(const QPsdAbstractLayerItem *item)
{
    QList<EffectEntry> ret;
    if (!item)
        return ret;
    const auto info = item->record().additionalLayerInformation();

    // lmfx (multiple instances) supersedes lfx2 when present
    QByteArray key;
    if (info.contains("lmfx"))
        key = "lmfx";
    else if (info.contains("lfx2"))
        key = "lfx2";

    if (!key.isEmpty()) {
        const QVariant v = info.value(key);
        if (!v.canConvert<QPsdDescriptor>())
            return ret;
        const auto fx = v.value<QPsdDescriptor>().data();
        if (!fx.value("masterFXSwitch", true).toBool())
            return ret;
        // The legacy lrFX is ignored when lfx2 says the effects are hidden
        if (key == "lmfx" && info.contains("lfx2")) {
            const QVariant l = info.value("lfx2");
            if (l.canConvert<QPsdDescriptor>()
                && !l.value<QPsdDescriptor>().data().value("masterFXSwitch", true).toBool())
                return ret;
        }

        struct Kind {
            const char *single;
            const char *multi;
            Caps::Effect effect;
            bool enabledByDefault;
        };
        static const Kind kinds[] = {
            { "DrSh", "dropShadowMulti", Caps::DropShadow, true },
            { "IrSh", "innerShadowMulti", Caps::InnerShadow, false },
            { "OrGl", nullptr, Caps::OuterGlow, false },
            { "IrGl", nullptr, Caps::InnerGlow, false },
            { "ebbl", nullptr, Caps::BevelEmboss, false },
            { "ChFX", nullptr, Caps::Satin, false },
            { "SoFi", "solidFillMulti", Caps::ColorOverlay, false },
            { "GrFl", "gradientFillMulti", Caps::GradientOverlay, false },
            { "patternFill", nullptr, Caps::PatternOverlay, false },
            { "FrFX", "frameFXMulti", Caps::Stroke, false },
        };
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
                if (!data.value("enab", kind.enabledByDefault).toBool())
                    continue;
                EffectEntry entry;
                entry.effect = kind.effect;
                entry.mode = descriptorBlendMode(data);
                switch (kind.effect) {
                case Caps::DropShadow:
                    entry.extent = number(data.value("Dstn")) + number(data.value("blur"));
                    break;
                case Caps::OuterGlow:
                    entry.extent = number(data.value("blur"));
                    break;
                case Caps::BevelEmboss:
                    entry.extent = number(data.value("blur")) + number(data.value("Sftn"));
                    break;
                case Caps::Stroke:
                    entry.extent = number(data.value("Sz  "));
                    break;
                default:
                    break;
                }
                ret.append(entry);
            }
        }
        return ret;
    }

    // Legacy effects (lrFX) only
    for (const QVariant &v : item->effects()) {
        EffectEntry entry;
        if (v.metaType() == QMetaType::fromType<QPsdShadowEffect>()) {
            const auto e = v.value<QPsdShadowEffect>();
            if (!e.isEnabled())
                continue;
            entry.effect = e.type() == QPsdAbstractEffect::InnerShadow ? Caps::InnerShadow : Caps::DropShadow;
            entry.mode = e.blendMode();
            if (entry.effect == Caps::DropShadow)
                entry.extent = qreal(e.distance()) + e.blur();
        } else if (v.metaType() == QMetaType::fromType<QPsdIglwEffect>()) {
            const auto e = v.value<QPsdIglwEffect>();
            if (!e.isEnabled())
                continue;
            entry.effect = Caps::InnerGlow;
            entry.mode = e.blendMode();
        } else if (v.metaType() == QMetaType::fromType<QPsdOglwEffect>()) {
            const auto e = v.value<QPsdOglwEffect>();
            if (!e.isEnabled())
                continue;
            entry.effect = Caps::OuterGlow;
            entry.mode = e.blendMode();
            entry.extent = e.blur();
        } else if (v.metaType() == QMetaType::fromType<QPsdBevlEffect>()) {
            const auto e = v.value<QPsdBevlEffect>();
            if (!e.isEnabled())
                continue;
            entry.effect = Caps::BevelEmboss;
            entry.extent = e.blur();
        } else if (v.metaType() == QMetaType::fromType<QPsdSofiEffect>()) {
            const auto e = v.value<QPsdSofiEffect>();
            if (!e.isEnabled())
                continue;
            entry.effect = Caps::ColorOverlay;
            entry.mode = e.blendMode();
        } else {
            continue;
        }
        if (entry.mode == QPsdBlend::Invalid)
            entry.mode = QPsdBlend::Normal;
        ret.append(entry);
    }
    return ret;
}

// Effects (and their reach) the target cannot express
Caps::Effects unsupportedEffects(const QList<EffectEntry> &entries, const Caps &caps, qreal *extent = nullptr)
{
    Caps::Effects ret;
    qreal reach = 0;
    for (const auto &entry : entries) {
        bool supported = caps.effects.testFlag(entry.effect);
        if (supported && (OverlayEffects & entry.effect) && entry.mode != QPsdBlend::Normal
            && !caps.overlayBlendModes.contains(entry.mode)) {
            supported = false;
        }
        if (!supported) {
            ret |= entry.effect;
            if (OuterEffects & entry.effect)
                reach = std::max(reach, entry.extent);
        }
    }
    if (extent)
        *extent = reach;
    return ret;
}

QString effectName(Caps::Effect effect)
{
    switch (effect) {
    case Caps::DropShadow: return u"drop shadow"_s;
    case Caps::InnerShadow: return u"inner shadow"_s;
    case Caps::OuterGlow: return u"outer glow"_s;
    case Caps::InnerGlow: return u"inner glow"_s;
    case Caps::BevelEmboss: return u"bevel and emboss"_s;
    case Caps::Satin: return u"satin"_s;
    case Caps::ColorOverlay: return u"color overlay"_s;
    case Caps::GradientOverlay: return u"gradient overlay"_s;
    case Caps::PatternOverlay: return u"pattern overlay"_s;
    case Caps::Stroke: return u"stroke"_s;
    default: break;
    }
    return {};
}

QString blendName(QPsdBlend::Mode mode)
{
    return QString::fromLatin1(QPsdBlend::toKey(mode)).trimmed();
}

bool isPlainBlend(QPsdBlend::Mode mode)
{
    return mode == QPsdBlend::Normal || mode == QPsdBlend::PassThrough || mode == QPsdBlend::Invalid;
}

// A coverage mask: Grayscale8 values over a rect in canvas coordinates
struct Mask {
    QRect rect;
    QImage a;

    bool isEmpty() const { return rect.isEmpty() || a.isNull(); }

    static Mask filled(const QRect &r, uchar value = 255)
    {
        Mask m;
        if (r.isEmpty())
            return m;
        m.rect = r;
        m.a = QImage(r.size(), QImage::Format_Grayscale8);
        m.a.fill(value);
        return m;
    }

    uchar at(int x, int y) const
    {
        if (!rect.contains(x, y))
            return 0;
        return a.constScanLine(y - rect.y())[x - rect.x()];
    }
};

// a * b, rounded up so that the product is non-zero iff both are
inline uchar mulUp(int a, int b)
{
    return uchar((a * b + 254) / 255);
}

Mask intersected(const Mask &a, const Mask &b)
{
    if (a.isEmpty() || b.isEmpty())
        return {};
    const QRect r = a.rect & b.rect;
    if (r.isEmpty())
        return {};
    Mask m = Mask::filled(r, 0);
    for (int y = r.top(); y <= r.bottom(); ++y) {
        const uchar *la = a.a.constScanLine(y - a.rect.y()) + (r.x() - a.rect.x());
        const uchar *lb = b.a.constScanLine(y - b.rect.y()) + (r.x() - b.rect.x());
        uchar *out = m.a.scanLine(y - r.y());
        for (int x = 0; x < r.width(); ++x)
            out[x] = mulUp(la[x], lb[x]);
    }
    return m;
}

Mask united(const Mask &a, const Mask &b)
{
    if (a.isEmpty())
        return b;
    if (b.isEmpty())
        return a;
    const QRect r = a.rect | b.rect;
    Mask m = Mask::filled(r, 0);
    for (const Mask *src : { &a, &b }) {
        for (int y = 0; y < src->rect.height(); ++y) {
            const uchar *in = src->a.constScanLine(y);
            uchar *out = m.a.scanLine(src->rect.y() - r.y() + y) + (src->rect.x() - r.x());
            for (int x = 0; x < src->rect.width(); ++x)
                out[x] = std::max(out[x], in[x]);
        }
    }
    return m;
}

// Shrink to the bounding rect of the non-zero values
Mask trimmed(const Mask &m)
{
    if (m.isEmpty())
        return {};
    int left = m.rect.width(), right = -1, top = m.rect.height(), bottom = -1;
    for (int y = 0; y < m.rect.height(); ++y) {
        const uchar *line = m.a.constScanLine(y);
        for (int x = 0; x < m.rect.width(); ++x) {
            if (line[x]) {
                left = std::min(left, x);
                right = std::max(right, x);
                top = std::min(top, y);
                bottom = std::max(bottom, y);
            }
        }
    }
    if (right < 0)
        return {};
    const QRect local(QPoint(left, top), QPoint(right, bottom));
    if (local.size() == m.rect.size())
        return m;
    Mask ret;
    ret.rect = local.translated(m.rect.topLeft());
    ret.a = m.a.copy(local);
    return ret;
}

class Baker
{
public:
    Baker(const QPsdExporterTreeItemModel *model, const Caps &caps)
        : model(model), caps(caps)
    {
        canvas = QRect(QPoint(0, 0), model->size());
        if (const auto *gui = model->guiLayerTreeItemModel())
            canvas = QRect(QPoint(0, 0), gui->size());
    }

    const QPsdAbstractLayerItem *item(const QModelIndex &index) const
    {
        return index.isValid() ? model->layerItem(index) : nullptr;
    }

    bool visible(const QModelIndex &index) const
    {
        for (QModelIndex i = index; i.isValid(); i = i.parent()) {
            const auto hint = model->layerHint(i);
            if (hint.type == QPsdExporterTreeItemModel::ExportHint::Skip || !hint.visible)
                return false;
            const auto *it = item(i);
            if (!it || !it->isVisible())
                return false;
        }
        return index.isValid();
    }

    QModelIndex clipBase(const QModelIndex &index) const
    {
        const auto *gui = model->guiLayerTreeItemModel();
        if (!gui)
            return {};
        const QModelIndex base = gui->clippingMaskIndex(model->mapToSource(index));
        const QModelIndex ret = model->mapFromSource(base);
        return ret == index ? QModelIndex() : ret;
    }

    Mask contentAlpha(const QPsdAbstractLayerItem *it) const
    {
        const QRect r = it->rect();
        if (r.isEmpty())
            return {};
        const QImage image = it->image();
        if (image.isNull() || !image.hasAlphaChannel())
            return Mask::filled(r);
        const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
        Mask m = Mask::filled(r, 0);
        const int w = std::min(r.width(), argb.width());
        const int h = std::min(r.height(), argb.height());
        for (int y = 0; y < h; ++y) {
            const QRgb *in = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
            uchar *out = m.a.scanLine(y);
            for (int x = 0; x < w; ++x)
                out[x] = uchar(qAlpha(in[x]));
        }
        return m;
    }

    // Raster layer mask over m's rect (same formula as the exporters and
    // QPsdView: density scales the masking, defaultColor applies outside)
    Mask applyLayerMask(const Mask &m, const QPsdAbstractLayerItem *it) const
    {
        const QImage mask = it->layerMask();
        if (m.isEmpty() || mask.isNull())
            return m;
        const QImage gray = mask.convertToFormat(QImage::Format_Grayscale8);
        const QRect maskRect = it->layerMaskRect();
        const int defaultColor = it->layerMaskDefaultColor();
        const int density = it->layerMaskDensity();
        Mask ret = m;
        ret.a.detach();
        for (int y = 0; y < m.rect.height(); ++y) {
            uchar *line = ret.a.scanLine(y);
            const int my = m.rect.y() + y - maskRect.y();
            const uchar *maskLine = (my >= 0 && my < gray.height()) ? gray.constScanLine(my) : nullptr;
            for (int x = 0; x < m.rect.width(); ++x) {
                const int mx = m.rect.x() + x - maskRect.x();
                int value = defaultColor;
                if (maskLine && mx >= 0 && mx < gray.width())
                    value = maskLine[mx];
                value = 255 - density * (255 - value) / 255;
                line[x] = mulUp(line[x], value);
            }
        }
        return ret;
    }

    Mask applyVectorMask(const Mask &m, const QPsdAbstractLayerItem *it) const
    {
        if (m.isEmpty() || it->type() == QPsdAbstractLayerItem::Shape)
            return m;
        const auto vm = it->vectorMask();
        QPainterPath path = vm.path;
        if (path.isEmpty()) {
            if (vm.type == QPsdAbstractLayerItem::PathInfo::Rectangle)
                path.addRect(vm.rect);
            else if (vm.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle)
                path.addRoundedRect(vm.rect, vm.radius, vm.radius);
        }
        if (vm.type == QPsdAbstractLayerItem::PathInfo::None || path.isEmpty())
            return m;
        QImage paint(m.rect.size(), QImage::Format_ARGB32_Premultiplied);
        paint.fill(Qt::transparent);
        {
            QPainter p(&paint);
            p.setRenderHint(QPainter::Antialiasing);
            p.translate(it->rect().topLeft() - m.rect.topLeft());
            p.fillPath(path, Qt::black);
        }
        Mask ret = m;
        ret.a.detach();
        for (int y = 0; y < m.rect.height(); ++y) {
            const QRgb *in = reinterpret_cast<const QRgb *>(paint.constScanLine(y));
            uchar *line = ret.a.scanLine(y);
            for (int x = 0; x < m.rect.width(); ++x)
                line[x] = mulUp(line[x], qAlpha(in[x]));
        }
        return ret;
    }

    Mask applyMasks(const Mask &m, const QPsdAbstractLayerItem *it) const
    {
        return applyVectorMask(applyLayerMask(m, it), it);
    }

    // Pixels an adjustment layer changes: what lies below it up to the
    // nearest isolated group, or the whole canvas
    Mask adjustmentScope(const QModelIndex &index, int depth) const
    {
        const auto *it = item(index);
        if (it && it->record().clipping() == QPsdLayerRecord::NonBase) {
            const QModelIndex base = clipBase(index);
            if (base.isValid())
                return coverage(base, depth + 1);
        }
        Mask below;
        QModelIndex branch = index;
        while (true) {
            const QModelIndex parent = branch.parent();
            for (int r = branch.row() + 1; r < model->rowCount(parent); ++r) {
                const QModelIndex sibling = model->index(r, 0, parent);
                if (visible(sibling))
                    below = united(below, coverage(sibling, depth + 1));
            }
            if (!parent.isValid())
                return Mask::filled(canvas);
            const auto *p = item(parent);
            if (p && p->record().blendMode() != QPsdBlend::PassThrough)
                return below;
            branch = parent;
        }
    }

    // Where the layer (with its masks and clipping) contributes
    Mask coverage(const QModelIndex &index, int depth = 0) const
    {
        const auto *it = item(index);
        if (!it || depth > 64)
            return {};
        Mask m;
        switch (it->type()) {
        case QPsdAbstractLayerItem::Folder: {
            const bool passThrough = it->record().blendMode() == QPsdBlend::PassThrough;
            for (int r = 0; r < model->rowCount(index); ++r) {
                const QModelIndex child = model->index(r, 0, index);
                if (!visible(child))
                    continue;
                const auto *c = item(child);
                // Inside an isolated group an adjustment only changes the
                // group's own content, which is already covered
                if (!passThrough && c && c->type() == QPsdAbstractLayerItem::Adjustment)
                    continue;
                m = united(m, coverage(child, depth + 1));
            }
            break;
        }
        case QPsdAbstractLayerItem::Adjustment:
            m = adjustmentScope(index, depth);
            break;
        default:
            m = contentAlpha(it);
            if (it->record().clipping() == QPsdLayerRecord::NonBase) {
                const QModelIndex base = clipBase(index);
                if (base.isValid())
                    m = intersected(m, coverage(base, depth + 1));
            }
            break;
        }
        m = intersected(m, Mask::filled(canvas));
        return applyMasks(m, it);
    }

    QModelIndexList paintOrder() const
    {
        QModelIndexList ret;
        std::function<void(const QModelIndex &)> collect = [&](const QModelIndex &parent) {
            for (int r = model->rowCount(parent) - 1; r >= 0; --r) {
                const QModelIndex idx = model->index(r, 0, parent);
                ret.append(idx);
                collect(idx);
            }
        };
        collect(QModelIndex());
        return ret;
    }

    static bool isDescendant(QModelIndex index, const QModelIndex &ancestor)
    {
        for (index = index.parent(); index.isValid(); index = index.parent()) {
            if (index == ancestor)
                return true;
        }
        return false;
    }

    // Painting the layer's export over an already final pixel leaves it
    // unchanged: a fully opaque, plain layer
    bool idempotent(const QModelIndex &index) const
    {
        const auto *it = item(index);
        if (!it || it->type() == QPsdAbstractLayerItem::Adjustment)
            return false;
        if (!isPlainBlend(it->record().blendMode()) || it->opacity() < 1.0 || it->fillOpacity() < 1.0)
            return false;
        if (!effectEntries(it).isEmpty())
            return false;
        for (QModelIndex p = index.parent(); p.isValid(); p = p.parent()) {
            const auto *pi = item(p);
            if (pi && (pi->opacity() < 1.0 || !isPlainBlend(pi->record().blendMode())))
                return false;
        }
        return true;
    }

    // Is anything exported above the bake going to change its pixels?
    QString overlapAbove(const QModelIndex &index, const Mask &cov) const
    {
        const QModelIndexList order = paintOrder();
        const qsizetype pos = order.indexOf(index);
        if (pos < 0)
            return {};
        QModelIndex skipSubtree;
        for (qsizetype j = pos + 1; j < order.size(); ++j) {
            const QModelIndex above = order.at(j);
            if (isDescendant(above, index))
                continue;
            if (skipSubtree.isValid() && isDescendant(above, skipSubtree))
                continue;
            if (!visible(above))
                continue;
            const auto *it = item(above);
            if (!it)
                continue;
            // A layer that is baked as well repaints the same final pixels
            if (QPsdLayerBake::decide(model, above, caps).bake) {
                if (it->type() == QPsdAbstractLayerItem::Folder)
                    skipSubtree = above;
                continue;
            }
            if (it->type() == QPsdAbstractLayerItem::Folder)
                continue;

            const auto entries = effectEntries(it);
            qreal reach = 0;
            for (const auto &e : entries)
                reach = std::max(reach, e.extent);
            const int margin = qCeil(reach);
            QRect bounds = it->type() == QPsdAbstractLayerItem::Adjustment ? canvas : it->rect();
            bounds.adjust(-margin, -margin, margin, margin);
            if (!bounds.intersects(cov.rect))
                continue;

            Mask footprint = coverage(above);
            if (margin > 0 && !footprint.isEmpty()) {
                const QRect grown = footprint.rect.adjusted(-margin, -margin, margin, margin) & canvas;
                footprint = united(footprint, Mask::filled(grown));
            }
            const Mask overlap = intersected(footprint, cov);
            if (overlap.isEmpty())
                continue;
            const bool plain = margin == 0 && idempotent(above);
            bool changes = false;
            for (int y = overlap.rect.top(); y <= overlap.rect.bottom() && !changes; ++y) {
                for (int x = overlap.rect.left(); x <= overlap.rect.right(); ++x) {
                    if (!overlap.at(x, y))
                        continue;
                    if (!plain || footprint.at(x, y) < 255) {
                        changes = true;
                        break;
                    }
                }
            }
            if (changes)
                return u"layer '%1' above overlaps the baked region"_s.arg(it->name());
        }
        return {};
    }

    const QPsdExporterTreeItemModel *model;
    const Caps caps;
    QRect canvas;
};

} // namespace

QPsdLayerBake::Capabilities::Effects QPsdLayerBake::layerEffects(const QPsdAbstractLayerItem *item)
{
    Capabilities::Effects ret;
    for (const auto &entry : effectEntries(item))
        ret |= entry.effect;
    return ret;
}

QPsdLayerBake::Decision QPsdLayerBake::decide(const QPsdExporterTreeItemModel *model, const QModelIndex &index,
                                              const Capabilities &caps)
{
    Decision ret;
    if (!model || !index.isValid())
        return ret;
    const auto *item = model->layerItem(index);
    if (!item)
        return ret;
    const auto hint = model->layerHint(index);
    if (hint.type == QPsdExporterTreeItemModel::ExportHint::Merged)
        return ret;
    const Baker baker(model, caps);
    if (!baker.visible(index))
        return ret;

    QStringList why;
    const auto blendMode = item->record().blendMode();
    if (item->type() == QPsdAbstractLayerItem::Adjustment) {
        if (!caps.adjustments) {
            ret.reasons |= Adjustment;
            why << u"adjustment layer"_s;
        }
    } else if (item->type() == QPsdAbstractLayerItem::Folder) {
        if (!isPlainBlend(blendMode) && !caps.groupBlendModes.contains(blendMode)) {
            ret.reasons |= GroupBlendMode;
            why << u"group blend mode %1"_s.arg(blendName(blendMode));
        }
    } else if (!isPlainBlend(blendMode) && !caps.blendModes.contains(blendMode)) {
        ret.reasons |= BlendMode;
        why << u"blend mode %1"_s.arg(blendName(blendMode));
    }

    if (item->record().clipping() == QPsdLayerRecord::NonBase && !caps.clipping
        && baker.clipBase(index).isValid()) {
        ret.reasons |= Clipping;
        why << u"clipped to the layer below"_s;
    }
    if (!item->layerMask().isNull() && !caps.layerMasks) {
        ret.reasons |= LayerMask;
        why << u"layer mask"_s;
    }
    if (item->type() != QPsdAbstractLayerItem::Shape
        && item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None && !caps.vectorMasks) {
        ret.reasons |= VectorMask;
        why << u"vector mask"_s;
    }
    ret.effects = unsupportedEffects(effectEntries(item), caps);
    if (ret.effects) {
        ret.reasons |= Effect;
        for (int bit = 0; bit < 10; ++bit) {
            const auto e = Capabilities::Effect(1 << bit);
            if (ret.effects.testFlag(e))
                why << u"effect %1"_s.arg(effectName(e));
        }
    }
    ret.bake = ret.reasons != NoReason;
    ret.why = why.join("; "_L1);
    return ret;
}

QPsdLayerBake::Result QPsdLayerBake::bake(const QPsdExporterTreeItemModel *model, const QModelIndex &index,
                                          const Capabilities &caps)
{
    Result ret;
    if (!model || !index.isValid())
        return ret;
    const auto *gui = model->guiLayerTreeItemModel();
    const auto *item = model->layerItem(index);
    if (!gui || !item)
        return ret;
    const QImage merged = gui->mergedImage();
    const Baker baker(model, caps);
    if (merged.isNull() || merged.size() != baker.canvas.size())
        return ret;

    Mask cov = baker.coverage(index);
    // Outer effects the target cannot draw are part of the composite
    qreal reach = 0;
    unsupportedEffects(effectEntries(item), caps, &reach);
    const int margin = qCeil(reach);
    if (margin > 0 && !cov.isEmpty()) {
        const Mask content = trimmed(cov);
        if (!content.isEmpty()) {
            const QRect grown = content.rect.adjusted(-margin, -margin, margin, margin) & baker.canvas;
            cov = united(cov, Mask::filled(grown));
        }
    }
    cov = trimmed(cov);
    if (cov.isEmpty())
        return ret;

    const QImage source = merged.convertToFormat(QImage::Format_ARGB32);
    ret.rect = cov.rect;
    ret.coverage = cov.a;
    ret.image = QImage(cov.rect.size(), QImage::Format_ARGB32);
    ret.image.fill(Qt::transparent);
    bool translucent = false;
    for (int y = 0; y < cov.rect.height(); ++y) {
        const QRgb *in = reinterpret_cast<const QRgb *>(source.constScanLine(cov.rect.y() + y)) + cov.rect.x();
        const uchar *c = cov.a.constScanLine(y);
        QRgb *out = reinterpret_cast<QRgb *>(ret.image.scanLine(y));
        for (int x = 0; x < cov.rect.width(); ++x) {
            if (!c[x])
                continue;
            out[x] = in[x];
            if (qAlpha(in[x]) < 255)
                translucent = true;
        }
    }

    QStringList reasons;
    if (translucent)
        reasons << u"the composite is partially transparent in the baked region"_s;
    for (QModelIndex p = index.parent(); p.isValid(); p = p.parent()) {
        const auto *pi = model->layerItem(p);
        if (!pi)
            continue;
        if (pi->opacity() < 1.0)
            reasons << u"group '%1' has opacity %2"_s.arg(pi->name()).arg(pi->opacity());
        if (!isPlainBlend(pi->record().blendMode()))
            reasons << u"group '%1' blends with %2"_s.arg(pi->name(), blendName(pi->record().blendMode()));
    }
    const QString above = baker.overlapAbove(index, cov);
    if (!above.isEmpty())
        reasons << above;
    ret.exact = reasons.isEmpty();
    ret.inexactReason = reasons.join("; "_L1);
    return ret;
}

QPsdLayerBake::Result QPsdLayerBake::bake(const QPsdExporterTreeItemModel *model, const QModelIndex &index)
{
    return bake(model, index, Capabilities());
}

QString QPsdLayerBake::bakedFileName(const QString &layerName, quint32 layerId)
{
    QString words;
    QChar previous;
    for (const QChar ch : layerName) {
        const bool ascii = ch.unicode() < 128 && ch.isLetterOrNumber();
        if (ascii) {
            if (ch.isUpper() && (previous.isLower() || previous.isDigit()))
                words += u'_';
            words += ch.toLower();
        } else {
            words += u'_';
        }
        previous = ascii ? ch : QChar();
    }
    QStringList parts = words.split(u'_', Qt::SkipEmptyParts);
    QString base = parts.join(u'_');
    if (base.isEmpty())
        base = u"layer_%1"_s.arg(layerId);
    return base + "_baked.png"_L1;
}

QString QPsdLayerBake::save(QPsdImageStore &store, const QString &layerName, const Result &result,
                            quint32 layerId, const QSize &scaledSize)
{
    if (result.isNull())
        return {};
    QImage image = result.image;
    if (scaledSize.isValid() && !scaledSize.isEmpty() && scaledSize != image.size())
        image = image.scaled(scaledSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    return store.save(bakedFileName(layerName, layerId), image, "PNG");
}

QT_END_NAMESPACE
