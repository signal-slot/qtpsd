// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include "qpsdadjustmentitem.h"
#include "qpsdscene.h"

#include <QtPsdGui/qpsdadjustments.h>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdImageLayerItem>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtGui/QOpenGLContext>
#include <QtGui/QOpenGLFunctions>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QGraphicsScene>

#include <algorithm>
#include <functional>

QT_BEGIN_NAMESPACE

namespace {

// Photoshop's Grain adjustment (grnA: amount, size, seed) adds procedural
// noise whose generator is not documented, so QPsdView cannot reproduce it.
// What it can do is draw the region the grain layer changes from the
// Photoshop-merged composite (the Image Data), which holds the grain, its
// blend mode and its opacity, together with everything below. That is exact
// only when nothing drawn above the grain layer changes the region again;
// GrainRegion decides that from the layer tree, conservatively: when in
// doubt the grain is left out, as before.
//
// Coverage masks are Grayscale8 images of the canvas size.
class GrainRegion
{
public:
    explicit GrainRegion(const QPsdGuiLayerTreeItemModel *model)
        : model(model), canvas(QPoint(0, 0), model->size())
    {}

    // The pixels the grain layer at index changes, or a null image when
    // drawing them from the composite would not be exact. `why` gets the
    // reason in that case.
    // `inverted` is set when an odd number of Invert adjustments above the
    // grain flips the region again: the grain must then be drawn inverted.
    QImage region(const QModelIndex &index, QString *why, bool *inverted) const;

private:
    const QPsdAbstractLayerItem *item(const QModelIndex &index) const
    {
        return index.isValid() ? model->layerItem(index) : nullptr;
    }

    static bool isPlainBlend(QPsdBlend::Mode mode)
    {
        return mode == QPsdBlend::Normal || mode == QPsdBlend::PassThrough || mode == QPsdBlend::Invalid;
    }

    // Layer effects of any kind, enabled or not (conservative)
    static bool hasEffects(const QPsdAbstractLayerItem *it)
    {
        const auto ali = it->record().additionalLayerInformation();
        for (const char *key : {"lmfx", "lfx2", "lfxs", "lrFX"}) {
            if (ali.contains(key))
                return true;
        }
        return !it->effects().isEmpty() || it->layerBlur() > 0;
    }

    static bool hasMasks(const QPsdAbstractLayerItem *it)
    {
        return !it->layerMask().isNull()
            || (it->type() != QPsdAbstractLayerItem::Shape
                && it->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None);
    }

    bool visible(const QModelIndex &index) const
    {
        for (QModelIndex i = index; i.isValid(); i = i.parent()) {
            const auto *it = item(i);
            if (!it || !it->isVisible())
                return false;
        }
        return index.isValid();
    }

    QModelIndex clipBase(const QModelIndex &index) const
    {
        const QModelIndex base = model->clippingMaskIndex(index);
        return base == index ? QModelIndex() : base;
    }

    QImage filled(uchar value) const
    {
        QImage m(canvas.size(), QImage::Format_Grayscale8);
        m.fill(value);
        return m;
    }

    // a * b, rounded up so that the product is non-zero iff both are
    static void intersect(QImage &a, const QImage &b)
    {
        if (a.isNull())
            return;
        if (b.isNull()) {
            a = QImage();
            return;
        }
        for (int y = 0; y < a.height(); ++y) {
            uchar *la = a.scanLine(y);
            const uchar *lb = b.constScanLine(y);
            for (int x = 0; x < a.width(); ++x)
                la[x] = uchar((la[x] * lb[x] + 254) / 255);
        }
    }

    static void unite(QImage &a, const QImage &b)
    {
        if (b.isNull())
            return;
        if (a.isNull()) {
            a = b;
            return;
        }
        for (int y = 0; y < a.height(); ++y) {
            uchar *la = a.scanLine(y);
            const uchar *lb = b.constScanLine(y);
            for (int x = 0; x < a.width(); ++x)
                la[x] = std::max(la[x], lb[x]);
        }
    }

