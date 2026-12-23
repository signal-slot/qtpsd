// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdexporterplugin.h>
#include <QtPsdExporter/qpsdimagestore.h>
#include <QtPsdExporter/qpsdlayerbake.h>

#include <QtCore/QCborMap>
#include <QtCore/QDir>

#include <optional>
#include <QtGui/QBrush>
#include <QtCore/QtMath>
#include <QtGui/QFontMetrics>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>

#include <array>
#include <cmath>

#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdGui/QPsdBorder>

QT_BEGIN_NAMESPACE

#define ARGF(x) arg(qRound(x))

// Slint uses CSS-style #rrggbbaa (alpha at end), not Qt's #aarrggbb
static QString colorToSlint(const QColor &color)
{
    if (color.alpha() == 255)
        return color.name();
    return QStringLiteral("#%1%2%3%4")
        .arg(color.red(), 2, 16, QChar('0'))
        .arg(color.green(), 2, 16, QChar('0'))
        .arg(color.blue(), 2, 16, QChar('0'))
        .arg(color.alpha(), 2, 16, QChar('0'));
}

// What Slint draws natively. Everything else is baked per layer from the
// Photoshop-merged composite (QPsdLayerBake): Slint has only Normal
// blending, no adjustment layers and no clipping; satin, inner glow and
// overlays with a non-Normal blend mode have no Slint counterpart. Layer
// masks are applied to the exported layer PNGs and vector masks of non-shape
// layers are clipped natively where possible, so both stay native.
static const QPsdLayerBake::Capabilities &slintBakeCapabilities()
{
    static const QPsdLayerBake::Capabilities caps = [] {
        using Caps = QPsdLayerBake::Capabilities;
        Caps c;
        c.layerMasks = true;
        c.vectorMasks = true;
        c.effects = Caps::Effects(Caps::AllEffects) & ~Caps::Effects(Caps::Satin | Caps::InnerGlow);
        return c;
    }();
    return caps;
}

class QPsdExporterSlintPlugin : public QPsdExporterPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdExporterFactoryInterface" FILE "slint.json")
public:
    int priority() const override { return 10; }
    QIcon icon() const override {
        return QIcon(":/slint/slint.png");
    }
    QString name() const override {
        return tr("&Slint");
    }
    ExportType exportType() const override { return QPsdExporterPlugin::Directory; }

    bool exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const override;

private:
    struct Element {
        QString type;
        QString id;
        QVariantHash properties;
        QList<Element> children;
    };

    using ImportData = QHash<QString, QSet<QString>>;
    struct Export {
        QString type;
        QString id;
        QString name;
        QVariant value;
    };
    using ExportData = QList<Export>;
    bool traverseTree(const QModelIndex &index, Element *, ImportData *, ExportData *, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> = std::nullopt) const;
    bool converTo(Element *element, ImportData *imports, const QPsdExporterTreeItemModel::ExportHint &hint) const;
    bool outputPath(const QPainterPath &path, Element *element) const;

    bool outputRect(const QRectF &rect, Element *element, bool skipEmpty = false) const;
    bool outputBase(const QModelIndex &index, Element *element, ImportData *imports, QRect rectBounds = {}) const;
    bool outputFolder(const QModelIndex &folderIndex, Element *element, ImportData *imports, ExportData *exports) const;
    bool outputText(const QModelIndex &textIndex, Element *element, ImportData *imports) const;
    bool outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports, const QString &base = u"Rectangle"_s) const;
    bool outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const;
    bool outputBaked(const QModelIndex &index, Element *element, ImportData *imports, ExportData *exports) const;
    bool outputSoftVectorMask(const QModelIndex &index, Element *element, ImportData *imports) const;

    bool saveTo(const QString &baseName, Element *element, const ImportData &imports, const ExportData &exports) const;
};

bool QPsdExporterSlintPlugin::exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const
{
    if (!initializeExport(model, to, config)) {
        return false;
    }

    ImportData imports;
    ExportData exports;

    Element window;
    window.type = "Window";
    outputRect(QRect { QPoint { 0, 0 }, canvasSize() }, &window);
    window.properties.insert("title", "\"\""_L1);

    for (int i = model->rowCount(QModelIndex {}) - 1; i >= 0; i--) {
        QModelIndex childIndex = model->index(i, 0, QModelIndex {});
        if (!traverseTree(childIndex, &window, &imports, &exports, std::nullopt))
            return false;
    }

    // Flattened PSD fallback: if no layers were produced, use the merged image
    if (window.children.isEmpty()) {
        const QImage merged = model->guiLayerTreeItemModel()->mergedImage();
        if (!merged.isNull()) {
            imageStore = QPsdImageStore(dir, "images"_L1);
            const QString name = imageStore.save("merged.png"_L1, merged, "PNG");
            Element img;
            img.type = "Image";
            outputRect(QRect { QPoint { 0, 0 }, canvasSize() }, &img);
            img.properties.insert("source", u"@image-url(\"images/%1\")"_s.arg(name));
            img.properties.insert("image-fit", "contain");
            window.children.append(img);
        }
    }

    return saveTo("MainWindow", &window, imports, exports);
}

bool QPsdExporterSlintPlugin::outputBase(const QModelIndex &index, Element *element, ImportData *imports, QRect rectBounds) const
{
    Q_UNUSED(imports);
    QRect rect = computeBaseRect(index, rectBounds);
    if (auto opac = displayOpacity(model()->layerItem(index)))
        element->properties.insert("opacity", *opac);
    outputRect(rect, element, true);

    return true;
};

bool QPsdExporterSlintPlugin::outputRect(const QRectF &rect, Element *element, bool skipEmpty) const
{
    element->properties.insert("x", u"%1px"_s.ARGF(rect.x() * horizontalScale));
    element->properties.insert("y", u"%1px"_s.ARGF(rect.y() * verticalScale));
    if (rect.isEmpty() && skipEmpty)
        return true;
    element->properties.insert("width", u"%1px"_s.ARGF(rect.width() * horizontalScale));
    element->properties.insert("height", u"%1px"_s.ARGF(rect.height() * verticalScale));
    return true;
}

bool QPsdExporterSlintPlugin::outputFolder(const QModelIndex &folderIndex, Element *element, ImportData *imports, ExportData *exports) const
{
    const auto *folder = dynamic_cast<const QPsdFolderLayerItem *>(model()->layerItem(folderIndex));
    if (element->type.isEmpty())
        element->type = "Rectangle"_L1;
    if (!outputBase(folderIndex, element, imports))
        return false;

    const auto *folderItem = model()->layerItem(folderIndex);
    const auto mask = folderItem->vectorMask();
    if (mask.type != QPsdAbstractLayerItem::PathInfo::None) {
        const bool filled = (mask.rect.topLeft() == QPointF(0, 0) && mask.rect.size() == folderItem->rect().size());
        if (filled && mask.type == QPsdAbstractLayerItem::PathInfo::Rectangle && mask.radius <= 0) {
            element->properties.insert("clip", true);
        }
    }

    if (folder->artboardRect().isValid() && folder->artboardBackground() != Qt::transparent) {
        Element artboard;
        artboard.type = "Rectangle"_L1;
        QRect bgRect(QPoint(0, 0), folder->artboardRect().size());
        outputRect(bgRect, &artboard);
        artboard.properties.insert("background"_L1, folder->artboardBackground().name());
        element->children.append(artboard);
    }

    for (int i = model()->rowCount(folderIndex) - 1; i >= 0; i--) {
        QModelIndex childIndex = model()->index(i, 0, folderIndex);
        if (!traverseTree(childIndex, element, imports, exports, std::nullopt))
            return false;
    }
    return true;
};

