// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef SLINTEXPORTER_P_H
#define SLINTEXPORTER_P_H

//
//  W A R N I N G
//  -------------
//
// This file is not part of the Qt API.  It exists purely as an
// implementation detail.  This header file may change from version to
// version without notice, or even be removed.
//
// We mean it.
//

#include <QtPsdExporter/qpsdexporterplugin.h>
#include <QtPsdExporter/qpsdimagestore.h>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/qpsdgradientsampler.h>

#include <QtGui/QPainterPath>
#include <QtGui/QPen>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>

QT_BEGIN_NAMESPACE

class QPsdAdjustmentLayerItem;

// Whole pixels; left for shadow offsets and blur. Geometry, text metrics and
// stroke lengths use slintLength().
#define ARGF(x) arg(qRound(x))

// What Slint draws natively: Normal blending, and another blend mode only where
// the colours beneath are known (planBlend), adjustment layers only by the
// colours of the layers they cover (planAdjustments), no clipping masks, layer
// masks on vector elements, texts and groups and vector masks only as a
// (rounded) rectangular clip (layerMaskClip, slintMaskClip), the density and
// feather of a vector mask on solid shapes only (outputSoftVectorMask), and of
// the layer effects only the drop shadow of texts, the stroke of an image
// layer, the shadows, glows, satin, overlays and smooth inner bevel of an
// opaque rectangular one, the shadows, edge glows and overlays of a rectangle
// shape, and the colour and gradient overlays of a path shape. What Slint
// cannot draw stays unsupported: the layer keeps its native element, only the
// attribute is left out and reported (reportUnsupported).
// Nothing is baked from the Photoshop-merged composite.

// The helpers shared by the files of the exporter. A unity build merges these
// files into one, so every helper has a name of its own in this namespace.
namespace SlintExport {

// slint.cpp
QString slintPathNumber(qreal v);
QString slintLength(qreal v);
QString colorToSlint(const QColor &color);

// slinttext.cpp

// A rotated text that Slint draws natively with transform-rotation: its
// transform() is a rotation with at most a uniform scale, and bounds() is the
// unrotated text box in text space, i.e. transform() maps bounds() onto the
// layer's rect() (rotated texts of the Figma importer). The text box is
// bounds() scaled by the uniform scale, its top-left corner lands on
// transform().map(bounds().topLeft()) and it turns by rotationAngle() about
// that corner. Rotated PSD texts carry their document-space bounding box in
// bounds() instead, do not pass the test and keep their output (the text
// transform is reported as omitted).
struct SlintTextRotation {
    QPointF topLeft; // document coordinates
    QSizeF size;
    qreal angle = 0; // degrees, clockwise on screen
};

std::optional<SlintTextRotation> slintTextRotation(const QPsdTextLayerItem *text);

// slintstroke.cpp
qreal slintStrokeWidth(const QPen &pen, qreal unitScale, bool minimumOne);
bool slintPlainPen(const QPen &pen);
struct SlintStroke;
// The gradient stroke effect of a shape layer when outputStrokeEffect() draws
// it, else null
const QPsdBorder *slintShapeStrokeEffect(const QPsdShapeLayerItem *shape);

// slintgradient.cpp
enum class SlintGradientTarget { Background, PathFill };
QString slintGradientBrush(const QGradient *gradient, SlintGradientTarget target);

// slinteffects.cpp

// One enabled layer effect of a layer
enum class SlintEffect {
    DropShadow, InnerShadow, OuterGlow, InnerGlow, BevelEmboss, Satin,
    ColorOverlay, GradientOverlay, PatternOverlay, Stroke,
};

QString slintEffectName(SlintEffect effect);
QList<SlintEffect> slintLayerEffects(const QPsdAbstractLayerItem *item);
// Has the layer an enabled colour or gradient overlay
bool slintHasOverlay(const QPsdAbstractLayerItem *item);
// color drawn with the given alpha over under; the alpha of under stays
QColor slintMixColor(const QColor &under, const QColor &color, qreal alpha);

// slintshape.cpp: a diamond gradient fill that outputDiamondFill() draws
bool slintDrawsDiamond(const QPsdShapeLayerItem *shape);
// slintshape.cpp: the rectangle a shape without a path of its own fills,
// relative to the layer's rect
QRectF slintFilledRect(const QPsdShapeLayerItem *shape);

// slintimage.cpp

// One enabled colour or gradient overlay of a layer
struct SlintOverlay {
    SlintEffect effect = SlintEffect::ColorOverlay;
    bool drawable = false;
    qreal opacity = 1;
    QColor color; // colour overlay
    QPsdBlend::Mode blendMode = QPsdBlend::Normal; // colour overlay
    bool onRectangle = false; // drawn as a Rectangle over an opaque rectangular layer
    // Gradient overlay, as QPsdAbstractLayerItem::gradientOverlayImage() has it
    QtPsdGui::GradientSpec spec;
    QByteArray type = "Lnr ";
    qreal angle = 90;           // degrees, counterclockwise from the right
    qreal scale = 1;
    QPointF offset;             // fractions of the reference box
    bool alignWithLayer = true; // the reference box: the layer, or the canvas

