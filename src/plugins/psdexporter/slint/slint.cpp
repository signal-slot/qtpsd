// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtCore/QDir>
#include <QtCore/QScopeGuard>

QT_BEGIN_NAMESPACE

namespace SlintExport {

// A path coordinate (MoveTo, LineTo, CubicTo) as written: up to 3 decimals,
// trailing zeros trimmed, C locale. Rounding to whole pixels (ARGF) made
// detailed paths coarse and stair-stepped; 3 decimals also turn float noise
// such as 120.999992 back into 121.
QString slintPathNumber(qreal v)
{
    QString s = QString::number(v, 'f', 3);
    if (s.contains(u'.')) {
        while (s.endsWith(u'0'))
            s.chop(1);
        if (s.endsWith(u'.'))
            s.chop(1);
    }
    if (s == QLatin1String("-0"))
        s = QStringLiteral("0");
    return s;
}

// A length in px as written: slintPathNumber() with the unit. A whole value
// stays an integer as before ARGF was replaced ("10px"); a fractional one
// (a Figma bar at x 20.75, a 1.5px stroke, half of a centred stroke) keeps
// up to 3 decimals instead of being rounded to a whole pixel.
QString slintLength(qreal v)
{
    return slintPathNumber(v) + "px"_L1;
}

// Slint uses CSS-style #rrggbbaa (alpha at end), not Qt's #aarrggbb
QString colorToSlint(const QColor &color)
{
    if (color.alpha() == 255)
        return color.name();
    return QStringLiteral("#%1%2%3%4")
        .arg(color.red(), 2, 16, QChar('0'))
        .arg(color.green(), 2, 16, QChar('0'))
        .arg(color.blue(), 2, 16, QChar('0'))
        .arg(color.alpha(), 2, 16, QChar('0'));
}

// The folder of the component master named name (componentName(), set by
// the Figma importer on a COMPONENT), depth first
QModelIndex slintComponentMaster(const QPsdExporterTreeItemModel *model, const QString &name,
                                 const QModelIndex &parent)
{
    for (int i = 0; i < model->rowCount(parent); ++i) {
        const QModelIndex index = model->index(i, 0, parent);
        const auto *item = model->layerItem(index);
        if (!item || item->type() != QPsdAbstractLayerItem::Folder)
            continue;
        if (item->componentName() == name)
            return index;
        const QModelIndex found = slintComponentMaster(model, name, index);
        if (found.isValid())
            return found;
    }
    return {};
}

} // namespace SlintExport

using namespace SlintExport;