bool QPsdExporterSlintPlugin::traverseTree(const QModelIndex &index, Element *parent, ImportData *imports, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload) const
{
    const QPsdAbstractLayerItem *item = model()->layerItem(index);
    const auto hint = model()->layerHint(index);
    const auto id = toKebabCase(hint.id);
    auto type = hint.type;
    if (hintOverload.has_value()) {
        type = *hintOverload;
    }

    // Layer is consumed by a Native Button's textSource/imageSource; the
    // button emits its content, so don't emit this layer standalone.
    if (isMergedSource(index))
        return true;

    switch (type) {
    case QPsdExporterTreeItemModel::ExportHint::Embed: {
        Element element;
        element.id = id;
        outputBase(index, &element, imports);
        bool generated = false;
        bool baked = false;
        // Layers Slint cannot express are baked from the merged composite;
        // the layer keeps its own element at its own z-position
        if (QPsdLayerBake::decide(model(), index, slintBakeCapabilities()).bake) {
            Element bakedElement;
            bakedElement.id = id;
            if (outputBaked(index, &bakedElement, imports, exports)) {
                element = bakedElement;
                generated = baked = true;
            }
        }
        if (!baked) switch (item->type()) {
        case QPsdAbstractLayerItem::Folder: {
            if (!id.isEmpty()) {
                generated = outputFolder(index, &element, imports, exports);
            } else {
                // Check if this folder needs clipping — if so, create a wrapper Rectangle
                const auto mask = item->vectorMask();
                const bool needsClip = mask.type == QPsdAbstractLayerItem::PathInfo::Rectangle
                    && mask.radius <= 0
                    && mask.rect.topLeft() == QPointF(0, 0)
                    && mask.rect.size() == item->rect().size();
                if (needsClip) {
                    generated = outputFolder(index, &element, imports, exports);
                } else {
                    // Check if folder needs wrapping for opacity/visibility
                    const bool needsWrapper = displayOpacity(item).has_value()
                        || !hint.visible || !item->isVisible();
                    if (needsWrapper) {
                        generated = outputFolder(index, &element, imports, exports);
                    } else {
                        // Flatten into parent: just add artboard background and children
                        const auto *f = dynamic_cast<const QPsdFolderLayerItem *>(item);
                        if (f && f->artboardRect().isValid() && f->artboardBackground() != Qt::transparent) {
                            Element artboard;
                            artboard.type = "Rectangle"_L1;
                            QRect bgRect = computeBaseRect(index);
                            outputRect(bgRect, &artboard);
                            artboard.properties.insert("background"_L1, f->artboardBackground().name());
                            parent->children.append(artboard);
                        }
                        for (int i = model()->rowCount(index) - 1; i >= 0; i--) {
                            QModelIndex childIndex = model()->index(i, 0, index);
                            if (!traverseTree(childIndex, parent, imports, exports, std::nullopt))
                                return false;
                        }
                        return true;
                    }
                }
            }
            break; }
        case QPsdAbstractLayerItem::Text: {
            generated = outputText(index, &element, imports);
            break; }
        case QPsdAbstractLayerItem::Shape: {
            generated = outputSoftVectorMask(index, &element, imports)
                || outputShape(index, &element, imports);
            break; }
        case QPsdAbstractLayerItem::Image: {
            generated = outputSoftVectorMask(index, &element, imports)
                || outputImage(index, &element, imports);
            break; }
        case QPsdAbstractLayerItem::Adjustment: {
            imageStore = QPsdImageStore(dir, "images"_L1);
            QString name = saveLayerImage(item);
            if (name.isEmpty())
                return true;
            element.type = "Image";
            if (!outputBase(index, &element, imports))
                return false;
            element.properties.insert("source", u"@image-url(\"images/%1\")"_s.arg(name));
            element.properties.insert("image-fit", "contain");
            generated = true;
            break; }
        default:
            return true;
        }
        if (!generated)
            return false;

        const bool hasRenderableContent = !element.type.isEmpty()
                                          || !element.children.isEmpty();
        if (!hasRenderableContent)
            return true;
        if (element.type.isEmpty()) {
            if (element.children.isEmpty())
                return true;
            element.type = "Rectangle";
        }

        if (!hint.visible || !item->isVisible())
            element.properties.insert("visible", "false");
        if (!id.isEmpty()) {
            if (hint.interactive) {
                Element touchArea { "TouchArea", element.id, {}, {} };
                outputBase(index, &touchArea, imports);
                if (baked) {
                    // The baked raster has its own rect; the touch area follows it
                    touchArea.properties.remove("opacity");
                    for (const char *key : { "x", "y", "width", "height" })
                        touchArea.properties.insert(QString::fromLatin1(key), element.properties.value(QString::fromLatin1(key)));
                }
                if (!hint.visible || !item->isVisible())
                    touchArea.properties.insert("visible", "false");
                element.id = QString();
                if (item->type() == QPsdAbstractLayerItem::Folder) {
                    element.properties.remove("x");
                    element.properties.remove("y");
                } else {
                    element.properties.insert("x", u"%1.pressed ? 2px : 0px"_s.arg(id));
                    element.properties.insert("y", "self.x");
                }
                touchArea.properties.insert("visible", element.properties.contains("visible") ? element.properties.take("visible") : true);
                touchArea.children.append(element);
                parent->children.append(touchArea);
                exports->append({"callback", id, "clicked", {}});
                if (hint.properties.contains("visible"))
                    exports->append({"bool", id, "visible", touchArea.properties.value("visible", true)});
                if (hint.properties.contains("position")) {
                    exports->append({"length", id, "x", touchArea.properties.value("x")});
                    exports->append({"length", id, "y", touchArea.properties.value("y")});
                }
                if (hint.properties.contains("size")) {
                    if (touchArea.properties.contains("width"))
                        exports->append({"length", id, "width", touchArea.properties.value("width")});
                    if (touchArea.properties.contains("height"))
                        exports->append({"length", id, "height", touchArea.properties.value("height")});
                }
            } else if (element.type == "Text") {
                if (hint.properties.contains("text"))
                    exports->append({"string", id, "text", element.properties.value("text")});
                if (hint.properties.contains("color"))
                    exports->append({"color", id, "color", element.properties.value("color")});
                if (!element.properties.contains("visible"))
                    element.properties.insert("visible", true);
                if (hint.properties.contains("visible"))
                    exports->append({"bool", id, "visible", element.properties.value("visible")});
                parent->children.append(element);
            } else {
                if (!element.properties.contains("visible"))
                    element.properties.insert("visible", true);
                if (hint.properties.contains("visible"))
                    exports->append({"bool", id, "visible", element.properties.value("visible")});
                if (hint.properties.contains("position")) {
                    exports->append({"length", id, "x", element.properties.value("x")});
                    exports->append({"length", id, "y", element.properties.value("y")});
                }
                if (hint.properties.contains("size")) {
                    if (element.properties.contains("width"))
                        exports->append({"length", id, "width", element.properties.value("width")});
                    if (element.properties.contains("height"))
                        exports->append({"length", id, "height", element.properties.value("height")});
                }
                parent->children.append(element);
            }
        } else {
            parent->children.append(element);
        }
        break; }
    case QPsdExporterTreeItemModel::ExportHint::Native: {
        Element element;
        element.id = id;
        outputBase(index, &element, imports);
        converTo(&element, imports, hint);
        if (element.type == "Button"_L1) {
            if (indexMergeMap.contains(index)) {
                const auto &mergedLayers = indexMergeMap.values(index);
                for (const auto &mergedIndex : mergedLayers) {
                    const auto *i = model()->layerItem(mergedIndex);
                    switch (i->type()) {
                    case QPsdAbstractLayerItem::Text: {
                        const auto *textItem = dynamic_cast<const QPsdTextLayerItem *>(i);
                        const auto runs = textItem->runs();
                        QString text;
                        for (const auto &run : runs) {
                            text += run.fontCaps == 2 ? run.text.trimmed().toUpper() : run.text.trimmed();
                        }
                        // Translatable lives on the Native Button itself
                        // (the layer that owns the textSource hint).
                        const bool translatable = hint.properties.contains("translatable"_L1);
                        element.properties.insert("text",
                            translatable
                                ? u"@tr(\"%1\" /* from textSource */)"_s.arg(text)
                                : u"\"%1\""_s.arg(text));
                        break; }
                    case QPsdAbstractLayerItem::Image:
                    case QPsdAbstractLayerItem::Shape: {
                        Element imageElem;
                        const QString name = saveLayerImage(i);
                        imageElem.type = "Image"_L1;
                        imageElem.properties.insert("source", u"@image-url(\"images/%1\")"_s.arg(name));
                        imageElem.properties.insert("image-fit", "contain");
                        element.children.append(imageElem);
                        break; }
                    default:
                        qWarning() << i->type() << "is not supported";
                    }
                }
            }
        }

        if (!hint.visible || !item->isVisible())
            element.properties.insert("visible", "false");
        if (element.type.isEmpty())
            return true;
        if (!id.isEmpty()) {
            if (element.type == "Button" || element.type == "TouchArea") {
                exports->append({"callback", element.id, "clicked", {}});
            } else if (element.type == "Text") {
                if (hint.properties.contains("text"))
                    exports->append({"string", id, "text", element.properties.value("text")});
                if (hint.properties.contains("color"))
                    exports->append({"color", id, "color", element.properties.value("color")});
            } else {
                qWarning() << element.type << "is not supported for" << element.id;
            }
        }

        parent->children.append(element);
        break; }
    case QPsdExporterTreeItemModel::ExportHint::Component: {
        ImportData i;
        ExportData x;
        Element component;
        bool generated = false;
        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder: {
            generated = outputFolder(index, &component, &i, &x);
            switch (hint.baseElement) {
            case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
                component.type = "";
                break;
            case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
            case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted:
                (*imports)["std-widgets.slint"].insert("Button");
                component.type = "Button";
                component.properties.insert("primary", (hint.baseElement == QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted));
                if (!id.isEmpty())
                    exports->append({"callback", id, "clicked", {}});
                break;
            default:
                break;
            }
            if (!id.isEmpty()) {
                switch (hint.baseElement) {
                case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
                case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted:
                    exports->append({"callback", id, "clicked", {}});
                    break;
                default:
                    break;
                }
                if (hint.properties.contains("visible"))
                    exports->append({"bool", id, "visible", component.properties.value("visible", true)});
            }
            break; }
        case QPsdAbstractLayerItem::Text: {
            generated = outputText(index, &component, &i);
            if (!id.isEmpty() && hint.properties.contains("text"))
                exports->append({"string", id, "text", component.properties.value("text")});
            if (!id.isEmpty() && hint.properties.contains("color"))
                exports->append({"color", id, "color", component.properties.value("color")});
            break; }
        case QPsdAbstractLayerItem::Shape: {
            switch (hint.baseElement) {
            case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
                generated = outputShape(index, &component, &i);
                break;
            case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
            case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted:
                i["std-widgets.slint"].insert("Button");
                generated = outputShape(index, &component, &i, "Button");
                break;
            default:
                return true;
            }

            if (!id.isEmpty()) {
                if (component.type == "Button" || component.type == "TouchArea") {
                    exports->append({"callback", id, "clicked", {}});
                } else if (component.type == "Text") {
                    if (hint.properties.contains("text"))
                        exports->append({"string", id, "text", component.properties.value("text")});
                    if (hint.properties.contains("color"))
                        exports->append({"color", id, "color", component.properties.value("color")});
                } else {
                    qWarning() << component.type << "is not supported for" << id;
                }
            }

            break; }
        case QPsdAbstractLayerItem::Image: {
            generated = outputImage(index, &component, &i);
            if (!id.isEmpty()) {
                switch (hint.baseElement) {
                case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
                    if (hint.properties.contains("visible"))
                        exports->append({"bool", id, "visible", component.properties.value("visible", true)});
                    break;
                case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
                case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted:
                    exports->append({"callback", id, "clicked", {}});
                    break;
                default:
                    exports->append({"image", id, "source", component.properties.value("source")});
                    break;
                }
            }
            break; }
        default:
            return true;
        }
        if (!generated)
            return false;
        if (!saveTo(hint.componentName, &component, i, x))
            return false;

        for (auto v = x.cbegin(), end = x.cend(); v != end; ++v) {
            const auto entry = *v;
            exports->append({entry.type, id, u"%1-%2"_s.arg(entry.id, entry.name), entry.value});
        }

        (*imports)[hint.componentName + ".slint"].insert(hint.componentName);
        Element element;
        element.type = hint.componentName;
        element.id = id;
        outputBase(index, &element, imports);
        if (!hint.visible || !item->isVisible())
            element.properties.insert("visible", "false");
        parent->children.append(element);
        break; }
    case QPsdExporterTreeItemModel::ExportHint::Merged:
    case QPsdExporterTreeItemModel::ExportHint::Skip:
        return true;
    }
    return true;
};

