// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdlayerandmaskinformation.h"
#include "qpsdfileheader.h"

#include <QtCore/QBuffer>

QT_BEGIN_NAMESPACE

class QPsdLayerAndMaskInformation::Private : public QSharedData
{
public:
    Private();
    QPsdLayerInfo layerInfo;
    QPsdGlobalLayerMaskInfo globalLayerMaskInfo;
    QHash<QByteArray, QVariant> additionalLayerInformation;
    QList<QByteArray> aliKeyOrder;
};

QPsdLayerAndMaskInformation::Private::Private()
{}

QPsdLayerAndMaskInformation::QPsdLayerAndMaskInformation()
    : QPsdSection()
    , d(new Private)
{}

QPsdLayerAndMaskInformation::QPsdLayerAndMaskInformation(QIODevice *source)
    : QPsdLayerAndMaskInformation()
{
    // Layer and Mask Information Section
    // https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/#50577409_75067

    // Length of the layer and mask information section. (**PSB** length is 8 bytes.)
    const quint64 length = readLength(source);
    EnsureSeek es(source, length);

    if (length == 0) {
        return;
    }
    d->layerInfo = QPsdLayerInfo(source);
    d->globalLayerMaskInfo = QPsdGlobalLayerMaskInfo(source);

    while (es.bytesAvailable() > 12) {
        QPsdAdditionalLayerInformation ali(source, 4);
        d->additionalLayerInformation.insert(ali.key(), ali.data());
        d->aliKeyOrder.append(ali.key());
    }

    // 32-bit files store the layers in Lr32 instead of the regular layer info.
    // (Lr16 is deliberately not unpacked: the writer round-trip would then emit the layers twice.)
    if (d->layerInfo.records().isEmpty()) {
        const QByteArray raw = d->additionalLayerInformation.value("Lr32").toByteArray();
        if (!raw.isEmpty()) {
            QBuffer buffer;
            buffer.setData(raw);
            buffer.setProperty("_q_psdFileVersion", source->property("_q_psdFileVersion"));
            buffer.open(QIODevice::ReadOnly);
            d->layerInfo = QPsdLayerInfo(&buffer, raw.size());
        }
    }
}

QPsdLayerAndMaskInformation::QPsdLayerAndMaskInformation(const QPsdLayerAndMaskInformation &other)
    : QPsdSection(other)
    , d(other.d)
{}

QPsdLayerAndMaskInformation &QPsdLayerAndMaskInformation::operator=(const QPsdLayerAndMaskInformation &other)
{
    if (this != &other) {
        QPsdSection::operator=(other);
        d.operator=(other.d);
    }
    return *this;
}

QPsdLayerAndMaskInformation::~QPsdLayerAndMaskInformation() = default;

QPsdLayerInfo QPsdLayerAndMaskInformation::layerInfo() const
{
    return d->layerInfo;
}

QPsdGlobalLayerMaskInfo QPsdLayerAndMaskInformation::globalLayerMaskInfo() const
{
    return d->globalLayerMaskInfo;
}

QHash<QByteArray, QVariant> QPsdLayerAndMaskInformation::additionalLayerInformation() const
{
    return d->additionalLayerInformation;
}

QList<QByteArray> QPsdLayerAndMaskInformation::aliKeyOrder() const
{
    return d->aliKeyOrder;
}

bool QPsdLayerAndMaskInformation::hasMergedAlpha() const
{
    return d->layerInfo.hasMergedAlpha();
}

void QPsdLayerAndMaskInformation::setLayerInfo(const QPsdLayerInfo &layerInfo)
{
    d->layerInfo = layerInfo;
}

void QPsdLayerAndMaskInformation::setGlobalLayerMaskInfo(const QPsdGlobalLayerMaskInfo &globalLayerMaskInfo)
{
    d->globalLayerMaskInfo = globalLayerMaskInfo;
}

void QPsdLayerAndMaskInformation::setAdditionalLayerInformation(const QHash<QByteArray, QVariant> &info)
{
    d->additionalLayerInformation = info;
}

void QPsdLayerAndMaskInformation::setFileHeader(const QPsdFileHeader &fileHeader)
{
    d->layerInfo.setFileHeader(fileHeader);
}

QT_END_NAMESPACE
