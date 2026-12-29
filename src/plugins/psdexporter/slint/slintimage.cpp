// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtPsdGui/QPsdBorder>

QT_BEGIN_NAMESPACE

using namespace SlintExport;

bool QPsdExporterSlintPlugin::outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const
{
    const auto *image = dynamic_cast<const QPsdImageLayerItem *>(model()->layerItem(imageIndex));
    imageStore = QPsdImageStore(dir, "images"_L1);
    QString name = saveLayerImage(image);
    if (name.isEmpty())
        return true;

    // saveLayerImage paints none of the effects Slint cannot draw; they are
    // reported by reportOmissions
    element->type = "Image";
    if (!outputBase(imageIndex, element, imports))
        return false;
    element->properties.insert("source", u"@image-url(\"images/%1\")"_s.arg(name));
    // The scale mode only exists on Figma-made items; PSD-made ones keep contain
    switch (image->imageFit()) {
    case QPsdImageLayerItem::Fill:
        element->properties.insert("image-fit", "cover");
        break;
    case QPsdImageLayerItem::Tile:
        // Native tiling; Slint draws the tiles at the image's own size
        element->properties.insert("horizontal-tiling", "repeat");
        element->properties.insert("vertical-tiling", "repeat");
        if (image->tileScale() > 0 && !qFuzzyCompare(image->tileScale(), 1.0))
            reportUnsupported(image, u"image fill tile scale"_s);
        break;
    case QPsdImageLayerItem::Stretch:
        element->properties.insert("image-fit", "fill");
        if (image->hasImageTransform() && !image->imageTransform().isIdentity())
            reportUnsupported(image, u"image fill transform"_s);
        break;
    case QPsdImageLayerItem::Fit:
    case QPsdImageLayerItem::Unspecified:
    default:
        element->properties.insert("image-fit", "contain");
        break;
    }

    const auto *border = image->border();
    if (border && border->isEnable()) {
        drawn.stroke = true;
        // The border is a solid colour at full opacity, blended normally
        if (border->fillType() == QPsdBorder::Gradient)
            reportUnsupported(image, u"gradient stroke effect"_s);
        else if (border->fillType() == QPsdBorder::Pattern)
            reportUnsupported(image, u"pattern stroke effect"_s);
        if (border->opacity() < 1.0)
            reportUnsupported(image, u"stroke effect opacity"_s);
        if (!slintIsPlainBlend(border->blendMode()))
            reportUnsupported(image, u"stroke effect blend mode %1"_s.arg(slintBlendName(border->blendMode())));
        const qreal bw = border->size() * unitScale;
        Element wrapper;
        wrapper.type = "Rectangle";
        if (!outputBase(imageIndex, &wrapper, imports))
            return false;
        QRect baseRect = computeBaseRect(imageIndex);
        switch (border->position()) {
        case QPsdBorder::Outer:
            // Expand wrapper outward; image stays at border offset inside
            wrapper.properties.insert("x", slintLength((baseRect.x() - border->size()) * horizontalScale));
            wrapper.properties.insert("y", slintLength((baseRect.y() - border->size()) * verticalScale));
            wrapper.properties.insert("width", slintLength((baseRect.width() + 2 * border->size()) * horizontalScale));
            wrapper.properties.insert("height", slintLength((baseRect.height() + 2 * border->size()) * verticalScale));
            element->properties.insert("x", slintLength(bw));
            element->properties.insert("y", slintLength(bw));
            break;
        case QPsdBorder::Inner:
            // Keep wrapper at original size; image shrinks inside the border
            element->properties.insert("x", slintLength(bw));
            element->properties.insert("y", slintLength(bw));
            element->properties.insert("width", slintLength((baseRect.width() - 2 * border->size()) * horizontalScale));
            element->properties.insert("height", slintLength((baseRect.height() - 2 * border->size()) * verticalScale));
            break;
        case QPsdBorder::Center:
            // Expand wrapper by half stroke; image offset by half stroke
            wrapper.properties.insert("x", slintLength((baseRect.x() - border->size() / 2.0) * horizontalScale));
            wrapper.properties.insert("y", slintLength((baseRect.y() - border->size() / 2.0) * verticalScale));
            wrapper.properties.insert("width", slintLength((baseRect.width() + border->size()) * horizontalScale));
            wrapper.properties.insert("height", slintLength((baseRect.height() + border->size()) * verticalScale));
            element->properties.insert("x", slintLength(bw / 2.0));
            element->properties.insert("y", slintLength(bw / 2.0));
            break;
        }
        wrapper.properties.insert("border-width", slintLength(bw));
        wrapper.properties.insert("border-color", colorToSlint(border->color()));
        wrapper.properties.insert("background", "transparent");
        wrapper.children.append(*element);
        *element = wrapper;
    }

    return true;
}

QT_END_NAMESPACE