// Photoshop blends text colors in gamma 1.45 (its Color Settings default), so
// the edge pixels of dark text come out lighter than a linear alpha blend of
// the layer raster. Slint blends linearly; bring the coverage of the dark
// pixels of a saved text raster to the gamma-blended value (measured against
// the merged Image Data of psd-zoo text/leading and text/multiline, where it
// maps every anti-aliasing step exactly). Lighter pixels are left alone.
static void slintApplyTextGamma(const QString &path)
{
    QImage image(path);
    if (image.isNull())
        return;
    image = image.convertToFormat(QImage::Format_ARGB32);
    static const auto lut = [] {
        std::array<uchar, 256> t{};
        for (int i = 0; i < 256; ++i)
            t[i] = uchar(qRound(255.0 * (1.0 - std::pow(1.0 - i / 255.0, 1.0 / 1.45))));
        return t;
    }();
    bool changed = false;
    for (int y = 0; y < image.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const QRgb px = line[x];
            const int a = qAlpha(px);
            if (a == 0 || a == 255 || qGray(px) >= 128)
                continue;
            line[x] = qRgba(qRed(px), qGreen(px), qBlue(px), lut[a]);
            changed = true;
        }
    }
    if (changed)
        image.save(path, "PNG");
}

// True when a Slint Text element cannot reproduce the text layer's runs.
// Rotated, skewed or non-uniformly scaled text cannot be a plain Text either
// (a uniform scale is already folded into the font size).
static bool slintCannotExpressText(const QPsdTextLayerItem *text)
{
    const QTransform t = text->transform();
    if (qAbs(t.m12()) > 0.001 || qAbs(t.m21()) > 0.001
        || qAbs(t.m11() - t.m22()) > 0.001 * qMax(qAbs(t.m11()), qAbs(t.m22())))
        return true;
    // Multi-line text with custom leading: Slint Text has no line spacing.
    {
        QString all;
        bool customLeading = false;
        for (const auto &run : text->runs()) {
            all += run.text;
            // Explicit leading, or an Auto leading ratio other than the
            // default 120% that a Slint Text approximates.
            if (run.lineHeight >= 0 || (run.autoLeading > 0 && qAbs(run.autoLeading - 1.2) > 0.05))
                customLeading = true;
        }
        // Text with empty paragraphs (paragraph spacing) keeps the native
        // Text: its blank line already matches Photoshop's paragraph gap
        // better than the raster does (measured, text/paragraph_*).
        const QString trimmed = all.trimmed();
        if (customLeading && trimmed.contains(QRegularExpression(u"[\\r\\n\\x03]"_s))
            && !trimmed.contains(QRegularExpression(u"[\\r\\n\\x03]\\s*[\\r\\n\\x03]"_s)))
            return true;
    }
    // Vertical text: a Slint Text only lays out horizontally.
    if (text->orientation() == Qt::Vertical)
        return true;
    const auto isEmoji = [](char32_t c) {
        return (c >= 0x1F000 && c <= 0x1FAFF) || (c >= 0x2600 && c <= 0x27BF);
    };
    for (const auto &run : text->runs()) {
        if (run.fauxBold || run.fauxItalic || run.fontCaps == 1)
            return true;
        // Underline and strikethrough lines are not drawn by the Text.
        if (run.underline || run.strikethrough)
            return true;
        if (qAbs(run.horizontalScale - 1.0) > 0.001 || qAbs(run.verticalScale - 1.0) > 0.001)
            return true;
        if (qAbs(run.baselineShift) > 0.001)
            return true;
        // List items: Slint Text draws neither the bullet / number markers
        // nor the marker column's indent, and the multi-run layout below
        // joins the items' paragraphs into one line.
        if (run.listLevel >= 0)
            return true;
        const auto ucs = run.text.toUcs4();
        for (const char32_t c : ucs)
            if (isEmoji(c))
                return true;
    }
    return false;
}

