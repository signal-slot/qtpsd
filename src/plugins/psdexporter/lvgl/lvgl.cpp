// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdexporterplugin.h>
#include <QtPsdExporter/qpsdimagestore.h>
#include <QtPsdExporter/qpsdlayerbake.h>

#include "lvglgradientstops.h"

#include <QtCore/QCborMap>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QTextStream>
#include <QtCore/QtMath>

#include <array>
#include <optional>
#include <QtGui/QBrush>
#include <QtGui/QConicalGradient>
#include <QtGui/QFontMetrics>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>
#include <QtGui/QRadialGradient>

#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdGui/QPsdBorder>

QT_BEGIN_NAMESPACE

// What LVGL draws natively. Everything else is baked per layer from the
// Photoshop-merged composite (QPsdLayerBake): LVGL blends with Multiply,
// Additive (Linear Dodge), Subtractive and Difference only, and has no
// adjustment layers, no clipping and no isolated group blending. Of the layer
// effects only the color overlay (Normal blending, bakeColorOverlay) and the
// gradient overlay (applyGradient in saveLayerImage) are applied to the layer
// image. Drop and inner shadows, glows, bevel and emboss, satin, pattern
// overlays and strokes are not drawn (wrapBorder only frames the layer's
// bounding box), so layers with them are baked. Layer masks are applied to
// the exported layer images.
static const QPsdLayerBake::Capabilities &lvglBakeCapabilities()
{
    static const QPsdLayerBake::Capabilities caps = [] {
        using Caps = QPsdLayerBake::Capabilities;
        Caps c;
        c.blendModes = { QPsdBlend::Mode::Multiply, QPsdBlend::Mode::LinearDodge,
                         QPsdBlend::Mode::Subtract, QPsdBlend::Mode::Difference };
        c.layerMasks = true;
        c.effects = Caps::ColorOverlay | Caps::GradientOverlay;
        return c;
    }();
    return caps;
}

// Generates plain C code against the MIT-licensed LVGL C API.
// The LVGL XML format is intentionally not used: since LVGL 9.5 the XML
// engine is a commercial component and the XML specification's license
// prohibits third-party tools from writing it.
class QPsdExporterLvglPlugin : public QPsdExporterPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdExporterFactoryInterface" FILE "lvgl.json")
public:
    int priority() const override { return 50; }
    QIcon icon() const override {
        return QIcon(":/lvgl/lvgl.png");
    }
    QString name() const override {
        return tr("&LVGL");
    }
    ExportType exportType() const override { return QPsdExporterPlugin::Directory; }

    bool exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const override;

private:
    struct Element {
        QString type;
        QString id;
        QMap<QString, QString> attributes;
        QList<Element> children;
    };

    mutable QList<QPair<QString, QString>> exportedImages; // name, filename

    using GradientStop = LvglGradientStop;
    struct GradientDef {
        QString name;
        enum Type { Linear, Radial, Conical } type = Linear;
        // Linear: (p1x,p1y)-(p2x,p2y) start/end points
        // Radial: (p1x,p1y) center, (p2x,p2y) point on the end circle
        // Conical: (p1x,p1y) center, p2x start angle, p2y end angle (degrees)
        int p1x = 0, p1y = 0, p2x = 0, p2y = 0;
        QList<GradientStop> stops;
    };
    mutable QList<GradientDef> exportedGradients;
    mutable int gradientCounter = 0;

    using ExportData = QList<QPair<QString, QString>>; // id, type for API props

    bool traverseTree(const QModelIndex &index, Element *parent, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload = std::nullopt) const;

    bool outputRect(const QRect &rect, Element *element) const;
    bool outputBase(const QModelIndex &index, Element *element, QRect rectBounds = {}) const;
    bool outputFolder(const QModelIndex &folderIndex, Element *element, ExportData *exports) const;
    void outputGroup(const QModelIndex &folderIndex, const QPsdExporterTreeItemModel::ExportHint &hint,
                     Element *element, ExportData *exports, QRect *groupRect = nullptr) const;
    bool outputText(const QModelIndex &textIndex, Element *element) const;
    bool outputShape(const QModelIndex &shapeIndex, Element *element) const;
    bool outputImage(const QModelIndex &imageIndex, Element *element) const;
    bool outputShapeImage(const QPsdShapeLayerItem *shape, const QModelIndex &index, Element *element) const;
    bool outputSoftVectorMask(const QModelIndex &index, Element *element) const;
    bool outputBaked(const QModelIndex &index, Element *element) const;
    void bakeColorOverlay(const QPsdAbstractLayerItem *item, const QString &name) const;
    void matchTextGamma(const QModelIndex &textIndex, const QString &name) const;
    void wrapBorder(const QPsdBorder *border, Element *element) const;

    QString generateGradientName(const QString &layerName) const;
    GradientDef makeGradientDef(const QString &name, const QGradient *gradient) const;

    // Photoshop blend modes LVGL can express natively
    static QString lvglBlendMode(QPsdBlend::Mode mode) {
        switch (mode) {
        case QPsdBlend::Mode::Multiply: return "LV_BLEND_MODE_MULTIPLY"_L1;
        case QPsdBlend::Mode::LinearDodge: return "LV_BLEND_MODE_ADDITIVE"_L1;
        case QPsdBlend::Mode::Subtract: return "LV_BLEND_MODE_SUBTRACTIVE"_L1;
        case QPsdBlend::Mode::Difference: return "LV_BLEND_MODE_DIFFERENCE"_L1;
        default: return QString();
        }
    }
    static QList<QPsdBlend::Mode> nativeBlendModes() {
        return { QPsdBlend::Mode::Multiply, QPsdBlend::Mode::LinearDodge,
                 QPsdBlend::Mode::Subtract, QPsdBlend::Mode::Difference };
    }

    bool saveHeader(const QString &baseName, const ExportData &exports) const;
    bool saveSource(const QString &baseName, const Element &root, const ExportData &exports, const QSize &targetSize) const;

    static QString escapeCString(const QString &text);
    static QString fontExpression(const QString &fontValue);
    // Built-in Montserrat fonts: even sizes 8..48 (tools/lvgl_capture/lv_conf.h)
    static constexpr int maxMontserratSize = 48;
    static int montserratSize(int pixelSize) { return qMax(8, (pixelSize + 1) / 2 * 2); }
    struct FontMetrics {
        int lineHeight; // lv_font_t::line_height
        int baseLine;   // lv_font_t::base_line, measured from the line's bottom
    };
    static FontMetrics montserratMetrics(int size);
    QString imageSourcePath(const QString &imageName) const;
    void emitGradient(QTextStream &out, const GradientDef &grad) const;
    void emitElement(QTextStream &out, const Element &element, const QString &parentVar,
                     int indent, int *counter, const QSet<QString> &exportIds) const;
};