    QImage contentAlpha(const QPsdAbstractLayerItem *it) const
    {
        const QRect r = it->rect() & canvas;
        if (r.isEmpty())
            return QImage();
        QImage m = filled(0);
        const QImage image = it->image();
        if (image.isNull() || !image.hasAlphaChannel()) {
            for (int y = r.top(); y <= r.bottom(); ++y)
                std::fill_n(m.scanLine(y) + r.left(), r.width(), uchar(255));
            return m;
        }
        const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
        const QPoint origin = it->rect().topLeft();
        for (int y = r.top(); y <= r.bottom(); ++y) {
            const int iy = y - origin.y();
            if (iy < 0 || iy >= argb.height())
                continue;
            const QRgb *in = reinterpret_cast<const QRgb *>(argb.constScanLine(iy));
            uchar *out = m.scanLine(y);
            for (int x = r.left(); x <= r.right(); ++x) {
                const int ix = x - origin.x();
                if (ix >= 0 && ix < argb.width())
                    out[x] = uchar(qAlpha(in[ix]));
            }
        }
        return m;
    }

    // The layer's raster and vector masks applied to m
    void applyMasks(QImage &m, const QPsdAbstractLayerItem *it) const
    {
        if (m.isNull())
            return;
        const QImage mask = it->layerMask();
        if (!mask.isNull()) {
            const QImage gray = mask.convertToFormat(QImage::Format_Grayscale8);
            const QRect maskRect = it->layerMaskRect();
            const int defaultColor = it->layerMaskDefaultColor();
            const int density = it->layerMaskDensity();
            for (int y = 0; y < m.height(); ++y) {
                uchar *line = m.scanLine(y);
                const int my = y - maskRect.y();
                const uchar *maskLine = (my >= 0 && my < gray.height()) ? gray.constScanLine(my) : nullptr;
                for (int x = 0; x < m.width(); ++x) {
                    const int mx = x - maskRect.x();
                    int value = defaultColor;
                    if (maskLine && mx >= 0 && mx < gray.width())
                        value = maskLine[mx];
                    value = 255 - density * (255 - value) / 255;
                    line[x] = uchar((line[x] * value + 254) / 255);
                }
            }
        }
        if (it->type() == QPsdAbstractLayerItem::Shape)
            return;
        const auto vm = it->vectorMask();
        QPainterPath path = vm.path;
        if (path.isEmpty()) {
            if (vm.type == QPsdAbstractLayerItem::PathInfo::Rectangle)
                path.addRect(vm.rect);
            else if (vm.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle)
                path.addRoundedRect(vm.rect, vm.radius, vm.radius);
        }
        if (vm.type == QPsdAbstractLayerItem::PathInfo::None || path.isEmpty())
            return;
        QImage paint(canvas.size(), QImage::Format_ARGB32_Premultiplied);
        paint.fill(Qt::transparent);
        {
            QPainter p(&paint);
            p.setRenderHint(QPainter::Antialiasing);
            p.translate(it->rect().topLeft());
            p.fillPath(path, Qt::black);
        }
        for (int y = 0; y < m.height(); ++y) {
            const QRgb *in = reinterpret_cast<const QRgb *>(paint.constScanLine(y));
            uchar *line = m.scanLine(y);
            for (int x = 0; x < m.width(); ++x)
                line[x] = uchar((line[x] * qAlpha(in[x]) + 254) / 255);
        }
    }