bool QPsdExporterSlintPlugin::exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const
{
    if (!initializeExport(model, to, config)) {
        return false;
    }

    groupFolds.clear();
    clippedNatively.clear();

    ImportData imports;
    ExportData exports;

    Element window;
    window.type = "Window";
    outputRect(QRect { QPoint { 0, 0 }, canvasSize() }, &window);
    window.properties.insert("title", "\"\""_L1);
    // The Figma page colour (never set for PSD models) as the window background
    if (const QColor canvas = model->canvasColor(); canvas.isValid() && canvas.alpha() > 0)
        window.properties.insert("background"_L1, colorToSlint(canvas));

    if (!traverseChildren({}, &window, &imports, &exports))
        return false;

    // Only a PSD without layers is drawn by its merged image: layers that
    // produce no element (skipped, reported) leave the window empty
    if (model->rowCount(QModelIndex {}) == 0) {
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
}

bool QPsdExporterSlintPlugin::outputRect(const QRectF &rect, Element *element, bool skipEmpty) const
{
    element->properties.insert("x", slintLength(rect.x() * horizontalScale));
    element->properties.insert("y", slintLength(rect.y() * verticalScale));
    if (rect.isEmpty() && skipEmpty)
        return true;
    element->properties.insert("width", slintLength(rect.width() * horizontalScale));
    element->properties.insert("height", slintLength(rect.height() * verticalScale));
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
    // A mask covering the whole group clips the group's own element; Slint
    // clips a Rectangle to its own border radii natively. A smaller mask is
    // a wrapping element (wrapInClip, traverseTree).
    if (slintFolderClips(folderItem))
        outputClip(*slintMaskClip(folderItem), element);

    if (folder->artboardRect().isValid() && folder->artboardBackground() != Qt::transparent) {
        Element artboard;
        artboard.type = "Rectangle"_L1;
        QRect bgRect(QPoint(0, 0), folder->artboardRect().size());
        outputRect(bgRect, &artboard);
        artboard.properties.insert("background"_L1, colorToSlint(folder->artboardBackground()));
        element->children.append(artboard);
    }

    if (!traverseChildren(folderIndex, element, imports, exports))
        return false;

    // A Figma INSTANCE that draws exactly its master keeps no children, only
    // a reference to the master (referencedComponent). The MainWindow draws
    // every frame of the page inline, the master too, so the instance draws
    // the master's content inline as well: its background and its children,
    // placed relative to the master as they are relative to the instance.
    // The copy gets no export ids (they would repeat the master's).
    if (!folderItem->referencedComponent().isEmpty() && model()->rowCount(folderIndex) == 0) {
        const QModelIndex master = slintComponentMaster(model(), folderItem->referencedComponent());
        if (!master.isValid()) {
            qWarning() << folderItem->name() << ": component" << folderItem->referencedComponent()
                       << "is not in the document; the instance content is not drawn";
            return true;
        }
        const auto *masterFolder = dynamic_cast<const QPsdFolderLayerItem *>(model()->layerItem(master));
        if (masterFolder && masterFolder->artboardRect().isValid()
            && masterFolder->artboardBackground() != Qt::transparent) {
            Element background;
            background.type = "Rectangle"_L1;
            outputRect(QRect(QPoint(0, 0), folderItem->rect().size()), &background);
            background.properties.insert("background"_L1, colorToSlint(masterFolder->artboardBackground()));
            element->children.append(background);
        }
        ExportData copyExports;
        ++inlinedInstanceDepth;
        const bool ok = traverseChildren(master, element, imports, &copyExports);
        --inlinedInstanceDepth;
        if (!ok)
            return false;
    }
    return true;
}

// The layers of a group, or of the document, bottom to top. Photoshop shows the
// layers clipped to a base only where the base has pixels, and gives them the
// opacity and the visibility of the base. Above a base that is a (rounded)
// rectangle (clippingBaseClip) they go into a Rectangle with clip: true; with an
// opacity below 1 the base goes in there too, so that the opacity applies to the
// group as a whole. Above any other base they stay unclipped and reported. Where
// the visibility of the base is a property of the component, the group follows it.
// The layers above a Figma mask are always unclipped, reported and visible.
bool QPsdExporterSlintPlugin::traverseChildren(const QModelIndex &parentIndex, Element *parent, ImportData *imports, ExportData *exports) const
{
    for (int i = model()->rowCount(parentIndex) - 1; i >= 0; i--) {
        const QModelIndex baseIndex = model()->index(i, 0, parentIndex);
        QModelIndexList clipped;
        while (i > 0 && slintIsClipped(model(), model()->index(i - 1, 0, parentIndex)))
            clipped.append(model()->index(--i, 0, parentIndex));

        Element base;
        if (!traverseTree(baseIndex, &base, imports, exports, std::nullopt))
            return false;
        const auto *baseItem = model()->layerItem(baseIndex);
        const auto clip = clipped.isEmpty() ? std::nullopt : clippingBaseClip(baseIndex);

        // Children keep their coordinates, which export hints can turn into
        // properties: content undoes the offset of the clip
        Element content;
        content.type = "Rectangle"_L1;
        for (const QModelIndex &index : std::as_const(clipped)) {
            // Set anew on every visit: an inlined Figma instance visits the
            // layers of its master, where the base may clip and here not
            if (clip)
                clippedNatively.insert(model()->layerItem(index));
            else
                clippedNatively.remove(model()->layerItem(index));
            if (!traverseTree(index, &content, imports, exports, std::nullopt))
                return false;
        }
        const auto baseHint = model()->layerHint(baseIndex);
        const QString baseId = inlinedInstanceDepth > 0 ? QString() : toKebabCase(baseHint.id);
        // Exported, and the element of the base is bound to it (saveTo)
        const bool exportsVisible = !baseId.isEmpty()
            && std::any_of(exports->cbegin(), exports->cend(), [&](const Export &e) {
                   return e.type == "bool"_L1 && e.id == baseId && e.name == "visible"_L1;
               })
            && std::any_of(base.children.cbegin(), base.children.cend(), [&](const Element &e) {
                   return e.id == baseId && e.properties.contains("visible");
               });
        // A Figma mask is hidden because its shape is not painted: what it
        // masks stays visible
        QString visible;
        if (slintIsFigmaMask(baseItem))
            visible.clear();
        else if (exportsVisible)
            visible = u"root.%1-visible"_s.arg(baseId);
        else if (!baseItem->isVisible() || !baseHint.visible)
            visible = u"false"_s;
        // A clipped adjustment layer has no element
        if (content.children.isEmpty() || (!clip && visible.isEmpty())) {
            parent->children.append(base.children + content.children);
            continue;
        }

        Element group;
        group.type = "Rectangle"_L1;
        if (!visible.isEmpty())
            group.properties.insert("visible", visible);
        if (clip && baseItem->opacity() < 1.0) {
            group.properties.insert("opacity", baseItem->opacity());
            for (Element &element : base.children) {
                if (element.properties.contains("opacity"))
                    group.properties.insert("opacity", element.properties.take("opacity"));
            }
            content.children = std::exchange(base.children, {}) + content.children;
        }
        const QRectF rect = clip ? clip->rect.translated(computeBaseRect(baseIndex).topLeft()) : QRectF();
        outputRect(rect, &group, true);
        if (clip)
            outputClip(*clip, &group);
        if (rect.topLeft().isNull()) {
            group.children = content.children;
        } else {
            outputRect(QRectF(-rect.topLeft(), QSizeF()), &content, true);
            group.children.append(content);
        }
        parent->children.append(base.children);
        parent->children.append(group);
    }
    return true;
}

bool QPsdExporterSlintPlugin::traverseTree(const QModelIndex &index, Element *parent, ImportData *imports, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload) const
{
    const QPsdAbstractLayerItem *item = model()->layerItem(index);
    const auto hint = model()->layerHint(index);
    const auto id = inlinedInstanceDepth > 0 ? QString() : toKebabCase(hint.id);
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
        drawn = {};
        // A vector mask Slint expresses: the group's own element clips
        // (outputFolder) when the mask covers the whole group, otherwise the
        // layer's element is wrapped in a clipping Rectangle (wrapInClip)
        const auto maskClip = slintMaskClip(item);
        const bool wrapClip = maskClip && !(item->type() == QPsdAbstractLayerItem::Folder && slintFolderClips(item));
        const auto layerClip = drawnLayerClip(index);
        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder: {
            // A blend mode over a known colour recolours the group's layers
            const SlintBlendPlan blend = planBlend(index);
            const auto folds = groupFolds;
            const auto restoreFolds = qScopeGuard([&] { groupFolds = folds; });
            if (blend.fold)
                groupFolds.append(*blend.fold);
            // Reported before the children, which reset drawn
            drawn.groupClip = maskClip.has_value();
            drawn.layerMask = layerClip.has_value();
            drawn.blend = blend.exact;
            reportOmissions(index);
            if (!id.isEmpty()) {
                generated = outputFolder(index, &element, imports, exports);
            } else {
                // A clipped folder keeps its element: flattening would drop the clip
                const bool needsClip = maskClip || layerClip;
                if (needsClip) {
                    generated = outputFolder(index, &element, imports, exports);
                } else {
                    // Check if folder needs wrapping for opacity/visibility
                    const bool needsWrapper = displayOpacity(item).has_value()
                        || !hint.visible || !item->isVisible();
                    // A folder with a real rect (Figma frames and groups) positions its
                    // children; flattening would drop that offset, so keep it as a plain
                    // positioned element. PSD group records have an empty rect.
                    const bool hasOffsetRect = !item->rect().isEmpty();
                    if (needsWrapper || hasOffsetRect) {
                        generated = outputFolder(index, &element, imports, exports);
                    } else {
                        // Flatten into parent: just add artboard background and children
                        const auto *f = dynamic_cast<const QPsdFolderLayerItem *>(item);
                        if (f && f->artboardRect().isValid() && f->artboardBackground() != Qt::transparent) {
                            Element artboard;
                            artboard.type = "Rectangle"_L1;
                            QRect bgRect = computeBaseRect(index);
                            outputRect(bgRect, &artboard);
                            artboard.properties.insert("background"_L1, colorToSlint(f->artboardBackground()));
                            parent->children.append(artboard);
                        }
                        return traverseChildren(index, parent, imports, exports);
                    }
                }
            }
            break; }
        case QPsdAbstractLayerItem::Text: {
            generated = outputText(index, &element, imports);
            break; }
        case QPsdAbstractLayerItem::Shape: {
            const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
            generated = outputShape(index, &element, imports);
            outputVectorStroke(shape, &element);
            outputShapeEffects(index, &element);
            outputStrokeEffect(shape, &element);
            outputFillOpacity(shape, &element);
            if (generated && !exportsProperties(index))
                outputSoftVectorMask(index, &element);
            break; }
        case QPsdAbstractLayerItem::Image: {
            generated = outputImage(index, &element, imports);
            break; }
        case QPsdAbstractLayerItem::Adjustment:
            // Slint has no adjustment layers and an adjustment has no
            // element of its own: nothing is emitted, the layer is reported
            reportOmissions(index);
            return true;
        default:
            return true;
        }
        // What Slint cannot draw of the layer is left out and reported
        if (item->type() != QPsdAbstractLayerItem::Folder) {
            const SlintBlendPlan blend = planBlend(index);
            applyBlend(blend, index, &element);
            drawn.groupClip = maskClip.has_value();
            drawn.layerMask = layerClip.has_value();
            drawn.blend = blend.exact;
            reportOmissions(index);
        }
        if (!generated)
            return false;

        const bool hasRenderableContent = !element.type.isEmpty()
                                          || !element.children.isEmpty();
        if (!hasRenderableContent) {
            // An image layer without pixels, or whose pixels could not be
            // written, has no element
            if (item->type() == QPsdAbstractLayerItem::Image)
                reportUnsupported(item, u"layer image"_s);
            return true;
        }
        if (element.type.isEmpty()) {
            if (element.children.isEmpty())
                return true;
            element.type = "Rectangle";
        }
        if (wrapClip)
            wrapInClip(index, *maskClip, &element);
        if (layerClip)
            wrapInClip(index, *layerClip, &element);

        if (!hint.visible || !item->isVisible())
            element.properties.insert("visible", "false");
        if (!id.isEmpty()) {
            if (hint.interactive) {
                Element touchArea { "TouchArea", element.id, {}, {} };
                outputBase(index, &touchArea, imports);
                if (!hint.visible || !item->isVisible())
                    touchArea.properties.insert("visible", "false");
                element.id = QString();
                if (wrapClip || layerClip) {
                    // The clipping wrapper keeps the mask's offset in the
                    // TouchArea, which sits at the layer origin
                    outputRect(QRectF((layerClip ? layerClip : maskClip)->rect.topLeft(), QSizeF()), &element, true);
                } else if (item->type() == QPsdAbstractLayerItem::Folder) {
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
        reportNativeOmissions(index);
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
                        imageStore = QPsdImageStore(dir, "images"_L1);
                        const QString name = saveLayerImage(i);
                        imageElem.type = "Image"_L1;
                        imageElem.properties.insert("source", u"@image-url(\"images/%1\")"_s.arg(name));
                        imageElem.properties.insert("image-fit", "contain");
                        element.children.append(imageElem);
                        break; }
                    default:
                        // A group or adjustment layer gives the button
                        // neither text nor image
                        if (model()->layerHint(mergedIndex).visible && i->isVisible()) {
                            reportUnsupported(i, model()->layerName(mergedIndex) == hint.imageSource
                                                     ? u"button image source"_s : u"button text source"_s);
                        }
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
        drawn = {};
        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder: {
            // Reported before the children, which reset drawn
            drawn.groupClip = slintFolderClips(item);
            reportOmissions(index);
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
                outputShapeEffects(index, &component);
                break;
            case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
            case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted:
                i["std-widgets.slint"].insert("Button");
                generated = outputShape(index, &component, &i, "Button");
                outputShapeEffects(index, &component);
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
        case QPsdAbstractLayerItem::Adjustment:
            // As in Embed: nothing is emitted, the layer is reported
            reportOmissions(index);
            return true;
        case QPsdAbstractLayerItem::Image: {
            generated = outputImage(index, &component, &i);
            if (component.type.isEmpty())
                reportUnsupported(item, u"layer image"_s); // as in Embed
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
                    if (const Element *image = imageElement(component))
                        exports->append({"image", id, "source", image->properties.value("source")});
                    break;
                }
            }
            break; }
        default:
            return true;
        }
        if (item->type() != QPsdAbstractLayerItem::Folder)
            reportOmissions(index);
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
        if (item->type() == QPsdAbstractLayerItem::Text) {
            // outputText() places a text by its baseline or its frame, not by
            // the layer's rect, and what is set here replaces the place the
            // component's root has: both are the same
            for (const QString &key : { u"x"_s, u"y"_s, u"width"_s, u"height"_s }) {
                if (component.properties.contains(key))
                    element.properties.insert(key, component.properties.value(key));
                else
                    element.properties.remove(key);
            }
        }
        if (!hint.visible || !item->isVisible())
            element.properties.insert("visible", "false");
        parent->children.append(element);
        break; }
    case QPsdExporterTreeItemModel::ExportHint::Merged:
        // No button names this layer as its source (isMergedSource() above)
        if (hint.visible && item->isVisible())
            reportUnsupported(item, u"merged export hint"_s);
        return true;
    case QPsdExporterTreeItemModel::ExportHint::Skip:
        return true;
    }
    return true;
}

