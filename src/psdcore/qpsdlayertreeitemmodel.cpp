// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdlayertreeitemmodel.h"
#include "qpsddescriptor.h"
#include "qpsdlayerrecord.h"
#include "qpsdparser.h"
#include "qpsdresolutioninfo.h"
#include "qpsdsectiondividersetting.h"

#include <QtCore/QFileInfo>
#include <QtCore/QVariant>

QT_BEGIN_NAMESPACE

class QPsdLayerTreeItemModel::Private
{
public:
    struct Node {
        qint32 recordIndex;
        quint32 layerId;
        qint32 parentNodeIndex;
        enum FolderType folderType;
        bool isCloseFolder;
    };

    struct IndexInfo {
        int row = -1;
        qint32 nodeIndex = -1;
    };

    Private(const ::QPsdLayerTreeItemModel *model);
    ~Private();

    bool isValidIndex(const QModelIndex &index) const;

    const ::QPsdLayerTreeItemModel *q;
    QString fileName;
    QFileInfo fileInfo;
    QString errorMessage;

    QPsdFileHeader fileHeader;
    QList<QPsdLayerRecord> layerRecords;
    QList<Node> treeNodeList;
    QList<int> groupIDs;
    QMultiMap<int, IndexInfo> groupsMap;
    QList<IndexInfo> clippingMasks;
    QPsdResolutionInfo resolutionInfo;
    QPsdFilterMask filterMask;
    bool hasMergedAlpha = false;
};

QPsdLayerTreeItemModel::Private::Private(const ::QPsdLayerTreeItemModel *model) : q(model)
{
}

QPsdLayerTreeItemModel::Private::~Private()
{
}

bool QPsdLayerTreeItemModel::Private::isValidIndex(const QModelIndex &index) const
{
    return index.isValid() && index.model() == q;
}

QPsdLayerTreeItemModel::QPsdLayerTreeItemModel(QObject *parent)
    : QAbstractItemModel(parent), d(new Private(this))
{
}

QPsdLayerTreeItemModel::~QPsdLayerTreeItemModel()
{
}

QHash<int, QByteArray> QPsdLayerTreeItemModel::roleNames() const
{
    auto roles = QAbstractItemModel::roleNames();
    roles.insert(Roles::LayerIdRole, QByteArrayLiteral("LayerId"));
    roles.insert(Roles::NameRole, QByteArrayLiteral("Name"));
    roles.insert(Roles::RectRole, QByteArrayLiteral("Rect"));
    roles.insert(Roles::LayerRecordObjectRole, QByteArrayLiteral("LayerRecordObject"));
    roles.insert(Roles::FolderTypeRole, QByteArrayLiteral("FolderType"));
    roles.insert(Roles::GroupIndexesRole, QByteArrayLiteral("GroupIndexes"));
    roles.insert(Roles::ClippingMaskIndexRole, QByteArrayLiteral("ClippingMaskIndex"));

    return roles;
}

QModelIndex QPsdLayerTreeItemModel::index(int row, int column, const QModelIndex &parent) const
{
    if (d->layerRecords.size() == 0 || d->treeNodeList.size() == 0) {
        return {};
    }

    qint32 parentNodeIndex = -1;
    if (parent.isValid()) {
        parentNodeIndex = parent.internalId();
    }

    int r = -1;
    int i = d->treeNodeList.size();
    for (auto it = d->treeNodeList.crbegin(); it != d->treeNodeList.crend(); ++it) {
        const auto node = *it;
        i--;
        if (node.isCloseFolder)
            continue;
        if (node.parentNodeIndex == parentNodeIndex) {
            r++;
            if (r == row) {
                return createIndex(row, column, i);
            }
        }
    }

    return {};
}

QModelIndex QPsdLayerTreeItemModel::parent(const QModelIndex &index) const
{
    if (!d->isValidIndex(index)) {
        return {};
    }

    qint32 nodeIndex = index.internalId();
    if (nodeIndex < 0 || d->treeNodeList.size() <= nodeIndex) {
        return {};
    }

    const auto &node = d->treeNodeList.at(nodeIndex);
    qint32 parentNodeIndex = node.parentNodeIndex;

    if (parentNodeIndex < 0 || d->treeNodeList.size() <= parentNodeIndex) {
        return {};
    }
    const auto &parentNode = d->treeNodeList.at(parentNodeIndex);
    qint32 grandParentNodeIndex = parentNode.parentNodeIndex;

    int r = -1;
    int i = d->treeNodeList.size();
    for (auto it = d->treeNodeList.crbegin(); it != d->treeNodeList.crend(); ++it) {
        const auto node = *it;
        i--;
        if (node.isCloseFolder)
            continue;
        if (node.parentNodeIndex == grandParentNodeIndex) {
            r++;
            if (i == parentNodeIndex) {
                return createIndex(r, 0, i);
            }
        }
    }

    return {};
}

