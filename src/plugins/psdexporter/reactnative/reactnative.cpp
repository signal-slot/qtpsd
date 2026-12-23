// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdexporterplugin.h>
#include <QtPsdExporter/qpsdimagestore.h>
#include <QtPsdExporter/qpsdlayerbake.h>

#include <QtCore/QCborMap>
#include <QtCore/QDir>
#include <QtCore/QQueue>

#include <optional>

#include <QtGui/QBrush>
#include <QtGui/QPen>

#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdGui/QPsdBorder>

QT_BEGIN_NAMESPACE

// What React Native draws natively. Everything else falls back to a raster of
// the layer's region of the Photoshop-merged composite (QPsdLayerBake), the
// same way the Slint and LVGL exporters do: React Native has only Normal
// blending (no mixBlendMode on native platforms), no adjustment layers, no
// clipping masks and none of the layer effects in this exporter. Layer masks
// are applied to the exported layer PNGs (saveLayerImage), and vector masks
// of non-shape layers are left to the masks/shapes work, so both stay native.
// The feature-family work extends this as it makes features native.
static const QPsdLayerBake::Capabilities &reactNativeBakeCapabilities()
{
    static const QPsdLayerBake::Capabilities caps = [] {
        QPsdLayerBake::Capabilities c;
        c.layerMasks = true;
        c.vectorMasks = true;
        return c;
    }();
    return caps;
}

class QPsdExporterReactNativePlugin : public QPsdExporterPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdExporterFactoryInterface" FILE "reactnative.json")
public:
    int priority() const override { return 50; }
    QIcon icon() const override {
        return QIcon(":/reactnative/reactnative.png");
    }
    QString name() const override {
        return tr("&React Native");
    }
    ExportType exportType() const override { return QPsdExporterPlugin::Directory; }

    bool exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const override;

    struct StyleProperty {
        QString name;
        QVariant value;
    };

    struct Element {
        QString type;
        QString id;
        QVariantHash props;
        QList<StyleProperty> styles;
        QList<Element> children;
        QString textContent;
    };

private:
    using ImportData = QSet<QString>;
    struct Export {
        QString type;
        QString name;
        QVariant defaultValue;
    };
    using ExportData = QList<Export>;

    mutable bool needsSvg = false;

    static QString colorValue(const QColor &color);
    static QString imagePath(const QString &name);

    bool outputRect(const QRectF &rect, Element *element, bool skipEmpty = false) const;
    bool outputBase(const QModelIndex &index, Element *element, QRect rectBounds = {}) const;
    bool outputFolder(const QModelIndex &folderIndex, Element *element, ImportData *imports, ExportData *exports) const;
    bool outputText(const QModelIndex &textIndex, Element *element, ImportData *imports) const;
    bool outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports) const;
    bool outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const;
    QPsdLayerBake::Decision needsRasterFallback(const QModelIndex &index) const;
    bool outputRasterFallback(const QModelIndex &index, Element *element) const;
    QString outputPathData(const QPainterPath &path) const;

    bool traverseTree(const QModelIndex &index, Element *parent, ImportData *imports, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload = std::nullopt) const;
    bool saveTo(const QString &baseName, Element *element, const ImportData &imports, const ExportData &exports) const;
};

QString QPsdExporterReactNativePlugin::colorValue(const QColor &color)
{
    if (color.alpha() == 255) {
        return u"'%1'"_s.arg(color.name().toUpper());
    } else {
        return u"'rgba(%1, %2, %3, %4)'"_s.arg(color.red()).arg(color.green()).arg(color.blue()).arg(color.alphaF(), 0, 'f', 2);
    }
}

QString QPsdExporterReactNativePlugin::imagePath(const QString &name)
{
    return u"require('../assets/images/%1')"_s.arg(name);
}

bool QPsdExporterReactNativePlugin::outputRect(const QRectF &rect, Element *element, bool skipEmpty) const
{
    element->styles.append({"left"_L1, qRound(rect.x() * horizontalScale)});
    element->styles.append({"top"_L1, qRound(rect.y() * verticalScale)});
    if (rect.isEmpty() && skipEmpty)
        return true;
    element->styles.append({"width"_L1, qRound(rect.width() * horizontalScale)});
    element->styles.append({"height"_L1, qRound(rect.height() * verticalScale)});
    return true;
}

bool QPsdExporterReactNativePlugin::outputBase(const QModelIndex &index, Element *element, QRect rectBounds) const
{
    QRect rect = computeBaseRect(index, rectBounds);

    element->styles.append({"position"_L1, "'absolute'"_L1});
    outputRect(rect, element, true);

    if (auto opac = displayOpacity(model()->layerItem(index)))
        element->styles.append({"opacity"_L1, *opac});

    return true;
}

