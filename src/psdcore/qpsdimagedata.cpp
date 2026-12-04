// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdimagedata.h"
#include "qpsdfileheader.h"

QT_BEGIN_NAMESPACE

class QPsdImageData::Private : public QSharedData
{
public:
    QByteArray imageData;
    quint16 compression = 0;
#ifdef QT_PSD_RAW_ROUND_TRIP
    QByteArray rawImageBytes;
#endif
};

QPsdImageData::QPsdImageData()
    : QPsdAbstractImage()
    , d(new Private)
{}

QPsdImageData::QPsdImageData(const QPsdFileHeader &header, QIODevice *source)
    : QPsdImageData()
{
    setHeader(header);
    setWidth(header.width());
    setHeight(header.height());
    // Image Data is the composite image - no layer opacity should be applied
    setOpacity(255);

    // Image Data Section
    // https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/#50577409_89817
    // Image Data is the last section, but some writers leave bytes after it
    // (e.g. PSB files embedded in smart objects, padded to a fixed size).
    // Unconsumed bytes are simply ignored.
    quint32 length = quint32(qMin<qint64>(source->bytesAvailable(), 0xffffffff));

#ifdef QT_PSD_RAW_ROUND_TRIP
    // Save raw image data section (compression u16 + compressed data) for lossless round-trip
    {
        const qint64 imgStart = source->pos();
        d->rawImageBytes = source->read(length);
        source->seek(imgStart);
    }
#endif

    // Compression method:
    // 0 = Raw image data
    // 1 = RLE compressed the image data starts with the byte counts for all the scan lines (rows * channels), with each count stored as a two-byte value. The RLE compressed data follows, with each scan line compressed separately. The RLE compression is the same compression algorithm used by the Macintosh ROM routine PackBits , and the TIFF standard.
    // 2 = ZIP without prediction
    // 3 = ZIP with prediction.
    if (length < 2)
        return;
    const quint16 compressionValue = readU16(source, &length);
    if (compressionValue > ZipWithPrediction) {
        qWarning("QPsdImageData: unsupported compression %u - image data treated as empty", compressionValue);
        return;
    }
    const Compression compression = static_cast<Compression>(compressionValue);
    d->compression = compressionValue;
    // The color data.
    switch (compression) {
    case RawData:
        d->imageData = source->readAll();
        length = 0;
        break;
    case RLE:
        d->imageData = readRLE(source, header.height() * header.channels(), &length);
        break;
    case ZipWithPrediction:
    case ZipWithoutPrediction:
        d->imageData = readZip(source, &length);
        break;
    }

    // Truncated files (e.g. psd-tools/blend-modes/group-divider-blend-mode.psd
    // stores 1606 of the 40000 raw bytes its header promises) would make the
    // channel pointers r()/g()/b()/a() run past the buffer. Zero-fill the
    // missing samples so decoding stays in bounds. Header values come from the
    // file, so guard against overflow and absurd sizes (PSB allows up to
    // 300000 pixels per side, at most 56 channels) before allocating.
    if (header.depth() >= 8) {
        const qsizetype maxDim = 300000;
        if (header.width() <= 0 || header.height() <= 0 || header.channels() <= 0
            || header.width() > maxDim || header.height() > maxDim || header.channels() > 56)
            return;
        qsizetype expected = 0;
        if (qMulOverflow(qsizetype(header.width()), qsizetype(header.height()), &expected)
            || qMulOverflow(expected, qsizetype(header.channels()), &expected)
            || qMulOverflow(expected, qsizetype(header.depth() / 8), &expected))
            return;
        if (d->imageData.size() < expected && expected <= (qsizetype(1) << 31))
            d->imageData.resize(expected, '\0');
    }
}

QPsdImageData::QPsdImageData(const QPsdImageData &other)
    : QPsdAbstractImage(other)
    , d(other.d)
{}

QPsdImageData &QPsdImageData::operator=(const QPsdImageData &other)
{
    if (this != &other) {
        QPsdAbstractImage::operator=(other);
        d.operator=(other.d);
    }
    return *this;
}

QPsdImageData::~QPsdImageData() = default;

QByteArray QPsdImageData::imageData() const
{
    return d->imageData;
}

void QPsdImageData::setImageData(const QByteArray &imageData)
{
    d->imageData = imageData;
}

quint16 QPsdImageData::compression() const
{
    return d->compression;
}

#ifdef QT_PSD_RAW_ROUND_TRIP
QByteArray QPsdImageData::rawImageBytes() const
{
    return d->rawImageBytes;
}

void QPsdImageData::setRawImageBytes(const QByteArray &data)
{
    d->rawImageBytes = data;
}
#endif

const unsigned char *QPsdImageData::gray() const
{
    return reinterpret_cast<const unsigned char *>(d->imageData.constData());
}

const unsigned char *QPsdImageData::r() const
{
    return gray();
}

const unsigned char *QPsdImageData::g() const
{
    return r() + width() * height() * depth() / 8;
}

const unsigned char *QPsdImageData::b() const
{
    return g() + width() * height() * depth() / 8;
}

const unsigned char *QPsdImageData::c() const
{
    return gray();
}

const unsigned char *QPsdImageData::m() const
{
    return c() + width() * height() * depth() / 8;
}

const unsigned char *QPsdImageData::y() const
{
    return m() + width() * height() * depth() / 8;
}

const unsigned char *QPsdImageData::k() const
{
    return y() + width() * height() * depth() / 8;
}

const unsigned char *QPsdImageData::a() const
{
    if (!hasAlpha())
        return nullptr;

    const auto channelSize = width() * height() * depth() / 8;
    switch (header().colorMode()) {
    case QPsdFileHeader::RGB:
        // Alpha comes after R, G, B
        return b() + channelSize;
    case QPsdFileHeader::CMYK:
        // Alpha comes after C, M, Y, K
        return k() + channelSize;
    default:
        return nullptr;
    }
}

bool QPsdImageData::hasAlpha() const
{
    const auto channels = header().channels();
    switch (header().colorMode()) {
    case QPsdFileHeader::RGB:
        return channels > 3;
    case QPsdFileHeader::CMYK:
        return channels > 4;
    case QPsdFileHeader::Grayscale:
        return channels > 1;
    default:
        return false;
    }
}

QT_END_NAMESPACE
