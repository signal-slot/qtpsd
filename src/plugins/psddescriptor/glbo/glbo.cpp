// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsddescriptorplugin.h>
#include <QtPsdCore/qpsddescriptor.h>

QT_BEGIN_NAMESPACE

class QPsdDescriptorGlbOPlugin : public QPsdDescriptorPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdDescriptorFactoryInterface" FILE "glbo.json")
public:
    // Global object: same layout as a descriptor
    QVariant parse(QIODevice *source , quint32 *length) const override {
        return QVariant::fromValue(QPsdDescriptor(source, length));
    }
};

QT_END_NAMESPACE

#include "glbo.moc"
