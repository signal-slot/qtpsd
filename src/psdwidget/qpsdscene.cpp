// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include "qpsdscene.h"

#include <QtPsdWidget/QPsdWidgetTreeItemModel>
#include <QtPsdWidget/QPsdAbstractItem>
#include <QtPsdWidget/QPsdAdjustmentItem>
#include <QtPsdWidget/QPsdFolderItem>
#include <QtPsdWidget/QPsdImageItem>
#include <QtPsdWidget/QPsdShapeItem>
#include <QtPsdWidget/QPsdTextItem>

#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtGui/QPainter>
#include <QtWidgets/QGraphicsEffect>
#include <QtWidgets/QGraphicsPixmapItem>

#include "qpsdcustomblend_p.h"

QT_BEGIN_NAMESPACE

// Photoshop composites a group with a non-pass-through blend mode as an
// isolated unit: the children are rendered against transparency first and
// the finished unit is blended onto the backdrop with the group's mode.
// A QGraphicsEffect receives exactly that subtree rendering as its source.
class QPsdGroupBlendEffect : public QGraphicsEffect
{
public:
    QPsdGroupBlendEffect(QPsdBlend::Mode mode, qreal opacity, const QPsdFolderItem *folder = nullptr, QObject *parent = nullptr)
        : QGraphicsEffect(parent), m_mode(mode), m_opacity(opacity), m_folder(folder)
    {}

protected:
    void draw(QPainter *painter) override {
        QPoint offset;
        const QPixmap pixmap = sourcePixmap(Qt::DeviceCoordinates, &offset, QGraphicsEffect::NoPad);
        if (pixmap.isNull())
            return;
        QImage image = pixmap.toImage();
        // The group's own mask applies to the unit before it is blended
        if (m_folder)
            m_folder->applyGroupMask(image, offset, painter->worldTransform());
        painter->save();
        painter->resetTransform();
        drawCustomBlended(painter, image,
                          QRectF(offset, pixmap.deviceIndependentSize()),
                          m_mode, m_opacity);
        painter->restore();
    }

private:
    QPsdBlend::Mode m_mode;
    qreal m_opacity;
    const QPsdFolderItem *m_folder;
};

class QPsdScene::Private
{
public:
    Private(QPsdScene *parent);
    ~Private();

private:
    QPsdScene *q;

public:
    void modelChanged(QPsdWidgetTreeItemModel *model);

    QPsdWidgetTreeItemModel *model = nullptr;
    QMetaObject::Connection modelConnection;
    bool showChecker = false;
    QImage documentAlphaMask;
    QColor canvasColor;
    bool compositeFallbackEnabled = true;
};

QPsdScene::Private::Private(QPsdScene *parent)
    : q(parent)
{
}

QPsdScene::Private::~Private()
{
}

void QPsdScene::Private::modelChanged(QPsdWidgetTreeItemModel *model)
{
    QObject::disconnect(modelConnection);

    if (model) {
        modelConnection = QObject::connect(model, &QAbstractItemModel::modelReset, q, &QPsdScene::reset);
    }
    q->reset();
}

QPsdScene::QPsdScene(QObject *parent)
    : QGraphicsScene(parent), d(new Private(this))
{
    connect(this, &QPsdScene::modelChanged, this, [this](QPsdWidgetTreeItemModel *model) {
        d->modelChanged(model); 
    });
}

QPsdScene::~QPsdScene()
{
}

QPsdWidgetTreeItemModel *QPsdScene::model() const
{
    return d->model;
}

void QPsdScene::setModel(QPsdWidgetTreeItemModel *model)
{
    if (model == d->model) {
        return;
    }
    d->model = model;

    emit modelChanged(model);
}

QImage QPsdScene::patternImage(const QString &patternId) const
{
    if (d->model)
        return d->model->patternImage(patternId);
    return QImage();
}

bool QPsdScene::showChecker() const
{
    return d->showChecker;
}

QColor QPsdScene::canvasColor() const
{
    return d->canvasColor;
}

void QPsdScene::setCanvasColor(const QColor &color)
{
    if (d->canvasColor == color)
        return;
    d->canvasColor = color;
    invalidate(sceneRect(), QGraphicsScene::BackgroundLayer);
}

bool QPsdScene::compositeFallbackEnabled() const
{
    return d->compositeFallbackEnabled;
}

void QPsdScene::setCompositeFallbackEnabled(bool enabled)
{
    if (d->compositeFallbackEnabled == enabled)
        return;
    d->compositeFallbackEnabled = enabled;
    if (d->model)
        reset();
}

bool QPsdScene::needsImageBackbuffer() const
{
    if (!d->documentAlphaMask.isNull())
        return true;
    const auto allItems = items();
    for (auto *item : allItems) {
        if (dynamic_cast<QPsdAdjustmentItem *>(item))
            return true;
    }
    return false;
}

