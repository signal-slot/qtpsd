// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdadditionallayerinformationplugin.h>
#include <QtPsdCore/qpsddescriptor.h>

#include <QtCore/QBuffer>

QT_BEGIN_NAMESPACE

class QPsdAdditionalLayerInformationVogkPlugin : public QPsdAdditionalLayerInformationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdAdditionalLayerInformationFactoryInterface" FILE "vogk.json")
public:
    QVariant parse(QIODevice *source , quint32 length) const override {
        auto cleanup = qScopeGuard([&] {
            // Q_ASSERT(length == 0);
        });
        // Version ( = 1 for Photoshop CC)
        auto version = readU32(source, &length);
        if (version != 1) {
            qWarning("vogk: unsupported version %u, skipping block", version);
            return QVariant();
        }

        // Version ( = 16 )
        version = readU32(source, &length);
        if (version != 16) {
            qWarning("vogk: unsupported descriptor version %u, skipping block", version);
            return QVariant();
        }

        QPsdDescriptor descriptor(source, &length);
        return QVariant::fromValue(descriptor);
    }

    QByteArray serialize(const QVariant &data) const override {
        QByteArray buf;
        QBuffer io(&buf);
        io.open(QIODevice::WriteOnly);
        writeU32(&io, 1);
        writeU32(&io, 16);
        data.value<QPsdDescriptor>().write(&io);
        return buf;
    }
};

QT_END_NAMESPACE

#include "vogk.moc"
