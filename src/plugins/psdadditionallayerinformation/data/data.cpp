// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdadditionallayerinformationplugin.h>

QT_BEGIN_NAMESPACE

class QPsdAdditionalLayerInformationDataPlugin : public QPsdAdditionalLayerInformationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdAdditionalLayerInformationFactoryInterface" FILE "data.json")
public:
    QVariant parse(QIODevice *source , quint32 length) const override {
        auto cleanup = qScopeGuard([&] {
            if (length != 0)
                qWarning("data: %u bytes remaining after parse", length);
        });
        // Raw bytes for text engine
        if (length > source->bytesAvailable()) {
            qWarning("data: block length %u exceeds the %lld bytes available, skipping block",
                     length, qint64(source->bytesAvailable()));
            source->skip(source->bytesAvailable());
            length = 0;
            return QByteArray();
        }
        auto data = readByteArray(source, length, &length);
        return data;
    }
};

QT_END_NAMESPACE

#include "data.moc"
