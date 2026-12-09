// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdabstractlayeritem.h"
#include "qpsdadjustmentlayeritem.h"
#include "qpsdfolderlayeritem.h"
#include "qpsdimagelayeritem.h"
#include "qpsdshapelayeritem.h"
#include "qpsdtextlayeritem.h"
#include "qpsdguilayertreeitemmodel.h"
#include "qpsdplacedlayer.h"
#include "qpsdplacedlayerdata.h"
#include "qpsdguiglobal.h"
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdTextListInfo>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdColorModeData>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdImageResourceBlock>

#include <QtCore/QCborMap>
#include <QtCore/QtEndian>

#include <QtGui/QPainter>
#include <QtGui/QPolygonF>

#include <cmath>

QT_BEGIN_NAMESPACE

namespace {

// A smart object holding more than one frame (a layer converted for the video
// timeline) is a video layer: Photoshop draws its current frame as an opaque
// video frame, i.e. the rendered content is flattened onto black across the
// placed bounds. The layer pixels stored in the file keep the frame's own
// transparency (e.g. an animated opacity inside the smart object), so drawing
// them as-is shows the layers below through the frame. Returns the image with
// the frame flattened, or a null image when the layer is not a video layer.
QImage flattenVideoFrame(const QPsdLayerRecord &record, const QImage &image)
{
    if (image.isNull())
        return {};
    const auto ali = record.additionalLayerInformation();
    if (!ali.contains("SoLd"))
        return {};
    const auto descriptor = ali.value("SoLd").value<QPsdPlacedLayerData>().descriptor().data();
    if (descriptor.value("frameCount").toInt() <= 1)
        return {};

    // Placed bounds in document coordinates: four corners (x, y) clockwise
    // from top-left. Prefer the non-affine transform, which includes
    // perspective; both are identical for affine placements.
    QVariantList corners = descriptor.value("nonAffineTransform").toList();
    if (corners.size() != 8)
        corners = descriptor.value("Trnf").toList();
    if (corners.size() != 8)
        return {};

    const QPointF origin = record.rect().topLeft();
    QPolygonF quad;
    for (int i = 0; i < 8; i += 2)
        quad << QPointF(corners.at(i).toDouble(), corners.at(i + 1).toDouble()) - origin;

    QImage frame(image.size(), QImage::Format_ARGB32_Premultiplied);
    frame.fill(Qt::transparent);
    QPainter painter(&frame);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::black);
    painter.drawPolygon(quad);
    painter.drawImage(0, 0, image);
    painter.end();
    return frame.convertToFormat(QImage::Format_ARGB32);
}

// In a 32 bits/channel document Photoshop keeps colours in linear light: a
// solid colour fill whose descriptor says (Rd, Grn, Bl) paints the float
// pixel value Rd / 255 etc., which imageDataToImage() then encodes to sRGB
// for display. The layer items paint descriptor colours as sRGB, so encode
// the solid colour fill (SoCo) of such a layer before the item is built.
// Returns the record unchanged for any other depth or colour.
QPsdLayerRecord linearSolidColorToSrgb(const QPsdLayerRecord &record)
{
    if (record.imageData().header().depth() != 32)
        return record;
    auto ali = record.additionalLayerInformation();
    const auto socoValue = ali.value("SoCo");
    if (socoValue.metaType() != QMetaType::fromType<QPsdDescriptor>())
        return record;
    auto soco = socoValue.value<QPsdDescriptor>();
    auto socoData = soco.data();
    const auto clrValue = socoData.value("Clr ");
    if (clrValue.metaType() != QMetaType::fromType<QPsdDescriptor>())
        return record;
    auto clr = clrValue.value<QPsdDescriptor>();
    if (clr.classID() != "RGBC" && clr.classID() != "RGBc")
        return record;
    auto clrData = clr.data();
    for (const char *key : {"Rd  ", "Grn ", "Bl  "}) {
        const auto it = clrData.find(key);
        if (it == clrData.end() || !it->canConvert<double>())
            continue;
        const double v = qBound(0.0, it->toDouble() / 255.0, 1.0);
        const double e = v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055;
        // Rounded: the shape item truncates the channel values to integers.
        *it = std::round(e * 255.0);
    }
    clr.setData(clrData);
    socoData.insert("Clr ", QVariant::fromValue(clr));
    soco.setData(socoData);
    ali.insert("SoCo", QVariant::fromValue(soco));
    QPsdLayerRecord converted = record;
    converted.setAdditionalLayerInformation(ali);
    return converted;
}

} // namespace