int QPsdLayerTreeItemModel::rowCount(const QModelIndex &parent) const
{
    if (d->layerRecords.size() == 0 || d->treeNodeList.size() == 0) {
        return 0;
    }

    qint32 parentNodeIndex = parent.isValid() ? parent.internalId() : -1;
    int count = 0;
    for (auto it = d->treeNodeList.crbegin(); it != d->treeNodeList.crend(); ++it) {
        const auto node = *it;

        if (node.parentNodeIndex == parentNodeIndex) {
            // Bounding dividers are not rows. This also covers stray ones.
            if (node.isCloseFolder) {
                continue;
            }

            count++;
        }
    }

    return count;
}

int QPsdLayerTreeItemModel::columnCount(const QModelIndex &parent) const
{
    Q_UNUSED(parent);
    return 2;
}

QVariant QPsdLayerTreeItemModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return {};

    switch (role) {
    case Qt::DisplayRole:
        switch (index.column()) {
        case Column::LayerIdColumn:
            return QString::number(layerId(index));
        case Column::NameColumn:
            return layerName(index);
        default:
            break;
        }
        break;
    case Qt::CheckStateRole:
        switch (index.column()) {
        case Column::FolderTypeColumn:
            switch (folderType(index)) {
            case FolderType::OpenFolder:
                return Qt::Checked;
            case FolderType::ClosedFolder:
                return Qt::Unchecked;
            default:
                break;
            }
            break;
        default:
            break;
        }
        break;
    case Roles::LayerIdRole:
        return QString::number(layerId(index));
    case Roles::NameRole:
        return layerName(index);
    case Roles::RectRole:
        return QVariant::fromValue(rect(index));
    case Roles::LayerRecordObjectRole:
        return QVariant::fromValue(layerRecord(index));
    case Roles::FolderTypeRole:
        return QVariant::fromValue(folderType(index));
    case Roles::GroupIndexesRole: {
        const auto list = groupIndexes(index);
        QList<QVariant> result;
        for (const auto &index : list) {
            result.append(QVariant::fromValue(index));
        }
        return QVariant(result); }
    case Roles::ClippingMaskIndexRole:
        return QVariant::fromValue(clippingMaskIndex(index));
    default:
        break;
    }

    return {};
}