bool QPsdExporterReactNativePlugin::outputFolder(const QModelIndex &folderIndex, Element *element, ImportData *imports, ExportData *exports) const
{
    const auto *folder = dynamic_cast<const QPsdFolderLayerItem *>(model()->layerItem(folderIndex));
    element->type = "View"_L1;
    if (!outputBase(folderIndex, element))
        return false;

    if (folder->artboardRect().isValid() && folder->artboardBackground() != Qt::transparent) {
        element->styles.append({"backgroundColor"_L1, colorValue(folder->artboardBackground())});
    }

    for (int i = model()->rowCount(folderIndex) - 1; i >= 0; i--) {
        QModelIndex childIndex = model()->index(i, 0, folderIndex);
        if (!traverseTree(childIndex, element, imports, exports, std::nullopt))
            return false;
    }
    return true;
}

bool QPsdExporterReactNativePlugin::outputText(const QModelIndex &textIndex, Element *element, ImportData *imports) const
{
    Q_UNUSED(imports);
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));
    const auto runs = text->runs();

    if (runs.size() == 1) {
        const auto run = runs.first();
        element->type = "Text"_L1;
        QRect rect = computeTextBounds(text);
        if (!outputBase(textIndex, element, rect))
            return false;

        element->textContent = run.text.trimmed().replace("\n"_L1, "\\n"_L1);
        element->styles.append({"fontFamily"_L1, u"'%1'"_s.arg(run.font.family())});
        element->styles.append({"fontSize"_L1, qRound(run.font.pointSizeF() * fontScaleFactor)});
        element->styles.append({"color"_L1, colorValue(run.color)});

        if (run.font.bold() || run.fauxBold) {
            element->styles.append({"fontWeight"_L1, "'bold'"_L1});
        }
        if (run.font.italic() || run.fauxItalic) {
            element->styles.append({"fontStyle"_L1, "'italic'"_L1});
        }
        if (run.underline)
            element->styles.append({"textDecorationLine"_L1, "'underline'"_L1});
        if (run.strikethrough)
            element->styles.append({"textDecorationLine"_L1, "'line-through'"_L1});
        if (run.fontCaps == 2)
            element->styles.append({"textTransform"_L1, "'uppercase'"_L1});

        element->styles.append({"textAlign"_L1,
            horizontalAlignmentString(run.alignment, {"'left'"_L1, "'right'"_L1, "'center'"_L1, "'justify'"_L1})});
    } else {
        // Multiple runs - wrap in View with nested Text elements
        element->type = "View"_L1;
        QRect multiRect = computeTextBounds(text);
        if (!outputBase(textIndex, element, multiRect))
            return false;

        for (const auto &run : runs) {
            const auto texts = run.text.trimmed().split("\n"_L1);
            for (const auto &textLine : texts) {
                Element textElement;
                textElement.type = "Text"_L1;
                textElement.textContent = textLine;
                textElement.styles.append({"fontFamily"_L1, u"'%1'"_s.arg(run.font.family())});
                textElement.styles.append({"fontSize"_L1, qRound(run.font.pointSizeF() * fontScaleFactor)});
                textElement.styles.append({"color"_L1, colorValue(run.color)});
                if (run.font.bold() || run.fauxBold) {
                    textElement.styles.append({"fontWeight"_L1, "'bold'"_L1});
                }
                if (run.font.italic() || run.fauxItalic) {
                    textElement.styles.append({"fontStyle"_L1, "'italic'"_L1});
                }
                if (run.underline)
                    textElement.styles.append({"textDecorationLine"_L1, "'underline'"_L1});
                if (run.strikethrough)
                    textElement.styles.append({"textDecorationLine"_L1, "'line-through'"_L1});
                if (run.fontCaps == 2)
                    textElement.styles.append({"textTransform"_L1, "'uppercase'"_L1});
                element->children.append(textElement);
            }
        }
    }
    return true;
}

QString QPsdExporterReactNativePlugin::outputPathData(const QPainterPath &path) const
{
    QString d;
    const auto commands = pathToCommands(path, horizontalScale, verticalScale);
    for (const auto &cmd : commands) {
        switch (cmd.type) {
        case PathCommand::MoveTo:
            d += u"M %1 %2 "_s.arg(cmd.x).arg(cmd.y);
            break;
        case PathCommand::LineTo:
            d += u"L %1 %2 "_s.arg(cmd.x).arg(cmd.y);
            break;
        case PathCommand::CubicTo:
            d += u"C %1 %2 %3 %4 %5 %6 "_s.arg(cmd.c1x).arg(cmd.c1y).arg(cmd.c2x).arg(cmd.c2y).arg(cmd.x).arg(cmd.y);
            break;
        case PathCommand::Close:
            d += "Z"_L1;
            break;
        }
    }
    return d.trimmed();
}