class QPsdGuiLayerTreeItemModel::Private
{
public:
    Private(const QPsdGuiLayerTreeItemModel *model);
    ~Private();

    QPsdAbstractLayerItem *layerItemObject(const QPsdLayerRecord *layerRecord, QPsdLayerTreeItemModel::FolderType folderType);

    const QPsdGuiLayerTreeItemModel *q;

    QMap<const QPsdLayerRecord *, QPsdAbstractLayerItem *> mapLayerItemObjects;
    QList<QPsdLinkedLayer::LinkedFile> linkedFiles;
    QByteArray iccProfile;
    QImage mergedImage;
    QHash<QString, QImage> patterns;
    // List definitions of the text layers, keyed by layer id (lyid)
    QHash<quint32, QPsdTextListInfo> textListInfos;
    // Document-wide text engine data (global Txt2), parsed on first use
    QByteArray textEngineDataBlock;
    QCborMap textEngineData;
    bool textEngineDataParsed = false;
    qreal globalLightAngle = 120.0;
    qreal globalLightAltitude = 30.0;
};

QPsdGuiLayerTreeItemModel::Private::Private(const QPsdGuiLayerTreeItemModel *model) : q(model)
{
}

QPsdGuiLayerTreeItemModel::Private::~Private()
{
    for (auto it = mapLayerItemObjects.begin(); it != mapLayerItemObjects.end(); ++it) {
        delete it.value();
    }
}

QPsdAbstractLayerItem *QPsdGuiLayerTreeItemModel::Private::layerItemObject(const QPsdLayerRecord *layerRecord,
                                                                           QPsdLayerTreeItemModel::FolderType folderType)
{
    if (!mapLayerItemObjects.contains(layerRecord)) {
        const auto additionalLayerInformation = layerRecord->additionalLayerInformation();

        QPsdAbstractLayerItem *item = nullptr;

        switch (folderType) {
        case QPsdLayerTreeItemModel::FolderType::OpenFolder:
            item = new QPsdFolderLayerItem(*layerRecord, true);
            break;
        case QPsdLayerTreeItemModel::FolderType::ClosedFolder:
            item = new QPsdFolderLayerItem(*layerRecord, false);
            break;
        default: {
            // Known adjustment layer ALI keys
            static const QList<QByteArray> adjustmentKeys = {
                "brit", "levl", "curv", "expA", "vibA", "hue2", "blnc",
                "blwh", "phfl", "mixr", "clrL", "nvrt", "post", "thrs",
                "grdm", "selc", "clrd", "grnA"
            };

            if (additionalLayerInformation.contains("TySh")) {
                const auto layerId = additionalLayerInformation.value("lyid").value<quint32>();
                auto *textItem = new QPsdTextLayerItem(*layerRecord, textListInfos.value(layerId));
                if (!textEngineDataBlock.isEmpty()) {
                    if (!textEngineDataParsed) {
                        textEngineData = QPsdTextLayerItem::parseDocumentEngineData(textEngineDataBlock);
                        textEngineDataParsed = true;
                    }
                    textItem->setDocumentEngineData(textEngineData);
                }
                item = textItem;
            } else if (additionalLayerInformation.contains("vscg") || additionalLayerInformation.contains("SoCo") || additionalLayerInformation.contains("PtFl") || additionalLayerInformation.contains("GdFl")) {
                item = new QPsdShapeLayerItem(linearSolidColorToSrgb(*layerRecord));
            } else {
                // Check for adjustment layer keys
                QByteArray foundKey;
                for (const auto &key : adjustmentKeys) {
                    if (additionalLayerInformation.contains(key)) {
                        foundKey = key;
                        break;
                    }
                }
                if (!foundKey.isEmpty()) {
                    item = new QPsdAdjustmentLayerItem(*layerRecord, foundKey);
                } else {
                    item = new QPsdImageLayerItem(*layerRecord);
                }
            }

            //TODO clipping support

            if (additionalLayerInformation.contains("SoLd")) {
                const auto sold = additionalLayerInformation.value("SoLd").value<QPsdPlacedLayerData>();
                const auto descriptor = sold.descriptor().data();
                if (descriptor.contains("Idnt")) {
                    const auto uniqueId = descriptor.value("Idnt").toString().toLatin1();
                    for (const auto &file : linkedFiles) {
                        if (file.uniqueId == uniqueId) {
                            item->setLinkedFile(file);
                            break;
                        }
                    }
                }
            } else if (additionalLayerInformation.contains("PlLd")) {
                const auto plld = additionalLayerInformation.value("PlLd").value<QPsdPlacedLayer>();
                for (const auto &file : linkedFiles) {
                    if (file.uniqueId == plld.uniqueId()) {
                        item->setLinkedFile(file);
                        break;
                    }
                }
            }

            break;
        } // default
        } // switch

        if (item) {
            item->setIccProfile(iccProfile);
            // After the ICC conversion, so CMYK layers are flattened in sRGB
            if (const QImage frame = flattenVideoFrame(*layerRecord, item->image()); !frame.isNull())
                item->setImage(frame);
            mapLayerItemObjects.insert(layerRecord, item);
        }
    }

    return mapLayerItemObjects.value(layerRecord);
}

