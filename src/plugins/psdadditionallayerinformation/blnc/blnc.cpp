// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdadditionallayerinformationplugin.h>

#include <QtCore/QBuffer>

QT_BEGIN_NAMESPACE

class QPsdAdditionalLayerInformationBlncPlugin : public QPsdAdditionalLayerInformationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdAdditionalLayerInformationFactoryInterface" FILE "blnc.json")
public:
    // Color Balance
    QVariant parse(QIODevice *source , quint32 length) const override {
        auto cleanup = qScopeGuard([&] {
            if (length > 3)
                qWarning("blnc: %u bytes remaining after parse", length);
        });

        const auto shadows = readBalance(source, &length);
        const auto midtones = readBalance(source, &length);
        const auto highlights = readBalance(source, &length);
        const auto preserveLuminosity = readU8(source, &length);

        QVariantMap result;
        result.insert(u"shadows"_s, shadows);
        result.insert(u"midtones"_s, midtones);
        result.insert(u"highlights"_s, highlights);
        result.insert(u"preserveLuminosity"_s, preserveLuminosity != 0);
        return result;
    }

    QByteArray serialize(const QVariant &data) const override {
        QByteArray buf;
        QBuffer io(&buf);
        io.open(QIODevice::WriteOnly);
        const auto map = data.toMap();
        const auto writeBalance = [&](const QString &key) {
            const auto b = map.value(key).toMap();
            writeS16(&io, static_cast<qint16>(b.value(u"cyanRed"_s).toInt()));
            writeS16(&io, static_cast<qint16>(b.value(u"magentaGreen"_s).toInt()));
            writeS16(&io, static_cast<qint16>(b.value(u"yellowBlue"_s).toInt()));
        };
        writeBalance(u"shadows"_s);
        writeBalance(u"midtones"_s);
        writeBalance(u"highlights"_s);
        writeU8(&io, map.value(u"preserveLuminosity"_s).toBool() ? 1 : 0);
        return buf;
    }

    QVariant readBalance(QIODevice *source, quint32 *length) const {
        const auto cyanRed = readS16(source, length);
        const auto magentaGreen = readS16(source, length);
        const auto yellowBlue = readS16(source, length);

        QVariantMap result;
        result.insert(u"cyanRed"_s, cyanRed);
        result.insert(u"magentaGreen"_s, magentaGreen);
        result.insert(u"yellowBlue"_s, yellowBlue);
        return result;
    }
};

QT_END_NAMESPACE

#include "blnc.moc"
