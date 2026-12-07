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
            if (source->atEnd() || (length && *length == 0))
                return ret;
            const qint64 left = rowEnd - source->pos();
            const auto size = readS8(source, length);
            if (size == -128) {
                // ignore size == -128 for padding
            } else if (size < 0) {
                if (left < 2)
                    return ret;
                const QByteArray b = readByteArray(source, 1, length);
                if (b.isEmpty())
                    return ret;
                ret.append(-size + 1, b.at(0));
            } else {
                if (left < size + 2)
                    return ret; // literal run extends past the row
                const QByteArray b = readByteArray(source, size + 1, length);
                if (b.isEmpty())
                    return ret;
                ret.append(b);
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
                    // missing bytes count as zero
                    quint8 value = i < quint32(data.size()) ? static_cast<quint8>(data[i]) : 0;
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
        // Channels 0, 1, 2 are L, a, b. Output is sRGB.
        auto labToSrgb8 = [](double L, double a, double b, QByteArray &rgb) {
            const double fy = (L + 16.0) / 116.0;
            const double fx = fy + a / 500.0;
            const double fz = fy - b / 200.0;
            constexpr double eps = 216.0 / 24389.0;
            constexpr double kappa = 24389.0 / 27.0;
            const double fx3 = fx * fx * fx;
            const double fz3 = fz * fz * fz;
            const double xr = fx3 > eps ? fx3 : (116.0 * fx - 16.0) / kappa;
            const double yr = L > kappa * eps ? fy * fy * fy : L / kappa;
            const double zr = fz3 > eps ? fz3 : (116.0 * fz - 16.0) / kappa;
            const double X = xr * 0.96422;
            const double Y = yr;
            const double Z = zr * 0.82521;
            const double lin[3] = {
                3.1338561 * X - 1.6168667 * Y - 0.4906146 * Z,
                -0.9787684 * X + 1.9161415 * Y + 0.0334540 * Z,
                0.0719453 * X - 0.2289914 * Y + 1.4052427 * Z
            };
            for (double c : lin) {
                c = qBound(0.0, c, 1.0);
                c = c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
                rgb.append(static_cast<char>(static_cast<quint8>(qBound(0.0, c, 1.0) * 255.0)));
            }
        };
        if (bytesPerChannel == 1) {
            auto pL = chan(r());
            auto pa = chan(g());
            auto pb = chan(b());
            for (quint32 i = 0; i < size; i++) {
                labToSrgb8(*pL++ * 100.0 / 255.0, *pa++ - 128.0, *pb++ - 128.0, ret);
            }
        } else if (bytesPerChannel == 2) {
            auto pL = chan(r());
            auto pa = chan(g());
            auto pb = chan(b());
            for (quint32 i = 0; i < size; i++) {
                const double L = qFromBigEndian<quint16>(pL) / 257.0 * 100.0 / 255.0;
                const double a = qFromBigEndian<quint16>(pa) / 257.0 - 32768.0 / 257.0;
                const double b = qFromBigEndian<quint16>(pb) / 257.0 - 32768.0 / 257.0;
                labToSrgb8(L, a, b, ret);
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
