// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdlayermaskadjustmentlayerdata.h"

#include <QtCore/qendian.h>
#include <cstring>

QT_BEGIN_NAMESPACE

class QPsdLayerMaskAdjustmentLayerData::Private : public QSharedData
{
public:
    Private();
    QRect rect;
    quint8 defaultColor;
    quint8 flags;
    QRect realUserMaskRect;
    QByteArray rawData;
    quint8 realFlags = 0;
    quint8 realDefaultColor = 0;
    bool hasRealUserMask = false;
    quint8 maskParameters = 0;
    quint8 userMaskDensity = 0;
    double userMaskFeather = 0.0;
    quint8 vectorMaskDensity = 0;
    double vectorMaskFeather = 0.0;
};

QPsdLayerMaskAdjustmentLayerData::Private::Private()
    : defaultColor(0)
    , flags(0)
{}

QPsdLayerMaskAdjustmentLayerData::QPsdLayerMaskAdjustmentLayerData()
    : QPsdSection()
    , d(new Private)
{}

QPsdLayerMaskAdjustmentLayerData::QPsdLayerMaskAdjustmentLayerData(QIODevice *source)
    : QPsdLayerMaskAdjustmentLayerData()
{
    // Layer mask / adjustment layer data
    // https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/#50577409_22582

    // Size of the data: Check the size and flags to determine what is or is not present. If zero, the following fields are not present
    auto length = readU32(source);
    if (length == 0)
        return;
    const bool psb = isPsb(source);
    d->rawData = source->peek(length);
    EnsureSeek es(source, length);

    // Parse from the captured bytes so that a short or corrupt record can
    // never read past its own size.
    const QByteArray &raw = d->rawData;
    const qsizetype total = raw.size();
    qsizetype pos = 0;
    auto remaining = [&] { return total - pos; };
    auto u8 = [&]() -> quint8 {
        return pos < total ? quint8(raw.at(pos++)) : quint8(0);
    };
    auto s32 = [&]() -> qint32 {
        if (remaining() < 4) {
            pos = total;
            return 0;
        }
        const auto v = qFromBigEndian<qint32>(raw.constData() + pos);
        pos += 4;
        return v;
    };
    auto f64 = [&]() -> double {
        if (remaining() < 8) {
            pos = total;
            return 0.0;
        }
        const auto v = qFromBigEndian<quint64>(raw.constData() + pos);
        pos += 8;
        double ret;
        std::memcpy(&ret, &v, sizeof(ret));
        return ret;
    };
    auto rectangle = [&]() -> QRect {
        // Top, left, bottom, right
        const qint64 top = s32();
        const qint64 left = s32();
        const qint64 bottom = s32();
        const qint64 right = s32();
        // The header limits a document to 30000 (PSB: 300000) pixels per side. An inverted
        // or larger rectangle is damaged: treat it as empty. An off-by-one inverted
        // rectangle (right == left - 1) becomes an empty one at the same position.
        const qint64 maxSize = psb ? 300000 : 30000;
        if (right - left < -1 || bottom - top < -1 || right - left > maxSize || bottom - top > maxSize) {
            qWarning("QPsdLayerMaskAdjustmentLayerData: invalid mask rectangle %lld %lld %lld %lld, treated as empty",
                     top, left, bottom, right);
            return QRect();
        }
        return QRect(QPoint(int(left), int(top)),
                     QSize(int(qMax<qint64>(right - left, 0)), int(qMax<qint64>(bottom - top, 0))));
    };
    // Size in bytes of the mask parameters block for a given parameters byte
    auto parametersSize = [](quint8 mp) -> qsizetype {
        return 1 + ((mp & 0x01) ? 1 : 0) + ((mp & 0x02) ? 8 : 0)
                 + ((mp & 0x04) ? 1 : 0) + ((mp & 0x08) ? 8 : 0);
    };

    // Rectangle enclosing layer mask: Top, left, bottom, right
    d->rect = rectangle();

    // Default color. 0 or 255
    d->defaultColor = u8();

    // Flags.
    // bit 0 = position relative to layer
    // bit 1 = layer mask disabled
    // bit 2 = invert layer mask when blending (Obsolete)
    // bit 3 = indicates that the user mask actually came from rendering other data
    // bit 4 = indicates that the user and/or vector masks have parameters applied to them
    d->flags = u8();

    // Mask Parameters. Only present if bit 4 of Flags set above.
    auto readMaskParameters = [&] {
        if (!(d->flags & 0x10) || remaining() < 1)
            return;
        d->maskParameters = u8();

        if (d->maskParameters & 0x01)
            d->userMaskDensity = u8();
        if (d->maskParameters & 0x02)
            d->userMaskFeather = f64();
        if (d->maskParameters & 0x04)
            d->vectorMaskDensity = u8();
        if (d->maskParameters & 0x08)
            d->vectorMaskFeather = f64();
    };

    // The 20-byte form (rect, default color, flags, 2 bytes padding) has no
    // real user mask block. Writers also emit the parameters directly after
    // the flags without the real block, so decide by how the size fits.
    bool shortForm = total < 36;
    if ((d->flags & 0x10) && total >= 36 && remaining() >= 1) {
        const qsizetype psize = parametersSize(quint8(raw.at(pos)));
        shortForm = remaining() == psize || remaining() == psize + 2;
    }

    if (shortForm) {
        readMaskParameters();
    } else if (remaining() >= 18) {
        // Real user mask block comes first, then the parameters
        d->hasRealUserMask = true;
        // Real Flags. Same as Flags information above.
        d->realFlags = u8();
        // Real user mask background. 0 or 255.
        d->realDefaultColor = u8();
        // Rectangle enclosing layer mask: Top, left, bottom, right.
        d->realUserMaskRect = rectangle();

        readMaskParameters();
    }
}