    // Pixels an adjustment layer changes: its clipping base, or what lies
    // below it up to the nearest isolated group, or the whole canvas
    QImage adjustmentScope(const QModelIndex &index, int depth) const
    {
        const auto *it = item(index);
        if (it && it->record().clipping() == QPsdLayerRecord::NonBase) {
            const QModelIndex base = clipBase(index);
            if (base.isValid())
                return coverage(base, depth + 1);
        }
        QImage below;
        QModelIndex branch = index;
        while (true) {
            const QModelIndex parent = branch.parent();
            for (int r = branch.row() + 1; r < model->rowCount(parent); ++r) {
                const QModelIndex sibling = model->index(r, 0, parent);
                if (visible(sibling))
                    unite(below, coverage(sibling, depth + 1));
            }
            if (!parent.isValid())
                return filled(255);
            const auto *p = item(parent);
            if (p && p->record().blendMode() != QPsdBlend::PassThrough)
                return below;
            branch = parent;
        }
    }

    // Where the layer (with its masks and clipping) contributes
    QImage coverage(const QModelIndex &index, int depth = 0) const
    {
        const auto *it = item(index);
        if (!it || depth > 64)
            return QImage();
        QImage m;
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
                unite(m, coverage(child, depth + 1));
            }
            if (!m.isNull())
                m.detach();
            break;
        }
        case QPsdAbstractLayerItem::Adjustment:
            m = adjustmentScope(index, depth);
            if (!m.isNull())
                m.detach();
            break;
        default:
            m = contentAlpha(it);
            if (it->record().clipping() == QPsdLayerRecord::NonBase) {
                const QModelIndex base = clipBase(index);
                if (base.isValid())
                    intersect(m, coverage(base, depth + 1));
            }
            break;
        }
        applyMasks(m, it);
        return m;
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

    // Painting the layer over an already final pixel where it is fully
    // opaque leaves the pixel unchanged: a plain, opaque layer without
    // effects or feathered masks, in plain, opaque groups
    bool idempotent(const QModelIndex &index) const
    {
        const auto *it = item(index);
        if (!it || it->type() == QPsdAbstractLayerItem::Adjustment)
            return false;
        if (!isPlainBlend(it->record().blendMode()) || it->opacity() < 1.0 || it->fillOpacity() < 1.0)
            return false;
        if (hasEffects(it))
            return false;
        if (it->vectorMaskFeather() > 0 || it->vectorMaskDensity() < 255)
            return false;
        for (QModelIndex p = index.parent(); p.isValid(); p = p.parent()) {
            const auto *pi = item(p);
            if (pi && (pi->opacity() < 1.0 || !isPlainBlend(pi->record().blendMode()) || hasEffects(pi)))
                return false;
        }
        return true;
    }

    // Does anything drawn above the grain change a pixel of `region`?
    // An Invert adjustment above the grain that Photoshop applies to the
    // whole canvas as is: visible, fully opaque, normal blend, unmasked,
    // unclipped, without effects, in groups the grain sits in too
    bool wholeCanvasInvert(const QModelIndex &grain, const QModelIndex &above) const
    {
        const auto *it = item(above);
        if (!it || it->type() != QPsdAbstractLayerItem::Adjustment
            || static_cast<const QPsdAdjustmentLayerItem *>(it)->adjustmentKey() != "nvrt")
            return false;
        if (!isPlainBlend(it->record().blendMode()) || it->opacity() < 1.0 || it->fillOpacity() < 1.0
            || hasEffects(it) || hasMasks(it) || clipBase(above).isValid())
            return false;
        // Its parent must contain the grain, else it only touches its own group
        for (QModelIndex p = above.parent(); p.isValid(); p = p.parent()) {
            bool contains = false;
            for (QModelIndex g = grain.parent(); g.isValid(); g = g.parent())
                contains = contains || g == p;
            const auto *pi = item(p);
            if (!contains || !pi || pi->opacity() < 1.0 || !isPlainBlend(pi->record().blendMode())
                || hasEffects(pi) || hasMasks(pi))
                return false;
        }
        return true;
    }

    QString changedAbove(const QModelIndex &index, const QImage &region, bool *inverted) const
    {
        *inverted = false;
        const QModelIndexList order = paintOrder();
        const qsizetype pos = order.indexOf(index);
        if (pos < 0)
            return QString();
        for (qsizetype j = pos + 1; j < order.size(); ++j) {
            const QModelIndex above = order.at(j);
            if (!visible(above))
                continue;
            const auto *it = item(above);
            if (!it)
                continue;
            if (wholeCanvasInvert(index, above)) {
                // Applied after the grain: the composite holds the inverted
                // grain, so the grain is drawn inverted and this layer
                // restores it
                *inverted = !*inverted;
                continue;
            }
            if (it->type() == QPsdAbstractLayerItem::Folder) {
                // The group's own effects reach an unknown distance; its
                // opacity and blend mode are checked with its children
                if (hasEffects(it))
                    return QStringLiteral("group '%1' above has layer effects").arg(it->name());
                continue;
            }
            const bool plain = idempotent(above);
            // Effects reach outside the layer's content; any of them may
            // touch the region
            const QImage footprint = hasEffects(it) ? filled(255) : coverage(above);
            if (footprint.isNull())
                continue;
            for (int y = 0; y < region.height(); ++y) {
                const uchar *r = region.constScanLine(y);
                const uchar *f = footprint.constScanLine(y);
                for (int x = 0; x < region.width(); ++x) {
                    if (r[x] && f[x] && (!plain || f[x] < 255))
                        return QStringLiteral("layer '%1' above changes the grain region").arg(it->name());
                }
            }
        }
        return QString();
    }

    const QPsdGuiLayerTreeItemModel *model;
    QRect canvas;
};

