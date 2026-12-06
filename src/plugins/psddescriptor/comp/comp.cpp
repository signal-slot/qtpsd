// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsddescriptorplugin.h>

QT_BEGIN_NAMESPACE

class QPsdDescriptorCompPlugin : public QPsdDescriptorPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdDescriptorFactoryInterface" FILE "comp.json")
public:
    // Large integer: low 32-bit word followed by high 32-bit word
    QVariant parse(QIODevice *source , quint32 *length) const override {
        const quint32 low = readU32(source, length);
        const quint32 high = readU32(source, length);
        return QVariant::fromValue<qlonglong>(qlonglong((quint64(high) << 32) | low));
    }
};

QT_END_NAMESPACE

#include "comp.moc"