QPsdGuiLayerTreeItemModel::QPsdGuiLayerTreeItemModel(QObject *parent)
    : QPsdLayerTreeItemModel{parent}, d{new Private(this)}
{
}

QPsdGuiLayerTreeItemModel::~QPsdGuiLayerTreeItemModel()
{
}

QHash<int, QByteArray> QPsdGuiLayerTreeItemModel::roleNames() const
{
    auto roles = QPsdLayerTreeItemModel::roleNames();
    roles.insert(Roles::LayerItemObjectRole, QByteArrayLiteral("LayerItemObject"));

    return roles;
}

QVariant QPsdGuiLayerTreeItemModel::data(const QModelIndex &index, int role) const
{
    switch (role) {
    case Roles::LayerItemObjectRole:
        return QVariant::fromValue(
            d->layerItemObject(
                QPsdLayerTreeItemModel::data(index, QPsdLayerTreeItemModel::Roles::LayerRecordObjectRole).value<const QPsdLayerRecord *>(),
                QPsdLayerTreeItemModel::data(index, QPsdLayerTreeItemModel::Roles::FolderTypeRole).value<QPsdLayerTreeItemModel::FolderType>()
                ));
    default:
        return QPsdLayerTreeItemModel::data(index, role);
    }
}

qreal QPsdGuiLayerTreeItemModel::globalLightAngle() const
{
    return d->globalLightAngle;
}

qreal QPsdGuiLayerTreeItemModel::globalLightAltitude() const
{
    return d->globalLightAltitude;
}

