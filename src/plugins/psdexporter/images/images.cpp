// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdexporterplugin.h>
#include <QtGui/QImage>
#include <QtCore/QDir>
#include <QtCore/QFile>

QT_BEGIN_NAMESPACE

class QPsdExporterImagesPlugin : public QPsdExporterPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdExporterFactoryInterface" FILE "images.json")
public:
    int priority() const override { return 100; }
    QIcon icon() const override {
        auto mimeType = mimeDatabase.mimeTypeForName("image/png");
        return QIcon::fromTheme(mimeType.iconName());
    }
    QString name() const override {
        return tr("&Images");
    }
    ExportType exportType() const override { return QPsdExporterPlugin::Directory; }

    bool exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const override;
};

bool QPsdExporterImagesPlugin::exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const
{
    beginUnsupportedReport(to);
    const auto imageScaling = config.imageScaling;
    std::function<void(const QModelIndex &, QDir *)> traverseTree;
    traverseTree = [&](const QModelIndex &index, QDir *directory) {
        bool isFolder = false;
        QString folderName;
        if (index.isValid()) {
            const auto *item = model->layerItem(index);
            switch (item->type()) {
            case QPsdAbstractLayerItem::Folder: {
                const auto *folder = dynamic_cast<const QPsdFolderLayerItem *>(item);
                folderName = folder->name();
                directory->mkdir(folderName);
                directory->cd(folderName);
                isFolder = true;
                break; }
            case QPsdAbstractLayerItem::Image: {
                const auto *imageItem = dynamic_cast<const QPsdImageLayerItem *>(item);
                const auto linkedFile = imageItem->linkedFile();
                if (!linkedFile.data.isEmpty()) {
                    const QFileInfo fi(linkedFile.name);
                    const QString uniqueName = imageFileName(linkedFile.name, fi.suffix(), linkedFile.uniqueId);
                    if (imageScaling) {
                        QImage qimage = imageItem->linkedImage();
                        if (!qimage.isNull()) {
                            qimage = qimage.scaled(item->rect().size(), Qt::KeepAspectRatio);
                            qimage = imageItem->applyGradient(qimage);
                            if (!qimage.save(directory->filePath(uniqueName))) {
                                // Write-unsupported format (e.g. PDF) -> PNG fallback
                                const QString name = imageFileName(linkedFile.name, "png"_L1, linkedFile.uniqueId);
                                qimage.save(directory->filePath(name));
                            }
                        } else {
                            // linkedImage() failed -> baked raster + PNG
                            QImage fallback = item->image().scaled(item->rect().size(), Qt::KeepAspectRatio);
                            fallback = imageItem->applyGradient(fallback);
                            fallback.save(directory->filePath(item->name() + ".png"_L1));
                        }
                    } else {
                        // No scaling -> write raw linked file data directly
                        if (imageItem->gradient()) {
                            // Has gradient -> must rasterize with gradient applied
                            QImage qimage = imageItem->linkedImage();
                            if (qimage.isNull())
                                qimage = item->image();
                            qimage = imageItem->applyGradient(qimage);
                            qimage.save(directory->filePath(item->name() + ".png"_L1));
                        } else {
                            QFile f(directory->filePath(uniqueName));
                            if (f.open(QIODevice::WriteOnly))
                                f.write(linkedFile.data);
                        }
                    }
                } else {
                    // No linked data -> baked raster + PNG
                    QImage image = item->image();
                    if (imageScaling)
                        image = image.scaled(item->rect().size(), Qt::KeepAspectRatio);
                    image = imageItem->applyGradient(image);
                    image.save(directory->filePath(item->name() + ".png"_L1));
                }
                break; }
            default:
                break;
            }
        }

        for (int i = 0; i < model->rowCount(index); i++) {
            traverseTree(model->index(i, 0, index), directory);
        }

        if (isFolder) {
            bool isEmpty = directory->isEmpty();
            directory->cdUp();
            if (isEmpty)
                directory->rmdir(folderName);
        }
    };

    QDir dir(to);
    traverseTree(QModelIndex{}, &dir);

    return true;
}

QT_END_NAMESPACE

#include "images.moc"
