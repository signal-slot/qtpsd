// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdtypetoolobjectsetting.h"
#include <QtPsdCore/qpsdunitfloat.h>

QT_BEGIN_NAMESPACE

class QPsdTypeToolObjectSetting::Private : public QSharedData
{
public:
    QList<qreal> transform;
    QPsdDescriptor textData;
    QPsdDescriptor warpData;
    QRectF rect;
    QRectF bounds;
    QByteArray rawData;
};

// Descriptor numbers may be unit floats or plain doubles/integers.
static qreal numberValue(const QVariant &value)
{
    if (value.canConvert<QPsdUnitFloat>() && value.metaType() == QMetaType::fromType<QPsdUnitFloat>())
        return value.value<QPsdUnitFloat>().value();
    return value.toDouble();
}

QPsdTypeToolObjectSetting::QPsdTypeToolObjectSetting()
    : QPsdSection()
    , d(new Private)
{}

QPsdTypeToolObjectSetting::QPsdTypeToolObjectSetting(QIODevice *source, quint32 *length)
    : QPsdTypeToolObjectSetting()
{
    auto warnUnexpected = [](const char *field, quint32 actual, quint32 expected) {
        if (actual != expected) {
            qWarning("TypeToolObjectSetting: unexpected %s value %u (expected %u)",
                     field, actual, expected);
        }
    };

    // Version ( =1 for Photoshop 6.0)
    auto version = readU16(source, length);
    warnUnexpected("version", version, 1u);

    // Transform: xx, xy, yx, yy, tx, and ty respectively.
    auto xx = readDouble(source, length);
    auto xy = readDouble(source, length);
    auto yx = readDouble(source, length);
    auto yy = readDouble(source, length);
    auto tx = readDouble(source, length);
    auto ty = readDouble(source, length);
    d->transform = { xx, xy, yx, yy, tx, ty };
 
    // Text version ( = 50 for Photoshop 6.0)
    auto textVersion = readU16(source, length);
    warnUnexpected("textVersion", textVersion, 50u);

    // Descriptor version ( = 16 for Photoshop 6.0)
    auto descriptorVersion = readU32(source, length);
    warnUnexpected("textDescriptorVersion", descriptorVersion, 16u);

    // Text data (see See Descriptor structure)
    d->textData = QPsdDescriptor(source, length);

    const auto &data = d->textData.data();
    if (data.contains("bounds")) {
        // The descriptor holds the untransformed text box; map it through
        // the PSD transform (x' = xx*x + yx*y + tx, y' = xy*x + yy*y + ty)
        // and keep the bounding box of the four mapped corners.
        const auto bounds = data.value("bounds").value<QPsdDescriptor>().data();
        const qreal l = numberValue(bounds.value("Left"));
        const qreal t = numberValue(bounds.value("Top "));
        const qreal r = numberValue(bounds.value("Rght"));
        const qreal b = numberValue(bounds.value("Btom"));

        const QPointF corners[4] = { { l, t }, { r, t }, { l, b }, { r, b } };
        qreal minX = 0, minY = 0, maxX = 0, maxY = 0;
        for (int i = 0; i < 4; ++i) {
            const qreal x = xx * corners[i].x() + yx * corners[i].y() + tx;
            const qreal y = xy * corners[i].x() + yy * corners[i].y() + ty;
            if (i == 0) {
                minX = maxX = x;
                minY = maxY = y;
            } else {
                minX = qMin(minX, x);
                maxX = qMax(maxX, x);
                minY = qMin(minY, y);
                maxY = qMax(maxY, y);
            }
        }
        d->bounds = QRectF(QPointF(minX, minY), QPointF(maxX, maxY));
    }

    // Warp version ( = 1 for Photoshop 6.0)
    auto warpVersion = readU16(source, length);
    warnUnexpected("warpVersion", warpVersion, 1u);

    // Descriptor version ( = 16 for Photoshop 6.0)
    descriptorVersion = readU32(source, length);
    warnUnexpected("warpDescriptorVersion", descriptorVersion, 16u);

    // Warp data (see See Descriptor structure)
    d->warpData = QPsdDescriptor(source, length);

    // left, top, right, bottom respectively, stored as 32-bit floats.
    const auto left = readFloat(source, length);
    const auto top = readFloat(source, length);
    const auto right = readFloat(source, length);
    const auto bottom = readFloat(source, length);
    d->rect = QRectF(QPointF(left, top), QPointF(right, bottom));
}

QPsdTypeToolObjectSetting::QPsdTypeToolObjectSetting(const QPsdTypeToolObjectSetting &other)
    : QPsdSection(other)
    , d(other.d)
{}

QPsdTypeToolObjectSetting &QPsdTypeToolObjectSetting::operator=(const QPsdTypeToolObjectSetting &other)
{
    if (this != &other) {
        QPsdSection::operator=(other);
        d.operator=(other.d);
    }
    return *this;
}

QPsdTypeToolObjectSetting::~QPsdTypeToolObjectSetting() = default;

QList<qreal> QPsdTypeToolObjectSetting::transform() const
{
    return d->transform;
}

void QPsdTypeToolObjectSetting::setTransform(const QList<qreal> &transform)
{
    d->transform = transform;
}

QPsdDescriptor QPsdTypeToolObjectSetting::textData() const
{
    return d->textData;
}

void QPsdTypeToolObjectSetting::setTextData(const QPsdDescriptor &textData)
{
    d->textData = textData;
}

QPsdDescriptor QPsdTypeToolObjectSetting::warpData() const
{
    return d->warpData;
}

void QPsdTypeToolObjectSetting::setWarpData(const QPsdDescriptor &warpData)
{
    d->warpData = warpData;
}

QRect QPsdTypeToolObjectSetting::rect() const
{
    return d->rect.toRect();
}

void QPsdTypeToolObjectSetting::setRect(const QRect &rect)
{
    d->rect = rect;
}

QRectF QPsdTypeToolObjectSetting::rectF() const
{
    return d->rect;
}

void QPsdTypeToolObjectSetting::setRectF(const QRectF &rect)
{
    d->rect = rect;
}

QRectF QPsdTypeToolObjectSetting::bounds() const
{
    return d->bounds;
}

QByteArray QPsdTypeToolObjectSetting::rawData() const
{
    return d->rawData;
}

void QPsdTypeToolObjectSetting::setRawData(const QByteArray &data)
{
    d->rawData = data;
}

void QPsdTypeToolObjectSetting::write(QIODevice *dest) const
{
    // Use raw data for lossless round-trip if available
    if (!d->rawData.isEmpty()) {
        dest->write(d->rawData);
        return;
    }

    // Version
    writeU16(dest, 1);
    // Transform: xx, xy, yx, yy, tx, ty
    for (int i = 0; i < 6; ++i)
        writeDouble(dest, i < d->transform.size() ? d->transform.at(i) : 0.0);
    // Text version
    writeU16(dest, 50);
    // Descriptor version
    writeU32(dest, 16);
    // Text data
    d->textData.write(dest);
    // Warp version
    writeU16(dest, 1);
    // Descriptor version
    writeU32(dest, 16);
    // Warp data
    d->warpData.write(dest);
    // Rectangle: left, top, right, bottom (as float32)
    writeFloat(dest, static_cast<float>(d->rect.left()));
    writeFloat(dest, static_cast<float>(d->rect.top()));
    writeFloat(dest, static_cast<float>(d->rect.right()));
    writeFloat(dest, static_cast<float>(d->rect.bottom()));
}

QT_END_NAMESPACE