bool QPsdExporterLvglPlugin::exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const
{
    if (!initializeExport(model, to, config)) {
        return false;
    }
    exportedImages.clear();
    exportedGradients.clear();
    gradientCounter = 0;
    const QSize targetSize = config.targetSize.isEmpty() ? canvasSize() : config.targetSize;

    ExportData exports;

    Element view;
    view.type = "view";
    outputRect(QRect(QPoint(0, 0), targetSize), &view);
    view.attributes.insert("style_pad_all", "0");
    view.attributes.insert("scrollbar_mode", "off");

    for (int i = model->rowCount(QModelIndex {}) - 1; i >= 0; i--) {
        QModelIndex childIndex = model->index(i, 0, QModelIndex {});
        if (!traverseTree(childIndex, &view, &exports, std::nullopt))
            return false;
    }

    // Flattened PSD fallback: if no layers were produced, use the merged image
    if (view.children.isEmpty()) {
        const QImage merged = model->guiLayerTreeItemModel()->mergedImage();
        if (!merged.isNull()) {
            imageStore = QPsdImageStore(dir, "images"_L1);
            const QString name = imageStore.save("merged.png"_L1, merged, "PNG");
            QFileInfo fi(name);
            QString imageName = fi.completeBaseName();
            exportedImages.append(qMakePair(imageName, name));
            Element img;
            img.type = "lv_image";
            outputRect(QRect { QPoint { 0, 0 }, canvasSize() }, &img);
            img.attributes.insert("src", imageName);
            view.children.append(img);
        }
    }

    // LVGL's PNG decoder corrupts its heap on 16-bit-per-channel PNGs
    {
        const QDir imageDir(dir.absoluteFilePath("images"_L1));
        const auto pngs = imageDir.entryInfoList({ "*.png"_L1 }, QDir::Files);
        for (const QFileInfo &fi : pngs) {
            QFile f(fi.absoluteFilePath());
            if (!f.open(QIODevice::ReadOnly))
                continue;
            const QByteArray head = f.read(26); // IHDR bit depth is byte 24
            f.close();
            if (head.size() < 25 || static_cast<quint8>(head.at(24)) == 8)
                continue;
            QImage img(fi.absoluteFilePath());
            if (img.isNull())
                continue;
            img = img.convertToFormat(QImage::Format_ARGB32);
            img.save(fi.absoluteFilePath(), "PNG");
        }
    }

    const QString baseName = "main_screen"_L1;
    if (!saveHeader(baseName, exports))
        return false;

    if (!saveSource(baseName, view, exports, targetSize))
        return false;

    return true;
}

bool QPsdExporterLvglPlugin::outputBase(const QModelIndex &index, Element *element, QRect rectBounds) const
{
    const QPsdAbstractLayerItem *item = model()->layerItem(index);
    QRect rect;
    if (rectBounds.isEmpty()) {
        rect = item->rect();
    } else {
        rect = rectBounds;
    }

    // Fill opacity is baked into the layer image when effects are present,
    // so only the opacity that remains to be applied at display time is set.
    if (const auto opac = displayOpacity(item))
        element->attributes.insert("style_opa", QString::number(qRound(*opac * 255)));

    outputRect(rect, element);
    return true;
}

bool QPsdExporterLvglPlugin::outputRect(const QRect &rect, Element *element) const
{
    element->attributes.insert("x", QString::number(rect.x()));
    element->attributes.insert("y", QString::number(rect.y()));
    element->attributes.insert("width", QString::number(rect.width()));
    element->attributes.insert("height", QString::number(rect.height()));
    return true;
}

bool QPsdExporterLvglPlugin::outputFolder(const QModelIndex &folderIndex, Element *element, ExportData *exports) const
{
    const auto *folder = dynamic_cast<const QPsdFolderLayerItem *>(model()->layerItem(folderIndex));
    // Only set type and base attributes if this is a new element (not the root view)
    if (element->type.isEmpty()) {
        element->type = "lv_obj";
        if (!outputBase(folderIndex, element))
            return false;
    }

    if (folder->artboardRect().isValid() && folder->artboardBackground() != Qt::transparent) {
        Element artboard;
        artboard.type = "lv_obj";
        QRect bgRect(QPoint(0, 0), folder->artboardRect().size());
        outputRect(bgRect, &artboard);
        QColor color = folder->artboardBackground();
        artboard.attributes.insert("style_bg_color", u"0x%1"_s.arg(color.rgb() & 0xFFFFFF, 6, 16, QChar('0')));
        artboard.attributes.insert("style_bg_opa", "255");
        element->children.append(artboard);
    }

    for (int i = model()->rowCount(folderIndex) - 1; i >= 0; i--) {
        QModelIndex childIndex = model()->index(i, 0, folderIndex);
        if (!traverseTree(childIndex, element, exports, std::nullopt))
            return false;
    }
    return true;
}

// A group's opacity and visibility belong to the group as a whole. LVGL's
// style_opa only scales the opacity each child is drawn with, so overlapping
// children of a partially transparent group blend twice; style_opa_layered
// instead renders the group into a layer of its own and composites that once.
// Every folder therefore goes through this container, whatever kind of group
// it is (plain, id-bearing, Native or Component).
void QPsdExporterLvglPlugin::outputGroup(const QModelIndex &folderIndex,
                                         const QPsdExporterTreeItemModel::ExportHint &hint,
                                         Element *element, ExportData *exports, QRect *groupRect) const
{
    const auto *item = model()->layerItem(folderIndex);
    element->type = "lv_obj";
    if (!outputBase(folderIndex, element))
        return;

    // Children keep their canvas coordinates and LVGL clips them to the
    // container, so a group without a rect of its own has to span the canvas.
    const QRect rect = item->rect().isEmpty() ? QRect(QPoint(0, 0), canvasSize()) : item->rect();
    outputRect(rect, element);
    if (groupRect)
        *groupRect = rect;

    // Strip the widget decoration LVGL's theme adds: this is a plain group
    element->attributes.insert("style_bg_opa", "0");
    element->attributes.insert("style_border_width", "0");
    element->attributes.insert("style_pad_all", "0");
    element->attributes.insert("style_radius", "0");
    element->attributes.insert("scrollbar_mode", "off");

    // outputBase put the group opacity into style_opa, which does not apply
    // to the group as a whole; move it to style_opa_layered
    element->attributes.remove("style_opa");
    if (const auto opac = displayOpacity(item))
        element->attributes.insert("style_opa_layered", QString::number(qRound(*opac * 255)));

    if (!hint.visible || !item->isVisible())
        element->attributes.insert("hidden", "true");

    outputFolder(folderIndex, element, exports);
}

