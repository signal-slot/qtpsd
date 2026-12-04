// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdparser.h"

#include <QtCore/QFile>

QT_BEGIN_NAMESPACE

class QPsdParser::Private : public QSharedData
{
public:
    QPsdFileHeader fileHeader;
    QPsdColorModeData colorModeData;
    QPsdImageResources imageResources;
    QPsdLayerAndMaskInformation layerAndMaskInformation;
    QPsdImageData imageData;
};

QPsdParser::QPsdParser()
    : d(new Private)
{}

QPsdParser::QPsdParser(const QPsdParser &other)
    : d(other.d)
{}

QPsdParser &QPsdParser::operator=(const QPsdParser &other)
{
    if (this != &other)
        d.operator=(other.d);
    return *this;
}

QPsdParser::~QPsdParser() = default;

void QPsdParser::load(const QString &psd)
{
    QFile file(psd);
    if (!file.open(QFile::ReadOnly)) {
        qWarning() << file.errorString();
        return;
    }

    // A section that cannot go on (bad signature, truncated data, ...) closes
    // the device. Parsing stops there; the sections read so far are kept and
    // the remaining ones stay empty.
    d->fileHeader = QPsdFileHeader(&file);
    if (!file.isOpen())
        return;
    if (file.atEnd()) {
        qWarning("QPsdParser: %ls ends after the file header", qUtf16Printable(psd));
        return;
    }

    d->colorModeData = QPsdColorModeData(&file);
    if (!file.isOpen())
        return;
    if (file.atEnd()) {
        qWarning("QPsdParser: %ls ends after the color mode data", qUtf16Printable(psd));
        return;
    }

    d->imageResources = QPsdImageResources(&file);
    if (!file.isOpen())
        return;
    if (file.atEnd()) {
        qWarning("QPsdParser: %ls ends after the image resources", qUtf16Printable(psd));
        return;
    }

    d->layerAndMaskInformation = QPsdLayerAndMaskInformation(&file);
    if (!file.isOpen())
        return;

    // Set file header on layer info so layer records have proper document size
    d->layerAndMaskInformation.setFileHeader(d->fileHeader);

    // The image data section starts with a 2 byte compression method.
    if (file.size() - file.pos() < 2) {
        qWarning("QPsdParser: %ls ends before the image data", qUtf16Printable(psd));
        return;
    }

    d->imageData = QPsdImageData(d->fileHeader, &file);
    if (!file.isOpen())
        return;

    file.close();
}

QPsdFileHeader QPsdParser::fileHeader() const
{
    return d->fileHeader;
}

QPsdColorModeData QPsdParser::colorModeData() const
{
    return d->colorModeData;
}

QPsdImageResources QPsdParser::imageResources() const
{
    return d->imageResources;
}

QPsdLayerAndMaskInformation QPsdParser::layerAndMaskInformation() const
{
    return d->layerAndMaskInformation;
}

QPsdImageData QPsdParser::imageData() const
{
    return d->imageData;
}

void QPsdParser::setFileHeader(const QPsdFileHeader &header)
{
    d->fileHeader = header;
}

void QPsdParser::setColorModeData(const QPsdColorModeData &data)
{
    d->colorModeData = data;
}

void QPsdParser::setImageResources(const QPsdImageResources &resources)
{
    d->imageResources = resources;
}

void QPsdParser::setLayerAndMaskInformation(const QPsdLayerAndMaskInformation &info)
{
    d->layerAndMaskInformation = info;
}

void QPsdParser::setImageData(const QPsdImageData &data)
{
    d->imageData = data;
}

QByteArray QPsdParser::iccProfile() const
{
    // ICC Profile resource ID is 0x040F (1039)
    constexpr quint16 IccProfileResourceId = 0x040F;

    const auto blocks = d->imageResources.imageResourceBlocks();
    for (const auto &block : blocks) {
        if (block.id() == IccProfileResourceId) {
            return block.data();
        }
    }
    return QByteArray();
}

QT_END_NAMESPACE
