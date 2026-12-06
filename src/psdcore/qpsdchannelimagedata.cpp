// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdchannelimagedata.h"
#include "qpsdlayerrecord.h"

#include <QtCore/QtEndian>

QT_BEGIN_NAMESPACE

class QPsdChannelImageData::Private : public QSharedData
{
public:
    Private();
    QHash<QPsdChannelInfo::ChannelID, QByteArray> imageData;
    QHash<QPsdChannelInfo::ChannelID, QPsdAbstractImage::Compression> channelCompression;
#ifdef QT_PSD_RAW_ROUND_TRIP
    QHash<QPsdChannelInfo::ChannelID, QByteArray> rawChannelBytes;
#endif

    const unsigned char *data(QPsdChannelInfo::ChannelID channelID) const {
        if (!imageData.contains(channelID))
            return nullptr;
        return reinterpret_cast<const unsigned char *>(imageData.value(channelID).constData());
    }

};

QPsdChannelImageData::Private::Private()
{}

// Undo the "ZIP with prediction" filter. The sample size is derived from the data size because
// the file header (and with it the bit depth) is not known while parsing layer records.
static QByteArray undoZipPrediction(const QByteArray &input, int width, int height)
{
    if (width <= 0 || height <= 0 || input.isEmpty() || input.size() % height != 0)
        return input;
    const qsizetype rowBytes = input.size() / height;
    if (rowBytes % width != 0)
        return input;
    const qsizetype bytesPerSample = rowBytes / width;
    if (bytesPerSample != 1 && bytesPerSample != 2 && bytesPerSample != 4)
        return input;

    QByteArray output(input.size(), Qt::Uninitialized);
    for (qsizetype y = 0; y < height; ++y) {
        const auto *src = reinterpret_cast<const uchar *>(input.constData()) + y * rowBytes;
        auto *dst = reinterpret_cast<uchar *>(output.data()) + y * rowBytes;
        switch (bytesPerSample) {
        case 1: {
            uchar acc = 0;
            for (int x = 0; x < width; ++x) {
                acc += src[x];
                dst[x] = acc;
            }
            break; }
        case 2: {
            quint16 acc = 0;
            for (int x = 0; x < width; ++x) {
                acc += qFromBigEndian<quint16>(src + x * 2);
                qToBigEndian<quint16>(acc, dst + x * 2);
            }
            break; }
        case 4: {
            // Byte-wise running sum over the row, which holds four byte planes (MSB first).
            QByteArray sums(rowBytes, Qt::Uninitialized);
            auto *sum = reinterpret_cast<uchar *>(sums.data());
            uchar acc = 0;
            for (qsizetype i = 0; i < rowBytes; ++i) {
                acc += src[i];
                sum[i] = acc;
            }
            for (qsizetype x = 0; x < width; ++x) {
                for (int k = 0; k < 4; ++k)
                    dst[x * 4 + k] = sum[k * width + x];
            }
            break; }
        }
    }
    return output;
}

QPsdChannelImageData::QPsdChannelImageData()
    : QPsdAbstractImage()
    , d(new Private)
{}

QPsdChannelImageData::QPsdChannelImageData(const QPsdLayerRecord &record, QIODevice *source)
    : QPsdChannelImageData()
{
    setWidth(record.rect().width());
    setHeight(record.rect().height());
    setOpacity(record.opacity());

    // Channel image data
    // https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/#50577409_26431

    for (const auto &channelInfo : record.channelInfo()) {
        auto id = channelInfo.id();
        // The length comes from the file: never trust it beyond what the device has left.
        const qint64 remaining = qMax<qint64>(source->size() - source->pos(), 0);
        quint32 length = quint32(qMin<quint64>(quint64(channelInfo.length()), quint64(qMin<qint64>(remaining, 0xffffffff))));
        // Unconsumed or trailing bytes are fine: EnsureSeek moves to the end of the section.
        EnsureSeek es(source, length);

        if (id < -3 || id > 3) {
            qWarning() << record.name() << record.blendMode() << id << length << "not supported";
        }

#ifdef QT_PSD_RAW_ROUND_TRIP
        // Save raw compressed bytes (compression u16 + compressed data) for lossless round-trip
        {
            const qint64 channelStart = source->pos();
            d->rawChannelBytes.insert(id, source->read(length));
            source->seek(channelStart);
        }
#endif

        // Compression. 0 = Raw Data, 1 = RLE compressed, 2 = ZIP without prediction, 3 = ZIP with prediction.
        if (length < 2)
            continue;
        const quint16 compressionValue = readU16(source, &length);
        if (compressionValue > ZipWithPrediction) {
            qWarning() << record.name() << id << "unsupported compression" << compressionValue << "- channel treated as empty";
            d->channelCompression.insert(id, RawData);
            d->imageData.insert(id, QByteArray());
            continue;
        }
        const Compression compression = static_cast<Compression>(compressionValue);
        d->channelCompression.insert(id, compression);

        if (es.bytesAvailable() <= 0)
            continue;

        // Image data.
        switch (compression) {
        case RawData:
            // If the compression code is 0, the image data is just the raw image data,
            // whose size is calculated as (LayerBottom-LayerTop)* (LayerRight-LayerLeft)
            // (from the first field in See Layer records).
            d->imageData.insert(id, readByteArray(source, length, &length));
            break;
        case RLE: {
            // If the compression code is 1,
            // the image data starts with the byte counts for all the scan lines in the channel
            // (LayerBottom-LayerTop) , with each count stored as a two-byte value.
            // (**PSB** each count stored as a four-byte value.)
            // The RLE compressed data follows, with each scan line compressed separately.
            // The RLE compression is the same compression algorithm used by the Macintosh
            // ROM routine PackBits, and the TIFF standard.
            auto height = record.rect().height();
            if (id == QPsdChannelInfo::UserSuppliedLayerMask) {
                height = record.layerMaskAdjustmentLayerData().rect().height();
            } else if (id == QPsdChannelInfo::RealUserSuppliedLayerMask) {
                height = record.layerMaskAdjustmentLayerData().realUserMaskRect().height();
            }

            d->imageData.insert(id, readRLE(source, height, &length));
            break; }
        case ZipWithPrediction:
        case ZipWithoutPrediction: {
            QByteArray decoded = readZip(source, &length);
            if (compression == ZipWithPrediction) {
                QRect rect = record.rect();
                if (id == QPsdChannelInfo::UserSuppliedLayerMask)
                    rect = record.layerMaskAdjustmentLayerData().rect();
                else if (id == QPsdChannelInfo::RealUserSuppliedLayerMask)
                    rect = record.layerMaskAdjustmentLayerData().realUserMaskRect();
                decoded = undoZipPrediction(decoded, rect.width(), rect.height());
            }
            d->imageData.insert(id, decoded);
            break; }
        }
        // If the layer's size, and therefore the data, is odd, a pad byte will be inserted at the end of the row.
        // If the layer is an adjustment layer, the channel data is undefined (probably all white.)
    }
}

