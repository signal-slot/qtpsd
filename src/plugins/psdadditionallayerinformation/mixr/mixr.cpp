// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdadditionallayerinformationplugin.h>

#include <QtCore/QBuffer>

QT_BEGIN_NAMESPACE

class QPsdAdditionalLayerInformationMixrPlugin : public QPsdAdditionalLayerInformationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdAdditionalLayerInformationFactoryInterface" FILE "mixr.json")
public:
    // Channel Mixer
    QVariant parse(QIODevice *source , quint32 length) const override {
        QVariantMap result;
        // version (2) + monochrome (2), then 10 bytes per channel
        // (4 values + constant); 4 channels for RGB, 5 for CMYK.
        if (length < 4) {
            skip(source, length, &length);
            return result;
        }
        const auto version = readU16(source, &length);
        const bool monochrome = readU16(source, &length) != 0;
        result.insert(u"version"_s, version);
        result.insert(u"monochrome"_s, monochrome);

        constexpr quint32 channelSize = 10;
        const quint32 channelCount = qMin<quint32>(length / channelSize, 5); // RGB: 4, CMYK: 5
        QVariantList channels;
        for (quint32 i = 0; i < channelCount; ++i)
            channels.append(readMixer(source, &length));
        if (channelCount >= 4) {
            result.insert(u"red"_s, channels.at(0));
            result.insert(u"green"_s, channels.at(1));
            result.insert(u"blue"_s, channels.at(2));
            result.insert(u"gray"_s, channels.at(3));
        } else if (!channels.isEmpty()) {
            result.insert(u"gray"_s, channels.first());
        }
        result.insert(u"channels"_s, channels);

        // never read past the block; consume any remainder
        if (length > 0)
            skip(source, length, &length);

        return result;
    }

    QByteArray serialize(const QVariant &data) const override {
        QByteArray buf;
        QBuffer io(&buf);
        io.open(QIODevice::WriteOnly);
        const auto map = data.toMap();
        const bool monochrome = map.value(u"monochrome"_s).toBool();
        writeU16(&io, map.value(u"version"_s, 1).toUInt());
        writeU16(&io, monochrome ? 1 : 0);
        const auto writeMixerEntry = [&](const QString &key) {
            const auto m = map.value(key).toMap();
            writeS16(&io, static_cast<qint16>(m.value(u"red"_s).toInt()));
            writeS16(&io, static_cast<qint16>(m.value(u"green"_s).toInt()));
            writeS16(&io, static_cast<qint16>(m.value(u"blue"_s).toInt()));
            writeU16(&io, 0); // unknown v1
            writeS16(&io, static_cast<qint16>(m.value(u"constant"_s).toInt()));
        };
        if (!monochrome) {
            writeMixerEntry(u"red"_s);
            writeMixerEntry(u"green"_s);
            writeMixerEntry(u"blue"_s);
        }
        writeMixerEntry(u"gray"_s);
        if (monochrome) {
            io.write(QByteArray(3 * 5 * 2, '\0'));
        }
        return buf;
    }

    QVariant readMixer(QIODevice *source, quint32 *length) const {
        const auto red = readS16(source, length);
        const auto green = readS16(source, length);
        const auto blue = readS16(source, length);

        const auto v1 = readU16(source, length);
        Q_UNUSED(v1);

        const auto constant = readS16(source, length);

        QVariantMap result;
        result.insert(u"red"_s, red);
        result.insert(u"green"_s, green);
        result.insert(u"blue"_s, blue);
        result.insert(u"constant"_s, constant);
        return result;
    }
};

QT_END_NAMESPACE

#include "mixr.moc"