bool QPsdExporterReactNativePlugin::outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports) const
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    const auto path = shape->pathInfo();

    // A React Native border and an SVG stroke here are one colour: a stroke
    // painted with a gradient, a texture or a pattern is only in the layer
    // raster Photoshop stored (fill and stroke together), so show that.
    const QPen pen = shape->pen();
    const bool hasStroke = pen.style() != Qt::NoPen;
    if (hasStroke
        && (pen.brush().gradient() || pen.brush().style() == Qt::TexturePattern
            || !shape->strokePatternId().isEmpty())
        && !shape->image().isNull()) {
        const QString name = saveLayerImage(static_cast<const QPsdAbstractLayerItem *>(shape));
        if (!name.isEmpty()) {
            element->type = "Image"_L1;
            if (!outputBase(shapeIndex, element))
                return false;
            element->props.insert("source"_L1, imagePath(name));
            element->props.insert("resizeMode"_L1, "'stretch'"_L1);
            return true;
        }
    }

    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::None: {
        element->type = "View"_L1;
        if (!outputBase(shapeIndex, element))
            return false;

        // Background color
        const QGradient *g = effectiveGradient(shape);
        if (g) {
            if (!g->stops().isEmpty()) {
                element->styles.append({"backgroundColor"_L1, colorValue(g->stops().first().second)});
            }
        } else {
            if (shape->brush() != Qt::NoBrush) {
                element->styles.append({"backgroundColor"_L1, colorValue(shape->brush().color())});
            }
        }
        break;
    }
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle: {
        element->type = "View"_L1;

        // A React Native border lies inside the View's box, so the box is
        // the shape's path rect grown by how far the stroke reaches out of
        // it: nothing (inside), half the width (center) or the width
        // (outside). Fractional positions keep the stroke on Photoshop's
        // pixels (a 3 px center stroke covers 28.5..31.5).
        const qreal strokeWidth = hasStroke ? qMax(qreal(1.0), pen.widthF()) : 0.0;
        qreal strokeOut = 0;
        if (hasStroke) {
            switch (shape->strokeAlignment()) {
            case QPsdShapeLayerItem::StrokeCenter: strokeOut = strokeWidth / 2; break;
            case QPsdShapeLayerItem::StrokeOutside: strokeOut = strokeWidth; break;
            case QPsdShapeLayerItem::StrokeInside: break;
            }
        }
        // path.rect is relative to the layer rect
        QRectF box = path.rect.isEmpty() ? QRectF(QPointF(), QSizeF(shape->rect().size())) : path.rect;
        box.translate(QPointF(shape->rect().topLeft()));
        box.adjust(-strokeOut, -strokeOut, strokeOut, strokeOut);
        // Parent-relative, as computeBaseRect() does for the layer rect
        if (shapeIndex.parent().isValid()) {
            if (const auto *parentItem = model()->layerItem(shapeIndex.parent()))
                box.translate(-QPointF(parentItem->rect().topLeft()));
        }
        const QRect alignedBox = hasStroke ? box.toAlignedRect() : QRect();
        if (!outputBase(shapeIndex, element, alignedBox))
            return false;
        // outputBase() works in whole pixels (and may move a merged layer);
        // keep its offset but give the exact box
        if (hasStroke) {
            const QPointF shift = QPointF(computeBaseRect(shapeIndex, alignedBox).topLeft() - alignedBox.topLeft());
            const QRectF exact = box.translated(shift);
            const auto px = [](qreal v) { return qRound(v * 100) / 100.0; };
            for (auto &style : element->styles) {
                if (style.name == "left"_L1)
                    style.value = px(exact.x() * horizontalScale);
                else if (style.name == "top"_L1)
                    style.value = px(exact.y() * verticalScale);
                else if (style.name == "width"_L1)
                    style.value = px(exact.width() * horizontalScale);
                else if (style.name == "height"_L1)
                    style.value = px(exact.height() * verticalScale);
            }
        }

        // Background color
        const QGradient *g = effectiveGradient(shape);
        if (g) {
            // React Native doesn't support gradients natively
            // Use first color as fallback
            if (!g->stops().isEmpty()) {
                element->styles.append({"backgroundColor"_L1, colorValue(g->stops().first().second)});
            }
        } else {
            if (shape->brush() != Qt::NoBrush) {
                element->styles.append({"backgroundColor"_L1, colorValue(shape->brush().color())});
            }
        }

        // Border
        if (hasStroke) {
            element->styles.append({"borderWidth"_L1, qRound(strokeWidth * unitScale * 100) / 100.0});
            element->styles.append({"borderColor"_L1, colorValue(pen.color())});
        }

        // Border radius: the outer edge of the box, so it grows with the
        // part of the stroke outside the path
        if (path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle) {
            if (hasStroke)
                element->styles.append({"borderRadius"_L1, qRound((path.radius + strokeOut) * unitScale * 100) / 100.0});
            else
                element->styles.append({"borderRadius"_L1, qRound(path.radius * unitScale)});
        }
        break;
    }
    case QPsdAbstractLayerItem::PathInfo::Path: {
        // Use react-native-svg for complex paths
        needsSvg = true;
        imports->insert("react-native-svg"_L1);

        element->type = "Svg"_L1;
        if (!outputBase(shapeIndex, element))
            return false;

        // Get bounding rect for SVG viewBox
        const QRectF bounds = path.path.boundingRect();
        element->props.insert("width"_L1, qRound(bounds.width() * horizontalScale));
        element->props.insert("height"_L1, qRound(bounds.height() * verticalScale));

        Element pathElement;
        pathElement.type = "Path"_L1;
        pathElement.props.insert("d"_L1, outputPathData(path.path));

        // Fill color
        const QGradient *g = effectiveGradient(shape);
        if (g) {
            if (!g->stops().isEmpty()) {
                pathElement.props.insert("fill"_L1, shape->brush().color().name().toUpper());
            }
        } else {
            if (shape->brush() != Qt::NoBrush) {
                pathElement.props.insert("fill"_L1, shape->brush().color().name().toUpper());
            } else {
                pathElement.props.insert("fill"_L1, "none"_L1);
            }
        }

        // Stroke. An SVG stroke is centred on the path. An outside stroke
        // under an opaque fill is the centred stroke of twice the width drawn
        // below the fill; other inside/outside strokes need a clip React
        // Native SVG here has not, so they are the layer raster Photoshop
        // stored (fill and stroke together).
        if (hasStroke) {
            const auto alignment = shape->strokeAlignment();
            const bool opaqueFill = !g && shape->brush().style() == Qt::SolidPattern
                && shape->brush().color().alpha() == 255;
            const bool strokeBelowFill = alignment == QPsdShapeLayerItem::StrokeOutside && opaqueFill;
            if (alignment != QPsdShapeLayerItem::StrokeCenter && !strokeBelowFill
                && !shape->image().isNull()) {
                const QString name = saveLayerImage(static_cast<const QPsdAbstractLayerItem *>(shape));
                if (!name.isEmpty()) {
                    *element = Element { "Image"_L1, element->id, {}, {}, {}, {} };
                    if (!outputBase(shapeIndex, element))
                        return false;
                    element->props.insert("source"_L1, imagePath(name));
                    element->props.insert("resizeMode"_L1, "'stretch'"_L1);
                    return true;
                }
            }

            // The stroke reaches out of the path bounds: the Svg covers the
            // layer rect, which Photoshop sizes to the painted pixels
            const QRect layerRect = computeBaseRect(shapeIndex, {});
            element->props.insert("width"_L1, qMax(element->props.value("width"_L1).toInt(), qRound(layerRect.width() * horizontalScale)));
            element->props.insert("height"_L1, qMax(element->props.value("height"_L1).toInt(), qRound(layerRect.height() * verticalScale)));

            const qreal width = qMax(qreal(1.0), pen.widthF()) * (strokeBelowFill ? 2 : 1);
            const auto num = [](qreal v) { return QString::number(qRound(v * 100) / 100.0); };
            Element strokeElement = pathElement;
            if (strokeBelowFill)
                strokeElement.props.insert("fill"_L1, "none"_L1);
            strokeElement.props.insert("stroke"_L1, pen.color().name().toUpper());
            if (pen.color().alpha() != 255)
                strokeElement.props.insert("strokeOpacity"_L1, num(pen.color().alphaF()));
            strokeElement.props.insert("strokeWidth"_L1, num(width * unitScale));
            switch (pen.capStyle()) {
            case Qt::RoundCap: strokeElement.props.insert("strokeLinecap"_L1, "round"_L1); break;
            case Qt::SquareCap: strokeElement.props.insert("strokeLinecap"_L1, "square"_L1); break;
            default: break;
            }
            switch (pen.joinStyle()) {
            case Qt::RoundJoin: strokeElement.props.insert("strokeLinejoin"_L1, "round"_L1); break;
            case Qt::BevelJoin: strokeElement.props.insert("strokeLinejoin"_L1, "bevel"_L1); break;
            default:
                if (!qFuzzyCompare(pen.miterLimit(), qreal(4))) // the SVG default
                    strokeElement.props.insert("strokeMiterlimit"_L1, num(pen.miterLimit()));
                break;
            }
            // Qt dashes and their offset are in units of the pen width
            if (pen.style() == Qt::CustomDashLine && !pen.dashPattern().isEmpty()) {
                QStringList dashes;
                for (const qreal d : pen.dashPattern())
                    dashes.append(num(d * pen.widthF() * unitScale));
                strokeElement.props.insert("strokeDasharray"_L1, dashes.join(u' '));
                if (!qFuzzyIsNull(pen.dashOffset()))
                    strokeElement.props.insert("strokeDashoffset"_L1, num(pen.dashOffset() * pen.widthF() * unitScale));
            }
            element->children.append(strokeElement);
            if (strokeBelowFill)
                element->children.append(pathElement);
        } else {
            element->children.append(pathElement);
        }
        break;
    }
    default:
        break;
    }

    return true;
}