void QPsdLayerTreeItemModel::fromParser(const QPsdParser &parser)
{
    beginResetModel();

    d->treeNodeList.clear();
    d->groupIDs.clear();
    d->groupsMap.clear();
    d->clippingMasks.clear();

    d->fileHeader = parser.fileHeader();
    const auto imageResources = parser.imageResources();

    // https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/#50577409_38034
    for (const auto &block : imageResources.imageResourceBlocks()) {
        switch (block.id()) {
        case 1005: { // ResolutionInfo - Contains the DPI/PPI of the image
            d->resolutionInfo = QPsdResolutionInfo(block);
            break; }
        case 1026: { // Layers group information. 2 bytes per layer containing a group ID for the dragging groups. Layers in a group have the same group ID.
            const QByteArray groupData = block.data();
            const quint16 *p = reinterpret_cast<const quint16 *>(groupData.constData());
            for (int i = 0; i < groupData.size() / 2; i++) {
                const auto id = *p++;
                d->groupIDs.append(id);
            }
            break; }
        case 1082: // (Photoshop CS5) Print Information. 4 bytes (descriptor version = 16), Descriptor (see See Descriptor structure) Information about the current print settings in the document. The color management options.
        case 1083: // (Photoshop CS5) Print Style. 4 bytes (descriptor version = 16), Descriptor (see See Descriptor structure) Information about the current print style in the document. The printing marks, labels, ornaments, etc.
        {
            QPsdDescriptor descriptor(block.data(), 16);
            qDebug() << descriptor;

            break; }
        default:
            qWarning() << "Image Resource ID" << block.id() << "not supported for " << block.name();
            break;
        }
    }
    const auto layerAndMaskInformation = parser.layerAndMaskInformation();
    d->hasMergedAlpha = layerAndMaskInformation.hasMergedAlpha();
    const auto layers = layerAndMaskInformation.layerInfo();
    d->layerRecords = layers.records();
    const auto channelImageData = layers.channelImageData();

    qint32 parentNodeIndex = -1;
    QList<int> rowStack;
    QList<QList<int>> pendingClipped = { {} };
    d->clippingMasks = QList<Private::IndexInfo>(d->layerRecords.size());
    int row = -1;
    qint32 i = d->layerRecords.size();
    std::for_each(d->layerRecords.rbegin(), d->layerRecords.rend(), [&](auto &record) {
        i--;
        auto imageData = channelImageData.at(i);
        imageData.setHeader(d->fileHeader);
        record.setImageData(imageData);

        const auto additionalLayerInformation = record.additionalLayerInformation();

        bool isCloseFolder = false;
        enum FolderType folderType = FolderType::NotFolder;

        // Layer structure
        if (additionalLayerInformation.contains("lsdk")) {
            const auto lsdk = additionalLayerInformation.value("lsdk").template value<QPsdSectionDividerSetting>();
            switch (lsdk.type()) {
            case QPsdSectionDividerSetting::OpenFolder:
                folderType = FolderType::OpenFolder;
                break;
            case QPsdSectionDividerSetting::ClosedFolder:
                folderType = FolderType::ClosedFolder;
                break;
            case QPsdSectionDividerSetting::BoundingSectionDivider:
                isCloseFolder = true;
                break;
            default:
                break;
            }
        } else {
            const auto lsct = additionalLayerInformation.value("lsct").template value<QPsdSectionDividerSetting>();
            switch (lsct.type()) {
            case QPsdSectionDividerSetting::OpenFolder:
                folderType = FolderType::OpenFolder;
                break;
            case QPsdSectionDividerSetting::ClosedFolder:
                folderType = FolderType::ClosedFolder;
                break;
            case QPsdSectionDividerSetting::BoundingSectionDivider:
                isCloseFolder = true;
                break;
            default:
                break;
            }
        }

        // A bounding divider without a matching open folder (seen in real
        // files) is treated like Photoshop and psd-tools do: it is ignored and
        // the layers stay at the current level.
        const bool isStrayClose = isCloseFolder && rowStack.isEmpty();

        if (!isCloseFolder)
            row++;
        Private::IndexInfo indexInfo;
        if (!isCloseFolder) {
            indexInfo = { row, i };

            if (i < d->groupIDs.size()) {
                const auto groupID = d->groupIDs.at(i);
                if (groupID > 0) {
                    d->groupsMap.insert(groupID, indexInfo);
                }
            }

            // Clipped layers (read top to bottom) attach to the next base
            // layer of the same level. Pending ones are kept per folder level.
            if (record.clipping() == QPsdLayerRecord::Clipping::Base) {
                for (const int clipped : std::as_const(pendingClipped.last()))
                    d->clippingMasks[clipped] = indexInfo;
                pendingClipped.last().clear();
            } else {
                pendingClipped.last().append(i);
            }
        }

        if (isCloseFolder && !isStrayClose) {
            row = rowStack.takeLast();
            pendingClipped.removeLast();
        } else if (folderType != FolderType::NotFolder) {
            rowStack.push_back(row);
            row = -1;
            pendingClipped.append(QList<int>());
        }

        // Layer ID
        const auto lyid = additionalLayerInformation.value("lyid").template value<quint32>();

        d->treeNodeList.prepend(QPsdLayerTreeItemModel::Private::Node {
            i,
            lyid,
            parentNodeIndex,
            folderType,
            isCloseFolder,
        });

        if (folderType != FolderType::NotFolder) {
            parentNodeIndex = i;
        }

        if (isCloseFolder && !isStrayClose) {
            const QPsdLayerTreeItemModel::Private::Node node = d->treeNodeList.at(parentNodeIndex - i);
            parentNodeIndex = node.parentNodeIndex;
        }
    });

    const auto additionalLayerInformation = layerAndMaskInformation.additionalLayerInformation();
    if (additionalLayerInformation.contains("FMsk")) {
        d->filterMask = additionalLayerInformation.value("FMsk").value<QPsdFilterMask>();
    }
    endResetModel();
}

