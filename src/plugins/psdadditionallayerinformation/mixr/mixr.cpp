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
    //
    // The block starts with a version (2 bytes) and the monochrome flag (2
    // bytes), then one record of 10 bytes per channel: the source percentages
    // red, green and blue, an unused 2-byte field and the constant. A colour
    // document writes one record per output channel (four records in the
    // 44 byte blocks Photoshop writes for RGB), a monochrome one its single
    // mixer first and zeroes after it. The record count follows from the block
    // length, so a block of any size is read exactly and never past its end.
    QVariant parse(QIODevice *source , quint32 length) const override {
        QVariantMap result;

        // Nothing may be sized or read from a crafted length before it is
        // checked against what the device actually holds.
        const qint64 available = source->bytesAvailable();
        if (qint64(length) > available) {
            qWarning("mixr: block length %u exceeds the %lld bytes available, skipping the block",
                     length, available);
            source->skip(available);
            return result;
        }

        constexpr quint32 headerSize = 2 * 2;
        constexpr quint32 recordSize = 5 * 2;
        if (length <= headerSize) {
            skip(source, length, &length);
            return result;
        }

        result.insert(u"version"_s, readU16(source, &length));
        const bool monochrome = readU16(source, &length) != 0;
        result.insert(u"monochrome"_s, monochrome);

        // The length bounds the record count; five is the most records a
        // channel mixer ever writes, so the count never grows with the length.
        const quint32 records = qMin(length / recordSize, 5u);
        QVariantList channels;
        for (quint32 i = 0; i < records; ++i)
            channels.append(readMixer(source, &length));

        // A trailing partial record or padding: consume it, never read past it.
        if (length > 0)
            skip(source, length, &length);

        if (monochrome) {
            // A monochrome conversion writes its single mixer first.
            if (!channels.isEmpty())
                result.insert(u"gray"_s, channels.first().toMap());
        } else {
            // Keep the names the adjustment code reads. A CMYK block carries a
            // fifth record that is consumed above but has no key here.
            static const QString keys[4] = { u"red"_s, u"green"_s, u"blue"_s, u"gray"_s };
            const int count = qMin(int(channels.size()), 4);
            for (int i = 0; i < count; ++i)
                result.insert(keys[i], channels.at(i).toMap());
        }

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
