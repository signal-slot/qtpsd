// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdresolutioninfo.h"
#include "qpsdimageresourceblock.h"

#include <QtCore/QDataStream>
#include <QtCore/QDebug>

QT_BEGIN_NAMESPACE

class QPsdResolutionInfo::Private : public QSharedData
{
public:
    bool valid = false;
    double horizontalResolution = 72.0;
    double verticalResolution = 72.0;
    QPsdResolutionInfo::Unit horizontalResolutionDisplayUnit = QPsdResolutionInfo::Inches;
    QPsdResolutionInfo::Unit verticalResolutionDisplayUnit = QPsdResolutionInfo::Inches;
    QPsdResolutionInfo::Unit widthUnit = QPsdResolutionInfo::Inches;
    QPsdResolutionInfo::Unit heightUnit = QPsdResolutionInfo::Inches;
};

QPsdResolutionInfo::QPsdResolutionInfo()
    : d(new Private)
{
}

QPsdResolutionInfo::QPsdResolutionInfo(const QPsdImageResourceBlock &block)
    : d(new Private)
{
    if (block.id() != 1005) {
        qWarning() << "QPsdResolutionInfo: Invalid block ID" << block.id() << "expected 1005";
        return;
    }

    const QByteArray data = block.data();
    if (data.size() < 16) {
        qWarning() << "QPsdResolutionInfo: Insufficient data size" << data.size() << "expected at least 16";
        return;
    }

    QDataStream stream(data);
    stream.setByteOrder(QDataStream::BigEndian);

    // ResolutionInfo structure:
    // 4 bytes: Horizontal resolution in pixels per inch as a fixed point number (16.16)
    // 2 bytes: Display unit for horizontal resolution (1=inches, 2=cm)
    // 2 bytes: Width unit (1=inches, 2=cm, 3=points, 4=picas, 5=columns)
    // 4 bytes: Vertical resolution in pixels per inch as a fixed point number (16.16)
    // 2 bytes: Display unit for vertical resolution (1=inches, 2=cm)
    // 2 bytes: Height unit (1=inches, 2=cm, 3=points, 4=picas, 5=columns)

    quint32 hRes;
    quint16 hResDisplayUnit;
    quint16 widthUnit;
    quint32 vRes;
    quint16 vResDisplayUnit;
    quint16 heightUnit;

    stream >> hRes >> hResDisplayUnit >> widthUnit >> vRes >> vResDisplayUnit >> heightUnit;
    if (stream.status() != QDataStream::Ok) {
        qWarning() << "QPsdResolutionInfo: truncated data";
        return;
    }

    // Convert fixed point 16.16 to double; zero is not a usable resolution
    auto fixResolution = [](quint32 raw, const char *name) {
        if (raw == 0) {
            qWarning() << "QPsdResolutionInfo: zero" << name << "resolution; using 72 dpi";
            return 72.0;
        }
        return raw / 65536.0;
    };
    d->horizontalResolution = fixResolution(hRes, "horizontal");
    d->verticalResolution = fixResolution(vRes, "vertical");

    // Set units, falling back to inches for unknown codes
    auto fixUnit = [](quint16 raw, const char *name) {
        if (raw < Inches || raw > Columns) {
            qWarning() << "QPsdResolutionInfo: unknown" << name << "unit" << raw << "; using inches";
            return Inches;
        }
        return static_cast<Unit>(raw);
    };
    d->horizontalResolutionDisplayUnit = fixUnit(hResDisplayUnit, "horizontal display");
    d->verticalResolutionDisplayUnit = fixUnit(vResDisplayUnit, "vertical display");
    d->widthUnit = fixUnit(widthUnit, "width");
    d->heightUnit = fixUnit(heightUnit, "height");

    d->valid = true;
}

QPsdResolutionInfo::QPsdResolutionInfo(const QPsdResolutionInfo &other)
    : d(other.d)
{
}

QPsdResolutionInfo &QPsdResolutionInfo::operator=(const QPsdResolutionInfo &other)
{
    if (this != &other) {
        d = other.d;
    }
    return *this;
}

QPsdResolutionInfo::~QPsdResolutionInfo() = default;

bool QPsdResolutionInfo::isValid() const
{
    return d->valid;
}

double QPsdResolutionInfo::horizontalResolution() const
{
    return d->horizontalResolution;
}

double QPsdResolutionInfo::verticalResolution() const
{
    return d->verticalResolution;
}

QPsdResolutionInfo::Unit QPsdResolutionInfo::horizontalResolutionDisplayUnit() const
{
    return d->horizontalResolutionDisplayUnit;
}

QPsdResolutionInfo::Unit QPsdResolutionInfo::verticalResolutionDisplayUnit() const
{
    return d->verticalResolutionDisplayUnit;
}

QPsdResolutionInfo::Unit QPsdResolutionInfo::widthUnit() const
{
    return d->widthUnit;
}

QPsdResolutionInfo::Unit QPsdResolutionInfo::heightUnit() const
{
    return d->heightUnit;
}

QT_END_NAMESPACE