bool QPsdExporterLvglPlugin::traverseTree(const QModelIndex &index, Element *parent, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload) const
{
    const QPsdAbstractLayerItem *item = model()->layerItem(index);
    const auto hint = model()->layerHint(index);
    const auto id = toSnakeCase(hint.id);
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
        outputBase(index, &element);
        QRect groupRect;
        // Layers LVGL cannot express are baked from the merged composite;
        // the layer keeps its own object at its own z-position
        const bool baked = outputBaked(index, &element);
        if (!baked) switch (item->type()) {
        case QPsdAbstractLayerItem::Folder: {
            // A group needs a container of its own as soon as its opacity,
            // its visibility or an id has to reach the generated code
            if (!id.isEmpty() || displayOpacity(item).has_value() || !hint.visible || !item->isVisible()) {
                outputGroup(index, hint, &element, exports, &groupRect);
            } else {
                outputFolder(index, parent, exports);
                return true;
            }
            break; }
        case QPsdAbstractLayerItem::Text: {
            outputText(index, &element);
            break; }
        case QPsdAbstractLayerItem::Shape: {
            if (!outputSoftVectorMask(index, &element))
                outputShape(index, &element);
            break; }
        case QPsdAbstractLayerItem::Image: {
            if (!outputSoftVectorMask(index, &element))
                outputImage(index, &element);
            break; }
        default:
            break;
        }

        if (element.type.isEmpty())
            return true;

        if (!hint.visible || !item->isVisible())
            element.attributes.insert("hidden", "true");

        const QString lvBlend = baked ? QString() : lvglBlendMode(item->record().blendMode());
        if (!lvBlend.isEmpty())
            element.attributes.insert("blend_mode", lvBlend);

        if (!id.isEmpty()) {
            if (hint.interactive) {
                Element touchArea;
                touchArea.type = "lv_button";
                touchArea.id = element.id;
                if (groupRect.isValid()) {
                    // The button covers exactly what the group container
                    // covers. The group's opacity stays on the container, so
                    // it is not repeated here as a per-child style_opa.
                    outputRect(groupRect, &touchArea);
                } else {
                    outputBase(index, &touchArea);
                }
                // Remove default button styling
                touchArea.attributes.insert("style_bg_opa", "0");
                touchArea.attributes.insert("style_border_width", "0");
                touchArea.attributes.insert("style_shadow_width", "0");
                touchArea.attributes.insert("style_pad_all", "0"); // Important: no padding to avoid child clipping
                if (baked) {
                    // The baked raster has its own rect and is drawn as it is
                    touchArea.attributes.remove("style_opa");
                    for (const char *key : { "x", "y", "width", "height" })
                        touchArea.attributes.insert(QString::fromLatin1(key), element.attributes.value(QString::fromLatin1(key)));
                }
                if (!hint.visible || !item->isVisible())
                    touchArea.attributes.insert("hidden", "true");
                element.id = QString();
                // Child position should be relative to parent (0,0)
                element.attributes.insert("x", "0");
                element.attributes.insert("y", "0");
                touchArea.children.append(element);
                parent->children.append(touchArea);
                if (hint.properties.contains("visible"))
                    exports->append({id, "bool"});
            } else {
                if (hint.properties.contains("visible"))
                    exports->append({id, "bool"});
                parent->children.append(element);
            }
        } else {
            parent->children.append(element);
        }
        break; }
    case QPsdExporterTreeItemModel::ExportHint::Native:
    case QPsdExporterTreeItemModel::ExportHint::Component: {
        Element element;
        element.id = id;
        outputBase(index, &element);
        if (!outputBaked(index, &element)) switch (item->type()) {
        case QPsdAbstractLayerItem::Folder: {
            // Native and Component folders are groups like any other: their
            // opacity and visibility apply to the group as a whole
            outputGroup(index, hint, &element, exports);
            break; }
        case QPsdAbstractLayerItem::Text: {
            outputText(index, &element);
            break; }
        case QPsdAbstractLayerItem::Shape: {
            if (!outputSoftVectorMask(index, &element))
                outputShape(index, &element);
            break; }
        case QPsdAbstractLayerItem::Image: {
            if (!outputSoftVectorMask(index, &element))
                outputImage(index, &element);
            break; }
        default:
            break;
        }

        if (element.type.isEmpty())
            return true;

        if (!hint.visible || !item->isVisible())
            element.attributes.insert("hidden", "true");
        if (!id.isEmpty() && hint.properties.contains("visible"))
            exports->append({id, "bool"});
        parent->children.append(element);
        break; }
    case QPsdExporterTreeItemModel::ExportHint::Merged:
    case QPsdExporterTreeItemModel::ExportHint::Skip:
        return true;
    }
    return true;
}

// Separable Gaussian blur of an 8-bit coverage image (sigma in pixels)
static void lvglBlurCoverage(QImage &coverage, double sigma)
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

// A vector mask below full density or with a feather has no LVGL
// counterpart: an lv_obj (or the layer raster) only shows the hard mask
// shape. Photoshop shows the layer outside the mask at (255 - density) / 255
// and softens the mask edge with a Gaussian of sigma = feather, so the layer
// is drawn into an lv_image with that alpha: a shape's fill over the whole
// canvas (a fill layer fills the canvas; the vector mask is what limits it),
// an image layer's pixels at its rect. The image is cropped to its non-empty
// pixels and placed in canvas coordinates, like outputBase(); the layer and
// fill opacity stay on style_opa.
//
// Returns false, leaving element untouched, when the layer has no such mask
// or its content cannot be drawn here (strokes, effects, raster masks): the
// native output (outputShape / outputImage) is used then.
bool QPsdExporterLvglPlugin::outputSoftVectorMask(const QModelIndex &index, Element *element) const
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
        const QGradient *gradient = effectiveGradient(shape);
        const QBrush brush = gradient ? QBrush(*gradient) : shape->brush();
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
        lvglBlurCoverage(coverage, feather);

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
    // Scaled like the other layer images (saveLayerImage)
    if (imageScaling) {
        const QSize scaledSize(qMax(1, qRound(bounds.width() * horizontalScale)),
                               qMax(1, qRound(bounds.height() * verticalScale)));
        if (cropped.size() != scaledSize)
            cropped = cropped.scaled(scaledSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }

    imageStore = QPsdImageStore(dir, "images"_L1);
    const QString name = imageStore.save(imageFileName(item->name(), "PNG"_L1), cropped, "PNG");
    if (name.isEmpty())
        return false;
    const QFileInfo fi(name);
    const QString imageName = fi.completeBaseName();
    exportedImages.append(qMakePair(imageName, name));

    Element image;
    image.type = "lv_image";
    image.id = element->id;
    // Opacity as for the native element (layer and fill opacity)
    outputBase(index, &image, bounds);
    image.attributes.insert("src", imageName);
    *element = image;
    return true;
}

// True when lv_label with a built-in Montserrat cannot reproduce the runs:
// a font other than Montserrat at an even size of 8..48 px, runs of
// different sizes or colors, tracking, underline, strikethrough, bold or
// italic (no such fonts are bundled), faux styles, small caps, scaling,
// baseline shift, emoji, no or Strong anti-aliasing, or effects on the text
// layer. The layer transform (rotation) is not exposed by QPsdTextLayerItem.
static bool lvglCannotExpressText(const QPsdTextLayerItem *text)
{
    const auto isEmoji = [](char32_t c) {
        return (c >= 0x1F000 && c <= 0x1FAFF) || (c >= 0x2600 && c <= 0x27BF);
    };
    if (!text->effects().isEmpty() || !text->dropShadow().isEmpty())
        return true;
    // lv_label draws with LVGL's 4 bpp anti-aliasing: no aliased glyphs and
    // no Strong emboldening
    const auto aa = text->antiAliasMethod();
    if (aa == QPsdTextLayerItem::AntiAliasMethod::None || aa == QPsdTextLayerItem::AntiAliasMethod::Strong)
        return true;
    const auto runs = text->runs();
    for (const auto &run : runs) {
        // Only the built-in Montserrat fonts (even sizes 8..48) are drawn as
        // the document draws them; any other family or size would be
        // replaced by the nearest Montserrat. The PSD's own font name counts
        // too, for hosts where Montserrat is not installed.
        if (run.font.family().compare("Montserrat"_L1, Qt::CaseInsensitive) != 0
            && run.originalFontName.compare("Montserrat"_L1, Qt::CaseInsensitive) != 0
            && !run.originalFontName.startsWith("Montserrat-"_L1, Qt::CaseInsensitive))
            return true;
        const qreal size = run.font.pointSizeF();
        const int whole = qRound(size);
        if (qAbs(size - whole) > 0.001 || whole % 2 != 0 || whole < 8 || whole > 48)
            return true;
        // One label has a single font, color and letter space, and no
        // underline, strikethrough or Photoshop tracking
        if (run.underline || run.strikethrough)
            return true;
        const QFont &f = run.font;
        const qreal ls = f.letterSpacing();
        const bool tracked = f.letterSpacingType() == QFont::AbsoluteSpacing
            ? qAbs(ls) > 0.01
            : (ls > 0.01 && qAbs(ls - 100.0) > 0.01);
        if (tracked)
            return true;
        const auto &first = runs.first();
        if (run.font.pointSizeF() != first.font.pointSizeF() || run.color != first.color)
            return true;
    }
    for (const auto &run : runs) {
        if (run.font.bold() || run.font.italic() || run.fauxBold || run.fauxItalic || run.fontCaps == 1)
            return true;
        if (qAbs(run.horizontalScale - 1.0) > 0.001 || qAbs(run.verticalScale - 1.0) > 0.001)
            return true;
        if (qAbs(run.baselineShift) > 0.001)
            return true;
        for (const char32_t c : run.text.toUcs4())
            if (isEmoji(c))
                return true;
    }
    return false;
}

