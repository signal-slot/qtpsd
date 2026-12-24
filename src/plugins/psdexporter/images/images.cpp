// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdexporterplugin.h>
#include <QtGui/QImage>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtPsdCore/qpsdblend.h>
#include <QtPsdCore/QPsdDescriptor>

QT_BEGIN_NAMESPACE

namespace {

// Photoshop's name of a blend mode, as in its Layers panel
QString imagesBlendName(QPsdBlend::Mode mode)
{
    static const struct { QPsdBlend::Mode mode; const char *name; } names[] = {
        { QPsdBlend::Dissolve, "Dissolve" }, { QPsdBlend::Darken, "Darken" },
        { QPsdBlend::Multiply, "Multiply" }, { QPsdBlend::ColorBurn, "Color Burn" },
        { QPsdBlend::LinearBurn, "Linear Burn" }, { QPsdBlend::DarkerColor, "Darker Color" },
        { QPsdBlend::Lighten, "Lighten" }, { QPsdBlend::Screen, "Screen" },
        { QPsdBlend::ColorDodge, "Color Dodge" }, { QPsdBlend::LinearDodge, "Linear Dodge" },
        { QPsdBlend::LighterColor, "Lighter Color" }, { QPsdBlend::Overlay, "Overlay" },
        { QPsdBlend::SoftLight, "Soft Light" }, { QPsdBlend::HardLight, "Hard Light" },
        { QPsdBlend::VividLight, "Vivid Light" }, { QPsdBlend::LinearLight, "Linear Light" },
        { QPsdBlend::PinLight, "Pin Light" }, { QPsdBlend::HardMix, "Hard Mix" },
        { QPsdBlend::Difference, "Difference" }, { QPsdBlend::Exclusion, "Exclusion" },
        { QPsdBlend::Subtract, "Subtract" }, { QPsdBlend::Divide, "Divide" },
        { QPsdBlend::Hue, "Hue" }, { QPsdBlend::Saturation, "Saturation" },
        { QPsdBlend::Color, "Color" }, { QPsdBlend::Luminosity, "Luminosity" },
    };
    for (const auto &n : names) {
        if (n.mode == mode)
            return QString::fromLatin1(n.name);
    }
    return QString::fromLatin1(QPsdBlend::toKey(mode)).trimmed();
}

} // namespace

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

private:
    void reportOmittedAttributes(const QPsdAbstractLayerItem *item, bool gradientReported) const;
};

void QPsdExporterImagesPlugin::reportOmittedAttributes(const QPsdAbstractLayerItem *item, bool gradientReported) const
{
    const auto mode = item->record().blendMode();
    if (mode != QPsdBlend::Normal && mode != QPsdBlend::PassThrough && mode != QPsdBlend::Invalid)
        reportUnsupported(item, u"blend mode %1"_s.arg(imagesBlendName(mode)));
    if (item->record().clipping() == QPsdLayerRecord::NonBase)
        reportUnsupported(item, u"clipping mask"_s);
    if (!item->layerMask().isNull())
        reportUnsupported(item, u"layer mask"_s);
    if (item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None)
        reportUnsupported(item, u"vector mask"_s);
    if (item->layerBlur() > 0)
        reportUnsupported(item, u"layer blur"_s);

    // Enabled layer effects (lmfx, else lfx2); none of them is painted
    const auto info = item->record().additionalLayerInformation();
    for (const char *key : { "lmfx", "lfx2" }) {
        if (!info.contains(key))
            continue;
        const QVariant v = info.value(key);
        if (!v.canConvert<QPsdDescriptor>())
            break;
        const auto fx = v.value<QPsdDescriptor>().data();
        if (!fx.value("masterFXSwitch", true).toBool())
            break;
        struct Kind { const char *single; const char *multi; const char *name; bool enabledByDefault; };
        static const Kind kinds[] = {
            { "DrSh", "dropShadowMulti", "drop shadow effect", true },
            { "IrSh", "innerShadowMulti", "inner shadow effect", false },
            { "OrGl", nullptr, "outer glow effect", false },
            { "IrGl", nullptr, "inner glow effect", false },
            { "ebbl", nullptr, "bevel and emboss effect", false },
            { "ChFX", nullptr, "satin effect", false },
            { "SoFi", "solidFillMulti", "color overlay effect", false },
            { "GrFl", "gradientFillMulti", "gradient overlay effect", false },
            { "patternFill", nullptr, "pattern overlay effect", false },
            { "FrFX", "frameFXMulti", "stroke effect", false },
        };
        for (const auto &kind : kinds) {
            if (gradientReported && QByteArray(kind.single) == "GrFl")
                continue;
            QList<QHash<QByteArray, QVariant>> descriptors;
            if (kind.multi && fx.contains(kind.multi)) {
                for (const auto &d : fx.value(kind.multi).toList()) {
                    if (d.canConvert<QPsdDescriptor>())
                        descriptors.append(d.value<QPsdDescriptor>().data());
                }
            }
            if (descriptors.isEmpty() && fx.contains(kind.single)) {
                const QVariant d = fx.value(kind.single);
                if (d.canConvert<QPsdDescriptor>())
                    descriptors.append(d.value<QPsdDescriptor>().data());
            }
            for (const auto &data : descriptors) {
                if (data.value("enab", kind.enabledByDefault).toBool()) {
                    reportUnsupported(item, QString::fromLatin1(kind.name));
                    break;
                }
            }
        }
        break;
    }
}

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
                // The layer's own pixels are written. Everything Photoshop
                // adds on top of them is left out and reported.
                // The gradient overlay is not painted into the written pixels
                bool gradientReported = false;
                if (imageItem->hasGradientOverlay()) {
                    reportUnsupported(item, u"gradient overlay effect"_s);
                    gradientReported = true;
                } else if (imageItem->gradient()) {
                    reportUnsupported(item, u"gradient fill"_s);
                }
                reportOmittedAttributes(item, gradientReported);
                const auto linkedFile = imageItem->linkedFile();
                if (!linkedFile.data.isEmpty()) {
                    const QFileInfo fi(linkedFile.name);
                    const QString uniqueName = imageFileName(linkedFile.name, fi.suffix(), linkedFile.uniqueId);
                    if (imageScaling) {
                        QImage qimage = imageItem->linkedImage();
                        if (!qimage.isNull()) {
                            qimage = qimage.scaled(item->rect().size(), Qt::KeepAspectRatio);
                            if (!qimage.save(directory->filePath(uniqueName))) {
                                // Write-unsupported format (e.g. PDF) -> PNG fallback
                                const QString name = imageFileName(linkedFile.name, "png"_L1, linkedFile.uniqueId);
                                qimage.save(directory->filePath(name));
                            }
                        } else {
                            // linkedImage() failed -> baked raster + PNG
                            QImage fallback = item->image().scaled(item->rect().size(), Qt::KeepAspectRatio);
                            fallback.save(directory->filePath(item->name() + ".png"_L1));
                        }
                    } else {
                        // No scaling -> write raw linked file data directly
                        QFile f(directory->filePath(uniqueName));
                        if (f.open(QIODevice::WriteOnly))
                            f.write(linkedFile.data);
                    }
                } else {
                    // No linked data -> baked raster + PNG
                    QImage image = item->image();
                    if (imageScaling)
                        image = image.scaled(item->rect().size(), Qt::KeepAspectRatio);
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