bool QPsdExporterSlintPlugin::outputText(const QModelIndex &textIndex, Element *element, ImportData *imports) const
{
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));
    if (!text) {
        qWarning() << "Invalid text layer item for index" << textIndex;
        return false;
    }
    // Warped text and text with features a single Slint Text cannot express
    // (scale, small caps, baseline shift, emoji, faux bold/italic, list
    // markers): draw the
    // text layer's own raster (never the merged composite). The @tr
    // translatable hint is lost for raster text.
    if (text->isWarped() || slintCannotExpressText(text)) {
        imageStore = QPsdImageStore(dir, "images"_L1);
        const QString name = saveLayerImage(static_cast<const QPsdAbstractLayerItem *>(text));
        if (!name.isEmpty()) {
            slintApplyTextGamma(dir.filePath(u"images/"_s + name));
            element->type = "Image";
            if (!outputBase(textIndex, element, imports))
                return false;
            element->properties.insert("source", u"@image-url(\"images/%1\")"_s.arg(name));
            element->properties.insert("image-fit", "contain");
            return true;
        }
    }

    const bool translatable = model()->layerHint(textIndex).properties.contains("translatable"_L1);
    auto formatText = [translatable](const QString &literal) {
        return translatable ? u"@tr(\"%1\")"_s.arg(literal) : u"\"%1\""_s.arg(literal);
    };
    const auto shadow = parseDropShadow(text->dropShadow());
    const auto runs = text->runs();
    if (runs.isEmpty()) {
        element->type = "Text";
        if (!outputBase(textIndex, element, imports, text->bounds().toRect()))
            return false;
        element->properties.insert("text", formatText(QString()));
        element->properties.insert("color", "#000000");
        return true;
    }
    if (runs.size() == 1) {
        const auto run = runs.first();
        QRect rect = computeTextBounds(text);
        QString displayText = run.text.trimmed();
        if (run.fontCaps == 2)
            displayText = displayText.toUpper();
        displayText.replace("\n"_L1, "\\n"_L1);

        auto setTextProperties = [&](Element *e) {
            e->type = "Text";
            e->properties.insert("text", formatText(displayText));
            e->properties.insert("font-family", u"\"%1\""_s.arg(run.font.family()));
            e->properties.insert("font-size", u"%1px"_s.ARGF(run.font.pointSizeF() * fontScaleFactor));
            if (run.font.bold() || run.fauxBold)
                e->properties.insert("font-weight", 700);
            if (run.font.italic() || run.fauxItalic)
                e->properties.insert("font-italic", true);
            if (run.font.letterSpacingType() == QFont::AbsoluteSpacing) {
                const qreal ls = run.font.letterSpacing();
                if (qAbs(ls) > 0.01)
                    e->properties.insert("letter-spacing", u"%1px"_s.ARGF(ls * fontScaleFactor));
            } else if (run.font.letterSpacingType() == QFont::PercentageSpacing) {
                const qreal ls = run.font.letterSpacing();
                if (ls > 0.01 && qAbs(ls - 100.0) > 0.01)
                    e->properties.insert("letter-spacing", u"%1px"_s.ARGF((ls - 100.0) / 100.0 * run.font.pointSizeF() * fontScaleFactor));
            }
            e->properties.insert("horizontal-alignment",
                horizontalAlignmentString(run.alignment, {"left"_L1, "right"_L1, "center"_L1, "left"_L1}));
            {
                const auto vAlign = verticalAlignmentString(run.alignment, {"top"_L1, "bottom"_L1, "center"_L1});
                if (!vAlign.isEmpty())
                    e->properties.insert("vertical-alignment", vAlign);
            }
            if (text->textType() == QPsdTextLayerItem::TextType::ParagraphText) {
                e->properties.insert("overflow", "clip");
                e->properties.insert("wrap", "word-wrap");
            }
        };

        if (shadow) {
            element->type = "Rectangle";
            if (!outputBase(textIndex, element, imports, rect))
                return false;
            element->properties.insert("background", "transparent");

            Element shadowText;
            setTextProperties(&shadowText);
            shadowText.properties.insert("color", colorToSlint(shadow->color));
            const auto offset = dropShadowOffset(*shadow, true);
            shadowText.properties.insert("x", u"%1px"_s.ARGF(offset.x()));
            shadowText.properties.insert("y", u"%1px"_s.ARGF(offset.y()));
            shadowText.properties.insert("width", "100%");
            shadowText.properties.insert("height", "100%");
            element->children.append(shadowText);

            Element mainText;
            setTextProperties(&mainText);
            mainText.properties.insert("color", colorToSlint(run.color));
            mainText.properties.insert("width", "100%");
            mainText.properties.insert("height", "100%");
            element->children.append(mainText);
        } else {
            setTextProperties(element);
            if (!outputBase(textIndex, element, imports, rect))
                return false;
            element->properties.insert("color", colorToSlint(run.color));
        }
    } else {
        element->type = "Rectangle";
        if (text->textType() == QPsdTextLayerItem::TextType::ParagraphText)
            element->properties.insert("clip", true);
        QRect multiRect = computeTextBounds(text);
        if (!outputBase(textIndex, element, imports, multiRect))
            return false;

        Element verticalLayout;
        verticalLayout.type = "VerticalLayout";
        verticalLayout.properties.insert("padding", 0);

        Element horizontalLayout;
        horizontalLayout.type = "HorizontalLayout";
        horizontalLayout.properties.insert("padding", 0);
        horizontalLayout.properties.insert("spacing", 0);

        for (const auto &run : runs) {
            const auto texts = run.text.trimmed().split("\n");
            bool first = true;
            for (const auto &text : texts) {
                if (first) {
                    first = false;
                } else {
                    verticalLayout.children.append(horizontalLayout);
                    horizontalLayout.children.clear();
                }
                Element textElement;
                textElement.type = "Text";
                QString displayText = text;
                if (run.fontCaps == 2)
                    displayText = displayText.toUpper();
                textElement.properties.insert("text", formatText(displayText));
                textElement.properties.insert("font-family", u"\"%1\""_s.arg(run.font.family()));
                textElement.properties.insert("font-size", u"%1px"_s.ARGF(run.font.pointSizeF() * fontScaleFactor));
                if (run.font.bold() || run.fauxBold)
                    textElement.properties.insert("font-weight", 700);
                if (run.font.italic() || run.fauxItalic)
                    textElement.properties.insert("font-italic", true);
                if (run.font.letterSpacingType() == QFont::AbsoluteSpacing) {
                    const qreal ls = run.font.letterSpacing();
                    if (qAbs(ls) > 0.01)
                        textElement.properties.insert("letter-spacing", u"%1px"_s.ARGF(ls * fontScaleFactor));
                } else if (run.font.letterSpacingType() == QFont::PercentageSpacing) {
                    const qreal ls = run.font.letterSpacing();
                    if (ls > 0.01 && qAbs(ls - 100.0) > 0.01)
                        textElement.properties.insert("letter-spacing", u"%1px"_s.ARGF((ls - 100.0) / 100.0 * run.font.pointSizeF() * fontScaleFactor));
                }
                textElement.properties.insert("color", colorToSlint(run.color));
                textElement.properties.insert("horizontal-alignment",
                    horizontalAlignmentString(run.alignment, {"left"_L1, "right"_L1, "center"_L1, "left"_L1}));
                {
                    const auto vAlign = verticalAlignmentString(run.alignment, {"top"_L1, "bottom"_L1, "center"_L1});
                    if (!vAlign.isEmpty())
                        textElement.properties.insert("vertical-alignment", vAlign);
                }
                if (shadow) {
                    // slint doesn't support dropshadow for text
                    textElement.properties.insert("stroke-width", u"%1px"_s.ARGF(2 * unitScale));
                    textElement.properties.insert("stroke", shadow->color.name(QColor::HexArgb));
                }
                horizontalLayout.children.append(textElement);
            }
        }
        verticalLayout.children.append(horizontalLayout);
        element->children.append(verticalLayout);
    }
    return true;
};