bool QPsdExporterLvglPlugin::outputText(const QModelIndex &textIndex, Element *element) const
{
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));
    const auto runs = text->runs();

    // The largest Montserrat size any run would need
    int largestFont = 0;
    for (const auto &run : runs)
        largestFont = qMax(largestFont, montserratSize(qRound(run.font.pointSizeF())));

    // Warped text: the layer raster contains Photoshop's warped rendering,
    // which lv_label cannot reproduce. Text larger than the biggest built-in
    // Montserrat would be drawn too small, so it uses the raster as well.
    // The raster is Photoshop's own rendering of the layer; its mask, fill
    // opacity and inner effects are applied like for any layer image.
    if ((text->isWarped() || lvglCannotExpressText(text) || largestFont > maxMontserratSize) && !text->image().isNull()) {
        imageStore = QPsdImageStore(dir, "images"_L1);
        const QString name = saveLayerImage(static_cast<const QPsdAbstractLayerItem *>(text));
        if (!name.isEmpty()) {
            bakeColorOverlay(text, name);
            matchTextGamma(textIndex, name);
            QFileInfo fi(name);
            exportedImages.append(qMakePair(fi.completeBaseName(), name));
            element->type = "lv_image";
            if (!outputBase(textIndex, element))
                return false;
            element->attributes.insert("src", fi.completeBaseName());
            return true;
        }
    }

    if (runs.isEmpty())
        return true;

    element->type = "lv_label";
    QRect rect = computeTextBounds(text);
    if (!outputBase(textIndex, element, rect))
        return false;

    QString fullText;
    for (const auto &run : runs) {
        fullText += run.fontCaps == 2 ? run.text.trimmed().toUpper() : run.text.trimmed();
    }
    element->attributes.insert("text", fullText);

    const auto &firstRun = runs.first();
    QColor color = firstRun.color;
    element->attributes.insert("style_text_color", u"0x%1"_s.arg(color.rgb() & 0xFFFFFF, 6, 16, QChar('0')));

    int fontSize = qRound(firstRun.font.pointSizeF());
    element->attributes.insert("style_text_font", u"montserrat %1"_s.arg(fontSize));

    // Letter space in px, as Photoshop's tracking
    {
        const QFont &f = firstRun.font;
        qreal ls = 0;
        if (f.letterSpacingType() == QFont::AbsoluteSpacing)
            ls = f.letterSpacing();
        else if (f.letterSpacing() > 0.01)
            ls = (f.letterSpacing() - 100.0) / 100.0 * f.pointSizeF();
        if (qAbs(ls) > 0.01)
            element->attributes.insert("style_text_letter_space", QString::number(qRound(ls)));
    }

    // Explicit leading maps to the space added to Montserrat's line height
    int lineSpace = 0;
    if (firstRun.lineHeight > 0 && fullText.contains(u'\n')) {
        lineSpace = qRound(firstRun.lineHeight) - montserratMetrics(montserratSize(fontSize)).lineHeight;
        if (lineSpace != 0)
            element->attributes.insert("style_text_line_space", QString::number(lineSpace));
    }

    const QString align = horizontalAlignmentString(firstRun.alignment, {"left"_L1, "right"_L1, "center"_L1, {}});
    element->attributes.insert("style_text_align", align);

    // Only paragraph text wraps in Photoshop. The box above is measured with
    // the PSD font, and the wider Montserrat would wrap point text inside it,
    // so point text keeps its lines and gets room to grow on the side its
    // alignment leaves free.
    if (text->textType() != QPsdTextLayerItem::TextType::ParagraphText) {
        element->attributes.insert("long_mode", "LV_LABEL_LONG_MODE_CLIP"_L1);
        if (align == "center"_L1) {
            element->attributes.insert("x", QString::number(rect.x() - rect.width() / 2));
            element->attributes.insert("width", QString::number(rect.width() * 2));
        } else if (align == "right"_L1) {
            element->attributes.insert("x", QString::number(rect.x() - rect.width()));
            element->attributes.insert("width", QString::number(rect.width() * 2));
        } else {
            element->attributes.insert("width", "LV_SIZE_CONTENT"_L1);
        }

        // The label's top is not the PSD font's ascent: the first line's
        // baseline sits on the point text origin, as in Photoshop, using the
        // metrics of the Montserrat size actually drawn.
        const auto metrics = montserratMetrics(montserratSize(fontSize));
        const int lineCount = fullText.count(u'\n') + 1;
        const int baselineFromTop = metrics.lineHeight - metrics.baseLine;
        element->attributes.insert("y", QString::number(qRound(text->textOrigin().y()) - baselineFromTop));
        element->attributes.insert("height", QString::number(lineCount * (metrics.lineHeight + lineSpace) - lineSpace));
    }

    return true;
}

bool QPsdExporterLvglPlugin::outputShape(const QModelIndex &shapeIndex, Element *element) const
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    const auto path = shape->pathInfo();

    // Gradient strokes are left alone (no plain border)
    const bool hasPen = shape->pen().style() != Qt::NoPen
        && !(shape->pen().brush().gradient());

    auto outputGradientOrSolid = [&](Element *el) {
        const QGradient *g = effectiveGradient(shape);
        if (g) {
            el->attributes.insert("style_bg_opa", "255");
            QString gradName = generateGradientName(shape->name());
            exportedGradients.append(makeGradientDef(gradName, g));
            el->attributes.insert("style_bg_grad", gradName);
        } else if (shape->brush() != Qt::NoBrush) {
            QColor color = shape->brush().color();
            el->attributes.insert("style_bg_color", u"0x%1"_s.arg(color.rgb() & 0xFFFFFF, 6, 16, QChar('0')));
            el->attributes.insert("style_bg_opa", QString::number(color.alpha()));
        }
        else
            el->attributes.insert("style_bg_opa", "0");
        // Remove default LVGL theme border unless the shape has a pen
        if (hasPen) {
            const qreal bw = computeStrokeWidth(shape->pen(), unitScale);
            el->attributes.insert("style_border_width", QString::number(qRound(bw)));
            el->attributes.insert("style_border_color",
                u"0x%1"_s.arg(shape->pen().color().rgb() & 0xFFFFFF, 6, 16, QChar('0')));
            el->attributes.insert("style_border_opa", QString::number(shape->pen().color().alpha()));
        } else {
            el->attributes.insert("style_border_width", "0");
        }
    };

    // A layer mask cannot be expressed with a plain filled object
    if (!shape->layerMask().isNull())
        return outputShapeImage(shape, shapeIndex, element);

    // LVGL borders and lines are one colour: a stroke painted with a gradient
    // or a texture is only in the layer image (fill and stroke together)
    if (shape->pen().style() != Qt::NoPen
        && (shape->pen().brush().gradient()
            || shape->pen().brush().style() == Qt::TexturePattern))
        return outputShapeImage(shape, shapeIndex, element);

    // A texture brush (the diamond gradient fill) or a hatch pattern is not a
    // colour lv_obj can show: reading its colour would draw solid black. The
    // layer image carries the fill.
    if (!effectiveGradient(shape)) {
        const Qt::BrushStyle bs = shape->brush().style();
        if (bs != Qt::NoBrush && bs != Qt::SolidPattern)
            return outputShapeImage(shape, shapeIndex, element);
    }

    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::None: {
        const QGradient *g = effectiveGradient(shape);
        if (g || shape->brush() != Qt::NoBrush) {
            element->type = "lv_obj";
            if (!outputBase(shapeIndex, element))
                return false;
            outputGradientOrSolid(element);
        } else {
            // No gradient and no brush — fall back to image
            outputShapeImage(shape, shapeIndex, element);
        }
        break; }
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle: {
        // A non-square ellipse is detected as a rounded rectangle whose radius
        // reaches half the smaller side; lv_obj radius would draw a stadium,
        // so use the layer raster instead.
        if (path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle
            && path.radius * 2 >= qMin(path.rect.width(), path.rect.height())
            && path.rect.width() != path.rect.height()) {
            if (!outputShapeImage(shape, shapeIndex, element))
                return false;
            break;
        }
        element->type = "lv_obj";
        QRect outer;
        if (hasPen) {
            const qreal dw = computeStrokeWidth(shape->pen(), unitScale);
            // path.rect is relative to the layer rect
            outer = adjustRectForStroke(path.rect, shape->strokeAlignment(), dw)
                        .translated(shape->rect().topLeft()).toAlignedRect();
        }
        if (!outputBase(shapeIndex, element, outer))
            return false;

        outputGradientOrSolid(element);

        if (path.radius > 0)
            element->attributes.insert("style_radius", QString::number(qRound(path.radius)));

        break; }
    case QPsdAbstractLayerItem::PathInfo::Path:
    default: {
        // For complex paths, export as image
        if (!outputShapeImage(shape, shapeIndex, element))
            return false;
        break; }
    }
    return true;
}