QImage GrainRegion::region(const QModelIndex &index, QString *why, bool *inverted) const
{
    *inverted = false;
    const auto *it = item(index);
    const QImage merged = model->mergedImage();
    if (!it || merged.isNull() || merged.size() != canvas.size()) {
        *why = QStringLiteral("the document has no merged composite");
        return QImage();
    }
    for (QModelIndex p = index.parent(); p.isValid(); p = p.parent()) {
        const auto *pi = item(p);
        if (!pi)
            continue;
        // The group's rendering would process the composite pixels again
        if (pi->opacity() < 1.0 || !isPlainBlend(pi->record().blendMode()) || hasEffects(pi) || hasMasks(pi)) {
            *why = QStringLiteral("group '%1' changes its content as a unit").arg(pi->name());
            return QImage();
        }
    }
    QImage cov = coverage(index);
    bool any = false;
    const QImage argb = merged.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; !cov.isNull() && y < cov.height(); ++y) {
        const uchar *c = cov.constScanLine(y);
        const QRgb *in = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        for (int x = 0; x < cov.width(); ++x) {
            if (!c[x])
                continue;
            any = true;
            if (qAlpha(in[x]) < 255) {
                *why = QStringLiteral("the composite is partially transparent in the grain region");
                return QImage();
            }
        }
    }
    if (!any) {
        *why = QStringLiteral("the grain changes no pixel");
        return QImage();
    }
    *why = changedAbove(index, cov, inverted);
    if (!why->isEmpty())
        return QImage();
    return cov;
}

} // namespace

class QPsdAdjustmentItem::Private
{
public:
    QSize canvasSize;
    const QPsdAbstractLayerItem *clipBase = nullptr;
    QImage weightMask;      // document coordinates, Grayscale8; null = full weight
    bool weightMaskBuilt = false;
    bool warnedUnsupported = false;

    // Grain (grnA): the Photoshop-merged composite over the pixels the grain
    // layer changes, opaque there and transparent elsewhere; null when the
    // grain is left out
    QImage grainImage;
    QString grainSkipReason;
    bool grainBuilt = false;
    void buildGrain(const QModelIndex &index);
    // Every layer is shown as authored (the composite assumes that)
    bool sceneAsAuthored(const QGraphicsScene *scene) const;
};