bool QPsdExporterSlintPlugin::outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports, const QString &base) const
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    const auto path = shape->pathInfo();

    // Slint has no texture brush, no gradient beyond linear/radial/conical and
    // no mask on a vector element: show the layer raster (with its raster
    // mask applied) as an Image at the layer's place instead.
    {
        const QGradient *fillGradient = effectiveGradient(shape);
        const bool texture = !fillGradient && shape->brush().style() == Qt::TexturePattern
            && shape->layerMask().isNull();
        const bool unsupportedGradient = fillGradient
            && fillGradient->type() != QGradient::LinearGradient
            && fillGradient->type() != QGradient::RadialGradient
            && fillGradient->type() != QGradient::ConicalGradient;
        const bool masked = !shape->layerMask().isNull();
        // A stroke painted with anything but a colour (a gradient, a texture)
        // has no Slint equivalent either: the layer raster holds fill and stroke
        const bool brushStroke = shape->pen().style() != Qt::NoPen
            && (shape->pen().brush().gradient()
                || shape->pen().brush().style() == Qt::TexturePattern);
        if ((texture || unsupportedGradient || masked || brushStroke) && (texture || !shape->image().isNull())) {
            imageStore = QPsdImageStore(dir, "images"_L1);
            QString name;
            if (texture) {
                // The brush is the sampled fill (e.g. a diamond gradient) in
                // the layer's own coordinates; the layer raster holds no fill
                QImage fill(shape->rect().size(), QImage::Format_ARGB32_Premultiplied);
                fill.fill(Qt::transparent);
                QPainterPath outline;
                switch (path.type) {
                case QPsdAbstractLayerItem::PathInfo::Rectangle:
                    outline.addRect(path.rect);
                    break;
                case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
                    outline.addRoundedRect(path.rect, path.radius, path.radius);
                    break;
                case QPsdAbstractLayerItem::PathInfo::Path:
                    outline = path.path;
                    break;
                default:
                    outline.addRect(QRectF(QPointF(0, 0), QSizeF(fill.size())));
                    break;
                }
                {
                    QPainter painter(&fill);
                    painter.setRenderHint(QPainter::Antialiasing);
                    painter.fillPath(outline, shape->brush());
                }
                if (imageScaling)
                    fill = fill.scaled(shape->rect().width() * horizontalScale, shape->rect().height() * verticalScale, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                name = imageStore.save(imageFileName(shape->name(), "PNG"_L1), fill, "PNG");
            } else {
                name = saveLayerImage(shape);
            }
            if (!name.isEmpty()) {
                element->type = "Image";
                if (!outputBase(shapeIndex, element, imports))
                    return false;
                element->properties.insert("source", u"@image-url(\"images/%1\")"_s.arg(name));
                element->properties.insert("image-fit", "contain");
                return true;
            }
        }
    }

    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle: {
        // Ellipse detection: if radius >= half the smaller dimension and non-square,
        // Rectangle+border-radius produces a stadium shape. Use Path+CubicTo instead.
        {
            const qreal minDim = qMin(path.rect.width(), path.rect.height());
            if (path.radius * 2 >= minDim && path.rect.width() != path.rect.height()
                && path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle) {
                element->type = "Path";
                if (!outputBase(shapeIndex, element, imports))
                    return false;
                const qreal cx = path.rect.center().x() * horizontalScale;
                const qreal cy = path.rect.center().y() * verticalScale;
                const qreal rx = path.rect.width() * horizontalScale / 2.0;
                const qreal ry = path.rect.height() * verticalScale / 2.0;
                if (shape->brush() != Qt::NoBrush)
                    element->properties.insert("fill", colorToSlint(shape->brush().color()));
                if (shape->pen().style() == Qt::NoPen) {
                    element->properties.insert("stroke", "transparent");
                } else {
                    element->properties.insert("stroke", colorToSlint(shape->pen().color()));
                    element->properties.insert("stroke-width",
                        u"%1px"_s.ARGF(computeStrokeWidth(shape->pen(), unitScale)));
                }
                // Approximate ellipse with 4 cubic bezier curves
                constexpr qreal k = 0.5522847498;
                auto fmt = [](qreal v) { return QString::number(v, 'f', 2); };
                auto addMoveTo = [&](qreal x, qreal y) {
                    Element cmd; cmd.type = "MoveTo";
                    cmd.properties.insert("x", fmt(x));
                    cmd.properties.insert("y", fmt(y));
                    element->children.append(cmd);
                };
                auto addCubicTo = [&](qreal c1x, qreal c1y, qreal c2x, qreal c2y, qreal x, qreal y) {
                    Element cmd; cmd.type = "CubicTo";
                    cmd.properties.insert("control-1-x", fmt(c1x));
                    cmd.properties.insert("control-1-y", fmt(c1y));
                    cmd.properties.insert("control-2-x", fmt(c2x));
                    cmd.properties.insert("control-2-y", fmt(c2y));
                    cmd.properties.insert("x", fmt(x));
                    cmd.properties.insert("y", fmt(y));
                    element->children.append(cmd);
                };
                addMoveTo(cx, cy - ry);
                addCubicTo(cx + rx * k, cy - ry, cx + rx, cy - ry * k, cx + rx, cy);
                addCubicTo(cx + rx, cy + ry * k, cx + rx * k, cy + ry, cx, cy + ry);
                addCubicTo(cx - rx * k, cy + ry, cx - rx, cy + ry * k, cx - rx, cy);
                addCubicTo(cx - rx, cy - ry * k, cx - rx * k, cy - ry, cx, cy - ry);
                return true;
            }
        }
        bool filled = isFilledRect(path, shape);
        if (!filled || base != "Rectangle") {
            element->type = base;
            if (!outputBase(shapeIndex, element, imports))
                return false;
        }

        Element element2;
        element2.type = "Rectangle";
        if (filled) {
            if (!outputBase(shapeIndex, &element2, imports))
                return false;
        } else {
            outputRect(path.rect, &element2);
        }
        const auto shapeShadow = parseDropShadow(shape->dropShadow());
        if (shapeShadow) {
            element2.properties.insert("drop-shadow-color", shapeShadow->color.name(QColor::HexArgb));
            const auto offset = dropShadowOffset(*shapeShadow, true);
            element2.properties.insert("drop-shadow-offset-x", u"%1px"_s.ARGF(offset.x()));
            element2.properties.insert("drop-shadow-offset-y", u"%1px"_s.ARGF(offset.y()));
            element2.properties.insert("drop-shadow-blur", u"%1px"_s.ARGF(shapeShadow->blur));
        }

        if (!shape->gradient()) {
            if (shape->pen().style() != Qt::NoPen) {
                qreal dw = computeStrokeWidth(shape->pen(), unitScale);
                outputRect(adjustRectForStroke(path.rect, shape->strokeAlignment(), dw), &element2);
                element2.properties.insert("border-width", u"%1px"_s.ARGF(dw));
                element2.properties.insert("border-color", shape->pen().color().name());
            }
        }
        const auto *g = effectiveGradient(shape);
        if (g) {
            switch (g->type()) {
            case QGradient::LinearGradient: {
                const auto linear = reinterpret_cast<const QLinearGradient *>(g);
                const auto angle = std::atan2(linear->finalStop().x() - linear->start().x(), linear->finalStop().y() - linear->start().y());
                QStringList grad = { "@linear-gradient(" + QString::number(180.0 - angle * 180.0 / M_PI, 'f', 3) + "deg" };
                for (const auto &stop : linear->stops()) {
                    grad.append(colorToSlint(stop.second) + " " + QString::number(stop.first * 100) + "%");
                }
                const QString gradString = grad.join(", ") + ")";
                element2.properties.insert("background", gradString);
                break; }
            case QGradient::RadialGradient: {
                const auto radial = reinterpret_cast<const QRadialGradient *>(g);
                const qreal radius = radial->radius();
                const QPointF center = radial->center();
                // Slint @radial-gradient(circle) uses CSS farthest-corner sizing
                // Scale stop positions: Qt radius vs CSS farthest-corner distance
                const qreal farthestCorner = std::sqrt(center.x() * center.x() + center.y() * center.y());
                const qreal scale = (farthestCorner > 0) ? (radius / farthestCorner) : 1.0;
                QStringList grad = { "@radial-gradient(circle" };
                const auto stops = radial->stops();
                for (const auto &stop : stops) {
                    grad.append(colorToSlint(stop.second) + " " + QString::number(stop.first * scale * 100) + "%");
                }
                if (!stops.isEmpty() && scale < 1.0) {
                    grad.append(colorToSlint(stops.last().second) + " 100%");
                }
                const QString gradString = grad.join(", ") + ")";
                element2.properties.insert("background", gradString);
                break; }
            case QGradient::ConicalGradient: {
                const auto conical = reinterpret_cast<const QConicalGradient *>(g);
                QStringList grad = { "@conic-gradient(from " +
                    QString::number(std::fmod(90.0 - conical->angle() + 360.0, 360.0), 'f', 3) + "deg" };
                const auto qtStops = conical->stops();
                for (int i = qtStops.size() - 1; i >= 0; --i) {
                    grad.append(colorToSlint(qtStops.at(i).second) + " " +
                        QString::number((1.0 - qtStops.at(i).first) * 360) + "deg");
                }
                const QString gradString = grad.join(", ") + ")";
                element2.properties.insert("background", gradString);
                break; }
            default:
                break;
            }
        } else {
            if (shape->brush() != Qt::NoBrush)
                element2.properties.insert("background", shape->brush().color().name());
        }
        if (path.radius > 0)
            element2.properties.insert("border-radius", u"%1px"_s.ARGF(path.radius * horizontalScale));
        if (!filled || base != "Rectangle") {
            element->children.append(element2);
        } else {
            *element = element2;
        }
        break; }
    case QPsdAbstractLayerItem::PathInfo::Path: {
        element->type = "Path";
        if (!outputBase(shapeIndex, element, imports))
            return false;
        const auto *pathGrad = effectiveGradient(shape);
        if (pathGrad) {
            element->properties.insert("stroke", "transparent");
            switch (pathGrad->type()) {
            case QGradient::LinearGradient: {
                const auto linear = reinterpret_cast<const QLinearGradient *>(pathGrad);
                const auto angle = std::atan2(linear->finalStop().x() - linear->start().x(), linear->finalStop().y() - linear->start().y());
                QStringList grad { "@linear-gradient(" + QString::number(180.0 - angle * 180.0 / M_PI, 'f', 3) + "deg " };
                for (const auto &stop : linear->stops()) {
                    grad.append(colorToSlint(stop.second) + " " + QString::number(stop.first * 100) + "%");
                }
                const QString gradString = grad.join(", ") + ")";
                element->properties.insert("fill", gradString);
                break; }
            case QGradient::RadialGradient: {
                const auto radial = reinterpret_cast<const QRadialGradient *>(pathGrad);
                const qreal radius = radial->radius();
                const QPointF center = radial->center();
                const qreal farthestCorner = std::sqrt(center.x() * center.x() + center.y() * center.y());
                const qreal scale = (farthestCorner > 0) ? (radius / farthestCorner) : 1.0;
                QStringList grad = { "@radial-gradient(circle" };
                const auto stops = radial->stops();
                for (const auto &stop : stops) {
                    grad.append(colorToSlint(stop.second) + " " + QString::number(stop.first * scale * 100) + "%");
                }
                if (!stops.isEmpty() && scale < 1.0) {
                    grad.append(colorToSlint(stops.last().second) + " 100%");
                }
                const QString gradString = grad.join(", ") + ")";
                element->properties.insert("fill", gradString);
                break; }
            case QGradient::ConicalGradient: {
                const auto conical = reinterpret_cast<const QConicalGradient *>(pathGrad);
                QStringList grad = { "@conic-gradient(from " +
                    QString::number(std::fmod(90.0 - conical->angle() + 360.0, 360.0), 'f', 3) + "deg" };
                const auto qtStops = conical->stops();
                for (int i = qtStops.size() - 1; i >= 0; --i) {
                    grad.append(colorToSlint(qtStops.at(i).second) + " " +
                        QString::number((1.0 - qtStops.at(i).first) * 360) + "deg");
                }
                const QString gradString = grad.join(", ") + ")";
                element->properties.insert("fill", gradString);
                break; }
            default:
                break;
            }
        } else {
            element->properties.insert("stroke-width", u"%1px"_s.ARGF(shape->pen().width() * unitScale));
            if (shape->pen().style() == Qt::NoPen)
                element->properties.insert("stroke", "transparent");
            else
                element->properties.insert("stroke", shape->pen().color().name());
            element->properties.insert("fill", shape->brush().color().name());
        }
        if (!outputPath(path.path, element))
            return false;
        break; }
    case QPsdAbstractLayerItem::PathInfo::None: {
        element->type = base;
        if (!outputBase(shapeIndex, element, imports))
            return false;
        Element element2;
        element2.type = "Rectangle";
        if (!outputBase(shapeIndex, &element2, imports))
            return false;
        const auto *g = effectiveGradient(shape);
        if (g) {
            switch (g->type()) {
            case QGradient::LinearGradient: {
                const auto linear = reinterpret_cast<const QLinearGradient *>(g);
                const auto angle = std::atan2(linear->finalStop().x() - linear->start().x(), linear->finalStop().y() - linear->start().y());
                QStringList grad = { "@linear-gradient(" + QString::number(180.0 - angle * 180.0 / M_PI, 'f', 3) + "deg" };
                for (const auto &stop : linear->stops()) {
                    grad.append(colorToSlint(stop.second) + " " + QString::number(stop.first * 100) + "%");
                }
                const QString gradString = grad.join(", ") + ")";
                element2.properties.insert("background", gradString);
                break; }
            case QGradient::RadialGradient: {
                const auto radial = reinterpret_cast<const QRadialGradient *>(g);
                const qreal radius = radial->radius();
                const QPointF center = radial->center();
                const qreal farthestCorner = std::sqrt(center.x() * center.x() + center.y() * center.y());
                const qreal scale = (farthestCorner > 0) ? (radius / farthestCorner) : 1.0;
                QStringList grad = { "@radial-gradient(circle" };
                const auto stops = radial->stops();
                for (const auto &stop : stops) {
                    grad.append(colorToSlint(stop.second) + " " + QString::number(stop.first * scale * 100) + "%");
                }
                if (!stops.isEmpty() && scale < 1.0) {
                    grad.append(colorToSlint(stops.last().second) + " 100%");
                }
                const QString gradString = grad.join(", ") + ")";
                element2.properties.insert("background", gradString);
                break; }
            case QGradient::ConicalGradient: {
                const auto conical = reinterpret_cast<const QConicalGradient *>(g);
                QStringList grad = { "@conic-gradient(from " +
                    QString::number(std::fmod(90.0 - conical->angle() + 360.0, 360.0), 'f', 3) + "deg" };
                const auto qtStops = conical->stops();
                for (int i = qtStops.size() - 1; i >= 0; --i) {
                    grad.append(colorToSlint(qtStops.at(i).second) + " " +
                        QString::number((1.0 - qtStops.at(i).first) * 360) + "deg");
                }
                const QString gradString = grad.join(", ") + ")";
                element2.properties.insert("background", gradString);
                break; }
            default:
                break;
            }
        } else {
            if (shape->brush() != Qt::NoBrush) {
                element2.properties.insert("background", shape->brush().color().name());
            } else {
                // No gradient and no brush (e.g. pattern fill) — fall back to image
                imageStore = QPsdImageStore(dir, "images"_L1);
                const QImage img = shape->image();
                if (!img.isNull()) {
                    const QString name = saveLayerImage(shape);
                    if (!name.isEmpty()) {
                        element2.type = "Image";
                        element2.properties.insert("source", u"@image-url(\"images/%1\")"_s.arg(name));
                        element2.properties.insert("image-fit", "contain");
                    }
                }
            }
        }
        element->children.append(element2);
        break; }
    default:
        break;
    }
    return true;
};

