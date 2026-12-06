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

// Looks at the header of the additional layer information block that
// QPsdAdditionalLayerInformation would read next, without consuming it, and
// returns whether the whole block lies within the next \a available bytes.
static bool additionalLayerInformationFits(QIODevice *source, qint64 available, bool psb)
{
    // QPsdAdditionalLayerInformation skips to the first '8' in the next 40 bytes.
    const QByteArray head = source->peek(qMin<qint64>(available, 40 + 16));
    qsizetype offset = head.left(40).indexOf('8');
    if (offset < 0)
        offset = 0;
    const QByteArray signature = head.mid(offset, 4);
    if (signature != "8BIM" && signature != "8B64") {
        qWarning() << "QPsdLayerAndMaskInformation: additional layer information expected, found" << signature;
        return false;
    }
    const QByteArray key = head.mid(offset + 4, 4);
    // Same rule as QPsdAdditionalLayerInformation: these keys, and blocks
    // signed '8B64', have an 8 byte length in PSB.
    static const QByteArrayList psbLongKeys = {
        "LMsk", "Lr16", "Lr32", "Layr", "Mt16", "Mt32", "Mtrn", "Alph", "FMsk", "lnk2", "FEid", "FXid", "PxSD",
    };
    const bool longLength = psb && (signature == "8B64" || psbLongKeys.contains(key));
    const qsizetype lengthSize = longLength ? 8 : 4;
    if (head.size() < offset + 8 + lengthSize) {
        qWarning() << "QPsdLayerAndMaskInformation: additional layer information" << key << "is truncated";
        return false;
    }
    const char *lengthData = head.constData() + offset + 8;
    const quint64 length = longLength ? qFromBigEndian<quint64>(lengthData) : qFromBigEndian<quint32>(lengthData);
    const quint64 rest = quint64(available) - quint64(offset + 8 + lengthSize);
    if (length > rest) {
        qWarning() << "QPsdLayerAndMaskInformation: additional layer information" << key
                   << "claims" << length << "bytes with only" << rest << "left";
        return false;
    }
    return true;
}

QPsdLayerAndMaskInformation::QPsdLayerAndMaskInformation(QIODevice *source)
    : QPsdLayerAndMaskInformation()
{
    // Layer and Mask Information Section
    // https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/#50577409_75067

    // Length of the layer and mask information section. (**PSB** length is 8 bytes.)
    const quint64 lengthSize = isPsb(source) ? 8 : 4;
    if (boundedLength(source, lengthSize) < lengthSize) {
        // Consume the partial length so that nobody takes it for the next section.
        source->skip(lengthSize);
        setErrorString("Layer and mask information truncated"_L1);
        return;
    }
    const quint64 claimedLength = readLength(source);
    // The length comes from the file: never go beyond the bytes that are left.
    const quint64 length = boundedLength(source, claimedLength);
    if (length < claimedLength)
        qWarning("QPsdLayerAndMaskInformation: length %llu exceeds the %llu bytes left", claimedLength, length);
    EnsureSeek es(source, length);

    if (length == 0) {
        return;
    }
    // Layer info length (4, **PSB** 8)
    if (es.bytesAvailable() < qint64(lengthSize)) {
        setErrorString("Layer and mask information truncated"_L1);
        return;
    }
    d->layerInfo = QPsdLayerInfo(source);
    // Global layer mask info length (4). The section may end before it.
    if (es.bytesAvailable() >= 4)
        d->globalLayerMaskInfo = QPsdGlobalLayerMaskInfo(source);

    while (es.bytesAvailable() > 12) {
        // A block that is cut off by the end of the section, or that does not
        // start with a signature, ends the list: its parser must not be run
        // on data that is not there.
        if (!additionalLayerInformationFits(source, es.bytesAvailable(), isPsb(source))) {
            setErrorString("Additional layer information truncated or invalid"_L1);
            break;
        }
        QPsdAdditionalLayerInformation ali(source, 4);
        d->additionalLayerInformation.insert(ali.key(), ali.data());
        d->aliKeyOrder.append(ali.key());
    }

    // 16-bit and 32-bit files store the layers in Lr16 / Lr32 instead of the
    // regular layer info. (The writer re-emits that block verbatim and then
    // leaves the regular layer info empty.)
    if (d->layerInfo.records().isEmpty()) {
        QByteArray raw = d->additionalLayerInformation.value("Lr32").toByteArray();
        if (raw.isEmpty())
            raw = d->additionalLayerInformation.value("Lr16").toByteArray();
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
