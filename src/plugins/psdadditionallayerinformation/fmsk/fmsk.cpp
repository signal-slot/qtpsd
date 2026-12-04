// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdadditionallayerinformationplugin.h>
#include <QtPsdCore/qpsdfiltermask.h>
#include <QtPsdCore/qpsdcolorspace.h>

#include <QtCore/QBuffer>

QT_BEGIN_NAMESPACE

class QPsdAdditionalLayerInformationFMskPlugin : public QPsdAdditionalLayerInformationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdAdditionalLayerInformationFactoryInterface" FILE "fmsk.json")
public:
    // Filter Mask (Photoshop CS3)
    QVariant parse(QIODevice *source , quint32 length) const override {
        // colour space id (2) + four colour values (8) + opacity (2)
        constexpr quint32 minLength = 12;
        if (length < minLength) {
            qWarning("fmsk: block too short (%u bytes), skipping", length);
            skip(source, length, &length);
            return {};
        }

        QPsdFilterMask filterMask;

        // Color space: validate the id instead of casting it blindly
        QPsdColorSpace colorSpace;
        colorSpace.setId(QPsdColorSpace::idFromValue(readU16(source, &length)));
        colorSpace.color().raw.value1 = readU16(source, &length);
        colorSpace.color().raw.value2 = readU16(source, &length);
        colorSpace.color().raw.value3 = readU16(source, &length);
        colorSpace.color().raw.value4 = readU16(source, &length);
        filterMask.setColorSpace(colorSpace);

        // Opacity (percent; clamped by QPsdFilterMask)
        const auto opacity = readU16(source, &length);
        if (opacity > 100)
            qWarning("fmsk: opacity %u out of range, clamping", opacity);
        filterMask.setOpacity(opacity / 100.0);

        // Trailing bytes are not understood: skip them
        if (length > 0) {
            qWarning("fmsk: %u trailing bytes ignored", length);
            skip(source, length, &length);
        }

        return QVariant::fromValue(filterMask);
    }

    QByteArray serialize(const QVariant &data) const override {
        QByteArray buf;
        QBuffer io(&buf);
        io.open(QIODevice::WriteOnly);
        const auto mask = data.value<QPsdFilterMask>();
        writeColorSpace(&io, mask.colorSpace());
        writeU16(&io, static_cast<quint16>(mask.opacity() * 100));
        return buf;
    }
};

QT_END_NAMESPACE

#include "fmsk.moc"