bool QPsdExporterSlintPlugin::outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const
{
    const auto *image = dynamic_cast<const QPsdImageLayerItem *>(model()->layerItem(imageIndex));
    imageStore = QPsdImageStore(dir, "images"_L1);
    QString name = saveLayerImage(image);
    if (name.isEmpty())
        return true;

    // Apply color overlay (SOFI) effect by baking it into the exported PNG
    for (const auto &effect : image->effects()) {
        if (effect.canConvert<QPsdSofiEffect>()) {
            const auto sofi = effect.value<QPsdSofiEffect>();
            if (sofi.blendMode() == QPsdBlend::Mode::Normal) {
                const QString path = dir.absoluteFilePath("images/"_L1 + name);
                QImage img(path);
                if (!img.isNull()) {
                    img = img.convertToFormat(QImage::Format_ARGB32);
                    const QColor overlayColor(sofi.nativeColor());
                    const qreal opacity = sofi.opacity();
                    const int or_ = overlayColor.red();
                    const int og = overlayColor.green();
                    const int ob = overlayColor.blue();
                    for (int y = 0; y < img.height(); ++y) {
                        QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
                        for (int x = 0; x < img.width(); ++x) {
                            const int a = qAlpha(line[x]);
                            if (a == 0) continue;
                            const int r = qRound(qRed(line[x]) * (1.0 - opacity) + or_ * opacity);
                            const int g = qRound(qGreen(line[x]) * (1.0 - opacity) + og * opacity);
                            const int b = qRound(qBlue(line[x]) * (1.0 - opacity) + ob * opacity);
                            line[x] = qRgba(r, g, b, a);
                        }
                    }
                    img.save(path);
                }
            } else {
                qWarning() << sofi.blendMode() << "not supported blend mode for Slint color overlay";
            }
        }
    }

    element->type = "Image";
    if (!outputBase(imageIndex, element, imports))
        return false;
    element->properties.insert("source", u"@image-url(\"images/%1\")"_s.arg(name));
    element->properties.insert("image-fit", "contain");

    const auto *border = image->border();
    if (border && border->isEnable()) {
        const qreal bw = border->size() * unitScale;
        Element wrapper;
        wrapper.type = "Rectangle";
        if (!outputBase(imageIndex, &wrapper, imports))
            return false;
        QRect baseRect = computeBaseRect(imageIndex);
        switch (border->position()) {
        case QPsdBorder::Outer:
            // Expand wrapper outward; image stays at border offset inside
            wrapper.properties.insert("x", u"%1px"_s.ARGF((baseRect.x() - border->size()) * horizontalScale));
            wrapper.properties.insert("y", u"%1px"_s.ARGF((baseRect.y() - border->size()) * verticalScale));
            wrapper.properties.insert("width", u"%1px"_s.ARGF((baseRect.width() + 2 * border->size()) * horizontalScale));
            wrapper.properties.insert("height", u"%1px"_s.ARGF((baseRect.height() + 2 * border->size()) * verticalScale));
            element->properties.insert("x", u"%1px"_s.ARGF(bw));
            element->properties.insert("y", u"%1px"_s.ARGF(bw));
            break;
        case QPsdBorder::Inner:
            // Keep wrapper at original size; image shrinks inside the border
            element->properties.insert("x", u"%1px"_s.ARGF(bw));
            element->properties.insert("y", u"%1px"_s.ARGF(bw));
            element->properties.insert("width", u"%1px"_s.ARGF((baseRect.width() - 2 * border->size()) * horizontalScale));
            element->properties.insert("height", u"%1px"_s.ARGF((baseRect.height() - 2 * border->size()) * verticalScale));
            break;
        case QPsdBorder::Center:
            // Expand wrapper by half stroke; image offset by half stroke
            wrapper.properties.insert("x", u"%1px"_s.ARGF((baseRect.x() - border->size() / 2.0) * horizontalScale));
            wrapper.properties.insert("y", u"%1px"_s.ARGF((baseRect.y() - border->size() / 2.0) * verticalScale));
            wrapper.properties.insert("width", u"%1px"_s.ARGF((baseRect.width() + border->size()) * horizontalScale));
            wrapper.properties.insert("height", u"%1px"_s.ARGF((baseRect.height() + border->size()) * verticalScale));
            element->properties.insert("x", u"%1px"_s.ARGF(bw / 2.0));
            element->properties.insert("y", u"%1px"_s.ARGF(bw / 2.0));
            break;
        }
        wrapper.properties.insert("border-width", u"%1px"_s.ARGF(bw));
        wrapper.properties.insert("border-color", border->color().name());
        wrapper.properties.insert("background", "transparent");
        wrapper.children.append(*element);
        *element = wrapper;
    }

    return true;
};