bool QPsdExporterReactNativePlugin::outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const
{
    Q_UNUSED(imports);
    const auto *image = dynamic_cast<const QPsdImageLayerItem *>(model()->layerItem(imageIndex));

    QString name = saveLayerImage(image);
    // An empty layer has no image to show (an empty require() breaks the bundle)
    if (name.isEmpty())
        return true;

    element->type = "Image"_L1;
    if (!outputBase(imageIndex, element))
        return false;
    element->props.insert("source"_L1, imagePath(name));
    element->props.insert("resizeMode"_L1, "'contain'"_L1);

    const auto *border = image->border();
    if (border && border->isEnable()) {
        element->styles.append({"borderWidth"_L1, qRound(border->size() * unitScale)});
        element->styles.append({"borderColor"_L1, colorValue(border->color())});
    }

    return true;
}

// Should the layer at index be drawn as a raster of the merged composite
// instead of native elements, and why. The single place that decides it;
// the feature-family work narrows it as React Native output gets native
// support (through reactNativeBakeCapabilities()).
QPsdLayerBake::Decision QPsdExporterReactNativePlugin::needsRasterFallback(const QModelIndex &index) const
{
    return QPsdLayerBake::decide(model(), index, reactNativeBakeCapabilities());
}

// Emit an <Image> of the layer's region of the Photoshop-merged composite
// (assets/images/<name>_baked.png) with opacity 1 and without masks or
// effects (they are part of the composite). A baked folder becomes that
// single Image and its subtree is not emitted. An adjustment layer's region
// covers what lies below it (up to the nearest isolated group), which stays
// native underneath. Returns false, leaving element untouched, when there is
// nothing to bake (no merged image of canvas size, or no coverage).
bool QPsdExporterReactNativePlugin::outputRasterFallback(const QModelIndex &index, Element *element) const
{
    const auto *item = model()->layerItem(index);
    if (!item)
        return false;
    const auto result = QPsdLayerBake::bake(model(), index, reactNativeBakeCapabilities());
    if (result.isNull())
        return false;

    const QSize scaledSize(qMax(1, qRound(result.rect.width() * horizontalScale)),
                           qMax(1, qRound(result.rect.height() * verticalScale)));
    const QString name = QPsdLayerBake::save(imageStore, item->name(), result, item->id(), scaledSize);
    if (name.isEmpty())
        return false;

    // Parent-relative position, the same convention as computeBaseRect()
    QRect rect = result.rect;
    if (index.parent().isValid()) {
        if (const auto *parentItem = model()->layerItem(index.parent()))
            rect.translate(-parentItem->rect().topLeft());
    }

    Element image;
    image.type = "Image"_L1;
    image.id = element->id;
    image.styles.append({"position"_L1, "'absolute'"_L1});
    outputRect(rect, &image);
    image.props.insert("source"_L1, imagePath(name));
    image.props.insert("resizeMode"_L1, "'stretch'"_L1);
    *element = image;
    return true;
}

