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
    // The length comes from the file: never go beyond the bytes that are left.
    const quint64 available = boundedLength(source, length);
    if (available < length) {
        qWarning("QPsdLayerInfo: length %llu exceeds the %llu bytes left", length, available);
        length = available;
    }
    EnsureSeek es(source, length);

    // Layer count (2). An empty layer info has no count at all.
    if (length < 2) {
        if (length > 0)
            qWarning("QPsdLayerInfo: truncated before the layer count");
        return;
    }

    const auto count = readS16(source);
    hasMergedAlpha = (count < 0);

    // The count is only a claim: stop at the first record that does not fit.
    for (int i = 0; i < std::abs(count); i++) {
        if (es.bytesAvailable() <= 0) {
            qWarning("QPsdLayerInfo: only %d of %d layer records present", i, std::abs(count));
            break;
        }
        const QPsdLayerRecord record(source);
        if (record.hasError()) {
            qWarning("QPsdLayerInfo: layer record %d of %d is broken (%ls); dropping it and the rest",
                     i, std::abs(count), qUtf16Printable(record.errorString()));
            break;
        }
        records.append(record);
    }

    // Channel image data follows in record order. Once the data of a record
    // is missing or its lengths make no sense, that record and all later
    // ones get empty image data so that both lists keep the same size.
    // The image data starts after the last record, so it cannot be located
    // when records are missing.
    bool broken = records.size() < std::abs(count);
    if (broken && !records.isEmpty())
        qWarning("QPsdLayerInfo: channel image data not read, layer records are missing");
    for (const QPsdLayerRecord &record : records) {
        if (!broken) {
            quint64 total = 0;
            const auto channelInfo = record.channelInfo();
            for (const auto &info : channelInfo) {
                // Every channel starts with a 2 byte compression method.
                if (info.length() < 2)
                    broken = true;
                total += info.length();
            }
            const qint64 left = es.bytesAvailable();
            if (!broken && (left < 0 || total > quint64(left)))
                broken = true;
            if (broken) {
                qWarning("QPsdLayerInfo: channel image data of layer %lld of %lld is truncated or invalid",
                         qlonglong(channelImageData.size()), qlonglong(records.size()));
            }
        }
        if (broken) {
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
    const quint64 lengthSize = isPsb(source) ? 8 : 4;
    if (boundedLength(source, lengthSize) < lengthSize) {
        setErrorString("Layer info truncated"_L1);
        return;
    }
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
