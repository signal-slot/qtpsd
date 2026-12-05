// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsddescriptorplugin.h>

QT_BEGIN_NAMESPACE

class QPsdDescriptorAlisPlugin : public QPsdDescriptorPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdDescriptorFactoryInterface" FILE "alis.json")
public:
    // Alias: length-prefixed bytes
    QVariant parse(QIODevice *source , quint32 *length) const override {
        const auto size = readU32(source, length);
        return readByteArray(source, size, length);
    }
};

QT_END_NAMESPACE

#include "alis.moc"