    bool hidesPixels() const
    {
        return opacity >= 1 && (effect == SlintEffect::ColorOverlay
            || std::all_of(spec.alphaStops.cbegin(), spec.alphaStops.cend(),
                           [](const auto &stop) { return stop.opacity >= 1; }));
    }
};

QString slintOverlayGradient(const SlintOverlay &overlay, const QSizeF &picture, const QRectF &box,
                             const std::optional<QColor> &under = std::nullopt);

// The blur of a box shadow closest to Photoshop's glow and satin blur
inline qreal slintTriangleBlur(qreal size) { return 0.8165 * size; }

// One enabled shadow or glow of a layer
struct SlintShadow {
    SlintEffect effect = SlintEffect::DropShadow;
    QColor color;
    QPsdBlend::Mode blendMode = QPsdBlend::Normal;
    qreal opacity = 1;
    QPointF offset;         // layer pixels
    qreal size = 0;
    qreal spread = 0;       // spread or choke, 0-1
    qreal range = 1;        // glows, 0-1
    bool center = false;    // an inner glow from the centre (centerGlowElement)
    bool drawable = true;   // false: a gradient glow, a centre glow with omitted attributes
    QStringList omitted;    // attributes a box shadow has no form for

    bool inner() const { return effect == SlintEffect::InnerShadow || effect == SlintEffect::InnerGlow; }
    qreal blur() const
    {
        const qreal full = effect == SlintEffect::InnerGlow ? slintTriangleBlur(size) : 2 * 0.426 * size;
        return full * (1 - spread) * std::pow(range, 0.65);
    }
    qreal grow() const { return size * spread + size * (1 - spread) * (1 - std::sqrt(range)); }
};

QList<SlintShadow> slintShadows(const QPsdAbstractLayerItem *item, qreal globalLightAngle);
std::optional<QColor> slintNormalColor(const SlintShadow &s, const std::optional<QColor> &backdrop);

// slintimage.cpp: values of an effect descriptor
qreal slintEffectNumber(const QHash<QByteArray, QVariant> &data, const QByteArray &key, qreal defaultValue);
// An RGB or gray colour; CMYK and Lab colours need the document's profile
std::optional<QColor> slintEffectColor(const QVariant &color);
bool slintLinearContour(const QVariant &contour);

// slintinnerglow.cpp
std::optional<QColor> slintEffectBlend(QPsdBlend::Mode mode, const QColor &backdrop, const QColor &color);

// slintblend.cpp: color over base with the blend mode and opacity, as one
// colour; nullopt where the blend arithmetic is not known to be Photoshop's
std::optional<QColor> slintBlendOverColor(QPsdBlend::Mode mode, const QColor &base, const QColor &color, qreal opacity);

// slintmask.cpp

// A vector mask Slint clips to natively: a Rectangle with clip: true at the
// mask's rect, with border-radius or the four border-*-radius properties.
// rect is relative to the layer's rect().topLeft(), like the mask itself.
struct SlintClip {
    QRectF rect;
    qreal radii[4] = { 0, 0, 0, 0 }; // top-left, top-right, bottom-right, bottom-left
};

// What the layer mask of a shape, text or group does (layerMaskClip)
struct SlintLayerMask {
    bool hidesNothing = false; // opaque all over the layer, or no mask
    std::optional<SlintClip> clip; // the mask as a clip; not set: no native form
};

std::optional<SlintClip> slintMaskClip(const QPsdAbstractLayerItem *item);
bool slintFolderClips(const QPsdAbstractLayerItem *item);

// slintblend.cpp
QString slintBlendName(QPsdBlend::Mode mode);
bool slintIsPlainBlend(QPsdBlend::Mode mode);
QString slintAdjustmentName(const QByteArray &key);
bool slintHasSpecialBlending(const QPsdAbstractLayerItem *item);
bool slintIsClipped(const QPsdExporterTreeItemModel *model, const QModelIndex &index);
QModelIndex slintComponentMaster(const QPsdExporterTreeItemModel *model, const QString &name,
                                 const QModelIndex &parent = {});

// What lies beneath an area, worked out from the layers (blendBackdrop)
struct SlintBackdrop {
    enum Kind {
        Unknown, // partly covered, changeable, or drawn by something not modelled
        Nothing, // no pixel: the bottom of the document or of an isolated group
        Color,   // one opaque colour everywhere
        Opaque,  // opaque everywhere, but not (known to be) of one colour
    };
    Kind kind = Unknown;
    QRgb color = 0; // Color only