// Emit a layer QPsdLayerBake decided to bake: an Image showing the layer's
// region of the Photoshop-merged composite (images/<name>_baked.png), with
// opacity 1 and without masks or effects (they are part of the composite).
//
// - A baked folder becomes a Rectangle at the folder's own rect holding the
//   baked Image. The baked Image already holds every descendant, so the
//   subtree is skipped: no descendant is emitted or baked again.
// - An adjustment layer changes the pixels below it. Its coverage is
//   everything below it up to the nearest isolated group (the whole canvas
//   at top level), so its baked Image covers the layers below it with the
//   adjusted result; those layers stay as native elements underneath.
bool QPsdExporterSlintPlugin::outputBaked(const QModelIndex &index, Element *element, ImportData *imports, ExportData *exports) const
{
    const auto *item = model()->layerItem(index);
    const auto result = QPsdLayerBake::bake(model(), index, slintBakeCapabilities());
    if (!item || result.isNull())
        return false;

    imageStore = QPsdImageStore(dir, "images"_L1);
    const QSize scaledSize(qMax(1, qRound(result.rect.width() * horizontalScale)),
                           qMax(1, qRound(result.rect.height() * verticalScale)));
    const QString name = QPsdLayerBake::save(imageStore, item->name(), result, item->id(), scaledSize);
    if (name.isEmpty())
        return false;

    Element image;
    image.type = "Image"_L1;
    image.properties.insert("source", u"@image-url(\"images/%1\")"_s.arg(name));
    image.properties.insert("image-fit", "fill");

    if (item->type() == QPsdAbstractLayerItem::Folder) {
        element->type = "Rectangle"_L1;
        // Like outputFolder(): an empty folder rect leaves the size to Slint
        const QRect folderRect = computeBaseRect(index);
        outputRect(folderRect, element, true);
        outputRect(result.rect.translated(-item->rect().topLeft()), &image);

        element->children.append(image);
        return true;
    }

    // Parent-relative position, the same convention as computeBaseRect()
    QRect rect = result.rect;
    if (index.parent().isValid()) {
        if (const auto *parentItem = model()->layerItem(index.parent()))
            rect.translate(-parentItem->rect().topLeft());
    }
    image.id = element->id;
    *element = image;
    outputRect(rect, element);
    return true;
}

// Separable Gaussian blur of an 8-bit coverage image (sigma in pixels)
static void blurCoverage(QImage &coverage, double sigma)
{
    const int radius = qCeil(3.0 * sigma);
    if (radius <= 0 || coverage.isNull())
        return;
    QList<float> kernel(2 * radius + 1);
    float sum = 0;
    for (int k = -radius; k <= radius; ++k) {
        kernel[k + radius] = float(std::exp(-(k * k) / (2.0 * sigma * sigma)));
        sum += kernel[k + radius];
    }
    for (float &k : kernel)
        k /= sum;
    const int w = coverage.width();
    const int h = coverage.height();
    QList<float> tmp(qsizetype(w) * h);
    for (int y = 0; y < h; ++y) {
        const uchar *src = coverage.constScanLine(y);
        for (int x = 0; x < w; ++x) {
            float acc = 0;
            for (int k = -radius; k <= radius; ++k) {
                const int sx = x + k;
                if (sx >= 0 && sx < w)
                    acc += kernel[k + radius] * src[sx];
            }
            tmp[qsizetype(y) * w + x] = acc;
        }
    }
    for (int y = 0; y < h; ++y) {
        uchar *dst = coverage.scanLine(y);
        for (int x = 0; x < w; ++x) {
            float acc = 0;
            for (int k = -radius; k <= radius; ++k) {
                const int sy = y + k;
                if (sy >= 0 && sy < h)
                    acc += kernel[k + radius] * tmp[qsizetype(sy) * w + x];
            }
            dst[x] = uchar(qBound(0, qRound(acc), 255));
        }
    }
}

// A vector mask below full density or with a feather has no Slint
// counterpart: Slint can only clip hard to a path. Photoshop shows the layer
// outside the mask at (255 - density) / 255 and softens the mask edge with a
// Gaussian of sigma = feather, so the layer is drawn into an image with that
// alpha: a shape's fill over the whole canvas (a fill layer fills the
// canvas; the vector mask is what limits it), an image layer's pixels at
// its rect. Returns false, leaving element untouched, when the layer has no
// such mask or its content cannot be drawn here (strokes, effects, raster
// masks): the native output is used then.
bool QPsdExporterSlintPlugin::outputSoftVectorMask(const QModelIndex &index, Element *element, ImportData *imports) const
{
    const auto *item = model()->layerItem(index);
    if (!item)
        return false;
    const auto vm = item->vectorMask();
    const quint8 density = item->vectorMaskDensity();
    const double feather = item->vectorMaskFeather();
    if (vm.type == QPsdAbstractLayerItem::PathInfo::None || (density >= 255 && feather <= 0))
        return false;
    if (!item->effects().isEmpty() || !item->dropShadow().isEmpty() || item->border()
        || !item->layerMask().isNull())
        return false;

    QPainterPath maskPath;
    switch (vm.type) {
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
        maskPath.addRect(vm.rect);
        break;
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
        maskPath.addRoundedRect(vm.rect, vm.radius, vm.radius);
        break;
    default:
        maskPath = vm.path;
        break;
    }
    if (maskPath.isEmpty())
        return false;

    const QRect canvas(QPoint(0, 0), canvasSize());
    const QPoint origin = item->rect().topLeft();
    QImage content(canvas.size(), QImage::Format_ARGB32_Premultiplied);
    if (content.isNull())
        return false;
    content.fill(Qt::transparent);
    switch (item->type()) {
    case QPsdAbstractLayerItem::Shape: {
        const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
        if (shape->pen().style() != Qt::NoPen)
            return false;
        const QBrush brush = shape->gradient() ? QBrush(*shape->gradient()) : shape->brush();
        if (brush.style() == Qt::NoBrush)
            return false;
        QPainter p(&content);
        p.translate(origin);
        p.fillRect(QRectF(canvas.translated(-origin)), brush);
        break; }
    case QPsdAbstractLayerItem::Image: {
        const QImage image = item->image();
        if (image.isNull())
            return false;
        QPainter p(&content);
        p.drawImage(origin, image);
        break; }
    default:
        return false;
    }

    QImage coverage(canvas.size(), QImage::Format_Grayscale8);
    coverage.fill(0);
    {
        QImage paint(canvas.size(), QImage::Format_ARGB32_Premultiplied);
        paint.fill(Qt::transparent);
        QPainter p(&paint);
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(origin);
        p.fillPath(maskPath, Qt::black);
        p.end();
        for (int y = 0; y < canvas.height(); ++y) {
            const QRgb *in = reinterpret_cast<const QRgb *>(paint.constScanLine(y));
            uchar *out = coverage.scanLine(y);
            for (int x = 0; x < canvas.width(); ++x)
                out[x] = uchar(qAlpha(in[x]));
        }
    }
    if (feather > 0)
        blurCoverage(coverage, feather);

    // alpha = outside + (1 - outside) * coverage, outside = (255 - density) / 255
    const int outside = 255 - density;
    QImage out = content.convertToFormat(QImage::Format_ARGB32);
    int left = canvas.width(), right = -1, top = canvas.height(), bottom = -1;
    for (int y = 0; y < canvas.height(); ++y) {
        const uchar *c = coverage.constScanLine(y);
        QRgb *line = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < canvas.width(); ++x) {
            const int m = outside + (255 - outside) * c[x] / 255;
            const int a = (qAlpha(line[x]) * m + 127) / 255;
            line[x] = qRgba(qRed(line[x]), qGreen(line[x]), qBlue(line[x]), a);
            if (a) {
                left = std::min(left, x);
                right = std::max(right, x);
                top = std::min(top, y);
                bottom = std::max(bottom, y);
            }
        }
    }
    if (right < 0)
        return false;
    const QRect bounds(QPoint(left, top), QPoint(right, bottom));
    QImage cropped = out.copy(bounds);
    const QSize scaledSize(qMax(1, qRound(bounds.width() * horizontalScale)),
                           qMax(1, qRound(bounds.height() * verticalScale)));
    if (cropped.size() != scaledSize)
        cropped = cropped.scaled(scaledSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

    imageStore = QPsdImageStore(dir, "images"_L1);
    const QString name = imageStore.save(imageFileName(item->name(), "PNG"_L1), cropped, "PNG");
    if (name.isEmpty())
        return false;

    Element image;
    image.id = element->id;
    image.type = "Image"_L1;
    // Opacity as for the native element (layer and fill opacity)
    outputBase(index, &image, imports);
    // Parent-relative position, the same convention as computeBaseRect()
    QRect rect = bounds;
    if (index.parent().isValid()) {
        if (const auto *parentItem = model()->layerItem(index.parent()))
            rect.translate(-parentItem->rect().topLeft());
    }
    outputRect(rect, &image);
    image.properties.insert("source", u"@image-url(\"images/%1\")"_s.arg(name));
    image.properties.insert("image-fit", "fill");
    *element = image;
    return true;
}