QSize QPsdLayerTreeItemModel::size() const
{
    return d->fileHeader.size();
}

qint32 QPsdLayerTreeItemModel::layerId(const QModelIndex &index) const
{
    int nodeIndex = index.internalId();
    const auto node = d->treeNodeList.at(nodeIndex);

    return node.layerId;
}

QString QPsdLayerTreeItemModel::layerName(const QModelIndex &index) const
{
    const auto *layerRecord = this->layerRecord(index);
    const auto additionalLayerInformation = layerRecord->additionalLayerInformation();

    // Layer name
    if (additionalLayerInformation.contains("luni")) {
        return additionalLayerInformation.value("luni").toString();
    } else {
        return QString::fromUtf8(layerRecord->name());
    }
}

QRect QPsdLayerTreeItemModel::rect(const QModelIndex &index) const
{
    int nodeIndex = index.internalId();

    return d->layerRecords.at(nodeIndex).rect();
}

const QPsdLayerRecord *QPsdLayerTreeItemModel::layerRecord(const QModelIndex &index) const
{
    int nodeIndex = index.internalId();

    return &(d->layerRecords.at(nodeIndex));
}

QPsdLayerTreeItemModel::FolderType QPsdLayerTreeItemModel::folderType(const QModelIndex &index) const
{
    int nodeIndex = index.internalId();
    const auto node = d->treeNodeList.at(nodeIndex);

    return node.folderType;
}

QList<QPersistentModelIndex> QPsdLayerTreeItemModel::groupIndexes(const QModelIndex &index) const
{
    QList<QPersistentModelIndex> ret;
    int nodeIndex = index.internalId();
    if (d->groupIDs.length() - 1 < nodeIndex) {
        qWarning() << "Illiegal group indexes access at" << nodeIndex << "for" << d->groupIDs;
        return ret;
    }
    const auto list = d->groupsMap.values(d->groupIDs.at(nodeIndex));
    for (const auto &info : list) {
        ret.append(createIndex(info.row, 0, info.nodeIndex));
    }
    return ret;
}

QPersistentModelIndex QPsdLayerTreeItemModel::clippingMaskIndex(const QModelIndex &index) const
{
    int nodeIndex = index.internalId();
    const auto &info = d->clippingMasks.at(nodeIndex);
    return createIndex(info.row, 0, info.nodeIndex);
}

QFileInfo QPsdLayerTreeItemModel::fileInfo() const
{
    return d->fileInfo;
}

QString QPsdLayerTreeItemModel::fileName() const
{
    return d->fileName;
}

QString QPsdLayerTreeItemModel::errorMessage() const
{
    return d->errorMessage;
}

QPsdFileHeader::ColorMode QPsdLayerTreeItemModel::colorMode() const
{
    return d->fileHeader.colorMode();
}

quint16 QPsdLayerTreeItemModel::channels() const
{
    return d->fileHeader.channels();
}

QPsdResolutionInfo QPsdLayerTreeItemModel::resolutionInfo() const
{
    return d->resolutionInfo;
}

QPsdFilterMask QPsdLayerTreeItemModel::filterMask() const
{
    return d->filterMask;
}

bool QPsdLayerTreeItemModel::hasMergedAlpha() const
{
    return d->hasMergedAlpha;
}

void QPsdLayerTreeItemModel::load(const QString &fileName)
{
    d->fileInfo = QFileInfo(fileName);
    d->fileName = fileName;
    if (!d->fileInfo.exists()) {
        setErrorMessage(tr("File not found"));
        return;
    }
    emit fileInfoChanged(d->fileInfo);

    QPsdParser parser;
    parser.load(fileName);

    fromParser(parser);

    const auto header = parser.fileHeader();
    if (!header.errorString().isEmpty()) {
        setErrorMessage(header.errorString());
        return;
    }
}

void QPsdLayerTreeItemModel::setErrorMessage(const QString &errorMessage)
{
    if (d->errorMessage == errorMessage) return;
    d->errorMessage = errorMessage;
    emit errorOccurred(errorMessage);
}

QT_END_NAMESPACE
