// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsddescriptorplugin.h>

QT_BEGIN_NAMESPACE

class QPsdDescriptorTypePlugin : public QPsdDescriptorPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdDescriptorFactoryInterface" FILE "type.json")
public:
    // Class: unicode name + class ID. Returns the class ID.
    QVariant parse(QIODevice *source , quint32 *length) const override {
        const auto name = readString(source, length);
        Q_UNUSED(name);
        const auto sizeClassID = readU32(source, length);
        return QString::fromLatin1(readByteArray(source, sizeClassID == 0 ? 4 : sizeClassID, length));
    }
};

QT_END_NAMESPACE

#include "type.moc"
