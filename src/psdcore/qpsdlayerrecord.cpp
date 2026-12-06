// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdlayerrecord.h"
#include "qpsdadditionallayerinformation.h"

QT_BEGIN_NAMESPACE

class QPsdLayerRecord::Private : public QSharedData
{
public:
    Private();
    QRect rect;
    QList<QPsdChannelInfo> channelInfo;
    QPsdBlend::Mode blendMode;
    quint8 opacity;
    Clipping clipping;
    quint8 flags;
    QPsdLayerMaskAdjustmentLayerData layerMaskAdjustmentLayerData;
    QPsdLayerBlendingRangesData layerBlendingRangesData;
    QByteArray name;
    QHash<QByteArray, QVariant> additionalLayerInformation;
    QList<QByteArray> aliKeyOrder;
    QPsdChannelImageData imageData;
};

QPsdLayerRecord::Private::Private()
    : blendMode(QPsdBlend::Normal)
    , opacity(0)
    , clipping(Base)
    , flags(0)
{}

QPsdLayerRecord::QPsdLayerRecord()
    : QPsdSection()
    , d(new Private)
{}

QPsdLayerRecord::QPsdLayerRecord(QIODevice *source)
    : QPsdLayerRecord()
{
    // Layer records
    // https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/#50577409_13084

    // Every length and count below comes from the file. A record that does
    // not fit in the bytes left in the device is reported through
    // errorString(); QPsdLayerInfo stops reading records when it sees one.

    // Rectangle (16) + number of channels (2)
    if (boundedLength(source, 18) < 18) {
        setErrorString("Layer record truncated"_L1);
        return;
    }

    // Rectangle containing the contents of the layer. Specified as top, left, bottom, right coordinates
    {
        const bool psb = isPsb(source);
        const qint64 top = readS32(source);
        const qint64 left = readS32(source);
        const qint64 bottom = readS32(source);
        const qint64 right = readS32(source);
        // The header limits a document to 30000 (PSB: 300000) pixels per side. An inverted
        // or larger rectangle is damaged: treat the layer as empty. Some writers store an
        // empty layer as bottom == top - 1 (or right == left - 1); that becomes an empty rectangle at the same position.
        const qint64 maxSize = psb ? 300000 : 30000;
        if (right - left < -1 || bottom - top < -1 || right - left > maxSize || bottom - top > maxSize) {
            qWarning("QPsdLayerRecord: invalid layer rectangle %lld %lld %lld %lld, treated as empty",
                     top, left, bottom, right);
            d->rect = QRect();
        } else {
            // An off-by-one inverted rectangle would give width() or height() of -1.
            d->rect = QRect(QPoint(int(left), int(top)),
                            QSize(int(qMax<qint64>(right - left, 0)), int(qMax<qint64>(bottom - top, 0))));
        }
    }

    // Number of channels in the layer
    const auto channels = readU16(source);

    // Channel information: 2 bytes for the id and 4 (**PSB** 8) for the length each.
    const quint64 channelInfoSize = quint64(channels) * (isPsb(source) ? 10 : 6);
    if (boundedLength(source, channelInfoSize) < channelInfoSize) {
        qWarning("QPsdLayerRecord: %u channels do not fit in the data left", uint(channels));
        setErrorString("Layer record truncated"_L1);
        return;
    }
    for (int i = 0; i < channels; i++) {
        d->channelInfo.append(QPsdChannelInfo(source));
    }

    // Blend mode signature (4) + key (4) + opacity, clipping, flags, filler (4) + extra data length (4)
    if (boundedLength(source, 16) < 16) {
        setErrorString("Layer record truncated"_L1);
        return;
    }

    // Blend mode signature: '8BIM'
    const auto signature = source->read(4);
    if (signature != "8BIM") {
        qWarning() << signature;
        setErrorString("Signature mismatch"_L1);
        return;
    }

    // Blend mode key:
    d->blendMode = QPsdBlend::from(readByteArray(source, 4));

    // Opacity. 0 = transparent ... 255 = opaque
    d->opacity = readU8(source);

    // Clipping: 0 = base, 1 = non-base
    d->clipping = static_cast<Clipping>(readU8(source));

    // Flags:
    // bit 0 = transparency protected;
    // bit 1 = visible;
    // bit 2 = obsolete;
    // bit 3 = 1 for Photoshop 5.0 and later, tells if bit 4 has useful information;
    // bit 4 = pixel data irrelevant to appearance of document
    d->flags = readU8(source);

    // Filler (zero)
    skip(source, 1);

    // Length of the extra data field ( = the total length of the next five fields).
    const auto length = readU32(source);
    if (boundedLength(source, length) < length) {
        qWarning("QPsdLayerRecord: extra data length %u exceeds the %llu bytes left",
                 length, boundedLength(source, length));
        setErrorString("Layer record truncated"_L1);
        return;
    }
    EnsureSeek es(source, length);

    // Layer mask data: See See Layer mask / adjustment layer data for structure. Can be 40 bytes, 24 bytes, or 4 bytes if no layer mask.
    d->layerMaskAdjustmentLayerData = QPsdLayerMaskAdjustmentLayerData(source);

    // Layer blending ranges: See See Layer blending ranges data.
    d->layerBlendingRangesData = QPsdLayerBlendingRangesData(source);

    // Layer name: Pascal string, padded to a multiple of 4 bytes.
    d->name = readPascalString(source, 4);

    // Additional layer information blocks fill the rest of the extra data.
    // A block is at least 12 bytes (signature, key, length), so a block with
    // empty data (e.g. 'nvrt') may end exactly at the end of the record.
    // Fewer than 12 remaining bytes, or anything that does not start with a
    // block signature, is alignment padding and ends the loop; EnsureSeek
    // then moves to the end of the record.
    while (es.bytesAvailable() >= 12) {
        const QByteArray signature = source->peek(4);
        if (signature != "8BIM" && signature != "8B64")
            break;
        const qint64 before = source->pos();
        QPsdAdditionalLayerInformation ali(source);
        if (source->pos() <= before)
            break;
        d->additionalLayerInformation.insert(ali.key(), ali.data());
        d->aliKeyOrder.append(ali.key());
    }
}