void QPsdScene::setItemVisible(quint32 id, bool visible)
{
    for (auto item : items()) {
        auto *psdItem = dynamic_cast<QPsdAbstractItem*>(item);
        if (psdItem && psdItem->id() == id) {
            psdItem->setVisible(visible);
            break;
        }
    }
}

void QPsdScene::selectItem(const QModelIndex &index)
{
    clearSelection();
    if (!index.isValid())
        return;
    for (auto item : items()) {
        auto *psdItem = dynamic_cast<QPsdAbstractItem*>(item);
        if (psdItem && psdItem->modelIndex() == index) {
            psdItem->setSelected(true);
            break;
        }
    }
}

void QPsdScene::reset()
{
    auto items = this->items();
    qDeleteAll(items);

    d->documentAlphaMask = QImage();

    if (d->model == nullptr) {
        return;
    }

    if (d->compositeFallbackEnabled && d->model->colorMode() == QPsdFileHeader::CMYK) {
        // Use the merged image from the Image Data section
        // For CMYK documents, this ensures correct color compositing in CMYK space
        QImage mergedImage = d->model->mergedImage();
        if (!mergedImage.isNull()) {
            QGraphicsPixmapItem *pixmapItem = new QGraphicsPixmapItem(QPixmap::fromImage(mergedImage));
            addItem(pixmapItem);
        }
        setSceneRect(QRect{ QPoint{}, d->model->size() });
        return;
    }

    std::function<void(const QModelIndex, QGraphicsItem *, QPainter::CompositionMode)> traverseTree = [&](const QModelIndex index, QGraphicsItem *parent, QPainter::CompositionMode groupMode) {
        if (index.isValid()) {
            const QPsdAbstractLayerItem *layer = d->model->layerItem(index);
            const QModelIndex maskIndex = d->model->clippingMaskIndex(index);
            const QPsdAbstractLayerItem *mask = nullptr;
            if (maskIndex.isValid()) {
                mask = d->model->layerItem(maskIndex);
            }
            const QList<QPersistentModelIndex> groupIndexesList = d->model->groupIndexes(index);
            QMap<quint32, QString> groupMap;
            for (auto &groupIndex : groupIndexesList) {
                quint32 id = d->model->layerId(groupIndex);
                QString name = d->model->layerName(groupIndex);
                groupMap.insert(id, name);
            }

            QPsdAbstractItem *item = nullptr;
            QGraphicsItem *nextParent = parent;
            QPainter::CompositionMode nextGroupMode = groupMode;
            switch (layer->type()) {
            case QPsdAbstractLayerItem::Text: {
                item = new QPsdTextItem(index, reinterpret_cast<const QPsdTextLayerItem *>(layer), mask, groupMap, parent);
                break; }
            case QPsdAbstractLayerItem::Shape: {
                item = new QPsdShapeItem(index, reinterpret_cast<const QPsdShapeLayerItem *>(layer), mask, groupMap, parent);
                break; }
            case QPsdAbstractLayerItem::Image: {
                item = new QPsdImageItem(index, reinterpret_cast<const QPsdImageLayerItem *>(layer), mask, groupMap, parent);
                break; }
            case QPsdAbstractLayerItem::Adjustment: {
                item = new QPsdAdjustmentItem(index, reinterpret_cast<const QPsdAdjustmentLayerItem *>(layer), mask, groupMap, d->model->size(), parent);
                break; }
            case QPsdAbstractLayerItem::Folder: {
                auto *folder = new QPsdFolderItem(index, reinterpret_cast<const QPsdFolderLayerItem *>(layer), mask, groupMap, parent);
                item = folder;
                nextParent = item;
                // Photoshop clips an artboard's contents to the artboard
                if (!reinterpret_cast<const QPsdFolderLayerItem *>(layer)->artboardRect().isEmpty())
                    item->setFlag(QGraphicsItem::ItemClipsChildrenToShape);
                const auto blendMode = layer->record().blendMode();
                if (auto *effect = item->createLayerEffectsGraphicsEffect(blendMode, layer->opacity())) {
                    // Group layer effects (drop shadow, glow, ...) around the
                    // composited subtree, which is blended as a unit
                    item->setGraphicsEffect(effect);
                    nextGroupMode = QPainter::CompositionMode_SourceOver;
                } else if (blendMode != QPsdBlend::PassThrough && blendMode != QPsdBlend::Invalid
                    && blendMode != QPsdBlend::Normal) {
                    // Isolated group compositing: render the subtree against
                    // transparency and blend the unit with the group's mode.
                    // The mode must not leak into the children.
                    item->setGraphicsEffect(new QPsdGroupBlendEffect(blendMode, layer->opacity(), folder));
                    nextGroupMode = QPainter::CompositionMode_SourceOver;
                } else if (layer->opacity() < 1.0 && folder->hasGroupMask()) {
                    // Fade the masked group as a unit; the mask must stay
                    item->setGraphicsEffect(new QPsdGroupBlendEffect(QPsdBlend::Normal, layer->opacity(), folder));
                } else if (layer->opacity() < 1.0) {
                    // Apply folder opacity as a compositing effect: render children first,
                    // then fade the whole group — correct for Figma group opacity
                    auto *effect = new QGraphicsOpacityEffect();
                    effect->setOpacity(layer->opacity());
                    item->setGraphicsEffect(effect);
                }
                break; }
            default:
                return;
            }

            if (groupMode != QPainter::CompositionMode_SourceOver) {
                item->setGroupCompositionMode(groupMode);
            }

            // Apply layer blur as a graphics effect
            if (layer->layerBlur() > 0 && !item->graphicsEffect()) {
                auto *blurEffect = new QGraphicsBlurEffect();
                blurEffect->setBlurRadius(layer->layerBlur());
                blurEffect->setBlurHints(QGraphicsBlurEffect::QualityHint);
                item->setGraphicsEffect(blurEffect);
            }

            if (parent == nullptr) {
                addItem(item);
            }

            parent = nextParent;
            groupMode = nextGroupMode;
        }

        for (int r = d->model->rowCount(index) - 1; r >= 0; r--) {
            traverseTree(d->model->index(r, 0, index), parent, groupMode);
        }
    };

    traverseTree(QModelIndex(), nullptr, QPainter::CompositionMode_SourceOver);

    // Without the composite fallbacks, the layers alone are shown: neither the
    // merged image's alpha nor the merged image itself
    if (!d->compositeFallbackEnabled) {
        setSceneRect(QRect{ QPoint{}, d->model->size() });
        return;
    }

    // Store document-level alpha mask for post-processing in drawForeground()
    d->documentAlphaMask = d->model->documentAlphaMask();

    // If no layers were added (e.g., bitmap mode PSD with no layer records),
    // fall back to rendering the merged image from the Image Data section
    if (this->items().isEmpty()) {
        QImage mergedImage = d->model->mergedImage();
        if (!mergedImage.isNull()) {
            QGraphicsPixmapItem *pixmapItem = new QGraphicsPixmapItem(QPixmap::fromImage(mergedImage));
            addItem(pixmapItem);
        }
    }

    setSceneRect(QRect{ QPoint{}, d->model->size() });
}

