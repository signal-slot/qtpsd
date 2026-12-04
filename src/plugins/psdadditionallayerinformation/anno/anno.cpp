// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdadditionallayerinformationplugin.h>
#include <QtPsdCore/qpsdcolorspace.h>

#include <QtCore/QBuffer>
#include <QtCore/QStringDecoder>

QT_BEGIN_NAMESPACE

class QPsdAdditionalLayerInformationAnnoPlugin : public QPsdAdditionalLayerInformationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdAdditionalLayerInformationFactoryInterface" FILE "anno.json")
public:
    // Annotations (Photoshop 6.0)
    QVariant parse(QIODevice *source , quint32 length) const override {
        QVariantList result;

        const auto major = readU16(source, &length);
        const auto minor = readU16(source, &length);
        if (major != 2 || minor != 1) {
            qWarning() << "unsupported annotation version" << major << minor;
            return result;
        }

        const auto count = readU32(source, &length);
        for (quint32 i = 0; i < count && length >= 4; i++) {
            // The length covers the whole annotation, including this field.
            const auto len = readU32(source, &length);
            if (len < 4) {
                qWarning() << "invalid annotation length" << len;
                break;
            }
            // Parse from a bounded copy so that the stream stays aligned
            // to the declared length, whatever the content looks like.
            QByteArray block = readByteArray(source, len - 4, &length);
            QBuffer buffer(&block);
            buffer.open(QIODevice::ReadOnly);
            quint32 remaining = block.size();

            if (remaining < 4 + 2 + 2 + 16 + 16 + 10) {
                qWarning() << "annotation too short" << len;
                continue;
            }
            const auto type = readByteArray(&buffer, 4, &remaining);
            Q_UNUSED(type);
            readU8(&buffer, &remaining); // open
            readU8(&buffer, &remaining); // flags
            readU16(&buffer, &remaining); // optional blocks
            readRectangle(&buffer, &remaining); // icon location
            readRectangle(&buffer, &remaining); // popup location
            const auto colorSpace = readColorSpace(&buffer, &remaining);
            Q_UNUSED(colorSpace); // TODO: Store annotation color
            const auto author = readPascalString(&buffer, 2, &remaining);
            const auto name = readPascalString(&buffer, 2, &remaining);
            const auto date = readPascalString(&buffer, 2, &remaining);
            if (remaining < 12) {
                qWarning() << "annotation without data section";
                continue;
            }
            readU32(&buffer, &remaining); // content length
            const auto dataType = readByteArray(&buffer, 4, &remaining);
            const auto dataLength = readU32(&buffer, &remaining);
            const auto rawData = readByteArray(&buffer, dataLength, &remaining);

            QVariantMap item;
            item.insert(u"author"_s, QString::fromLatin1(author));
            item.insert(u"name"_s, QString::fromLatin1(name));
            item.insert(u"date"_s, QString::fromLatin1(date));
            item.insert(u"dataType"_s, QString::fromLatin1(dataType));
            if (dataType == "txtC"_ba) {
                if (rawData.size() >= 2) {
                    const quint16 bom = (quint16(quint8(rawData[0])) << 8) | quint8(rawData[1]);
                    if (bom == 0xfeff) {
                        QStringDecoder decoder(QStringDecoder::Utf16BE);
                        item.insert(u"text"_s, QString(decoder.decode(rawData.mid(2))));
                    } else if (bom == 0xfffe) {
                        QStringDecoder decoder(QStringDecoder::Utf16LE);
                        item.insert(u"text"_s, QString(decoder.decode(rawData.mid(2))));
                    } else {
                        item.insert(u"text"_s, QString::fromLatin1(rawData));
                    }
                }
            } else if (dataType == "sndA"_ba) {
                item.insert(u"data"_s, rawData);
            } else {
                qWarning() << "unknown annotation data type" << dataType;
                continue;
            }
            result.append(item);
        }

        return result;
    }
};

QT_END_NAMESPACE

#include "anno.moc"