bool QPsdExporterLvglPlugin::outputShapeImage(const QPsdShapeLayerItem *shape, const QModelIndex &index, Element *element) const
{
    if (shape->image().isNull())
        return true;
    imageStore = QPsdImageStore(dir, "images"_L1);
    const QString name = saveLayerImage(static_cast<const QPsdAbstractLayerItem *>(shape));
    if (name.isEmpty())
        return true;
    const QFileInfo fi(name);
    const QString imageName = fi.completeBaseName();
    exportedImages.append(qMakePair(imageName, name));
    element->type = "lv_image";
    if (!outputBase(index, element))
        return false;
    element->attributes.insert("src", imageName);
    return true;
}

// What LVGL draws for a text layer. A text layer with any effect is drawn
// from its layer raster (lvglCannotExpressText), never as an lv_label, and
// that raster only gets the color overlay (bakeColorOverlay), the gradient
// overlay, satin and inner glow (saveLayerImage). Shadows, glows, bevels,
// pattern overlays and strokes on text are therefore baked from the
// Photoshop-merged composite, whatever lvglBakeCapabilities() says LVGL draws
// for other layers (psd-zoo text/with_effect: stroke and drop shadow).
static const QPsdLayerBake::Capabilities &lvglTextBakeCapabilities()
{
    static const QPsdLayerBake::Capabilities caps = [] {
        using Caps = QPsdLayerBake::Capabilities;
        Caps c = lvglBakeCapabilities();
        c.effects &= Caps::ColorOverlay | Caps::GradientOverlay | Caps::Satin | Caps::InnerGlow;
        return c;
    }();
    return caps;
}

// Emit a layer QPsdLayerBake decides to bake as an lv_image showing the
// layer's region of the Photoshop-merged composite (images/<name>_baked.png),
// with full opacity, Normal blending and without masks or effects (they are
// part of the composite). A baked folder becomes that single image; its
// children are not emitted, like the Merged export hint. An adjustment
// layer's region covers what lies below it, which stays native underneath.
//
// Returns false, leaving element untouched, when the layer is exported
// natively: LVGL expresses it, or the bake would not reproduce the
// composite (then a warning tells why).
bool QPsdExporterLvglPlugin::outputBaked(const QModelIndex &index, Element *element) const
{
    const auto *layer = model()->layerItem(index);
    const auto &caps = layer && layer->type() == QPsdAbstractLayerItem::Text
        ? lvglTextBakeCapabilities() : lvglBakeCapabilities();
    const auto decision = QPsdLayerBake::decide(model(), index, caps);
    if (!decision.bake)
        return false;
    const auto *item = model()->layerItem(index);
    const auto result = QPsdLayerBake::bake(model(), index, caps);
    if (!item || result.isNull())
        return false;
    if (!result.exact) {
        qWarning().noquote() << u"lvgl exporter: layer '%1' (%2) is exported natively; its bake is not exact: %3"_s
                                    .arg(item->name(), decision.why, result.inexactReason);
        return false;
    }

    imageStore = QPsdImageStore(dir, "images"_L1);
    // Scaled like the other layer images (saveLayerImage)
    QSize scaledSize;
    if (imageScaling)
        scaledSize = QSize(qMax(1, qRound(result.rect.width() * horizontalScale)),
                           qMax(1, qRound(result.rect.height() * verticalScale)));
    const QString name = QPsdLayerBake::save(imageStore, item->name(), result, item->id(), scaledSize);
    if (name.isEmpty())
        return false;
    const QFileInfo fi(name);
    const QString imageName = fi.completeBaseName();
    exportedImages.append(qMakePair(imageName, name));

    Element image;
    image.type = "lv_image";
    image.id = element->id;
    // Canvas coordinates, the same convention as outputBase()
    outputRect(result.rect, &image);
    image.attributes.insert("src", imageName);
    *element = image;
    return true;
}

bool QPsdExporterLvglPlugin::outputImage(const QModelIndex &imageIndex, Element *element) const
{
    const auto *image = dynamic_cast<const QPsdImageLayerItem *>(model()->layerItem(imageIndex));
    // Bakes the layer mask, gradient and fill opacity into the image
    imageStore = QPsdImageStore(dir, "images"_L1);
    const QString name = saveLayerImage(image);
    if (name.isEmpty())
        return true;

    bakeColorOverlay(image, name);

    const QFileInfo fi(name);
    const QString imageName = fi.completeBaseName();
    exportedImages.append(qMakePair(imageName, name));

    element->type = "lv_image";
    if (!outputBase(imageIndex, element))
        return false;
    element->attributes.insert("src", imageName);

    wrapBorder(image->border(), element);
    return true;
}

// Photoshop's Color Overlay (normal blend) is applied to the exported PNG
void QPsdExporterLvglPlugin::bakeColorOverlay(const QPsdAbstractLayerItem *item, const QString &name) const
{
    for (const auto &effect : item->effects()) {
        if (!effect.canConvert<QPsdSofiEffect>())
            continue;
        const auto sofi = effect.value<QPsdSofiEffect>();
        if (sofi.blendMode() != QPsdBlend::Mode::Normal)
            continue;
        const QString path = dir.absoluteFilePath("images/"_L1 + name);
        QImage img(path);
        if (img.isNull())
            continue;
        img = img.convertToFormat(QImage::Format_ARGB32);
        const QColor color(sofi.nativeColor());
        const qreal opacity = sofi.opacity();
        for (int y = 0; y < img.height(); ++y) {
            QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                const int a = qAlpha(line[x]);
                if (a == 0)
                    continue;
                line[x] = qRgba(qRound(qRed(line[x]) * (1.0 - opacity) + color.red() * opacity),
                                qRound(qGreen(line[x]) * (1.0 - opacity) + color.green() * opacity),
                                qRound(qBlue(line[x]) * (1.0 - opacity) + color.blue() * opacity), a);
            }
        }
        img.save(path, "PNG");
    }
}

