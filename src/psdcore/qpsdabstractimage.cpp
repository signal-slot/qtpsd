// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdabstractimage.h"
#include "qpsdfileheader.h"
#include "qpsdchannelimagedata.h"

#include <cmath>
#include <QtEndian>

QT_BEGIN_NAMESPACE

class QPsdAbstractImage::Private : public QSharedData
{
public:
    quint32 width = 0;
    quint32 height = 0;
    quint8 opacity = 0;
    QPsdFileHeader header;
};

QPsdAbstractImage::QPsdAbstractImage()
    : QPsdSection()
    , d(new Private)
{}

QPsdAbstractImage::QPsdAbstractImage(const QPsdAbstractImage &other)
    : QPsdSection(other)
    , d(other.d)
{}

QPsdAbstractImage &QPsdAbstractImage::operator=(const QPsdAbstractImage &other)
{
    if (this != &other) {
        QPsdSection::operator=(other);
        d.operator=(other.d);
    }
    return *this;
}

QPsdAbstractImage::~QPsdAbstractImage() = default;

quint32 QPsdAbstractImage::width() const
{
    return d->width;
}

void QPsdAbstractImage::setWidth(quint32 width)
{
    d->width = width;
}

quint32 QPsdAbstractImage::height() const
{
    return d->height;
}

void QPsdAbstractImage::setHeight(quint32 height)
{
    d->height = height;
}

quint16 QPsdAbstractImage::depth() const
{
    // Return header depth if set (non-zero), otherwise default to 8
    quint16 headerDepth = d->header.depth();
    return headerDepth ? headerDepth : 8;
}

quint8 QPsdAbstractImage::opacity() const
{
    return d->opacity;
}

void QPsdAbstractImage::setOpacity(quint8 opacity)
{
    d->opacity = opacity;
}

QPsdFileHeader QPsdAbstractImage::header() const
{
    return d->header;
}

void QPsdAbstractImage::setHeader(const QPsdFileHeader &header)
{
    d->header = header;
}

QByteArray QPsdAbstractImage::readRLE(QIODevice *source, int height, quint32 *length)
{
    QByteArray ret;
    // Each scan line's byte count is two bytes in PSD and four bytes in PSB.
    const bool psb = isPsb(source);
    QList<qint64> byteCounts;
    for (int y = 0; y < height; y++) {
        if (source->bytesAvailable() < (psb ? 4 : 2))
            return ret; // the row counts are cut short
        byteCounts.append(psb ? qint64(readU32(source, length)) : qint64(readS16(source, length)));
    }
    for (qint64 byteCount : byteCounts) {
        if (byteCount < 0)
            byteCount = 0;
        // A row never extends past the end of the data.
        const qint64 avail = source->bytesAvailable();
        if (byteCount > avail)
            byteCount = avail;
        const qint64 rowEnd = source->pos() + byteCount;
        while (source->pos() < rowEnd) {
            const qint64 left = rowEnd - source->pos();
            const auto size = readS8(source, length);
            if (size == -128) {
                // ignore size == -128 for padding
            } else if (size < 0) {
                if (left < 2)
                    return ret;
                ret.append(-size + 1, readByteArray(source, 1, length).at(0));
            } else {
                if (left < size + 2)
                    return ret; // literal run extends past the row
                ret.append(readByteArray(source, size + 1, length));
            }
        }
        if (source->pos() != rowEnd && !source->seek(rowEnd))
            return ret;
    }
    return ret;
}

QByteArray QPsdAbstractImage::readZip(QIODevice *source, quint32 *length)
{
    quint32 beLength = qToBigEndian(*length);
    QByteArray zipData = readByteArray(source, *length, length);
    zipData.prepend(reinterpret_cast<char *>(&beLength), sizeof(quint32));

    return qUncompress(zipData);
}

