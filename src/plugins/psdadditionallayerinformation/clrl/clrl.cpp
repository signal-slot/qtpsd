// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdadditionallayerinformationplugin.h>
#include <QtPsdCore/qpsddescriptor.h>

#include <QtCore/QBuffer>

QT_BEGIN_NAMESPACE

class QPsdAdditionalLayerInformationClrlPlugin : public QPsdAdditionalLayerInformationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdAdditionalLayerInformationFactoryInterface" FILE "clrl.json")
public:
    // Color Lookup (Photoshop CS6)
    QVariant parse(QIODevice *source , quint32 length) const override {
        auto cleanup = qScopeGuard([&] {
            // Q_ASSERT(length == 0);
        });
        // Save raw bytes for lossless round-trip
        const qint64 startPos = source->pos();
        const quint32 totalLength = length;
        if (totalLength < 6) {
            qWarning() << "clrL: block too short:" << totalLength << "bytes";
            return source->read(totalLength);
        }
        // Version ( = 1)
        auto version1 = readU16(source, &length);
        if (version1 != 1) {
            qWarning() << "clrL: unsupported version" << version1 << "- skipping" << totalLength << "bytes";
            source->seek(startPos);
            return source->read(totalLength);
        }
        // Version ( = 16 for Photoshop 6.0)
        auto version = readU32(source, &length);
        if (version != 16) {
            qWarning() << "clrL: unsupported descriptor version" << version << "- skipping" << totalLength << "bytes";
            source->seek(startPos);
            return source->read(totalLength);
        }
        QPsdDescriptor descriptor(source, &length);
        const qint64 endPos = source->pos();
        source->seek(startPos);
        descriptor.setRawData(source->read(totalLength));
        source->seek(endPos);
        return QVariant::fromValue(descriptor);
    }

    QByteArray serialize(const QVariant &data) const override {
        const auto descriptor = data.value<QPsdDescriptor>();
        const auto rawData = descriptor.rawData();
        if (!rawData.isEmpty())
            return rawData;
        QByteArray buf;
        QBuffer io(&buf);
        io.open(QIODevice::WriteOnly);
        writeU16(&io, 1);
        writeU32(&io, 16);
        descriptor.write(&io);
        return buf;
    }
};

QT_END_NAMESPACE

#include "clrl.moc"