bool QPsdExporterReactNativePlugin::traverseTree(const QModelIndex &index, Element *parent, ImportData *imports, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload) const
{
    const auto *item = model()->layerItem(index);
    const auto hint = model()->layerHint(index);
    const auto id = toLowerCamelCase(hint.id);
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

        // Layers React Native cannot express are drawn from the merged
        // composite; the layer keeps its own element at its own z-position
        const bool fallback = needsRasterFallback(index).bake && outputRasterFallback(index, &element);
        if (!fallback) switch (item->type()) {
        case QPsdAbstractLayerItem::Folder:
            outputFolder(index, &element, imports, exports);
            break;
        case QPsdAbstractLayerItem::Text:
            outputText(index, &element, imports);
            break;
        case QPsdAbstractLayerItem::Shape:
            outputShape(index, &element, imports);
            break;
        case QPsdAbstractLayerItem::Image:
            outputImage(index, &element, imports);
            break;
        default:
            break;
        }

        // Nothing React Native can show (an adjustment layer without a bake,
        // an empty layer): emitting it would give an invalid "< />"
        if (element.type.isEmpty())
            return true;

        if (!id.isEmpty() && hint.interactive) {
            Element touchable;
            touchable.type = "TouchableOpacity"_L1;
            touchable.id = id;
            imports->insert("react-native"_L1);

            // Copy position styles to touchable
            for (const auto &style : element.styles) {
                if (style.name == "position"_L1 || style.name == "left"_L1 ||
                    style.name == "top"_L1 || style.name == "width"_L1 ||
                    style.name == "height"_L1) {
                    touchable.styles.append(style);
                }
            }

            // Remove position styles from inner element
            QList<StyleProperty> innerStyles;
            for (const auto &style : element.styles) {
                if (style.name != "position"_L1 && style.name != "left"_L1 &&
                    style.name != "top"_L1) {
                    innerStyles.append(style);
                }
            }
            element.styles = innerStyles;
            element.id.clear();

            touchable.children.append(element);

            exports->append({"() => void"_L1, u"on%1Press"_s.arg(toUpperCamelCase(hint.id)), QVariant()});
            parent->children.append(touchable);
        } else {
            parent->children.append(element);
        }
        break;
    }
    case QPsdExporterTreeItemModel::ExportHint::Native: {
        Element element;
        element.id = id;

        switch (hint.baseElement) {
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
            element.type = "View"_L1;
            outputBase(index, &element);
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted:
            element.type = "TouchableOpacity"_L1;
            outputBase(index, &element);
            exports->append({"() => void"_L1, u"on%1Press"_s.arg(toUpperCamelCase(hint.id)), QVariant()});

            if (indexMergeMap.contains(index)) {
                const auto &mergedLayers = indexMergeMap.values(index);
                for (const auto &mergedIndex : mergedLayers) {
                    const auto *i = model()->layerItem(mergedIndex);
                    switch (i->type()) {
                    case QPsdAbstractLayerItem::Text: {
                        Element textElem;
                        outputText(mergedIndex, &textElem, imports);
                        element.children.append(textElem);
                        break;
                    }
                    case QPsdAbstractLayerItem::Image: {
                        Element imageElem;
                        outputImage(mergedIndex, &imageElem, imports);
                        if (!imageElem.type.isEmpty())
                            element.children.append(imageElem);
                        break;
                    }
                    case QPsdAbstractLayerItem::Shape: {
                        Element shapeElem;
                        outputShape(mergedIndex, &shapeElem, imports);
                        element.children.append(shapeElem);
                        break;
                    }
                    default:
                        qWarning() << i->type() << "is not supported in button";
                    }
                }
            }
            break;
        }

        parent->children.append(element);
        break;
    }
    case QPsdExporterTreeItemModel::ExportHint::Component: {
        ImportData i;
        ExportData x;

        Element component;

        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder:
            outputFolder(index, &component, &i, &x);
            break;
        case QPsdAbstractLayerItem::Text:
            outputText(index, &component, &i);
            break;
        case QPsdAbstractLayerItem::Shape:
            outputShape(index, &component, &i);
            break;
        case QPsdAbstractLayerItem::Image:
            outputImage(index, &component, &i);
            break;
        default:
            break;
        }

        // Handle base element wrapping
        switch (hint.baseElement) {
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted: {
            Element wrapper;
            wrapper.type = "TouchableOpacity"_L1;
            wrapper.children.append(component);
            component = wrapper;
            x.append({"() => void"_L1, "onPress"_L1, QVariant()});
            break;
        }
        default:
            break;
        }

        saveTo(hint.componentName, &component, i, x);

        // Add import for custom component
        imports->insert(u"./%1"_s.arg(hint.componentName));

        Element element;
        element.type = hint.componentName;
        element.id = id;
        outputBase(index, &element);

        // Forward exports
        for (const auto &exp : x) {
            Export forwarded;
            forwarded.type = exp.type;
            forwarded.name = u"%1%2"_s.arg(id.isEmpty() ? hint.componentName : id, toUpperCamelCase(exp.name));
            forwarded.defaultValue = exp.defaultValue;
            exports->append(forwarded);
        }

        parent->children.append(element);
        break;
    }
    case QPsdExporterTreeItemModel::ExportHint::Merged:
    case QPsdExporterTreeItemModel::ExportHint::Skip:
        return true;
    }

    return true;
}