void QPsdScene::drawBackground(QPainter *painter, const QRectF &rect)
{
    QGraphicsScene::drawBackground(painter, rect);
    if (d->canvasColor.isValid() && d->canvasColor.alpha() > 0) {
        painter->fillRect(sceneRect().intersected(rect), d->canvasColor);
    }
}

void QPsdScene::drawForeground(QPainter *painter, const QRectF &rect)
{
    Q_UNUSED(rect);

    if (d->documentAlphaMask.isNull())
        return;

    // Apply document-level alpha mask as post-processing
    // This handles PSD documents with extra channels (user-defined alpha, saved selections, spot colors)
    QImage *backbuffer = dynamic_cast<QImage *>(painter->device());
    if (backbuffer) {
        const QTransform xf = painter->combinedTransform();
        const QRectF sr = sceneRect();
        const QRect deviceRect = xf.mapRect(sr).toAlignedRect().intersected(backbuffer->rect());
        if (deviceRect.isEmpty())
            return;

        // Scale document alpha mask to match the device rect
        QImage mask = d->documentAlphaMask.scaled(deviceRect.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

        // Apply alpha mask: clip the existing alpha to the mask value. The
        // merged image's alpha already is the composite of the layers, so
        // multiplying would apply a partly transparent document's alpha twice
        QImage region = backbuffer->copy(deviceRect).convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < region.height(); ++y) {
            QRgb *rgbLine = reinterpret_cast<QRgb *>(region.scanLine(y));
            const uchar *maskLine = mask.constScanLine(y);
            for (int x = 0; x < region.width(); ++x) {
                const int a = qAlpha(rgbLine[x]);
                const int newA = qMin(a, int(maskLine[x]));
                rgbLine[x] = qRgba(qRed(rgbLine[x]), qGreen(rgbLine[x]), qBlue(rgbLine[x]), newA);
            }
        }

        painter->save();
        painter->resetTransform();
        painter->setCompositionMode(QPainter::CompositionMode_Source);
        painter->drawImage(deviceRect.topLeft(), region);
        painter->restore();
    }
}

void QPsdScene::setShowChecker(bool showChecker)
{
    if (d->showChecker == showChecker) {
        return;
    }

    if (showChecker) {
        const auto unitSize = 25;
        QImage checker(unitSize * 2, unitSize * 2, QImage::Format_ARGB32);
        QPainter painter(&checker);
        painter.fillRect(0, 0, unitSize * 2, unitSize * 2, QColor(0x10, 0x10, 0x10));
        painter.fillRect(0, 0, unitSize, unitSize, Qt::darkGray);
        painter.fillRect(unitSize + 1, unitSize + 1, unitSize, unitSize, Qt::darkGray);
        setBackgroundBrush(QBrush{checker});
    } else {
        setBackgroundBrush(Qt::NoBrush);
    }

    d->showChecker = showChecker;
    emit showCheckerChanged(showChecker);
}

QT_END_NAMESPACE
