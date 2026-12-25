// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDIMAGELAYERITEM_H
#define QPSDIMAGELAYERITEM_H

#include <QtPsdGui/qpsdabstractlayeritem.h>
#include <QtGui/QTransform>

QT_BEGIN_NAMESPACE

class Q_PSDGUI_EXPORT QPsdImageLayerItem : public QPsdAbstractLayerItem
{
public:
    QPsdImageLayerItem(const QPsdLayerRecord &record);
    QPsdImageLayerItem();
    ~QPsdImageLayerItem() override;
    Type type() const override { return Image; }

    // How the image fills its rect. Only set by importers that know it (Figma
    // IMAGE fill scaleMode); PSD-made items keep Unspecified.
    enum ImageFit { Unspecified, Fill, Fit, Tile, Stretch };
    ImageFit imageFit() const;
    void setImageFit(ImageFit fit);

    // TILE: Figma scalingFactor (image scale per tile); 0 when not given.
    qreal tileScale() const;
    void setTileScale(qreal scale);

    // STRETCH: Figma imageTransform (2x3, x' = a*x + b*y + tx) as a QTransform
    // in normalized image/rect space. Null when not given.
    QTransform imageTransform() const;
    bool hasImageTransform() const;
    void setImageTransform(const QTransform &transform);

    QImage linkedImage() const;

private:
    class Private;
    QScopedPointer<Private> d;
};

QT_END_NAMESPACE

#endif // QPSDIMAGELAYERITEM_H