// A Native hint element has the layer's position, size, opacity and visibility
// only: everything else the layer has is reported
void QPsdExporterSlintPlugin::reportNativeOmissions(const QModelIndex &index) const
{
    const QPsdAbstractLayerItem *item = model()->layerItem(index);
    drawn = {};
    drawn.nativeElement = true;
    reportOmissions(index);

    switch (item->type()) {
    case QPsdAbstractLayerItem::Text:
        reportUnsupported(item, u"text"_s);
        break;
    case QPsdAbstractLayerItem::Image:
        reportUnsupported(item, u"layer image"_s);
        if (!layerMaskClip(index).hidesNothing)
            reportUnsupported(item, u"layer mask"_s);
        break;
    case QPsdAbstractLayerItem::Shape: {
        const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
        // The fill is the brush; shape->gradient() is the gradient overlay,
        // which reportOmissions() reports
        const QBrush brush = shape->brush();
        if (const QGradient *g = brush.gradient()) {
            reportUnsupported(item, g->type() == QGradient::LinearGradient ? u"linear gradient fill"_s
                                  : g->type() == QGradient::RadialGradient ? u"radial gradient fill"_s
                                  : g->type() == QGradient::ConicalGradient ? u"angle gradient fill"_s
                                                                            : u"gradient fill"_s);
        } else if (brush.style() == Qt::TexturePattern) {
            reportUnsupported(item, u"diamond gradient fill"_s);
        } else if (!shape->vscgPatternId().isEmpty()) {
            reportUnsupported(item, u"pattern fill"_s);
        } else if (brush.style() != Qt::NoBrush) {
            reportUnsupported(item, u"fill"_s);
        }
        const QPen pen = shape->pen();
        if (pen.style() != Qt::NoPen) {
            reportUnsupported(item, !shape->strokePatternId().isEmpty() ? u"pattern stroke"_s
                                  : pen.brush().gradient() ? u"gradient stroke"_s
                                  : pen.brush().style() == Qt::TexturePattern ? u"diamond gradient stroke"_s
                                                                              : u"stroke"_s);
        }
        // A plain rectangle is the element's own box
        const auto path = shape->pathInfo().type;
        if (path == QPsdAbstractLayerItem::PathInfo::RoundedRectangle
            || path == QPsdAbstractLayerItem::PathInfo::Path) {
            reportUnsupported(item, u"vector mask"_s);
        }
        break; }
    case QPsdAbstractLayerItem::Folder: {
        const auto *folder = static_cast<const QPsdFolderLayerItem *>(item);
        if (folder->artboardRect().isValid() && folder->artboardBackground() != Qt::transparent)
            reportUnsupported(item, u"fill"_s);
        reportNativeChildren(index);
        break; }
    default:
        break;
    }
    // reportOmissions() covers the fill opacity of shapes and texts
    if ((item->type() == QPsdAbstractLayerItem::Image || item->type() == QPsdAbstractLayerItem::Folder)
        && computeEffectiveOpacity(item).hasEffects && item->fillOpacity() < 1.0) {
        reportUnsupported(item, u"fill opacity"_s);
    }
}