// Photoshop composites text in a gamma 1.45 space of linear light ("Blend
// Text Colors Using Gamma: 1.45" in its Color Settings, on by default), while
// LVGL blends images in sRGB values, so the text layer's raster drawn as it is
// comes out too heavy for dark text on a light background (psd-zoo
// text/small_font: a glyph pixel of alpha 187 shows as 68 instead of the
// Image Data's 107). The coverage of every partly covered pixel of the saved
// raster (images/<name>) is remapped so that sRGB blending over the backdrop
// gives the Photoshop-merged composite: the backdrop is recovered from the
// Image Data by undoing the gamma blend, and the new alpha is the least
// squares solution of merged = a * text + (1 - a) * backdrop. Fully covered
// and empty pixels, and the colors, stay as they are.
//
// Only done when the merged composite at the layer is the plain text over an
// opaque backdrop: the layer is visible, has Normal blending, full opacity and
// no effects, and QPsdLayerBake finds nothing above it or around it that
// changes those pixels again. Otherwise the raster is left untouched.
void QPsdExporterLvglPlugin::matchTextGamma(const QModelIndex &textIndex, const QString &name) const
{
    const auto *text = model()->layerItem(textIndex);
    if (!text || imageScaling)
        return;
    for (QModelIndex i = textIndex; i.isValid(); i = i.parent()) {
        const auto *it = model()->layerItem(i);
        if (!it || !it->isVisible())
            return;
    }
    if (!text->effects().isEmpty() || !text->dropShadow().isEmpty() || text->border()
        || text->opacity() < 1.0 || text->fillOpacity() < 1.0
        || text->record().blendMode() != QPsdBlend::Mode::Normal)
        return;
    const QImage merged = model()->guiLayerTreeItemModel()->mergedImage().convertToFormat(QImage::Format_ARGB32);
    if (merged.isNull() || merged.size() != canvasSize())
        return;
    const auto bake = QPsdLayerBake::bake(model(), textIndex, lvglBakeCapabilities());
    if (bake.isNull() || !bake.exact)
        return;

    const QString path = dir.absoluteFilePath("images/"_L1 + name);
    QImage img(path);
    if (img.isNull() || img.size() != text->rect().size())
        return;
    img = img.convertToFormat(QImage::Format_ARGB32);

    constexpr qreal gamma = 1.45;
    static const auto toBlend = [] {
        std::array<qreal, 256> t {};
        for (int v = 0; v < 256; ++v) {
            const qreal s = v / 255.0;
            const qreal linear = s <= 0.04045 ? s / 12.92 : qPow((s + 0.055) / 1.055, 2.4);
            t[v] = qPow(linear, 1.0 / gamma);
        }
        return t;
    }();
    const auto fromBlend = [](qreal e) {
        const qreal linear = qPow(qBound(0.0, e, 1.0), gamma);
        const qreal s = linear <= 0.0031308 ? linear * 12.92 : 1.055 * qPow(linear, 1.0 / 2.4) - 0.055;
        return s * 255.0;
    };

    const QPoint origin = text->rect().topLeft();
    bool changed = false;
    for (int y = 0; y < img.height(); ++y) {
        const int cy = origin.y() + y;
        if (cy < 0 || cy >= merged.height())
            continue;
        QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        const QRgb *mline = reinterpret_cast<const QRgb *>(merged.constScanLine(cy));
        for (int x = 0; x < img.width(); ++x) {
            const int cx = origin.x() + x;
            const int sa = qAlpha(line[x]);
            if (sa == 0 || sa == 255 || cx < 0 || cx >= merged.width() || qAlpha(mline[cx]) != 255)
                continue;
            const qreal a = sa / 255.0;
            const int s[3] = { qRed(line[x]), qGreen(line[x]), qBlue(line[x]) };
            const int m[3] = { qRed(mline[cx]), qGreen(mline[cx]), qBlue(mline[cx]) };
            qreal num = 0, den = 0;
            for (int c = 0; c < 3; ++c) {
                const qreal b = fromBlend((toBlend[m[c]] - a * toBlend[s[c]]) / (1.0 - a));
                num += (b - s[c]) * (b - m[c]);
                den += (b - s[c]) * (b - s[c]);
            }
            // Text and backdrop of about the same color: any alpha fits
            if (den < 3 * 4.0 * 4.0)
                continue;
            const int na = qBound(1, qRound(qBound(0.0, num / den, 1.0) * 255), 255);
            if (na != sa) {
                line[x] = qRgba(s[0], s[1], s[2], na);
                changed = true;
            }
        }
    }
    if (changed)
        img.save(path, "PNG");
}

// Turns element into a bordered container around itself. LVGL lays children
// out inside the border, so the child always sits at (0, 0) of the container.
void QPsdExporterLvglPlugin::wrapBorder(const QPsdBorder *border, Element *element) const
{
    if (!border || !border->isEnable())
        return;
    const int bw = qRound(border->size() * unitScale);
    const int x = element->attributes.value("x").toInt();
    const int y = element->attributes.value("y").toInt();
    const int w = element->attributes.value("width").toInt();
    const int h = element->attributes.value("height").toInt();

    Element wrapper;
    wrapper.type = "lv_obj";
    int grow = 0; // total growth of the container (all sides)
    int childW = w, childH = h;
    switch (border->position()) {
    case QPsdBorder::Outer: grow = 2 * bw; break;
    case QPsdBorder::Center: grow = bw; break;
    case QPsdBorder::Inner: childW = w - 2 * bw; childH = h - 2 * bw; break;
    }
    // Container outer box, then the inner box LVGL gives the child
    const int off = grow / 2;
    wrapper.attributes.insert("x", QString::number(x - off));
    wrapper.attributes.insert("y", QString::number(y - off));
    wrapper.attributes.insert("width", QString::number(w + grow));
    wrapper.attributes.insert("height", QString::number(h + grow));
    if (element->attributes.contains("style_opa"))
        wrapper.attributes.insert("style_opa", element->attributes.take("style_opa"));
    if (element->attributes.contains("hidden"))
        wrapper.attributes.insert("hidden", element->attributes.take("hidden"));
    wrapper.attributes.insert("style_bg_opa", "0");
    wrapper.attributes.insert("style_pad_all", "0");
    wrapper.attributes.insert("style_radius", "0");
    wrapper.attributes.insert("scrollbar_mode", "off");
    wrapper.attributes.insert("style_border_width", QString::number(bw));
    wrapper.attributes.insert("style_border_color", u"0x%1"_s.arg(border->color().rgb() & 0xFFFFFF, 6, 16, QChar('0')));
    wrapper.attributes.insert("style_border_opa", QString::number(qRound(border->opacity() * 255)));

    element->attributes.insert("x", "0");
    element->attributes.insert("y", "0");
    element->attributes.insert("width", QString::number(childW));
    element->attributes.insert("height", QString::number(childH));
    wrapper.id = element->id;
    element->id = QString();
    wrapper.children.append(*element);
    *element = wrapper;
}

QString QPsdExporterLvglPlugin::generateGradientName(const QString &layerName) const
{
    QString base = toSnakeCase(layerName);
    if (base.isEmpty())
        base = "grad"_L1;
    return u"%1_%2"_s.arg(base).arg(gradientCounter++);
}

QPsdExporterLvglPlugin::GradientDef QPsdExporterLvglPlugin::makeGradientDef(const QString &name, const QGradient *gradient) const
{
    GradientDef def;
    def.name = name;

    // Convert stops
    for (const auto &stop : gradient->stops()) {
        GradientStop gs;
        gs.offset = qRound(stop.first * 255);
        gs.rgb = stop.second.rgb() & 0xFFFFFF;
        gs.opa = stop.second.alpha();
        def.stops.append(gs);
    }

    switch (gradient->type()) {
    case QGradient::LinearGradient: {
        def.type = GradientDef::Linear;
        const auto *lg = static_cast<const QLinearGradient *>(gradient);
        QPointF s = lg->start();
        QPointF e = lg->finalStop();
        // LVGL's software renderer requires start <= end for proper rendering.
        // If the gradient direction is reversed, swap start/end and invert stop offsets.
        bool needsReverse = false;
        if (qFuzzyCompare(s.x(), e.x())) {
            // Vertical gradient: check y direction
            needsReverse = (s.y() > e.y());
        } else {
            // Use the dominant axis
            needsReverse = (s.x() > e.x());
        }
        if (needsReverse) {
            std::swap(s, e);
            for (auto &stop : def.stops)
                stop.offset = 255 - stop.offset;
            std::reverse(def.stops.begin(), def.stops.end());
        }
        def.p1x = qRound(s.x());
        def.p1y = qRound(s.y());
        def.p2x = qRound(e.x());
        def.p2y = qRound(e.y());
        break; }
    case QGradient::RadialGradient: {
        def.type = GradientDef::Radial;
        const auto *rg = static_cast<const QRadialGradient *>(gradient);
        def.p1x = qRound(rg->center().x());
        def.p1y = qRound(rg->center().y());
        // edge point: center + radius in the x direction
        def.p2x = qRound(rg->center().x() + rg->radius());
        def.p2y = qRound(rg->center().y());
        break; }
    case QGradient::ConicalGradient: {
        def.type = GradientDef::Conical;
        const auto *cg = static_cast<const QConicalGradient *>(gradient);
        def.p1x = qRound(cg->center().x());
        def.p1y = qRound(cg->center().y());
        def.p2x = qRound(cg->angle());
        def.p2y = qRound(cg->angle()) + 360;
        // LVGL uses clockwise like PSD, but Qt uses counter-clockwise.
        // brushFromGdFl reversed the stops for Qt — undo for LVGL.
        for (auto &stop : def.stops)
            stop.offset = 255 - stop.offset;
        std::reverse(def.stops.begin(), def.stops.end());
        break; }
    default:
        def.type = GradientDef::Linear;
        break;
    }

    return def;
}