void QPsdGuiLayerTreeItemModel::fromParser(const QPsdParser &parser)
{
    // Set the current PSD path context for font resolution
    // Note: fileName() is available from the parent class after load() is called
    QPsdTextLayerItem::setCurrentPsdPath(fileName());

    // Before the base class resets the model: layer items are created
    // lazily from data(), which views may call during the reset.
    d->textListInfos.clear();
    {
        const auto records = parser.layerAndMaskInformation().layerInfo().records();
        const auto listInfos = QPsdTextListInfo::fromParser(parser);
        QSet<quint32> ambiguous;
        for (auto it = listInfos.cbegin(); it != listInfos.cend(); ++it) {
            if (it.key() < 0 || it.key() >= records.size() || !it.value().hasListItems())
                continue;
            const auto ali = records.at(it.key()).additionalLayerInformation();
            if (!ali.contains("lyid"))
                continue;
            const auto layerId = ali.value("lyid").value<quint32>();
            if (d->textListInfos.contains(layerId))
                ambiguous.insert(layerId);
            d->textListInfos.insert(layerId, it.value());
        }
        // Layer ids must identify the layer; drop lists of duplicated ids
        for (const auto layerId : std::as_const(ambiguous))
            d->textListInfos.remove(layerId);
    }

    d->textEngineDataBlock = parser.layerAndMaskInformation().additionalLayerInformation().value("Txt2").toByteArray();
    d->textEngineData = QCborMap();
    d->textEngineDataParsed = false;

    d->globalLightAngle = 120.0;
    d->globalLightAltitude = 30.0;
    for (const auto &block : parser.imageResources().imageResourceBlocks()) {
        const QByteArray data = block.data();
        if (data.size() < 4)
            continue;
        const qint32 value = qFromBigEndian<qint32>(data.constData());
        if (block.id() == 1037) // Global Angle
            d->globalLightAngle = value;
        else if (block.id() == 1049) // Global Altitude
            d->globalLightAltitude = value;
    }

    QPsdLayerTreeItemModel::fromParser(parser);

    const auto layerAndMaskInformation = parser.layerAndMaskInformation();
    const auto additionalLayerInformation = layerAndMaskInformation.additionalLayerInformation();

    if (additionalLayerInformation.contains("lnk2")) {
        const auto lnk2 = additionalLayerInformation.value("lnk2").value<QPsdLinkedLayer>();
        d->linkedFiles = lnk2.files();
    }

    // Store the merged image (Image Data section) for fallback rendering
    // This is useful when the PSD has no layer records (e.g., bitmap mode files)
    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    const auto colorModeData = parser.colorModeData();
    const auto iccProfile = parser.iccProfile();
    d->iccProfile = iccProfile;
    d->mergedImage = QtPsdGui::imageDataToImage(imageData, header, colorModeData, iccProfile);
    if (!hasMergedAlpha()) {
        // Extra channels are NOT transparency — strip alpha from merged image
        d->mergedImage = d->mergedImage.convertToFormat(QImage::Format_RGB32);
    }

    // Store pattern images for pattern fill rendering
    for (const auto &key : {"Patt", "Pat2", "Pat3"}) {
        if (additionalLayerInformation.contains(key)) {
            const auto patternMap = additionalLayerInformation.value(key).value<QVariantHash>();
            for (auto it = patternMap.begin(); it != patternMap.end(); ++it) {
                d->patterns.insert(it.key(), it.value().value<QImage>());
            }
        }
    }
}

const QPsdAbstractLayerItem *QPsdGuiLayerTreeItemModel::layerItem(const QModelIndex &index) const
{
    return d->layerItemObject(layerRecord(index), folderType(index));
}

void QPsdGuiLayerTreeItemModel::setLayerItem(const QModelIndex &index, QPsdAbstractLayerItem *item)
{
    const QPsdLayerRecord *record = layerRecord(index);
    if (d->mapLayerItemObjects.contains(record)) {
        delete d->mapLayerItemObjects.take(record);
    }
    if (item) {
        item->setIccProfile(d->iccProfile);
        d->mapLayerItemObjects.insert(record, item);
    }
}

QImage QPsdGuiLayerTreeItemModel::mergedImage() const
{
    return d->mergedImage;
}

QImage QPsdGuiLayerTreeItemModel::documentAlphaMask() const
{
    if (!hasMergedAlpha() || d->mergedImage.isNull() || !d->mergedImage.hasAlphaChannel())
        return QImage();

    // Extract alpha channel from the merged image as a grayscale mask
    const QImage src = d->mergedImage.convertToFormat(QImage::Format_ARGB32);
    QImage mask(src.width(), src.height(), QImage::Format_Grayscale8);
    for (int y = 0; y < src.height(); ++y) {
        const QRgb *srcLine = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        uchar *dstLine = mask.scanLine(y);
        for (int x = 0; x < src.width(); ++x) {
            dstLine[x] = static_cast<uchar>(qAlpha(srcLine[x]));
        }
    }
    // A merged image without a single visible pixel is the placeholder some
    // writers (e.g. ag-psd) store instead of a composite: it says nothing
    // about the layers' coverage, so do not mask the render with it.
    bool anyVisible = false;
    for (int y = 0; y < mask.height() && !anyVisible; ++y) {
        const uchar *line = mask.constScanLine(y);
        for (int x = 0; x < mask.width(); ++x) {
            if (line[x]) {
                anyVisible = true;
                break;
            }
        }
    }
    if (!anyVisible)
        return QImage();
    return mask;
}

QImage QPsdGuiLayerTreeItemModel::patternImage(const QString &patternId) const
{
    return d->patterns.value(patternId);
}

QT_END_NAMESPACE
