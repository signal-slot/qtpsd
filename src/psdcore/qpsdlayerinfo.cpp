// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdlayerinfo.h"
#include "qpsdfileheader.h"

QT_BEGIN_NAMESPACE

class QPsdLayerInfo::Private : public QSharedData
{
public:
    Private();
    void parse(QIODevice *source, quint64 length);

    QList<QPsdLayerRecord> records;
    QList<QPsdChannelImageData> channelImageData;
    bool hasMergedAlpha = false;
};

QPsdLayerInfo::Private::Private()
{}

void QPsdLayerInfo::Private::parse(QIODevice *source, quint64 length)
{
    EnsureSeek es(source, length);

    const auto count = readS16(source);
    hasMergedAlpha = (count < 0);

    for (int i = 0; i < std::abs(count); i++) {
        if (source->atEnd()) {
            // truncated file: the layer count claims more records than exist
            break;
        }
        const QPsdLayerRecord record(source);
        if (!record.errorString().isEmpty()) {
            // A corrupt record leaves the stream misaligned: the remaining
            // records and the channel image data cannot be located.
            qWarning("QPsdLayerInfo: layer record %d is corrupt; ignoring the remaining layers", i);
            records.clear();
            return;
        }
        records.append(record);
    }

    bool truncated = false;
    for (const QPsdLayerRecord &record : records) {
        if (!truncated) {
            // Channel lengths come from the file: refuse to decode a record
            // whose channels claim more data than the file still holds.
            quint64 needed = 0;
            for (const auto &channelInfo : record.channelInfo())
                needed += channelInfo.length();
            const qint64 remaining = qMax<qint64>(0, source->size() - source->pos());
            if (needed > quint64(remaining)) {
                qWarning("QPsdLayerInfo: channel image data of layer \"%s\" is truncated (%llu > %lld bytes)",
                         record.name().constData(), needed, remaining);
                truncated = true;
            }
        }
        if (truncated) {
            channelImageData.append(QPsdChannelImageData());
            continue;
        }
        QPsdChannelImageData imageData(record, source);
        channelImageData.append(imageData);
    }
}

QPsdLayerInfo::QPsdLayerInfo()
    : QPsdSection()
    , d(new Private)
{}

QPsdLayerInfo::QPsdLayerInfo(QIODevice *source)
    : QPsdLayerInfo()
{
    // Layer info
    // https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/#50577409_16000

    // Length of the layers info section, rounded up to a multiple of 2. (**PSB** length is 8 bytes.)
    const quint64 length = readLength(source);
    d->parse(source, length);
}

QPsdLayerInfo::QPsdLayerInfo(QIODevice *source, quint32 length)
    : QPsdLayerInfo()
{
    d->parse(source, length);
}

QPsdLayerInfo::QPsdLayerInfo(const QPsdLayerInfo &other)
    : QPsdSection(other)
    , d(other.d)
{}

QPsdLayerInfo &QPsdLayerInfo::operator=(const QPsdLayerInfo &other)
{
    if (this != &other) {
        QPsdSection::operator=(other);
        d.operator=(other.d);
    }
    return *this;
}

QPsdLayerInfo::~QPsdLayerInfo() = default;

QList<QPsdLayerRecord> QPsdLayerInfo::records() const
{
    return d->records;
}

QList<QPsdChannelImageData> QPsdLayerInfo::channelImageData() const
{
    return d->channelImageData;
}

bool QPsdLayerInfo::hasMergedAlpha() const
{
    return d->hasMergedAlpha;
}

void QPsdLayerInfo::setRecords(const QList<QPsdLayerRecord> &records)
{
    d->records = records;
}

void QPsdLayerInfo::setChannelImageData(const QList<QPsdChannelImageData> &channelImageData)
{
    d->channelImageData = channelImageData;
}

void QPsdLayerInfo::setHasMergedAlpha(bool hasMergedAlpha)
{
    d->hasMergedAlpha = hasMergedAlpha;
}

void QPsdLayerInfo::setFileHeader(const QPsdFileHeader &fileHeader)
{
    // Set the file header on all channel image data entries
    for (int i = 0; i < d->channelImageData.size(); ++i) {
        d->channelImageData[i].setHeader(fileHeader);
    }

    // Also update records with their corresponding image data
    for (int i = 0; i < d->records.size() && i < d->channelImageData.size(); ++i) {
        d->records[i].setImageData(d->channelImageData[i]);
    }
}

QT_END_NAMESPACE
