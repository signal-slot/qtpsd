// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsddescriptorplugin.h>
#include <QtPsdCore/qpsdunitfloat.h>

QT_BEGIN_NAMESPACE

class QPsdDescriptorUnitFloat32Plugin : public QPsdDescriptorPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdDescriptorFactoryInterface" FILE "unfl.json")
public:
    // Unit float (32-bit value)
    QVariant parse(QIODevice *source , quint32 *length) const override {
        const auto unit = readByteArray(source, 4, length);
        const auto value = readFloat(source, length);
        return QVariant::fromValue(QPsdUnitFloat(unit, value));
    }
};

QT_END_NAMESPACE

#include "unfl.moc"