QPsdLayerMaskAdjustmentLayerData::QPsdLayerMaskAdjustmentLayerData(const QPsdLayerMaskAdjustmentLayerData &other)
    : QPsdSection(other)
    , d(other.d)
{}

QPsdLayerMaskAdjustmentLayerData &QPsdLayerMaskAdjustmentLayerData::operator=(const QPsdLayerMaskAdjustmentLayerData &other)
{
    if (this != &other) {
        QPsdSection::operator=(other);
        d.operator=(other.d);
    }
    return *this;
}

QPsdLayerMaskAdjustmentLayerData::~QPsdLayerMaskAdjustmentLayerData() = default;

bool QPsdLayerMaskAdjustmentLayerData::isEmpty() const
{
    return d->rect.isEmpty();
}

bool QPsdLayerMaskAdjustmentLayerData::isNull() const
{
    // rawData is only captured when the section length is non-zero, so an
    // absent mask section is distinguishable from a mask with an empty rect
    // (e.g. a fully inverted mask stored as default color only).
    return d->rawData.isEmpty();
}

QRect QPsdLayerMaskAdjustmentLayerData::rect() const
{
    return d->rect;
}

quint8 QPsdLayerMaskAdjustmentLayerData::defaultColor() const
{
    return d->defaultColor;
}

bool QPsdLayerMaskAdjustmentLayerData::isPositionRelativeToLayer() const
{
    return d->flags & 0x01;
}

bool QPsdLayerMaskAdjustmentLayerData::isLayerMaskDisabled() const
{
    return d->flags & 0x02;
}

bool QPsdLayerMaskAdjustmentLayerData::isLayerMaskFromRenderingOtherData() const
{
    return d->flags & 0x08;
}

bool QPsdLayerMaskAdjustmentLayerData::hasMaskParameters() const
{
    return d->flags & 0x10;
}

QRect QPsdLayerMaskAdjustmentLayerData::realUserMaskRect() const
{
    if (d->realUserMaskRect.isEmpty()) {
        return d->rect;
    } else {
        return d->realUserMaskRect;
    }
}

QByteArray QPsdLayerMaskAdjustmentLayerData::rawData() const
{
    return d->rawData;
}

quint8 QPsdLayerMaskAdjustmentLayerData::flags() const
{
    return d->flags;
}

quint8 QPsdLayerMaskAdjustmentLayerData::realFlags() const
{
    return d->realFlags;
}

quint8 QPsdLayerMaskAdjustmentLayerData::realDefaultColor() const
{
    return d->realDefaultColor;
}

bool QPsdLayerMaskAdjustmentLayerData::hasRealUserMask() const
{
    return d->hasRealUserMask;
}

quint8 QPsdLayerMaskAdjustmentLayerData::maskParameters() const
{
    return d->maskParameters;
}

quint8 QPsdLayerMaskAdjustmentLayerData::userMaskDensity() const
{
    return d->userMaskDensity;
}

double QPsdLayerMaskAdjustmentLayerData::userMaskFeather() const
{
    return d->userMaskFeather;
}

quint8 QPsdLayerMaskAdjustmentLayerData::vectorMaskDensity() const
{
    return d->vectorMaskDensity;
}

double QPsdLayerMaskAdjustmentLayerData::vectorMaskFeather() const
{
    return d->vectorMaskFeather;
}

QT_END_NAMESPACE