QPsdLayerRecord::QPsdLayerRecord(const QPsdLayerRecord &other)
    : QPsdSection(other)
    , d(other.d)
{}

QPsdLayerRecord &QPsdLayerRecord::operator=(const QPsdLayerRecord &other)
{
    if (this != &other) {
        QPsdSection::operator=(other);
        d.operator=(other.d);
    }
    return *this;
}

QPsdLayerRecord::~QPsdLayerRecord() = default;

QRect QPsdLayerRecord::rect() const
{
    return d->rect;
}

QList<QPsdChannelInfo> QPsdLayerRecord::channelInfo() const
{
    return d->channelInfo;
}

QPsdBlend::Mode QPsdLayerRecord::blendMode() const
{
    return d->blendMode;
}

quint8 QPsdLayerRecord::opacity() const
{
    return d->opacity;
}

QPsdLayerRecord::Clipping QPsdLayerRecord::clipping() const
{
    return d->clipping;
}

bool QPsdLayerRecord::isTransparencyProtected() const
{
    return d->flags & 0x01;
}

bool QPsdLayerRecord::isVisible() const
{
    return d->flags & 0x02;
}

bool QPsdLayerRecord::hasPixelDataIrrelevantToAppearanceDocument() const
{
    return d->flags & 0x08;
}

bool QPsdLayerRecord::isPixelDataIrrelevantToAppearanceDocument() const
{
    return d->flags & 0x10;
}

quint8 QPsdLayerRecord::flags() const
{
    return d->flags;
}

QPsdLayerMaskAdjustmentLayerData QPsdLayerRecord::layerMaskAdjustmentLayerData() const
{
    return d->layerMaskAdjustmentLayerData;
}

QPsdLayerBlendingRangesData QPsdLayerRecord::layerBlendingRangesData() const
{
    return d->layerBlendingRangesData;
}

QByteArray QPsdLayerRecord::name() const
{
    return d->name;
}

QHash<QByteArray, QVariant> QPsdLayerRecord::additionalLayerInformation() const
{
    return d->additionalLayerInformation;
}

QList<QByteArray> QPsdLayerRecord::aliKeyOrder() const
{
    return d->aliKeyOrder;
}

QPsdChannelImageData QPsdLayerRecord::imageData() const
{
    return d->imageData;
}

void QPsdLayerRecord::setImageData(const QPsdChannelImageData &imageData)
{
    d->imageData = imageData;
}

void QPsdLayerRecord::setRect(const QRect &rect)
{
    d->rect = rect;
}

void QPsdLayerRecord::setChannelInfo(const QList<QPsdChannelInfo> &channelInfo)
{
    d->channelInfo = channelInfo;
}

void QPsdLayerRecord::setBlendMode(QPsdBlend::Mode blendMode)
{
    d->blendMode = blendMode;
}

void QPsdLayerRecord::setOpacity(quint8 opacity)
{
    d->opacity = opacity;
}

void QPsdLayerRecord::setClipping(Clipping clipping)
{
    d->clipping = clipping;
}

void QPsdLayerRecord::setFlags(quint8 flags)
{
    d->flags = flags;
}

void QPsdLayerRecord::setName(const QByteArray &name)
{
    d->name = name;
}

void QPsdLayerRecord::setAdditionalLayerInformation(const QHash<QByteArray, QVariant> &info)
{
    d->additionalLayerInformation = info;
}

void QPsdLayerRecord::setLayerMaskAdjustmentLayerData(const QPsdLayerMaskAdjustmentLayerData &data)
{
    d->layerMaskAdjustmentLayerData = data;
}

void QPsdLayerRecord::setLayerBlendingRangesData(const QPsdLayerBlendingRangesData &data)
{
    d->layerBlendingRangesData = data;
}

QT_END_NAMESPACE
