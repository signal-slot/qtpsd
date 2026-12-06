// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdadditionallayerinformationplugin.h>
#include <QtPsdCore/qpsddescriptor.h>

#include <QtCore/QBuffer>

QT_BEGIN_NAMESPACE

class QPsdAdditionalLayerInformationLevlPlugin : public QPsdAdditionalLayerInformationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdAdditionalLayerInformationFactoryInterface" FILE "levl.json")
public:
    // Levels
    QVariant parse(QIODevice *source , quint32 length) const override {
        auto cleanup = qScopeGuard([&] {
            if (length != 0)
                qWarning("levl: %u bytes remaining after parse", length);
        });

        if (length > source->bytesAvailable()) {
            qWarning("levl: block length %u exceeds the %lld bytes available, skipping block",
                     length, qint64(source->bytesAvailable()));
            source->skip(source->bytesAvailable());
            length = 0;
            return QVariant();
        }

        if (length != 0x0278) {
            qWarning("levl: unexpected block length %u, skipping block", length);
            return QVariant();
        }

        // Levels layer info starts with a 2-byte version (= 2); without
        // consuming it every level record field is shifted by one.
        const auto version = readU16(source, &length);
        if (!(version == 2)) {
            qWarning("levl: unsupported version %u, skipping block", unsigned(version));
            return QVariant();
        }

        const auto rgb = readLevels(source, &length);
        const auto red = readLevels(source, &length);
        const auto green = readLevels(source, &length);
        const auto blue = readLevels(source, &length);

        // has many unknown data.. (590 bytes)
        if (length > source->bytesAvailable()) {
            qWarning("levl: %u trailing bytes exceed the %lld available, skipping block",
                     length, qint64(source->bytesAvailable()));
            length = 0;
            return QVariant();
        }
        const auto unknownData = readByteArray(source, length, &length);

        QVariantMap result;
        result.insert(u"rgb"_s, rgb);
        result.insert(u"red"_s, red);
        result.insert(u"green"_s, green);
        result.insert(u"blue"_s, blue);
        result.insert(u"unknownData"_s, unknownData);
        return result;
    }

    QByteArray serialize(const QVariant &data) const override {
        QByteArray buf;
        QBuffer io(&buf);
        io.open(QIODevice::WriteOnly);
        const auto map = data.toMap();
        writeU16(&io, 2); // version
        const auto writeLevels = [&](const QString &key) {
            const auto l = map.value(key).toMap();
            writeU16(&io, static_cast<quint16>(l.value(u"shadowInput"_s).toUInt()));
            writeU16(&io, static_cast<quint16>(l.value(u"highlightInput"_s).toUInt()));
            writeU16(&io, static_cast<quint16>(l.value(u"shadowOutput"_s).toUInt()));
            writeU16(&io, static_cast<quint16>(l.value(u"highlightOutput"_s).toUInt()));
            writeU16(&io, static_cast<quint16>(l.value(u"midtoneInput"_s).toUInt()));
        };
        writeLevels(u"rgb"_s);
        writeLevels(u"red"_s);
        writeLevels(u"green"_s);
        writeLevels(u"blue"_s);
        // Unknown data (590 bytes typically)
        const auto unknownData = map.value(u"unknownData"_s).toByteArray();
        if (!unknownData.isEmpty()) {
            io.write(unknownData);
        } else {
            io.write(QByteArray(590, '\0'));
        }
        return buf;
    }

    QVariant readLevels(QIODevice *source, quint32 *length) const {
        const auto shadowInput = readU16(source, length);
        const auto highlightInput = readU16(source, length);
        const auto shadowOutput = readU16(source, length);
        const auto highlightOutput = readU16(source, length);
        const auto midtoneInput = readU16(source, length);

        QVariantMap result;
        result.insert(u"shadowInput"_s, shadowInput);
        result.insert(u"highlightInput"_s, highlightInput);
        result.insert(u"shadowOutput"_s, shadowOutput);
        result.insert(u"highlightOutput"_s, highlightOutput);
        result.insert(u"midtoneInput"_s, midtoneInput);
        return result;
    }
};

QT_END_NAMESPACE

#include "levl.moc"
