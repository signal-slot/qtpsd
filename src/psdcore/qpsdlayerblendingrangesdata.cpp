// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdlayerblendingrangesdata.h"

QT_BEGIN_NAMESPACE

class QPsdLayerBlendingRangesData::Private : public QSharedData
{
public:
    Private();
    Range grayBlendSourceRange;
    Range grayBlendDestinationRange;
    QList<Range> channelSourceRanges;
    QList<Range> channelDestinationRanges;
    QByteArray rawData;
};

QPsdLayerBlendingRangesData::Private::Private()
{}

QPsdLayerBlendingRangesData::QPsdLayerBlendingRangesData()
    : QPsdSection()
    , d(new Private)
{}

QPsdLayerBlendingRangesData::QPsdLayerBlendingRangesData(QIODevice *source)
    : QPsdLayerBlendingRangesData()
{
    // Layer blending ranges data
    // https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/#50577409_21332

    // Length of layer blending ranges data
    auto length = readU32(source);
    if (length > 0)
        d->rawData = source->peek(length);
    EnsureSeek es(source, length);

    // Every range is 4 bytes: 2 black values followed by 2 white values
    auto readRange = [&]() {
        Range range;
        range.blackLow = readU8(source);
        range.blackHigh = readU8(source);
        range.whiteLow = readU8(source);
        range.whiteHigh = readU8(source);
        return range;
    };

    // Composite gray blend source and destination ranges
    if (es.bytesAvailable() >= 8) {
        d->grayBlendSourceRange = readRange();
        d->grayBlendDestinationRange = readRange();
    }

    // Then a source and a destination range per channel
    while (es.bytesAvailable() >= 8) {
        d->channelSourceRanges.append(readRange());
        d->channelDestinationRanges.append(readRange());
    }
}

QPsdLayerBlendingRangesData::QPsdLayerBlendingRangesData(const QPsdLayerBlendingRangesData &other)
    : QPsdSection(other)
    , d(other.d)
{}

QPsdLayerBlendingRangesData &QPsdLayerBlendingRangesData::operator=(const QPsdLayerBlendingRangesData &other)
{
    if (this != &other) {
        QPsdSection::operator=(other);
        d.operator=(other.d);
    }
    return *this;
}

QPsdLayerBlendingRangesData::~QPsdLayerBlendingRangesData() = default;

QPsdLayerBlendingRangesData::Range QPsdLayerBlendingRangesData::grayBlendSourceRange() const
{
    return d->grayBlendSourceRange;
}

QPsdLayerBlendingRangesData::Range QPsdLayerBlendingRangesData::grayBlendDestinationRange() const
{
    return d->grayBlendDestinationRange;
}

QList<QPsdLayerBlendingRangesData::Range> QPsdLayerBlendingRangesData::channelSourceRanges() const
{
    return d->channelSourceRanges;
}

QList<QPsdLayerBlendingRangesData::Range> QPsdLayerBlendingRangesData::channelDestinationRanges() const
{
    return d->channelDestinationRanges;
}

QByteArray QPsdLayerBlendingRangesData::rawData() const
{
    return d->rawData;
}

bool QPsdLayerBlendingRangesData::hasBlendIf() const
{
    // Some writers fill the section with zeros; an all-zero range would
    // hide every pixel, so it is treated as unset like the default one
    auto restricts = [](const Range &range) {
        return !range.isDefault() && range != Range{0, 0, 0, 0};
    };
    if (restricts(d->grayBlendSourceRange) || restricts(d->grayBlendDestinationRange))
        return true;
    for (const auto &range : d->channelSourceRanges) {
        if (restricts(range))
            return true;
    }
    for (const auto &range : d->channelDestinationRanges) {
        if (restricts(range))
            return true;
    }
    return false;
}

QT_END_NAMESPACE