// The layers of a group with the Native hint are not emitted, except those a
// button takes as its source. A group holding such a source is searched; any
// other group stands for its layers
void QPsdExporterSlintPlugin::reportNativeChildren(const QModelIndex &index) const
{
    const std::function<bool(const QModelIndex &)> holdsSource = [&](const QModelIndex &parent) {
        for (int i = 0; i < model()->rowCount(parent); ++i) {
            const QModelIndex child = model()->index(i, 0, parent);
            if (isMergedSource(child) || holdsSource(child))
                return true;
        }
        return false;
    };
    for (int i = model()->rowCount(index) - 1; i >= 0; i--) {
        const QModelIndex child = model()->index(i, 0, index);
        const QPsdAbstractLayerItem *item = model()->layerItem(child);
        const auto hint = model()->layerHint(child);
        if (isMergedSource(child) || hint.type == QPsdExporterTreeItemModel::ExportHint::Skip
            || !hint.visible || !item->isVisible()) {
            continue;
        }
        if (holdsSource(child))
            reportNativeChildren(child);
        else if (hint.type == QPsdExporterTreeItemModel::ExportHint::Merged)
            reportUnsupported(item, u"merged export hint"_s);
        else
            reportUnsupported(item, u"layer"_s);
    }
}

// The Image in the output of outputImage(): the element itself, or inside the
// Rectangles that draw its stroke, shadows and glows
const QPsdExporterSlintPlugin::Element *QPsdExporterSlintPlugin::imageElement(const Element &element)
{
    if (element.type == "Image"_L1)
        return &element;
    for (const auto &child : element.children) {
        if (const Element *image = imageElement(child))
            return image;
    }
    return nullptr;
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
}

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

    if (element->type.isEmpty()) {
        // A component without a base type only has the layout properties.
        // border-radius, clip, background etc. are properties of Rectangle:
        // a root that carries them must inherit Rectangle (slint-viewer
        // rejects them otherwise: "Unknown property border-radius").
        static const QSet<QString> rootProperties = {
            u"x"_s, u"y"_s, u"width"_s, u"height"_s,
            u"min-width"_s, u"min-height"_s, u"max-width"_s, u"max-height"_s,
            u"preferred-width"_s, u"preferred-height"_s,
            u"opacity"_s, u"visible"_s,
        };
        bool needsRectangle = false;
        for (auto it = element->properties.cbegin(); it != element->properties.cend(); ++it) {
            if (!rootProperties.contains(it.key())) {
                needsRectangle = true;
                break;
            }
        }
        if (needsRectangle)
            element->type = u"export component %1 inherits Rectangle"_s.arg(baseName);
        else
            element->type = u"export component %1"_s.arg(baseName);
    }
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
}

QT_END_NAMESPACE