    bool isColor() const { return kind == Color; }
};

// A blend mode over one known opaque colour: maps a source colour to the
// colour that gives the same picture when it is drawn normally
struct SlintBlendFold {
    QPsdBlend::Mode mode = QPsdBlend::Normal;
    QRgb backdrop = 0;
};

// How a layer with a blend mode is drawn (planBlend)
struct SlintBlendPlan {
    bool exact = false; // Photoshop's result: the blend mode is not reported
    std::optional<SlintBlendFold> fold; // form C: recolour the layer
    // Form B: draw the layer in this colour, its opacity times opacityFactor
    std::optional<QRgb> flatColor;
    qreal opacityFactor = 1;
};

struct SlintBlendContent;
struct SlintBlendLeaf;

// The colours a layer is drawn in, as far as a fold depends on them
enum class SlintSource {
    Flat,     // every element has one colour
    Gradient, // interpolated between stops
    Pixels,   // an image of several colours
    Other,    // a fill Slint does not draw by colour (pattern, emoji, ...)
};

// The pixels of an image within area (image coordinates)
struct SlintPixels {
    bool empty = true;     // every pixel is transparent
    bool opaque = true;    // every pixel is opaque
    bool flat = true;      // every pixel has the same alpha
    bool hard = true;      // no pixel is partly transparent
    bool oneColor = true;  // the visible pixels have one colour
    QRgb color = 0;        // the colour of the first visible pixel, with its alpha
    QRect bounds;          // of the visible pixels
};

bool slintHasSpecialBlending(const QPsdAbstractLayerItem *item);
bool slintHasEffects(const QPsdAbstractLayerItem *item);
bool slintDrawsMoreThanLayers(const QPsdAbstractLayerItem *item);
bool slintHasMask(const QPsdAbstractLayerItem *item);
bool slintIsClipped(const QPsdExporterTreeItemModel *model, const QModelIndex &index);
bool slintIsChangeable(const QPsdExporterTreeItemModel::ExportHint &hint);
SlintPixels slintScanPixels(const QImage &source, const QRect &area);
SlintSource slintBlendSource(const QPsdAbstractLayerItem *item, const QGradient *gradient, QList<QRgb> *colors);

// slintadjust.cpp

// How an adjustment layer is drawn (planAdjustments)
struct SlintAdjustPlan {
    enum Form {
        Omitted, // not at all, and reported
        Nothing, // hidden or neutral: there is nothing to draw
        Recolor, // the covered elements are written in the adjusted colours
        Patch,   // a Rectangle of one colour in place of a rectangular mask
    };
    Form form = Omitted;
    bool exact = false; // Photoshop's result: the adjustment is not reported
    QRgb color = 0;     // Patch only
    QRect rect;         // Patch only, document coordinates
};

struct SlintAdjustLeaf;
QList<QRgb> slintAdjustColors(const QPsdAdjustmentLayerItem *adjustment, const QList<QRgb> &colors);

} // namespace SlintExport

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
    // The colour and gradient overlays of a layer. On an image layer: the
    // colorize property of its Image and further Images of the same source
    // (slintimage.cpp)
    struct ImageOverlays {
        QList<SlintExport::SlintOverlay> drawn; // bottom-most first
        bool color = false;    // the colour overlays are drawn, all of them
        bool gradient = false; // the gradient overlays are drawn, all of them

        explicit ImageOverlays(const QPsdAbstractLayerItem *item);
    };
    void outputImageOverlays(const QPsdImageLayerItem *image, const ImageOverlays &overlays, const QString &name, Element *element) const;
    bool outputFolder(const QModelIndex &folderIndex, Element *element, ImportData *imports, ExportData *exports) const;
    bool outputText(const QModelIndex &textIndex, Element *element, ImportData *imports) const;
    bool outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports, const QString &base = u"Rectangle"_s) const;
    // The stroke of a rectangle shape as the border of its Rectangle, and the
    // stroke of a path shape on its Path (slintstroke.cpp)
    void outputShapeBorder(const QPsdShapeLayerItem *shape, Element *element) const;
    void outputPathStroke(const QPsdShapeLayerItem *shape, Element *element) const;
    // The vector strokes those two leave out (dashes on a rectangle, a gradient
    // on a path, any stroke of a gradient-filled shape) and the gradient stroke
    // effect of a shape, as an element of their own on top of the fill
    // (slintstroke.cpp). For the output of outputShape() and
    // outputShapeEffects()
    void outputVectorStroke(const QPsdShapeLayerItem *shape, Element *element) const;
    void outputStrokeEffect(const QPsdShapeLayerItem *shape, Element *element) const;
    Element strokeElement(const SlintExport::SlintStroke &stroke, const QPointF &origin) const;
    Element *pathStrokeParent(const QPsdShapeLayerItem *shape, Element *element) const;
    static void unclipContent(Element *element);
    // Takes the fill opacity off the element when effects are drawn in it
    // (slinteffects.cpp)
    void outputFillOpacity(const QPsdShapeLayerItem *shape, Element *element) const;
    // The diamond gradient fill of a rectangle shape, as children of the
    // shape's Rectangle: one linear gradient per quadrant (slintshape.cpp)
    void outputDiamondFill(const QPsdShapeLayerItem *shape, Element *element) const;
    // Calls add with the Rectangle to put a fill made of elements into: element,
    // the Rectangle of the shape, or one below its border (slintshape.cpp)
    void outputFillContent(const QPsdShapeLayerItem *shape, Element *element, const std::function<void(Element *)> &add) const;
    // A tiled pattern (slintpattern.cpp)
    struct Pattern {
        QString id;
        qreal scale = 1;
        qreal angle = 0; // degrees, counterclockwise
        QPointF phase;
        qreal opacity = 1;
    };
    std::optional<Element> patternElement(const Pattern &pattern, const QRectF &area) const;
    void outputPatternFill(const QPsdShapeLayerItem *shape, Element *element) const;
    std::optional<Element> patternOverlayElement(const QPsdShapeLayerItem *shape, const QRectF &bounds, bool *hides) const;
    // The drop shadow of a rectangle shape without effect descriptors (Figma),
    // and the effects of a PSD shape on the output of outputShape()
    // (slinteffects.cpp)
    void outputShapeShadow(const QPsdShapeLayerItem *shape, Element *element) const;
    void outputShapeEffects(const QModelIndex &shapeIndex, Element *element) const;
    void outputShapeOverlays(const QPsdShapeLayerItem *shape, Element *target, QList<Element> *onTop) const;
    void outputShapeShadows(const QModelIndex &shapeIndex, Element *target) const;
    bool outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const;
    static const Element *imageElement(const Element &element);
    // The drop shadow, outer glow, inner shadow and inner glow of an image
    // layer whose pixels fill its rect, as Rectangles behind and on top of its
    // element (slintimage.cpp)
    void outputImageShadows(const QModelIndex &imageIndex, const QString &imageName, Element *element) const;
    // What outputImageShadows() puts over the Image for a centre inner glow and
    // for a satin (slintinnerglow.cpp); no satin: it stays reported. pixels is
    // the one colour of the layer
    Element centerGlowElement(const QColor &color, qreal size, qreal inset) const;
    std::optional<Element> satinElement(const QPsdAbstractLayerItem *item, const std::optional<QColor> &pixels,
                                        qreal inset, bool *corners) const;
    // The edges of a smooth bevel or emboss on such a layer, over everything
    // else (slintbevel.cpp); empty: it stays reported as a whole
    QList<Element> bevelElements(const QPsdAbstractLayerItem *item, QStringList *omitted) const;
    void outputClip(const SlintExport::SlintClip &clip, Element *element) const;
    void wrapInClip(const QModelIndex &index, const SlintExport::SlintClip &clip, Element *element) const;
    // Layer masks, and the density and feather of a shape's vector mask
    // (slintmask.cpp)
    QRect maskArea(const QModelIndex &index) const;
    SlintExport::SlintLayerMask layerMaskClip(const QModelIndex &index) const;
    bool exportsProperties(const QModelIndex &index) const;
    std::optional<SlintExport::SlintClip> drawnLayerClip(const QModelIndex &index) const;
    bool drawsAllLimits(const QModelIndex &index) const;
    void outputSoftVectorMask(const QModelIndex &index, Element *element) const;
    // What the output functions drew of the current layer's attributes,
    // reset by traverseTree() for every layer it emits
    struct Drawn {
        bool colorOverlay = false;    // every colour overlay of an image or shape layer
        bool gradientOverlay = false; // every gradient overlay of an image or shape layer
        bool fillHidden = false;  // a drawn overlay covers the fill of a shape layer
        bool diamondFill = false; // outputDiamondFill()
        bool patternFill = false; // outputPatternFill()
        bool dropShadow = false; // a drop shadow on a Rectangle or Text
        bool stroke = false;     // the stroke effect as a border
        bool vectorStroke = false; // outputVectorStroke(), or a gradient border
        bool strokeDash = false;   // the dashes of a stroke drawn by outputPathStroke()
        bool groupClip = false;  // the vector mask drawn as a native clip
        bool layerMask = false;  // the layer mask drawn as a native clip
        bool vectorMaskDensity = false; // outputSoftVectorMask()
        bool vectorMaskFeather = false; // outputSoftVectorMask()
        QList<SlintExport::SlintEffect> imageEffects; // outputImageShadows(), outputShapeShadows(), a pattern overlay
        bool blend = false;      // the blend mode, exactly (planBlend)
        bool nativeElement = false; // a Native hint element draws no shape
    };
    mutable Drawn drawn;
    // SlintExport::slintLayerEffects() without the effects in
    // drawn.imageEffects. It hides the free function in the members of this
    // class on purpose: reportOmissions() reports only what is left to report
    QList<SlintExport::SlintEffect> slintLayerEffects(const QPsdAbstractLayerItem *item) const;
    // Inside the master content of an instance (outputFolder): the content
    // is a second copy, so its export ids are left out
    mutable int inlinedInstanceDepth = 0;

    // Blend modes (slintblend.cpp). blendBackdrop() answers which single
    // opaque colour lies beneath the layer at index within rect (document
    // coordinates); clip rect to the canvas first
    SlintExport::SlintBackdrop blendBackdrop(const QModelIndex &index, const QRect &rect) const;
    SlintExport::SlintBlendPlan planBlend(const QModelIndex &index) const;
    void applyBlend(const SlintExport::SlintBlendPlan &plan, const QModelIndex &index, Element *element) const;
    // The folds of the blended groups around the current layer, outermost first
    mutable QList<SlintExport::SlintBlendFold> groupFolds;
    SlintExport::SlintBlendContent blendContent(const QModelIndex &index, const QRect &rect) const;
    bool blendLayersBelow(const QModelIndex &parent, int row, const QRect &rect,
                          QList<SlintExport::SlintBlendContent> *contents) const;
    static const QGradient *blendGradient(const QPsdAbstractLayerItem *item);
    QRect blendExtents(const QModelIndex &index) const;
    QRect blendBounds(const QModelIndex &index) const;
    bool blendLeaves(const QModelIndex &folder, qreal opacity, QList<SlintExport::SlintBlendLeaf> *leaves) const;

    // Hides the function of the base class on purpose: reportShapeOmissions()
    // names every stroke attribute that a Rectangle's border or a Path's plain
    // stroke lacks, and those that are drawn (drawn.vectorStroke,
    // drawn.strokeDash) are not reported (slintstroke.cpp)
    using QPsdExporterPlugin::reportUnsupported;
    void reportUnsupported(const QPsdAbstractLayerItem *item, const QString &attribute) const;

    // Adjustment layers (slintadjust.cpp), planned before anything is output:
    // an adjustment changes the elements of the layers beneath it
    void planAdjustments(const QModelIndex &parent) const;
    SlintExport::SlintAdjustPlan planAdjustment(const QModelIndex &index, QList<SlintExport::SlintAdjustLeaf> *leaves) const;
    bool adjustCovered(const QModelIndex &index, QList<SlintExport::SlintAdjustLeaf> *leaves) const;
    bool adjustLeaves(const QModelIndex &index, bool translucent, QList<SlintExport::SlintAdjustLeaf> *leaves) const;
    SlintExport::SlintBlendContent adjustContent(const QModelIndex &index, const QRect &rect) const;
    void applyAdjustments(const QModelIndex &index, Element *element) const;
    void outputAdjustment(const QModelIndex &index, Element *parent) const;
    mutable QHash<QModelIndex, SlintExport::SlintAdjustPlan> adjustPlans;
    // The adjustments that recolour a layer, bottom first
    mutable QHash<QModelIndex, QList<QModelIndex>> adjustedBy;

    void reportOmissions(const QModelIndex &index) const;
    void reportTextOmissions(const QPsdTextLayerItem *text) const;
    void reportShapeOmissions(const QPsdShapeLayerItem *shape) const;
    // A layer with the Native hint and the layers below it (slint.cpp)
    void reportNativeOmissions(const QModelIndex &index) const;
    void reportNativeChildren(const QModelIndex &index) const;

    bool saveTo(const QString &baseName, Element *element, const ImportData &imports, const ExportData &exports) const;
};

QT_END_NAMESPACE

#endif // SLINTEXPORTER_P_H