bool QPsdExporterSlintPlugin::converTo(Element *element, ImportData *imports, const QPsdExporterTreeItemModel::ExportHint &hint) const
{
    switch (hint.baseElement) {
    case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
        element->type = "Rectangle";
        break;
    case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted:
        element->properties.insert("primary", (hint.baseElement == QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted));
        Q_FALLTHROUGH();
    case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
        (*imports)["std-widgets.slint"].insert("Button");
        element->type = "Button";
        break;
    }
    return true;
};

bool QPsdExporterSlintPlugin::outputPath(const QPainterPath &path, Element *element) const
{
    switch (path.fillRule()) {
    case Qt::OddEvenFill:
        element->properties.insert("fill-rule", "evenodd");
        break;
    case Qt::WindingFill:
        element->properties.insert("fill-rule", "nonzero");
        break;
    }

    const auto commands = pathToCommands(path, horizontalScale, verticalScale);
    for (const auto &cmd : commands) {
        switch (cmd.type) {
        case PathCommand::MoveTo: {
            Element moveTo;
            moveTo.type = "MoveTo";
            moveTo.properties.insert("x", u"%1"_s.ARGF(cmd.x));
            moveTo.properties.insert("y", u"%1"_s.ARGF(cmd.y));
            element->children.append(moveTo);
            break; }
        case PathCommand::LineTo: {
            Element lineTo;
            lineTo.type = "LineTo";
            lineTo.properties.insert("x", u"%1"_s.ARGF(cmd.x));
            lineTo.properties.insert("y", u"%1"_s.ARGF(cmd.y));
            element->children.append(lineTo);
            break; }
        case PathCommand::CubicTo: {
            Element cubicTo;
            cubicTo.type = "CubicTo";
            cubicTo.properties.insert("control-1-x", u"%1"_s.ARGF(cmd.c1x));
            cubicTo.properties.insert("control-1-y", u"%1"_s.ARGF(cmd.c1y));
            cubicTo.properties.insert("control-2-x", u"%1"_s.ARGF(cmd.c2x));
            cubicTo.properties.insert("control-2-y", u"%1"_s.ARGF(cmd.c2y));
            cubicTo.properties.insert("x", u"%1"_s.ARGF(cmd.x));
            cubicTo.properties.insert("y", u"%1"_s.ARGF(cmd.y));
            element->children.append(cubicTo);
            break; }
        case PathCommand::Close:
            break;
        }
    }
    return true;
};

bool QPsdExporterSlintPlugin::saveTo(const QString &baseName, Element *element, const ImportData &imports, const ExportData &exports) const
{
    QFile file(dir.absoluteFilePath(baseName + ".slint"));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QTextStream out(&file);

    writeLicenseHeader(out);

    for (auto i = imports.cbegin(), end = imports.cend(); i != end; ++i) {
        out << "import {" << i.value().values().join(", ") << "} from \"" << i.key() << "\";\n";
    }

    if (element->type.isEmpty())
        element->type = u"export component %1"_s.arg(baseName);
    else
        element->type = u"export component %1 inherits %2"_s.arg(baseName, element->type);

    std::function<bool(const Element *, int)> traverseElement;
    traverseElement = [&](const Element *element, int level) -> bool {
        if (element->id.isEmpty())
            out << QByteArray(level * 4, ' ') << element->type << " {\n";
        else
            out << QByteArray(level * 4, ' ') << element->id << " := " << element->type << " {\n";
        level++;

        // API
        if (level == 1) {
            QList<Export> list = exports;
            std::sort(list.begin(), list.end(), [&](const Export &a, const Export &b) {
                if (a.type == "callback" && b.type != "callback")
                    return false;
                if (a.type != "callback" && b.type == "callback")
                    return true;
                if (a.id == b.id)
                    return a.name < b.name;
                return a.id < b.id;
            });
            for (const auto &entry: list) {
                if (entry.type == "callback") {
                    out << QByteArray(level * 4, ' ') << u"%1 %2-%3 <=> %2.%3;\n"_s.arg(entry.type, entry.id, entry.name);
                } else {
                    auto value = entry.value;
                    QString text;
                    switch (value.typeId()) {
                    case QMetaType::QString:
                        text = value.toString();
                        break;
                    case QMetaType::Bool:
                        text = value.toBool() ? "true" : "false";
                        break;
                    default:
                        qWarning() << entry.type << "not supported" << value;
                    }
                    out << QByteArray(level * 4, ' ') << u"in-out property<%1> %2-%3: %4;\n"_s.arg(entry.type, entry.id, entry.name, text);
                }
            }
        }

        // property
        auto keys = element->properties.keys();
        std::sort(keys.begin(), keys.end(), std::less<QString>());
        for (const auto &key : keys) {
            QString valueAsText;
            // check if the property is exported, if so point it
            for (const auto &entry : exports) {
                if (entry.type != "callback" && entry.id == element->id && entry.name == key) {
                    valueAsText = u"root.%1-%2"_s.arg(entry.id, entry.name);
                    break;
                }
            }

            if (valueAsText.isEmpty()) {
                const auto value = element->properties.value(key);
                switch (value.typeId()) {
                case QMetaType::QString:
                    valueAsText = value.toString();
                    break;
                case QMetaType::Int:
                    valueAsText = QString::number(value.toInt());
                    break;
                case QMetaType::Double:
                    valueAsText = QString::number(value.toDouble());
                    break;
                case QMetaType::Bool:
                    valueAsText = value.toBool() ? "true" : "false";
                    break;
                default:
                    qFatal() << value.typeName() << "is not supported";
                }
            }
            out << QByteArray(level * 4, ' ') << key << ": " << valueAsText << ";\n";
        }

        // children
        for (const auto &child : element->children) {
            traverseElement(&child, level);
        }
        level--;
        out << QByteArray(level * 4, ' ') << "}\n";
        return true;
    };

    return traverseElement(element, 0);
};

QT_END_NAMESPACE

#include "slint.moc"
