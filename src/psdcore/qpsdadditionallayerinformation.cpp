// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdadditionallayerinformation.h"
#include "qpsdadditionallayerinformationplugin.h"

#include <limits>

QT_BEGIN_NAMESPACE

Q_LOGGING_CATEGORY(lcQPsdAdditionalLayerInformation, "qt.psdcore.additionalinformation")

class QPsdAdditionalLayerInformation::Private : public QSharedData
{
public:
    QByteArray key;
    QVariant data;
};

QPsdAdditionalLayerInformation::QPsdAdditionalLayerInformation()
    : QPsdSection()
    , d(new Private)
{}

QPsdAdditionalLayerInformation::QPsdAdditionalLayerInformation(QIODevice *source, int padding)
    : QPsdAdditionalLayerInformation()
{
    // Additional Layer Information
    // https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/#50577409_71546

    QByteArray peek4 = source->peek(40);
    if (peek4.indexOf('8') > 0) {
        qWarning() << "skipping" << peek4.indexOf('8') << "bytes to find right signature";
        source->read(peek4.indexOf('8'));
    }
    // Signature: '8BIM' or '8B64'
    const auto signature = readByteArray(source, 4);
    if (signature != "8BIM" && signature != "8B64") {
        qWarning() << "Additional layer information: bad signature" << signature << "at" << (source->pos() - 4)
                   << "- ignoring the remaining blocks";
        // Callers loop while their own EnsureSeek has bytes left. Move to the end of the
        // device so that loop stops; their EnsureSeek restores the position afterwards.
        // The blocks read so far are kept. The key stays empty.
        if (!source->isSequential())
            source->seek(source->size());
        else
            source->readAll();
        return;
    }

    // Key: a 4-character code (See individual sections)
    d->key = readByteArray(source, 4);

    // Length data below, rounded up to an even byte count.
    // (**PSB**, the following keys have a length count of 8 bytes: LMsk, Lr16, Lr32, Layr, Mt16, Mt32, Mtrn, Alph, FMsk, lnk2, FEid, FXid, PxSD.
    static const QByteArrayList psbLongKeys = {
        "LMsk", "Lr16", "Lr32", "Layr", "Mt16", "Mt32", "Mtrn", "Alph", "FMsk", "lnk2", "FEid", "FXid", "PxSD",
    };
    // Photoshop also writes other keys (e.g. cinf) with an 8-byte length in PSB
    // and marks those blocks with the '8B64' signature.
    const bool longLength = isPsb(source) && (signature == "8B64" || psbLongKeys.contains(d->key));
    // The 8-byte length is bounded to the bytes left in the device (see boundedLength()).
    const quint64 fullLength = longLength ? readBoundedU64(source) : readU32(source);
    EnsureSeek es(source, fullLength, padding);
    // Plugins take a 32-bit length; no block of a readable file comes close to 4 GiB.
    const quint32 length = quint32(qMin<quint64>(fullLength, std::numeric_limits<quint32>::max()));

    auto plugin = QPsdAdditionalLayerInformationPlugin::plugin(d->key);
    if (plugin) {
        qCDebug(lcQPsdAdditionalLayerInformation) << (void *)source->pos() << d->key << length;
        const qint64 start = source->pos();
        d->data = plugin->parse(source, length);
        // The length of a block includes up to 3 zero bytes of alignment
        // padding, which plugins need not consume.
        const qint64 consumed = source->pos() - start;
        const qint64 rest = qint64(length) - consumed;
        bool paddingOnly = rest == 0;
        if (rest > 0 && rest < 4) {
            const QByteArray tail = source->peek(rest);
            paddingOnly = tail.size() == rest && tail == QByteArray(rest, '\0');
        }
        if (!paddingOnly)
            qWarning() << d->key << "plugin consumed" << consumed << "bytes of" << length;
        qCDebug(lcQPsdAdditionalLayerInformation) << (void *)source->pos() << d->key << d->data;
    } else {
        QByteArray data;
        if (es.bytesAvailable() > 0)
            data = source->read(es.bytesAvailable());
        d->data = data;
        if (data.size() > 32) {
            data.resize(32);
            data.append("...");
        }
        qWarning() << source->pos() << d->key << length << "not supported" << data;
    }
}

QPsdAdditionalLayerInformation::QPsdAdditionalLayerInformation(const QPsdAdditionalLayerInformation &other)
    : QPsdSection(other)
    , d(other.d)
{}

QPsdAdditionalLayerInformation &QPsdAdditionalLayerInformation::operator=(const QPsdAdditionalLayerInformation &other)
{
    if (this != &other) {
        QPsdSection::operator=(other);
        d.operator=(other.d);
    }
    return *this;
}

QPsdAdditionalLayerInformation::~QPsdAdditionalLayerInformation() = default;

QByteArray QPsdAdditionalLayerInformation::key() const
{
    return d->key;
}

QVariant QPsdAdditionalLayerInformation::data() const
{
    return d->data;
}

QT_END_NAMESPACE