QByteArray QPsdAbstractImage::toImage(QPsdFileHeader::ColorMode colorMode) const
{
    QByteArray ret;
    const auto size = width() * height();
    const auto bytesPerChannel = depth() / 8;

    // The channel accessors return bare pointers without a length. Work out how
    // many bytes really back each pointer and hand out zero-padded copies, so a
    // short or missing channel never makes the loops below read past the end.
    QList<QByteArray> padded;
    bool warned = false;
    qsizetype wanted = 0;
    if (qMulOverflow(qsizetype(width()), qsizetype(height()), &wanted)
        || qMulOverflow(wanted, qsizetype(qMax<quint16>(bytesPerChannel, 1)), &wanted)
        || wanted > (qsizetype(1) << 40)) {
        qWarning() << "QPsdAbstractImage::toImage: image size overflows";
        return {};
    }
    auto chan = [&](const unsigned char *p, bool optional = false) -> const unsigned char * {
        if (!p && optional)
            return nullptr;
        const char *cp = reinterpret_cast<const char *>(p);
        QByteArray backing;
        qsizetype avail = 0;
        if (!p) {
            // missing channel: all zeros
        } else if (auto *channels = dynamic_cast<const QPsdChannelImageData *>(this)) {
            for (auto id : { QPsdChannelInfo::Red, QPsdChannelInfo::Green, QPsdChannelInfo::Blue,
                             QPsdChannelInfo::Alpha, QPsdChannelInfo::TransparencyMask }) {
                const QByteArray data = channels->channelData(id);
                if (data.constData() == cp) {
                    avail = data.size();
                    break;
                }
            }
        } else {
            backing = imageData();
            const char *base = backing.constData();
            if (cp >= base && cp <= base + backing.size())
                avail = base + backing.size() - cp;
        }
        QByteArray copy(wanted, '\0');
        if (avail < wanted && !warned) {
            warned = true;
            qWarning() << "QPsdAbstractImage::toImage: channel buffer has" << avail
                       << "bytes, expected" << wanted << "- padding with zeros";
        }
        if (avail > 0)
            memcpy(copy.data(), cp, size_t(qMin(avail, wanted)));
        padded.append(copy);
        return reinterpret_cast<const unsigned char *>(padded.last().constData());
    };

    auto appendNative16 = [&ret](const unsigned char *p) {
        const quint16 v = qFromBigEndian<quint16>(p);
        ret.append(reinterpret_cast<const char *>(&v), 2);
    };

    switch (colorMode) {
    case QPsdFileHeader::Grayscale:
        ret = imageData();
        if (bytesPerChannel == 2) {
            // 16-bit samples are big-endian; convert to native endian
            auto *w16 = reinterpret_cast<uchar *>(ret.data());
            for (qsizetype i = 0; i + 1 < ret.size(); i += 2)
                qToUnaligned(qFromBigEndian<quint16>(w16 + i), w16 + i);
        }
        break;
    case QPsdFileHeader::Bitmap:
    case QPsdFileHeader::Indexed:
        // For bitmap and grayscale, imageData() contains the raw pixel data
        // For indexed, this returns palette indices that need to be converted to RGB using the color table
        // but we should verify it matches the expected size
        ret = imageData();
        break;
    case QPsdFileHeader::RGB: {
        auto pr = chan(r());
        auto pg = chan(g());
        auto pb = chan(b());
        auto pa = chan(a(), true);
        double o = opacity();

        if (bytesPerChannel == 0 || bytesPerChannel == 1) {
            // 8-bit per channel
            for (quint32 i = 0; i < size; i++) {
                ret.append(*pb++);
                ret.append(*pg++);
                ret.append(*pr++);
                if (pa) {
                    ret.append(*pa++ * o / 0xff);
                }
            }
        } else if (bytesPerChannel == 2) {
            // 16-bit per channel: PSD samples are big-endian; emit native endian
            for (quint32 i = 0; i < size; i++) {
                appendNative16(pb);
                pb += 2;
                appendNative16(pg);
                pg += 2;
                appendNative16(pr);
                pr += 2;
                if (pa) {
                    // For 16-bit, we need to scale opacity differently
                    quint16 alpha = qFromBigEndian<quint16>(pa);
                    alpha = static_cast<quint16>(alpha * o / 0xff);
                    ret.append(reinterpret_cast<const char*>(&alpha), 2);
                    pa += 2;
                }
            }
        } else if (bytesPerChannel == 4) {
            // 32-bit per channel (float) - PSD stores floats in big-endian
            for (quint32 i = 0; i < size; i++) {
                // Convert from big-endian to native endianness
                quint32 bVal = qFromBigEndian<quint32>(pb);
                quint32 gVal = qFromBigEndian<quint32>(pg);
                quint32 rVal = qFromBigEndian<quint32>(pr);
                ret.append(reinterpret_cast<const char*>(&bVal), 4);
                pb += 4;
                ret.append(reinterpret_cast<const char*>(&gVal), 4);
                pg += 4;
                ret.append(reinterpret_cast<const char*>(&rVal), 4);
                pr += 4;
                if (pa) {
                    quint32 aVal = qFromBigEndian<quint32>(pa);
                    float alpha;
                    memcpy(&alpha, &aVal, 4);
                    alpha = alpha * static_cast<float>(o / 0xff);
                    ret.append(reinterpret_cast<const char*>(&alpha), 4);
                    pa += 4;
                }
            }
        } else {
            qWarning() << "bytesPerChannel" << bytesPerChannel << "not supported";
        }
        break; }
    case QPsdFileHeader::CMYK: {
        if (bytesPerChannel == 1) {
            auto pc = chan(c(), true);  // Channel 0 = Cyan
            if (pc) {
                auto pm = chan(m());  // Channel 1 = Magenta
                auto py = chan(y());  // Channel 2 = Yellow
                auto pk = chan(k());  // Channel 3 = Black (K)

                const auto size = width() * height();
                for (quint32 i = 0; i < size; i++) {
                    // CMYK order for QImage::Format_CMYK8888
                    ret.append(255 - *pc++);  // C
                    ret.append(255 - *pm++);  // M
                    ret.append(255 - *py++);  // Y
                    ret.append(255 - *pk++);  // K
                }
            } else {
                // Fallback: single-channel data treated as grayscale CMYK
                const auto data = imageData();
                for (quint32 i = 0; i < size; i++) {
                    quint8 value = static_cast<quint8>(data[i]);
                    quint8 cmykValue = value ? 0 : 255;
                    ret.append(cmykValue);  // C
                    ret.append(cmykValue);  // M
                    ret.append(cmykValue);  // Y
                    ret.append(cmykValue);  // K
                }
            }
        } else if (bytesPerChannel == 2) {
            // 16-bit CMYK - convert to 8-bit
            auto pc = chan(c());  // Channel 0 = Cyan
            auto pm = chan(m());  // Channel 1 = Magenta
            auto py = chan(y());  // Channel 2 = Yellow
            auto pk = chan(k());  // Channel 3 = Black (K)

            const auto size = width() * height();
            for (quint32 i = 0; i < size; i++) {
                // Read 16-bit values and convert to 8-bit
                quint16 c16 = qFromBigEndian<quint16>(pc);
                quint16 m16 = qFromBigEndian<quint16>(pm);
                quint16 y16 = qFromBigEndian<quint16>(py);
                quint16 k16 = qFromBigEndian<quint16>(pk);

                // Convert 16-bit to 8-bit by taking high byte
                // PSD stores CMYK inverted, so we need to invert back
                ret.append(255 - (c16 >> 8));  // C
                ret.append(255 - (m16 >> 8));  // M
                ret.append(255 - (y16 >> 8));  // Y
                ret.append(255 - (k16 >> 8));  // K

                pc += 2;
                pm += 2;
                py += 2;
                pk += 2;
            }
        } else {
            qWarning() << "bytesPerChannel" << bytesPerChannel << "not supported";
        }
        break; }
    case QPsdFileHeader::Lab: {
        if (bytesPerChannel == 1) {
            // 8-bit Lab
            auto pL = chan(b());  // Lightness channel
            auto pa = chan(r());     // a channel (green-red)
            auto pb = chan(g());     // b channel (blue-yellow)

            const auto size = width() * height();
            for (quint32 i = 0; i < size; i++) {
                // Convert Lab to RGB
                // L: 0-255 maps to 0-100
                // a,b: 0-255 maps to -128 to +127 (128 is neutral)
                float L = (*pL++) * 100.0f / 255.0f;
                float a = (*pa++) - 128.0f;
                float b = (*pb++) - 128.0f;

                // Lab to XYZ conversion
                float fy = (L + 16.0f) / 116.0f;
                float fx = a / 500.0f + fy;
                float fz = fy - b / 200.0f;

                // Helper function for f^-1
                auto finv = [](float t) -> float {
                    const float delta = 6.0f / 29.0f;
                    if (t > delta) {
                        return t * t * t;
                    } else {
                        return 3.0f * delta * delta * (t - 4.0f / 29.0f);
                    }
                };

                // D65 illuminant
                const float Xn = 0.95047f;
                const float Yn = 1.00000f;
                const float Zn = 1.08883f;

                float X = Xn * finv(fx);
                float Y = Yn * finv(fy);
                float Z = Zn * finv(fz);

                // XYZ to RGB (sRGB matrix)
                float R = 3.2404542f * X - 1.5371385f * Y - 0.4985314f * Z;
                float G = -0.9692660f * X + 1.8760108f * Y + 0.0415560f * Z;
                float B = 0.0556434f * X - 0.2040259f * Y + 1.0572252f * Z;

                // Apply gamma correction and clamp
                auto gammaCorrect = [](float c) -> quint8 {
                    if (c <= 0.0031308f) {
                        c = 12.92f * c;
                    } else {
                        c = 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
                    }
                    c = qBound(0.0f, c, 1.0f);
                    return static_cast<quint8>(c * 255.0f);
                };

                ret.append(gammaCorrect(R));
                ret.append(gammaCorrect(G));
                ret.append(gammaCorrect(B));
            }
        } else if (bytesPerChannel == 2) {
            // 16-bit Lab
            auto pL = chan(gray());  // Lightness channel
            auto pa = chan(r());     // a channel
            auto pb = chan(g());     // b channel

            const auto size = width() * height();
            for (quint32 i = 0; i < size; i++) {
                // Read 16-bit values
                quint16 L16 = qFromBigEndian<quint16>(pL);
                quint16 a16 = qFromBigEndian<quint16>(pa);
                quint16 b16 = qFromBigEndian<quint16>(pb);

                // Convert to 8-bit for now (can be improved later)
                quint8 L8 = L16 >> 8;
                quint8 a8 = a16 >> 8;
                quint8 b8 = b16 >> 8;

                // Convert Lab to RGB using same logic as 8-bit
                float L = L8 * 100.0f / 255.0f;
                float a = a8 - 128.0f;
                float b = b8 - 128.0f;

                // Lab to XYZ conversion
                float fy = (L + 16.0f) / 116.0f;
                float fx = a / 500.0f + fy;
                float fz = fy - b / 200.0f;

                // Helper function for f^-1
                auto finv = [](float t) -> float {
                    const float delta = 6.0f / 29.0f;
                    if (t > delta) {
                        return t * t * t;
                    } else {
                        return 3.0f * delta * delta * (t - 4.0f / 29.0f);
                    }
                };

                // D65 illuminant
                const float Xn = 0.95047f;
                const float Yn = 1.00000f;
                const float Zn = 1.08883f;

                float X = Xn * finv(fx);
                float Y = Yn * finv(fy);
                float Z = Zn * finv(fz);

                // XYZ to RGB (sRGB matrix)
                float R = 3.2404542f * X - 1.5371385f * Y - 0.4985314f * Z;
                float G = -0.9692660f * X + 1.8760108f * Y + 0.0415560f * Z;
                float B = 0.0556434f * X - 0.2040259f * Y + 1.0572252f * Z;

                // Apply gamma correction and clamp
                auto gammaCorrect = [](float c) -> quint8 {
                    if (c <= 0.0031308f) {
                        c = 12.92f * c;
                    } else {
                        c = 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
                    }
                    c = qBound(0.0f, c, 1.0f);
                    return static_cast<quint8>(c * 255.0f);
                };

                ret.append(gammaCorrect(R));
                ret.append(gammaCorrect(G));
                ret.append(gammaCorrect(B));

                pL += 2;
                pa += 2;
                pb += 2;
            }
        } else {
            qWarning() << "bytesPerChannel" << bytesPerChannel << "not supported for Lab color mode";
        }
        break; }
    case QPsdFileHeader::Multichannel: {
        // Multichannel mode - convert first channel to grayscale
        // This mode is typically used for spot colors in printing
        if (bytesPerChannel == 1) {
            // 8-bit multichannel
            auto pChan0 = chan(gray());  // Use first channel
            const auto size = width() * height();
            for (quint32 i = 0; i < size; i++) {
                ret.append(*pChan0++);
            }
        } else if (bytesPerChannel == 2) {
            // 16-bit multichannel - convert to 8-bit
            auto pChan0 = chan(gray());  // Use first channel
            const auto size = width() * height();
            for (quint32 i = 0; i < size; i++) {
                quint16 val16 = qFromBigEndian<quint16>(pChan0);
                ret.append(val16 >> 8);  // Take high byte
                pChan0 += 2;
            }
        } else {
            qWarning() << "bytesPerChannel" << bytesPerChannel << "not supported for Multichannel mode";
        }
        break; }
    case QPsdFileHeader::Duotone: {
        // Duotone mode - treat as grayscale for display
        // The actual duotone colors are stored in the color mode data section
        if (bytesPerChannel == 1) {
            // 8-bit duotone
            auto pGray = chan(gray());
            const auto size = width() * height();
            for (quint32 i = 0; i < size; i++) {
                ret.append(*pGray++);
            }
        } else if (bytesPerChannel == 2) {
            // 16-bit duotone - convert to 8-bit
            auto pGray = chan(gray());
            const auto size = width() * height();
            for (quint32 i = 0; i < size; i++) {
                quint16 val16 = qFromBigEndian<quint16>(pGray);
                ret.append(val16 >> 8);  // Take high byte
                pGray += 2;
            }
        } else {
            qWarning() << "bytesPerChannel" << bytesPerChannel << "not supported for Duotone mode";
        }
        break; }
    default:
        qFatal("Color mode %d not supported", colorMode);
    }
    return ret;
}

QT_END_NAMESPACE