void QPsdAdjustmentItem::Private::buildGrain(const QModelIndex &index)
{
    grainBuilt = true;
    const auto *model = qobject_cast<const QPsdGuiLayerTreeItemModel *>(index.model());
    if (!model) {
        grainSkipReason = QStringLiteral("no layer model");
        return;
    }
    bool inverted = false;
    const QImage cov = GrainRegion(model).region(index, &grainSkipReason, &inverted);
    if (cov.isNull())
        return;
    QImage image = model->mergedImage().convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < image.height(); ++y) {
        const uchar *c = cov.constScanLine(y);
        QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (!c[x])
                line[x] = 0;
            else if (inverted)
                line[x] = qRgba(255 - qRed(line[x]), 255 - qGreen(line[x]), 255 - qBlue(line[x]), qAlpha(line[x]));
        }
    }
    grainImage = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

bool QPsdAdjustmentItem::Private::sceneAsAuthored(const QGraphicsScene *scene) const
{
    if (!scene)
        return true;
    const auto allItems = scene->items();
    for (const auto *item : allItems) {
        const auto *psdItem = dynamic_cast<const QPsdAbstractItem *>(item);
        if (psdItem && psdItem->abstractLayer()
            && psdItem->isVisible() != psdItem->abstractLayer()->isVisible()) {
            return false;
        }
    }
    return true;
}

QPsdAdjustmentItem::QPsdAdjustmentItem(const QModelIndex &index, const QPsdAdjustmentLayerItem *layer,
                                       const QPsdAbstractLayerItem *maskItem,
                                       const QMap<quint32, QString> group,
                                       const QSize &canvasSize, QGraphicsItem *parent)
    : QPsdAbstractItem(index, layer, maskItem, group, parent)
    , d(new Private)
{
    d->canvasSize = canvasSize;
    d->clipBase = maskItem;
    // The item spans the whole canvas; it must not swallow clicks or
    // selection meant for the layers underneath
    setFlag(ItemIsSelectable, false);
    setAcceptedMouseButtons(Qt::NoButton);
}

QPsdAdjustmentItem::~QPsdAdjustmentItem() = default;

QRectF QPsdAdjustmentItem::boundingRect() const
{
    // Adjustment layers affect the whole canvas regardless of their own
    // (usually empty) layer rect.
    return mapRectFromScene(QRectF(QPointF(0, 0), QSizeF(d->canvasSize)));
}

void QPsdAdjustmentItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget)
{
    Q_UNUSED(option);
    Q_UNUSED(widget);

    const auto *adj = layer<QPsdAdjustmentLayerItem>();

    if (adj->adjustmentKey() == "grnA") {
        // The grain is drawn from the merged composite, one of the scene's
        // composite fallbacks
        const auto *psdScene = qobject_cast<const QPsdScene *>(scene());
        const bool compositeAllowed = !psdScene || psdScene->compositeFallbackEnabled();
        if (compositeAllowed && !d->grainBuilt)
            d->buildGrain(modelIndex());
        if (compositeAllowed && !d->grainImage.isNull() && d->sceneAsAuthored(scene())) {
            painter->save();
            painter->setOpacity(1.0);
            painter->setCompositionMode(QPainter::CompositionMode_SourceOver);
            painter->drawImage(mapRectFromScene(QRectF(QPointF(0, 0), QSizeF(d->canvasSize))),
                               d->grainImage);
            painter->restore();
            return;
        }
        if (!d->warnedUnsupported) {
            const QString why = !compositeAllowed ? QStringLiteral("the scene's composite fallbacks are off")
                : d->grainImage.isNull()              ? d->grainSkipReason
                                                      : QStringLiteral("a layer's visibility was changed");
            qWarning("QPsdAdjustmentItem: grain layer '%s' is not drawn: %s",
                     qPrintable(adj->name()), qPrintable(why));
            d->warnedUnsupported = true;
        }
        return;
    }

    if (!d->weightMaskBuilt) {
        d->weightMask = QtPsdGui::adjustmentWeightMask(adj, d->clipBase, d->canvasSize);
        d->weightMaskBuilt = true;
    }

    painter->save();

    const QTransform xf = painter->combinedTransform();
    const QRect deviceRect = xf.mapRect(boundingRect()).toAlignedRect();
    const QTransform sceneToDevice = sceneTransform().inverted() * xf;

    auto deviceWeightMask = [&](const QRect &clipped) -> QImage {
        if (d->weightMask.isNull())
            return QImage();
        const QRect docRect = sceneToDevice.inverted().mapRect(QRectF(clipped))
                                  .toAlignedRect().intersected(d->weightMask.rect());
        if (docRect.isEmpty())
            return QImage();
        QImage region = d->weightMask.copy(docRect);
        if (region.size() != clipped.size())
            region = region.scaled(clipped.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        return region;
    };

    auto applyAndWriteBack = [&](QImage &region, const QRect &clipped) {
        if (!QtPsdGui::applyAdjustmentToImage(region, adj, deviceWeightMask(clipped))) {
            if (!d->warnedUnsupported) {
                qWarning("QPsdAdjustmentItem: adjustment type '%s' is not implemented; layer '%s' is ignored",
                         adj->adjustmentKey().constData(), qPrintable(adj->name()));
                d->warnedUnsupported = true;
            }
            return;
        }
        painter->resetTransform();
        painter->setCompositionMode(QPainter::CompositionMode_Source);
        painter->setOpacity(1.0);
        painter->drawImage(clipped.topLeft(), region);
    };

    // Fast path: QImage paint device — direct pixel access
    if (QImage *backbuffer = dynamic_cast<QImage *>(painter->device())) {
        const QRect clipped = deviceRect.intersected(backbuffer->rect());
        if (!clipped.isEmpty()) {
            QImage region = backbuffer->copy(clipped);
            applyAndWriteBack(region, clipped);
        }
        painter->restore();
        return;
    }

    // QPixmap paint device — e.g. inside an enclosing QGraphicsEffect's
    // subtree rasterization
    if (QPixmap *pixmapDevice = dynamic_cast<QPixmap *>(painter->device())) {
        const QRect clipped = deviceRect.intersected(pixmapDevice->rect());
        if (!clipped.isEmpty()) {
            QImage region = pixmapDevice->copy(clipped).toImage();
            applyAndWriteBack(region, clipped);
        }
        painter->restore();
        return;
    }

    // OpenGL path: read back the framebuffer via glReadPixels
    if (QOpenGLContext *ctx = QOpenGLContext::currentContext()) {
        const QSize devSize(painter->device()->width(), painter->device()->height());
        const QRect clipped = deviceRect.intersected(QRect(QPoint(0, 0), devSize));
        if (!clipped.isEmpty()) {
            painter->beginNativePainting();
            QOpenGLFunctions *f = ctx->functions();
            QImage readback(clipped.width(), clipped.height(), QImage::Format_RGBA8888);
            f->glReadPixels(clipped.x(),
                            devSize.height() - clipped.y() - clipped.height(),
                            clipped.width(), clipped.height(),
                            GL_RGBA, GL_UNSIGNED_BYTE, readback.bits());
            painter->endNativePainting();
            QImage region = readback.mirrored(false, true);
            applyAndWriteBack(region, clipped);
        }
        painter->restore();
        return;
    }

    // Unknown paint device (e.g. direct widget painting without a readable
    // backbuffer): the adjustment cannot be applied
    if (!d->warnedUnsupported) {
        qWarning("QPsdAdjustmentItem: paint device does not support readback; adjustment '%s' skipped",
                 adj->adjustmentKey().constData());
        d->warnedUnsupported = true;
    }
    painter->restore();
}

QT_END_NAMESPACE