bool QPsdExporterReactNativePlugin::saveTo(const QString &baseName, Element *element, const ImportData &imports, const ExportData &exports) const
{
    QFile file(dir.absoluteFilePath(u"components/%1.tsx"_s.arg(baseName)));
    QDir().mkpath(dir.absoluteFilePath("components"_L1));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QTextStream out(&file);

    // License header
    writeLicenseHeader(out);

    // Imports
    out << "import React from 'react';\n";

    // Collect React Native imports
    QStringList rnImports = {"View"_L1, "StyleSheet"_L1};
    std::function<void(const Element *)> collectImports;
    collectImports = [&](const Element *elem) {
        if (elem->type == "Text"_L1 && !rnImports.contains("Text"_L1)) {
            rnImports.append("Text"_L1);
        } else if (elem->type == "Image"_L1 && !rnImports.contains("Image"_L1)) {
            rnImports.append("Image"_L1);
        } else if (elem->type == "TouchableOpacity"_L1 && !rnImports.contains("TouchableOpacity"_L1)) {
            rnImports.append("TouchableOpacity"_L1);
        }
        for (const auto &child : elem->children) {
            collectImports(&child);
        }
    };
    collectImports(element);
    out << "import { " << rnImports.join(", "_L1) << " } from 'react-native';\n";

    // SVG imports if needed
    if (imports.contains("react-native-svg"_L1)) {
        QStringList svgNamedImports;
        std::function<void(const Element *)> collectSvgImports;
        collectSvgImports = [&](const Element *elem) {
            if (elem->type == "Path"_L1 && !svgNamedImports.contains("Path"_L1)) {
                svgNamedImports.append("Path"_L1);
            } else if (elem->type == "Rect"_L1 && !svgNamedImports.contains("Rect"_L1)) {
                svgNamedImports.append("Rect"_L1);
            } else if (elem->type == "Circle"_L1 && !svgNamedImports.contains("Circle"_L1)) {
                svgNamedImports.append("Circle"_L1);
            }
            for (const auto &child : elem->children) {
                collectSvgImports(&child);
            }
        };
        collectSvgImports(element);
        if (svgNamedImports.isEmpty()) {
            out << "import Svg from 'react-native-svg';\n";
        } else {
            out << "import Svg, { " << svgNamedImports.join(", "_L1) << " } from 'react-native-svg';\n";
        }
    }

    // Custom component imports
    for (const auto &import : imports) {
        if (import.startsWith("./"_L1)) {
            out << "import " << import.mid(2) << " from '" << import << "';\n";
        }
    }

    out << "\n";

    // Remove duplicate exports
    ExportData uniqueExports;
    QSet<QString> seenNames;
    for (const auto &exp : exports) {
        if (!seenNames.contains(exp.name)) {
            seenNames.insert(exp.name);
            uniqueExports.append(exp);
        }
    }

    // Props interface
    if (!uniqueExports.isEmpty()) {
        out << "interface " << baseName << "Props {\n";
        for (const auto &exp : uniqueExports) {
            out << "  " << exp.name << "?: " << exp.type << ";\n";
        }
        out << "}\n\n";
    }

    // Component
    if (uniqueExports.isEmpty()) {
        out << "const " << baseName << ": React.FC = () => {\n";
    } else {
        out << "const " << baseName << ": React.FC<" << baseName << "Props> = ({\n";
        for (const auto &exp : uniqueExports) {
            out << "  " << exp.name << ",\n";
        }
        out << "}) => {\n";
    }

    out << "  return (\n";

    // Collect all styles
    QHash<QString, QList<StyleProperty>> styleMap;
    int styleCounter = 0;

    std::function<QString(Element *, int)> renderElement;
    renderElement = [&](Element *elem, int indent) -> QString {
        QString result;
        QString indentStr = QString(indent * 2, ' ');

        // Generate style name
        QString styleName;
        if (!elem->id.isEmpty()) {
            styleName = elem->id;
        } else {
            styleName = u"style%1"_s.arg(styleCounter++);
        }

        // Store styles
        if (!elem->styles.isEmpty()) {
            styleMap.insert(styleName, elem->styles);
        }

        // Render element
        if (elem->type == "Text"_L1) {
            result += indentStr + "<Text";
            if (!elem->styles.isEmpty()) {
                result += u" style={styles.%1}"_s.arg(styleName);
            }
            result += ">";
            result += elem->textContent;
            result += "</Text>\n";
        } else if (elem->type == "Image"_L1) {
            result += indentStr + "<Image\n";
            if (elem->props.contains("source"_L1)) {
                result += indentStr + "  source={" + elem->props.value("source"_L1).toString() + "}\n";
            }
            if (!elem->styles.isEmpty()) {
                result += indentStr + u"  style={styles.%1}\n"_s.arg(styleName);
            }
            if (elem->props.contains("resizeMode"_L1)) {
                result += indentStr + "  resizeMode=" + elem->props.value("resizeMode"_L1).toString() + "\n";
            }
            result += indentStr + "/>\n";
        } else if (elem->type == "Svg"_L1) {
            result += indentStr + "<Svg";
            if (elem->props.contains("width"_L1)) {
                result += u" width={%1}"_s.arg(elem->props.value("width"_L1).toInt());
            }
            if (elem->props.contains("height"_L1)) {
                result += u" height={%1}"_s.arg(elem->props.value("height"_L1).toInt());
            }
            if (!elem->styles.isEmpty()) {
                result += u" style={styles.%1}"_s.arg(styleName);
            }
            result += ">\n";
            for (auto &child : elem->children) {
                result += renderElement(&child, indent + 1);
            }
            result += indentStr + "</Svg>\n";
        } else if (elem->type == "Path"_L1) {
            result += indentStr + "<Path\n";
            if (elem->props.contains("d"_L1)) {
                result += indentStr + "  d=\"" + elem->props.value("d"_L1).toString() + "\"\n";
            }
            if (elem->props.contains("fill"_L1)) {
                result += indentStr + "  fill=\"" + elem->props.value("fill"_L1).toString() + "\"\n";
            }
            if (elem->props.contains("stroke"_L1)) {
                result += indentStr + "  stroke=\"" + elem->props.value("stroke"_L1).toString() + "\"\n";
            }
            if (elem->props.contains("strokeWidth"_L1)) {
                result += indentStr + u"  strokeWidth={%1}\n"_s.arg(elem->props.value("strokeWidth"_L1).toString());
            }
            for (const auto name : { "strokeOpacity"_L1, "strokeMiterlimit"_L1, "strokeDashoffset"_L1 }) {
                if (elem->props.contains(name))
                    result += indentStr + u"  %1={%2}\n"_s.arg(name, elem->props.value(name).toString());
            }
            for (const auto name : { "strokeLinecap"_L1, "strokeLinejoin"_L1, "strokeDasharray"_L1 }) {
                if (elem->props.contains(name))
                    result += indentStr + u"  %1=\"%2\"\n"_s.arg(name, elem->props.value(name).toString());
            }
            result += indentStr + "/>\n";
        } else if (elem->type == "TouchableOpacity"_L1) {
            result += indentStr + "<TouchableOpacity";
            if (!elem->styles.isEmpty()) {
                result += u" style={styles.%1}"_s.arg(styleName);
            }
            if (!elem->id.isEmpty()) {
                result += u" onPress={on%1Press}"_s.arg(toUpperCamelCase(elem->id));
            }
            result += ">\n";
            for (auto &child : elem->children) {
                result += renderElement(&child, indent + 1);
            }
            result += indentStr + "</TouchableOpacity>\n";
        } else {
            // View or other elements
            result += indentStr + "<" + elem->type;
            if (!elem->styles.isEmpty()) {
                result += u" style={styles.%1}"_s.arg(styleName);
            }
            if (elem->children.isEmpty() && elem->textContent.isEmpty()) {
                result += " />\n";
            } else {
                result += ">\n";
                for (auto &child : elem->children) {
                    result += renderElement(&child, indent + 1);
                }
                result += indentStr + "</" + elem->type + ">\n";
            }
        }

        return result;
    };

    out << renderElement(element, 2);

    out << "  );\n";
    out << "};\n\n";

    // StyleSheet
    out << "const styles = StyleSheet.create({\n";
    auto styleKeys = styleMap.keys();
    std::sort(styleKeys.begin(), styleKeys.end());
    for (const auto &key : styleKeys) {
        out << "  " << key << ": {\n";
        const auto &props = styleMap.value(key);
        for (const auto &prop : props) {
            QString valueStr;
            switch (prop.value.typeId()) {
            case QMetaType::QString:
                valueStr = prop.value.toString();
                break;
            case QMetaType::Int:
                valueStr = QString::number(prop.value.toInt());
                break;
            case QMetaType::Double:
                valueStr = QString::number(prop.value.toDouble());
                break;
            default:
                valueStr = prop.value.toString();
            }
            out << "    " << prop.name << ": " << valueStr << ",\n";
        }
        out << "  },\n";
    }
    out << "});\n\n";

    out << "export default " << baseName << ";\n";

    return true;
}