QString QPsdExporterLvglPlugin::escapeCString(const QString &text)
{
    QString ret;
    for (const QChar &ch : text) {
        switch (ch.unicode()) {
        case '"': ret += "\\\""_L1; break;
        case '\\': ret += "\\\\"_L1; break;
        case '\n': ret += "\\n"_L1; break;
        case '\r': ret += "\\r"_L1; break;
        case '\t': ret += "\\t"_L1; break;
        default:
            ret += ch;
            break;
        }
    }
    return ret;
}

QString QPsdExporterLvglPlugin::fontExpression(const QString &fontValue)
{
    // "montserrat <size>" → &lv_font_montserrat_<n> with n rounded to the
    // nearest size LVGL actually ships (even numbers 8..48)
    const auto parts = fontValue.split(QChar(' '));
    int size = 14;
    if (parts.size() == 2)
        size = parts.at(1).toInt();
    int rounded = qMin(montserratSize(size), maxMontserratSize);
    return u"&lv_font_montserrat_%1"_s.arg(rounded);
}

QPsdExporterLvglPlugin::FontMetrics QPsdExporterLvglPlugin::montserratMetrics(int size)
{
    // line_height and base_line of LVGL's (v9) lv_font_montserrat_<size>.c,
    // sizes 8, 10, .., 48
    static constexpr FontMetrics metrics[] = {
        { 10, 2 }, { 11, 2 }, { 15, 3 }, { 16, 3 }, { 18, 3 }, { 21, 4 }, { 22, 4 },
        { 24, 4 }, { 27, 5 }, { 29, 5 }, { 30, 5 }, { 33, 6 }, { 35, 6 }, { 38, 7 },
        { 40, 7 }, { 41, 7 }, { 44, 8 }, { 46, 8 }, { 49, 9 }, { 50, 9 }, { 52, 9 },
    };
    const int index = (qBound(8, size, maxMontserratSize) - 8) / 2;
    return metrics[index];
}

QString QPsdExporterLvglPlugin::imageSourcePath(const QString &imageName) const
{
    for (const auto &pair : exportedImages) {
        if (pair.first == imageName)
            return u"A:images/%1"_s.arg(pair.second);
    }
    return u"A:images/%1.png"_s.arg(imageName);
}

void QPsdExporterLvglPlugin::emitGradient(QTextStream &out, const GradientDef &grad) const
{
    const QString n = grad.name;
    // lv_grad_init_stops() takes at most LV_GRADIENT_MAX_STOPS (8 by default)
    // stops and hangs on more: every emitted gradient is capped here
    const QList<GradientStop> stops = lvglCapGradientStops(grad.stops);
    out << "    static lv_grad_dsc_t grad_" << n << ";\n";
    out << "    {\n";
    out << "        static const lv_color_t stops_" << n << "_colors[] = {";
    for (const auto &stop : stops)
        out << " LV_COLOR_MAKE(0x" << QString::number((stop.rgb >> 16) & 0xFF, 16)
            << ", 0x" << QString::number((stop.rgb >> 8) & 0xFF, 16)
            << ", 0x" << QString::number(stop.rgb & 0xFF, 16) << "),";
    out << " };\n";
    out << "        static const lv_opa_t stops_" << n << "_opa[] = {";
    for (const auto &stop : stops)
        out << " " << stop.opa << ",";
    out << " };\n";
    out << "        static const uint8_t stops_" << n << "_fracs[] = {";
    for (const auto &stop : stops)
        out << " " << stop.offset << ",";
    out << " };\n";
    switch (grad.type) {
    case GradientDef::Linear:
        out << "        lv_grad_linear_init(&grad_" << n << ", " << grad.p1x << ", " << grad.p1y
            << ", " << grad.p2x << ", " << grad.p2y << ", LV_GRAD_EXTEND_PAD);\n";
        break;
    case GradientDef::Radial:
        out << "        lv_grad_radial_init(&grad_" << n << ", " << grad.p1x << ", " << grad.p1y
            << ", " << grad.p2x << ", " << grad.p2y << ", LV_GRAD_EXTEND_PAD);\n";
        break;
    case GradientDef::Conical:
        out << "        lv_grad_conical_init(&grad_" << n << ", " << grad.p1x << ", " << grad.p1y
            << ", " << grad.p2x << ", " << grad.p2y << ", LV_GRAD_EXTEND_PAD);\n";
        break;
    }
    out << "        lv_grad_init_stops(&grad_" << n << ", stops_" << n << "_colors, stops_" << n
        << "_opa, stops_" << n << "_fracs, " << stops.size() << ");\n";
    out << "    }\n";
}