QPsdChannelImageData::QPsdChannelImageData(const QPsdChannelImageData &other)
    : QPsdAbstractImage(other)
    , d(other.d)
{}

QPsdChannelImageData &QPsdChannelImageData::operator=(const QPsdChannelImageData &other)
{
    if (this != &other) {
        QPsdAbstractImage::operator=(other);
        d.operator=(other.d);
    }
    return *this;
}

QPsdChannelImageData::~QPsdChannelImageData() = default;

QByteArray QPsdChannelImageData::imageData() const
{
    return d->imageData.value(QPsdChannelInfo::Red);
}

QByteArray QPsdChannelImageData::transparencyMaskData() const
{
    return d->imageData.contains(QPsdChannelInfo::TransparencyMask) ? d->imageData.value(QPsdChannelInfo::TransparencyMask) : QByteArray();
}

QByteArray QPsdChannelImageData::userSuppliedLayerMask() const
{
    return d->imageData.contains(QPsdChannelInfo::UserSuppliedLayerMask) ? d->imageData.value(QPsdChannelInfo::UserSuppliedLayerMask) : QByteArray();
}

QByteArray QPsdChannelImageData::channelData(QPsdChannelInfo::ChannelID channelId) const
{
    return d->imageData.value(channelId);
}

void QPsdChannelImageData::setChannelData(QPsdChannelInfo::ChannelID channelId, const QByteArray &data)
{
    d->imageData.insert(channelId, data);
}

QPsdChannelImageData::Compression QPsdChannelImageData::channelCompression(QPsdChannelInfo::ChannelID channelId) const
{
    return d->channelCompression.value(channelId, RawData);
}

void QPsdChannelImageData::setChannelCompression(QPsdChannelInfo::ChannelID channelId, Compression compression)
{
    d->channelCompression.insert(channelId, compression);
}

#ifdef QT_PSD_RAW_ROUND_TRIP
QByteArray QPsdChannelImageData::rawChannelBytes(QPsdChannelInfo::ChannelID channelId) const
{
    return d->rawChannelBytes.value(channelId);
}

void QPsdChannelImageData::setRawChannelBytes(QPsdChannelInfo::ChannelID channelId, const QByteArray &data)
{
    d->rawChannelBytes.insert(channelId, data);
}
#endif

const unsigned char *QPsdChannelImageData::gray() const
{
    return r();
}

const unsigned char *QPsdChannelImageData::r() const
{
    return d->data(QPsdChannelInfo::Red);
}

const unsigned char *QPsdChannelImageData::g() const
{
    return d->data(QPsdChannelInfo::Green);
}

const unsigned char *QPsdChannelImageData::b() const
{
    return d->data(QPsdChannelInfo::Blue);
}

const unsigned char *QPsdChannelImageData::a() const
{
    // Check for transparency mask first (channel -1), then alpha channel (channel 3)
    const unsigned char *alpha = d->data(QPsdChannelInfo::TransparencyMask);
    if (!alpha) {
        alpha = d->data(QPsdChannelInfo::Alpha);
    }
    return alpha;
}

const unsigned char *QPsdChannelImageData::c() const
{
    return d->data(QPsdChannelInfo::Red);    // Channel 0 = Cyan in CMYK
}

const unsigned char *QPsdChannelImageData::m() const
{
    return d->data(QPsdChannelInfo::Green);  // Channel 1 = Magenta in CMYK
}

const unsigned char *QPsdChannelImageData::y() const
{
    return d->data(QPsdChannelInfo::Blue);   // Channel 2 = Yellow in CMYK
}

const unsigned char *QPsdChannelImageData::k() const
{
    return d->data(QPsdChannelInfo::Alpha);  // Channel 3 = Key (Black) in CMYK
}

QT_END_NAMESPACE