bool QPsdExporterReactNativePlugin::exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const
{
    if (!initializeExport(model, to, config, "assets/images"_L1)) {
        return false;
    }
    needsSvg = false;

    // Create directories
    QDir().mkpath(dir.absoluteFilePath("assets/images"_L1));
    QDir().mkpath(dir.absoluteFilePath("components"_L1));

    ImportData imports;
    ExportData exports;

    Element root;
    root.type = "View"_L1;
    root.id = "root"_L1;
    root.styles.append({"flex"_L1, 1});
    root.styles.append({"width"_L1, qRound(canvasSize().width() * horizontalScale)});
    root.styles.append({"height"_L1, qRound(canvasSize().height() * verticalScale)});
    root.styles.append({"backgroundColor"_L1, "'#FFFFFF'"_L1});

    for (int i = model->rowCount(QModelIndex {}) - 1; i >= 0; i--) {
        QModelIndex childIndex = model->index(i, 0, QModelIndex {});
        if (!traverseTree(childIndex, &root, &imports, &exports, std::nullopt))
            return false;
    }

    // Flattened PSD fallback: if no layers were produced, use the merged image
    if (root.children.isEmpty()) {
        const QImage merged = model->guiLayerTreeItemModel()->mergedImage();
        if (!merged.isNull()) {
            const QString name = imageStore.save("merged.png"_L1, merged, "PNG");
            if (!name.isEmpty()) {
                Element image;
                image.type = "Image"_L1;
                image.styles.append({"position"_L1, "'absolute'"_L1});
                outputRect(QRect { QPoint { 0, 0 }, canvasSize() }, &image);
                image.props.insert("source"_L1, imagePath(name));
                image.props.insert("resizeMode"_L1, "'stretch'"_L1);
                root.children.append(image);
            }
        }
    }

    return saveTo("MainScreen", &root, imports, exports);
}

QT_END_NAMESPACE

#include "reactnative.moc"