void QPsdExporterLvglPlugin::emitElement(QTextStream &out, const Element &element, const QString &parentVar,
                                         int indent, int *counter, const QSet<QString> &exportIds) const
{
    const QString pad(indent * 4, QChar(' '));
    QString var = u"obj_%1"_s.arg((*counter)++);

    QString createFunc = "lv_obj_create"_L1;
    if (element.type == "lv_label"_L1)
        createFunc = "lv_label_create"_L1;
    else if (element.type == "lv_image"_L1)
        createFunc = "lv_image_create"_L1;
    else if (element.type == "lv_button"_L1)
        createFunc = "lv_button_create"_L1;

    out << pad << "{\n";
    const QString ipad = pad + "    "_L1;
    out << ipad << "lv_obj_t * " << var << " = " << createFunc << "(" << parentVar << ");\n";
    if (!element.id.isEmpty() && exportIds.contains(element.id))
        out << ipad << "s_" << element.id << " = " << var << ";\n";

    // Position and size first
    const auto &attrs = element.attributes;
    if (attrs.contains("x"_L1) && attrs.contains("y"_L1))
        out << ipad << "lv_obj_set_pos(" << var << ", " << attrs.value("x"_L1) << ", " << attrs.value("y"_L1) << ");\n";
    if (attrs.contains("width"_L1) && attrs.contains("height"_L1))
        out << ipad << "lv_obj_set_size(" << var << ", " << attrs.value("width"_L1) << ", " << attrs.value("height"_L1) << ");\n";

    for (auto it = attrs.constBegin(); it != attrs.constEnd(); ++it) {
        const QString &key = it.key();
        const QString &value = it.value();
        if (key == "x"_L1 || key == "y"_L1 || key == "width"_L1 || key == "height"_L1)
            continue;
        if (key == "hidden"_L1) {
            if (value == "true"_L1)
                out << ipad << "lv_obj_add_flag(" << var << ", LV_OBJ_FLAG_HIDDEN);\n";
        } else if (key == "blend_mode"_L1) {
            out << ipad << "lv_obj_set_style_blend_mode(" << var << ", " << value << ", 0);\n";
        } else if (key == "scrollbar_mode"_L1) {
            if (value == "off"_L1)
                out << ipad << "lv_obj_set_scrollbar_mode(" << var << ", LV_SCROLLBAR_MODE_OFF);\n";
        } else if (key == "style_pad_all"_L1) {
            out << ipad << "lv_obj_set_style_pad_all(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_opa"_L1) {
            out << ipad << "lv_obj_set_style_opa(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_opa_layered"_L1) {
            out << ipad << "lv_obj_set_style_opa_layered(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_bg_color"_L1) {
            out << ipad << "lv_obj_set_style_bg_color(" << var << ", lv_color_hex(" << value << "), 0);\n";
        } else if (key == "style_bg_opa"_L1) {
            out << ipad << "lv_obj_set_style_bg_opa(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_bg_grad"_L1) {
            out << ipad << "lv_obj_set_style_bg_grad(" << var << ", &grad_" << value << ", 0);\n";
        } else if (key == "style_radius"_L1) {
            out << ipad << "lv_obj_set_style_radius(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_border_width"_L1) {
            out << ipad << "lv_obj_set_style_border_width(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_border_color"_L1) {
            out << ipad << "lv_obj_set_style_border_color(" << var << ", lv_color_hex(" << value << "), 0);\n";
        } else if (key == "style_border_opa"_L1) {
            out << ipad << "lv_obj_set_style_border_opa(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_shadow_width"_L1) {
            out << ipad << "lv_obj_set_style_shadow_width(" << var << ", " << value << ", 0);\n";
        } else if (key == "text"_L1) {
            out << ipad << "lv_label_set_text(" << var << ", \"" << escapeCString(value) << "\");\n";
        } else if (key == "long_mode"_L1) {
            out << ipad << "lv_label_set_long_mode(" << var << ", " << value << ");\n";
        } else if (key == "style_text_color"_L1) {
            out << ipad << "lv_obj_set_style_text_color(" << var << ", lv_color_hex(" << value << "), 0);\n";
        } else if (key == "style_text_font"_L1) {
            out << ipad << "lv_obj_set_style_text_font(" << var << ", " << fontExpression(value) << ", 0);\n";
        } else if (key == "style_text_letter_space"_L1) {
            out << ipad << "lv_obj_set_style_text_letter_space(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_text_line_space"_L1) {
            out << ipad << "lv_obj_set_style_text_line_space(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_text_align"_L1) {
            QString align;
            if (value == "left"_L1)
                align = "LV_TEXT_ALIGN_LEFT"_L1;
            else if (value == "right"_L1)
                align = "LV_TEXT_ALIGN_RIGHT"_L1;
            else if (value == "center"_L1)
                align = "LV_TEXT_ALIGN_CENTER"_L1;
            if (!align.isEmpty())
                out << ipad << "lv_obj_set_style_text_align(" << var << ", " << align << ", 0);\n";
        } else if (key == "src"_L1) {
            out << ipad << "lv_image_set_src(" << var << ", \"" << imageSourcePath(value) << "\");\n";
        } else {
            qWarning() << "lvgl exporter: unhandled attribute" << key << "=" << value;
        }
    }

    for (const Element &child : element.children)
        emitElement(out, child, var, indent + 1, counter, exportIds);

    out << pad << "}\n";
}

bool QPsdExporterLvglPlugin::saveHeader(const QString &baseName, const ExportData &exports) const
{
    QFile file(dir.absoluteFilePath(baseName + ".h"_L1));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;

    QTextStream out(&file);
    const QString guard = baseName.toUpper() + "_H"_L1;
    out << "/* Generated by Qt PSD Exporter - LVGL C exporter */\n";
    out << "#ifndef " << guard << "\n";
    out << "#define " << guard << "\n\n";
    out << "#include \"lvgl.h\"\n\n";
    out << "#ifdef __cplusplus\n";
    out << "extern \"C\" {\n";
    out << "#endif\n\n";
    out << "extern const int32_t " << baseName << "_width;\n";
    out << "extern const int32_t " << baseName << "_height;\n\n";
    out << "/* Create the screen contents as a child of `parent`.\n";
    out << " * Image assets are loaded from \"A:images/\"; register an LVGL\n";
    out << " * filesystem driver for the 'A' drive letter accordingly. */\n";
    out << "lv_obj_t * " << baseName << "_create(lv_obj_t * parent);\n";
    for (const auto &exp : exports) {
        out << "\nvoid " << baseName << "_set_" << exp.first << "_visible(bool visible);\n";
    }
    out << "\n#ifdef __cplusplus\n";
    out << "} /* extern \"C\" */\n";
    out << "#endif\n\n";
    out << "#endif /* " << guard << " */\n";
    return true;
}

bool QPsdExporterLvglPlugin::saveSource(const QString &baseName, const Element &root, const ExportData &exports, const QSize &targetSize) const
{
    QFile file(dir.absoluteFilePath(baseName + ".c"_L1));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;

    QSet<QString> exportIds;
    for (const auto &exp : exports)
        exportIds.insert(exp.first);

    QTextStream out(&file);
    out << "/* Generated by Qt PSD Exporter - LVGL C exporter */\n";
    out << "#include \"" << baseName << ".h\"\n\n";
    out << "const int32_t " << baseName << "_width = " << targetSize.width() << ";\n";
    out << "const int32_t " << baseName << "_height = " << targetSize.height() << ";\n";

    for (const QString &id : std::as_const(exportIds))
        out << "\nstatic lv_obj_t * s_" << id << ";\n";

    out << "\nlv_obj_t * " << baseName << "_create(lv_obj_t * parent)\n";
    out << "{\n";

    for (const auto &grad : std::as_const(exportedGradients))
        emitGradient(out, grad);
    if (!exportedGradients.isEmpty())
        out << "\n";

    // Root object corresponds to the artboard/canvas
    out << "    lv_obj_t * root = lv_obj_create(parent);\n";
    Element rootCopy = root;
    const auto &attrs = rootCopy.attributes;
    out << "    lv_obj_set_pos(root, " << attrs.value("x"_L1, "0"_L1) << ", " << attrs.value("y"_L1, "0"_L1) << ");\n";
    out << "    lv_obj_set_size(root, " << attrs.value("width"_L1) << ", " << attrs.value("height"_L1) << ");\n";
    out << "    lv_obj_set_style_pad_all(root, 0, 0);\n";
    out << "    lv_obj_set_style_border_width(root, 0, 0);\n";
    out << "    lv_obj_set_style_radius(root, 0, 0);\n";
    out << "    lv_obj_set_style_bg_opa(root, 0, 0);\n";
    out << "    lv_obj_set_scrollbar_mode(root, LV_SCROLLBAR_MODE_OFF);\n";

    int counter = 0;
    for (const Element &child : std::as_const(rootCopy.children))
        emitElement(out, child, "root"_L1, 1, &counter, exportIds);

    out << "    return root;\n";
    out << "}\n";

    for (const auto &exp : exports) {
        out << "\nvoid " << baseName << "_set_" << exp.first << "_visible(bool visible)\n";
        out << "{\n";
        out << "    if (s_" << exp.first << " == NULL) return;\n";
        out << "    if (visible) lv_obj_remove_flag(s_" << exp.first << ", LV_OBJ_FLAG_HIDDEN);\n";
        out << "    else lv_obj_add_flag(s_" << exp.first << ", LV_OBJ_FLAG_HIDDEN);\n";
        out << "}\n";
    }

    return true;
}

QT_END_NAMESPACE

#include "lvgl.moc"
