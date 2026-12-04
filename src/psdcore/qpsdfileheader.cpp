// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdfileheader.h"

QT_BEGIN_NAMESPACE

class QPsdFileHeader::Private : public QSharedData
{
public:
    Private();
    quint16 version;
    quint16 channels;
    quint32 height;
    quint32 width;
    quint16 depth;
    ColorMode colorMode;
};

QPsdFileHeader::Private::Private()
    : version(1)
    , channels(0)
    , height(0)
    , width(0)
    , depth(0)
    , colorMode(Bitmap)
{}

QPsdFileHeader::QPsdFileHeader()
    : QPsdSection()
    , d(new Private)
{}

QPsdFileHeader::QPsdFileHeader(QIODevice *source)
    : QPsdFileHeader()
{
    // File Header Section
    // https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/#50577409_19840

    // The header has a fixed size of 26 bytes. Do not read any of it from a
    // file that is shorter: the fields would be garbage.
    constexpr quint64 headerSize = 26;
    if (boundedLength(source, headerSize) < headerSize) {
        source->close();
        setErrorString("File header truncated"_L1);
        return;
    }

    // Signature: always equal to '8BPS' . Do not try to read the file if the signature does not match this value.
    const auto signature = source->read(4);
    if (signature != "8BPS") {
        qWarning() << signature;
        source->close();
        setErrorString("Signature mismatch"_L1);
        return;
    }

    // Version: always equal to 1. Do not try to read the file if the version does not match this value. (**PSB** version is 2.)
    const auto version = readU16(source);
    if (version != 1 && version != 2) {
        qWarning() << version;
        source->close();
        setErrorString("Version error"_L1);
        return;
    }

    // Reserved: must be zero.
    skip(source, 6);

    // The number of channels in the image, including any alpha channels. Supported range is 1 to 56.
    const auto channels = readU16(source);

    // The height of the image in pixels. Supported range is 1 to 30,000.
    // (**PSB** max of 300,000.)
    const auto height = readU32(source);

    // The width of the image in pixels. Supported range is 1 to 30,000
    // (**PSB** max of 300,000.)
    const auto width = readU32(source);

    // Depth: the number of bits per channel. Supported values are 1, 8, 16 and 32.
    const auto depth = readU16(source);

    // The color mode of the file. Supported values are: Bitmap = 0; Grayscale = 1; Indexed = 2; RGB = 3; CMYK = 4; Multichannel = 7; Duotone = 8; Lab = 9.
    const auto colorMode = readU16(source);

    // The values size every buffer that is allocated later on, so a header
    // outside the supported ranges is refused instead of being trusted. The
    // object keeps its defaults (an empty document) in that case.
    const quint32 maxSize = version == 2 ? 300000 : 30000;
    bool valid = true;
    if (channels < 1 || channels > 56) {
        qWarning("QPsdFileHeader: unsupported number of channels %u", uint(channels));
        valid = false;
    }
    if (height < 1 || height > maxSize || width < 1 || width > maxSize) {
        qWarning("QPsdFileHeader: unsupported image size %ux%u", width, height);
        valid = false;
    }
    if (depth != 1 && depth != 8 && depth != 16 && depth != 32) {
        qWarning("QPsdFileHeader: unsupported depth %u", uint(depth));
        valid = false;
    }
    switch (colorMode) {
    case Bitmap:
    case Grayscale:
    case Indexed:
    case RGB:
    case CMYK:
    case Multichannel:
    case Duotone:
    case Lab:
        break;
    default:
        qWarning("QPsdFileHeader: unsupported color mode %u", uint(colorMode));
        valid = false;
    }
    if (!valid) {
        source->close();
        setErrorString("File header invalid"_L1);
        return;
    }

    d->version = version;
    setFileVersion(source, version);
    d->channels = channels;
    d->height = height;
    d->width = width;
    d->depth = depth;
    d->colorMode = static_cast<ColorMode>(colorMode);
}

QPsdFileHeader::QPsdFileHeader(const QPsdFileHeader &other)
    : QPsdSection(other)
    , d(other.d)
{}

QPsdFileHeader &QPsdFileHeader::operator=(const QPsdFileHeader &other)
{
    if (this != &other) {
        QPsdSection::operator=(other);
        d.operator=(other.d);
    }
    return *this;
}

QPsdFileHeader::~QPsdFileHeader() = default;

quint16 QPsdFileHeader::version() const
{
    return d->version;
}

bool QPsdFileHeader::isPsb() const
{
    return d->version == 2;
}

quint16 QPsdFileHeader::channels() const
{
    return d->channels;
}

quint32 QPsdFileHeader::height() const
{
    return d->height;
}

quint32 QPsdFileHeader::width() const
{
    return d->width;
}

quint16 QPsdFileHeader::depth() const
{
    return d->depth;
}

QPsdFileHeader::ColorMode QPsdFileHeader::colorMode() const
{
    return d->colorMode;
}

void QPsdFileHeader::setVersion(quint16 version)
{
    d->version = version;
}

void QPsdFileHeader::setChannels(quint16 channels)
{
    d->channels = channels;
}

void QPsdFileHeader::setHeight(quint32 height)
{
    d->height = height;
}

void QPsdFileHeader::setWidth(quint32 width)
{
    d->width = width;
}

void QPsdFileHeader::setDepth(quint16 depth)
{
    d->depth = depth;
}

void QPsdFileHeader::setColorMode(ColorMode colorMode)
{
    d->colorMode = colorMode;
}

QT_END_NAMESPACE
