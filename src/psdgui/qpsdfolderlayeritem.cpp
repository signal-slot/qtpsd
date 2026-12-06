// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdfolderlayeritem.h"

QT_BEGIN_NAMESPACE

namespace {
// Descriptor ALI data arrives as a QPsdDescriptor (v16descriptor plugin) or as
// a QVariantMap; nested descriptors likewise.
QVariantMap descriptorMap(const QVariant &value)
{
    if (value.metaType() == QMetaType::fromType<QPsdDescriptor>()) {
        QVariantMap map;
        const auto data = value.value<QPsdDescriptor>().data();
        for (auto it = data.cbegin(); it != data.cend(); ++it)
            map.insert(QString::fromLatin1(it.key()), it.value());
        return map;
    }
    return value.toMap();
}
}

class QPsdFolderLayerItem::Private
{
public:
    bool opened = true;
    QRect artboardRect;
    QString artboardPresetName;
    QColor artboardBackground;
};

QPsdFolderLayerItem::QPsdFolderLayerItem(int width, int height)
    : QPsdAbstractLayerItem(width, height)
    , d(new Private)
{}

QPsdFolderLayerItem::QPsdFolderLayerItem(const QPsdLayerRecord &record, bool opened)
    : QPsdAbstractLayerItem(record)
    , d(new Private)
{
    d->opened = opened;
    const auto additionalLayerInformation = record.additionalLayerInformation();
    // Photoshop has written the artboard descriptor under three keys over time
    QVariantMap artb;
    for (const char *key : { "artb", "artd", "abdd" }) {
        artb = descriptorMap(additionalLayerInformation.value(key));
        if (!artb.isEmpty())
            break;
    }
    if (!artb.isEmpty()) {
        const auto artboardRect = descriptorMap(artb.value("artboardRect"));
        const auto btom = artboardRect.value("Btom").toDouble();
        const auto rght = artboardRect.value("Rght").toDouble();
        const auto left = artboardRect.value("Left").toDouble();
        const auto top_ = artboardRect.value("Top ").toDouble();
        // Crafted files may carry NaN/inf/huge doubles; a float-to-int conversion
        // out of range is undefined, so treat non-finite rects as absent and clamp.
        if (qIsFinite(left) && qIsFinite(top_) && qIsFinite(rght) && qIsFinite(btom)) {
            constexpr double limit = 300000.0;
            const int l = qRound(qBound(-limit, left, limit));
            const int t = qRound(qBound(-limit, top_, limit));
            const int r = qRound(qBound(-limit, rght, limit));
            const int b = qRound(qBound(-limit, btom, limit));
            d->artboardRect = QRect(l, t, r - l, b - t);
        }

        d->artboardPresetName = artb.value("artboardPresetName").toString();

        const auto artboardBackgroundType = artb.value("artboardBackgroundType").toInt();
        // https://community.adobe.com/t5/photoshop-ecosystem-discussions/combining-mulitple-photoshop-files-into-1-photoshop-file-with-artboards/td-p/12218200
        // 1 = White, 2 = Black, 3 = Transparent, 4 = Other
        switch (artboardBackgroundType) {
        case 1:
            d->artboardBackground = Qt::white;
            break;
        case 2:
            d->artboardBackground = Qt::black;
            break;
        case 3:
            d->artboardBackground = Qt::transparent;
            break;
        case 4: {
            const auto clr = descriptorMap(artb.value("Clr "));
            const auto rd__ = clr.value("Rd  ").toDouble();
            const auto grn_ = clr.value("Grn ").toDouble();
            const auto bl__ = clr.value("Bl  ").toDouble();
            d->artboardBackground = QColor::fromRgbF(rd__ / 255.0, grn_ / 255.0, bl__ / 255.0);
            break; }
        }
    }
}

QPsdFolderLayerItem::QPsdFolderLayerItem()
    : QPsdAbstractLayerItem()
    , d(new Private)
{
}

QPsdFolderLayerItem::~QPsdFolderLayerItem() = default;

bool QPsdFolderLayerItem::isOpened() const
{
    return d->opened;
}

void QPsdFolderLayerItem::setIsOpened(bool opened)
{
    d->opened = opened;
}

QRect QPsdFolderLayerItem::artboardRect() const
{
    return d->artboardRect;
}

void QPsdFolderLayerItem::setArtboardRect(const QRect &rect)
{
    d->artboardRect = rect;
}

QString QPsdFolderLayerItem::artboardPresetName() const
{
    return d->artboardPresetName;
}

QColor QPsdFolderLayerItem::artboardBackground() const
{
    return d->artboardBackground;
}

void QPsdFolderLayerItem::setArtboardBackground(const QColor &color)
{
    d->artboardBackground = color;
}

QT_END_NAMESPACE
