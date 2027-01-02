// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdexporterplugin.h>
#include <QtPsdExporter/qpsdimagestore.h>

#include <QtCore/QCborMap>
#include <QtCore/QDir>
#include <QtCore/QQueue>
#include <QtCore/QRegularExpression>
#include <QtCore/QTextBoundaryFinder>

#include <algorithm>
#include <cmath>
#include <functional>
#include <array>
#include <optional>
#include <utility>

#include <QtGui/QBrush>
#include <QtGui/QConicalGradient>
#include <QtGui/QLinearGradient>
#include <QtGui/QRadialGradient>
#include <QtGui/QFontMetricsF>
#include <QtGui/QPen>
#include <QtGui/QRawFont>
#include <QtGui/QImage>
#include <QtGui/QTextLayout>

#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/qpsdbevleffect.h>
#include <QtPsdCore/qpsddescriptor.h>
#include <QtPsdCore/qpsdenum.h>
#include <QtPsdCore/QPsdEngineDataParser>
#include <QtCore/QCborArray>
#include <QtPsdCore/qpsdiglweffect.h>
#include <QtPsdCore/qpsdoglweffect.h>
#include <QtPsdCore/qpsdshadoweffect.h>
#include <QtPsdCore/qpsdtypetoolobjectsetting.h>
#include <QtPsdCore/qpsdunitfloat.h>
#include <QtPsdCore/qpsdvectorstrokedata.h>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdGui/qpsdadjustments.h>
#include <QtPsdGui/qpsdgradientsampler.h>
#include <QtPsdGui/qpsdlistmarker.h>
#include <QtPsdGui/qpsdtextwarp.h>

QT_BEGIN_NAMESPACE

// What React Native cannot draw stays unsupported: the layer keeps its own
// native element and only the attribute is left out, reported through
// QPsdExporterPlugin::reportUnsupported() (a warning and a line of
// unsupported_attributes.txt naming the layer and the attribute). An
// adjustment layer has no element: one the filter style redoes is a filter
// on a View around the layers it changes (applyAdjustmentFilter()), one
// react-native-svg filter primitives redo is a Filter on a G holding those
// layers (outputAdjustmentPrimitives()), any other is reported with its kind
// and nothing is emitted.
// Nothing is rasterized from the Photoshop-merged composite; the only raster
// of the composite is the whole merged image of a document without layers.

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
    // Whether paragraphColumn() lays out the paragraphs of the text:
    // horizontal box text without list items (lists keep their own layout)
    static bool paragraphsDrawnNatively(const QPsdTextLayerItem *text);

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
        // Elements the parent draws right below and above this one (the
        // boxShadow Views of an image layer, layerShadowStyles())
        QList<Element> below;
        QList<Element> above;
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
    bool isFlattenedPassThroughGroup(const QModelIndex &index) const;
    bool outputPassThroughChildren(const QModelIndex &groupIndex, const QModelIndex &parentIndex, Element *element, ImportData *imports, ExportData *exports) const;
    // The layers of a group or of the document, bottom to top, with the
    // clipping groups among them (a base and the layers clipped to it)
    bool outputChildren(const QModelIndex &parentIndex, Element *element, ImportData *imports, ExportData *exports) const;
    // The raster layer mask of a layer drawn as an Svg: a react-native-svg Mask
    // (origin: the document position of the Svg's coordinate origin)
    bool outputLayerMask(const QPsdAbstractLayerItem *item, Element *svg, const QPointF &origin) const;
    // The layers drawn inside the clip of their base (outputChildren())
    mutable QSet<const QPsdAbstractLayerItem *> clippedNatively;
    // Adjustment layers drawn as a filter on what they change
    // (applyAdjustmentFilter())
    mutable QSet<const QPsdAbstractLayerItem *> adjustedNatively;
    // (origin: the document position the elements below are relative to)
    bool applyAdjustmentFilter(const QModelIndex &index, QList<Element> *below, qsizetype first, const QPointF &origin, ImportData *imports) const;
    QPointF contentOrigin(const QModelIndex &parentIndex) const;
    // Threshold, Gradient Map and the per-channel kinds as react-native-svg filters
    bool outputAdjustmentPrimitives(const QPsdAdjustmentLayerItem *adjustment, qreal opacity, bool masked, const QPointF &origin, QList<Element> *below, qsizetype first, ImportData *imports) const;
    // Draw below[first...] in one Svg with a filter made of primitives, through
    // the layer mask of item when masked
    bool drawFilteredSvg(const QPsdAbstractLayerItem *item, const QList<Element> &primitives, qreal opacity, bool masked, const QPointF &origin, QList<Element> *below, qsizetype first, ImportData *imports, bool *filtered) const;
    bool isOpaqueOver(const Element &e, const QRectF &area) const;
    bool isClippedToBase(const QModelIndex &index) const;
    // Box text whose paragraph settings one <Text> cannot hold (justified
    // lines, indents, paragraph spacing, mixed alignments) is a column of
    // paragraph <Text>s. paragraphColumn() lays it out (nothing when the
    // layer stays one <Text>), applyParagraphColumn() makes the finished
    // <Text> of outputText() that column.
    struct ParagraphSpan {
        qsizetype run = 0;       // index into the runs of outputText()
        QString text;
        qreal extraSpacing = 0;  // letter spacing on top of the run's
    };
    struct ParagraphBlock {      // one <Text> of the column
        QList<StyleProperty> styles;
        QList<ParagraphSpan> spans;
    };
    struct ParagraphLine {       // one line, for the decoration bars
        qsizetype start = 0;     // in the text of the runs put together
        qsizetype end = 0;       // without the line's trailing blanks
        int row = 0;             // lines above it
        qreal space = 0;         // paragraph spacing above it
        QList<qreal> x;          // of the cursor positions start .. end, from the box's left
    };
    struct ParagraphColumn {
        QList<ParagraphBlock> blocks;
        QList<ParagraphLine> lines;
    };
    std::optional<ParagraphColumn> paragraphColumn(const QPsdTextLayerItem *text, const QList<QPsdTextLayerItem::Run> &runs, qsizetype textStart, qreal width) const;
    static void applyParagraphColumn(const ParagraphColumn &column, const QList<QPsdTextLayerItem::Run> &runs, Element *element);
    bool outputText(const QModelIndex &textIndex, Element *element, ImportData *imports) const;
    // Warped text, one react-native-svg text per glyph with the affine
    // transform the warp gives it; false when the text stays flat
    bool outputWarpedText(const QModelIndex &textIndex, const QList<QPsdTextLayerItem::Run> &runs, Element *element, ImportData *imports) const;

    // Vertical point text as a column (verticalTextDrawn()): the <Text>
    // turned a quarter clockwise, or per-character <Text>s for the upright
    // CJK glyphs; false when the text is not drawn that way
    bool outputVerticalText(const QModelIndex &textIndex, const QList<QPsdTextLayerItem::Run> &runs, Element *element, ImportData *imports) const;
    // Set while outputVerticalText() lays the line out with outputText()
    mutable bool verticalTextLine = false;
    QList<StyleProperty> textRunStyles(const QPsdTextLayerItem::Run &run) const;
    // A text layer with list items as a column of paragraphs, each list item
    // a row of its marker and its text (outputText())
    void outputListItems(const QPsdTextLayerItem *text, const QList<QPsdTextLayerItem::Run> &runs, Element *element) const;
    bool outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports) const;
    // How the fill of a shape layer is drawn (shapeFill())
    enum class ShapeFill {
        Plain,      // a colour (backgroundColor, an SVG fill colour) or none
        Gradient,   // an SVG LinearGradient or RadialGradient (diamond, angle: a Pattern of shapes)
        Pattern,    // an SVG Pattern of the pattern image
        Omitted,    // left out (reported)
    };
    ShapeFill shapeFill(const QPsdShapeLayerItem *shape) const;
    QString outputSvgFill(const QPsdShapeLayerItem *shape, ShapeFill kind, Element *svg,
                          const std::function<QColor(const QColor &)> &color, bool *opaque) const;
public:
    // A colour, gradient or pattern overlay effect (layerOverlays())
    struct Overlay {
        int effect = 0;         // LayerEffect
        QPsdBlend::Mode blendMode = QPsdBlend::Normal;
        qreal opacity = 1;
        QColor color;
        QtPsdGui::GradientSpec spec;
        QByteArray gradientType = "Lnr ";
        qreal angle = 90;
        qreal scale = 1;
        QPointF offset;         // fraction of the reference box
        bool aligned = true;    // "Align with Layer" / "Link with Layer"
        QString patternId;
        QPointF patternPhase;
    };
private:
    // The overlays of item React Native draws (overlay effects), bottom to top
    // (handled: the LayerEffect bits that need no report, drawnOverlays())
    QList<Overlay> drawnOverlays(const QPsdAbstractLayerItem *item, int *handled = nullptr) const;
    int overlaysDrawnBits(const QPsdAbstractLayerItem *item) const
    {
        int handled = 0;
        drawnOverlays(item, &handled);
        return handled;
    }
    // The fill of an overlay: a colour, or the url() of a paint added to the Defs of svg
    QString outputOverlayPaint(const QPsdAbstractLayerItem *item, const Overlay &overlay, Element *svg) const;
    // The overlays of a shape drawn as an Svg path (outputShape())
    void outputShapeOverlays(const QPsdShapeLayerItem *shape, const Element &pathElement, Element *svg,
                             QList<Element> *inside, QList<Element> *blended) const;
    // The overlays of an image layer: Svgs drawn right above the Image
    void outputImageOverlays(const QModelIndex &imageIndex, const QString &imageName, Element *element, ImportData *imports) const;
    bool outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const;
    // Where the drop shadows, inner shadows and outer glows of a layer can
    // be drawn natively (layerShadowStyles())
    enum class ShadowTarget {
        None,       // nowhere: every one is reported
        View,       // the box of a View (boxShadow, inset for inner shadows)
        Text,       // the glyphs of a Text (textShadow*, one shadow)
    };
    // The boxShadow entries of a View target, outside the box and inset
    struct BoxShadows {
        QStringList outer;
        QStringList inset;
        // Drop and inner shadows blending other than Normal: each is a View
        // of its own with the mixBlendMode (appendBlendedShadows())
        struct Blended {
            QString entry;
            QString mixBlendMode;
            bool inset = false;
        };
        QList<Blended> blended;
    };
    // The blended shadows as Views of the box (box's position, size, opacity,
    // transform and corner radii) below (drop) and above (inner) element
    static void appendBlendedShadows(Element *element, const Element &box, const BoxShadows &shadows);
    BoxShadows outputShadows(const QPsdAbstractLayerItem *item, ShadowTarget target, Element *element) const;
    static void appendBoxShadow(Element *element, const QStringList &entries);
    // The inner glows and satins of an image layer as react-native-svg
    // filters over its pixels (innerEffectFilter())
    void outputInnerEffects(const QPsdAbstractLayerItem *item, const QString &imageName, Element *element,
                            ImportData *imports) const;
    // The inset boxShadow entries approximating the bevel and emboss of a
    // View target (outputBevel()); reported when left out
    QStringList outputBevel(const QPsdAbstractLayerItem *item, ShadowTarget target) const;
    // Append element to the children of parent between its below and above
    static void appendElement(Element *parent, Element element)
    {
        parent->children.append(std::exchange(element.below, {}));
        const QList<Element> above = std::exchange(element.above, {});
        parent->children.append(element);
        parent->children.append(above);
    }
    QString outputSvgStroke(const QPsdAbstractLayerItem *item, const QPsdBorder *effect, const QRectF &effectBox,
                            Element *svg, const std::function<QColor(const QColor &)> &color) const;
    void reportAdvancedBlending(const QPsdAbstractLayerItem *item) const;
    // drawn: false for a Native export hint, which draws none of the layer's
    // own content (fill, mask, effects, text), only its box (outputBase())
    void reportUnsupported(const QModelIndex &index, bool drawn = true) const;
    // One omitted attribute of item (QPsdExporterPlugin::reportUnsupported())
    void reportOmitted(const QPsdAbstractLayerItem *item, const QString &attribute) const
    {
        QPsdExporterPlugin::reportUnsupported(item, attribute);
    }
    QString outputPathData(const QPainterPath &path) const;
    // Underline and strikethrough of flat text as react-native-svg Rects at
    // Photoshop's position and thickness, in element->above
    // `lines`: the lines of a paragraph column (else those of the one <Text>)
    void outputTextDecorations(const QList<QPsdTextLayerItem::Run> &runs, bool wrap, qreal lineHeight, qreal baseline, Element *element, ImportData *imports, const QList<ParagraphLine> *lines = nullptr) const;

    bool traverseTree(const QModelIndex &index, Element *parent, ImportData *imports, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload = std::nullopt) const;
    bool saveTo(const QString &baseName, Element *element, const ImportData &imports, const ExportData &exports) const;

    // Arithmetic blend modes (Linear Dodge, Subtract, Divide, Linear Light,
    // Hard Mix, Pin Light, Vivid Light, Lighter Color) drawn with react-native-svg filters (outputArithmeticBlend())
    mutable QSet<const QPsdAbstractLayerItem *> blendedByFilter;
    bool isArithmeticBlendCandidate(const QModelIndex &index) const;
    std::optional<bool> outputArithmeticBlend(const QModelIndex &index, Element *element, qsizetype firstChild,
                                              ImportData *imports, ExportData *exports) const;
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

namespace {

// The blend mode of a group: Photoshop stores it in the section divider
// (lsdk, else lsct), and the layer record of a pass-through group may still
// say Normal, so the record is only the last resort.
QPsdBlend::Mode groupBlendMode(const QPsdAbstractLayerItem *item)
{
    const auto ali = item->record().additionalLayerInformation();
    for (const QByteArray &key : { QByteArray("lsdk"), QByteArray("lsct") }) {
        if (ali.contains(key)) {
            const auto mode = ali.value(key).value<QPsdSectionDividerSetting>().key();
            if (mode != QPsdBlend::Invalid)
                return mode;
        }
    }
    return item->record().blendMode();
}

// The blend mode a layer composites with; for a group the divider's.
QPsdBlend::Mode effectiveBlendMode(const QPsdAbstractLayerItem *item)
{
    return item->type() == QPsdAbstractLayerItem::Folder ? groupBlendMode(item) : item->record().blendMode();
}

bool isPlainBlendMode(QPsdBlend::Mode mode)
{
    return mode == QPsdBlend::PassThrough || mode == QPsdBlend::Normal || mode == QPsdBlend::Invalid;
}

// The React Native mixBlendMode value (React Native 0.82+, New Architecture)
// of a blend mode, empty when React Native has none.
QString mixBlendModeValue(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::Darken: return u"'darken'"_s;
    case QPsdBlend::Multiply: return u"'multiply'"_s;
    case QPsdBlend::ColorBurn: return u"'color-burn'"_s;
    case QPsdBlend::Lighten: return u"'lighten'"_s;
    case QPsdBlend::Screen: return u"'screen'"_s;
    case QPsdBlend::ColorDodge: return u"'color-dodge'"_s;
    case QPsdBlend::Overlay: return u"'overlay'"_s;
    case QPsdBlend::SoftLight: return u"'soft-light'"_s;
    case QPsdBlend::HardLight: return u"'hard-light'"_s;
    case QPsdBlend::Difference: return u"'difference'"_s;
    case QPsdBlend::Exclusion: return u"'exclusion'"_s;
    case QPsdBlend::Hue: return u"'hue'"_s;
    case QPsdBlend::Saturation: return u"'saturation'"_s;
    case QPsdBlend::Color: return u"'color'"_s;
    case QPsdBlend::Luminosity: return u"'luminosity'"_s;
    default: return {};
    }
}

// The mixBlendMode of a layer (not a group: outputFolder() emits a group's),
// empty for Normal and for modes React Native lacks (reportUnsupported()
// reports those). It goes on the layer's outer View, Svg, Image or Text, so
// the layer blends with what lies below inside the nearest isolated ancestor.
QString layerMixBlendMode(const QPsdAbstractLayerItem *item)
{
    if (!item || item->type() == QPsdAbstractLayerItem::Folder)
        return {};
    return mixBlendModeValue(item->record().blendMode());
}

// True when the layer or an ancestor has the Skip export hint (it is not
// exported at all, so nothing of it is reported); hidden layers are not skipped
bool isSkipped(const QPsdExporterTreeItemModel *model, const QModelIndex &index)
{
    for (QModelIndex i = index; i.isValid(); i = i.parent()) {
        if (model->layerHint(i).type == QPsdExporterTreeItemModel::ExportHint::Skip)
            return true;
    }
    return false;
}

bool hasBlendedShadow(const QPsdAbstractLayerItem *item);

// A layer or group a child of which blends with something other than Normal
bool hasBlendedDescendant(const QPsdExporterTreeItemModel *model, const QModelIndex &folder)
{
    for (int i = 0; i < model->rowCount(folder); ++i) {
        const QModelIndex child = model->index(i, 0, folder);
        const auto *item = model->layerItem(child);
        if (!item || !item->isVisible())
            continue;
        if (!isPlainBlendMode(effectiveBlendMode(item)) || hasBlendedShadow(item))
            return true;
        // blends inside a pass-through group reach this group's backdrop
        if (item->type() == QPsdAbstractLayerItem::Folder
            && groupBlendMode(item) == QPsdBlend::PassThrough
            && hasBlendedDescendant(model, child))
            return true;
    }
    return false;
}

// The fill opacity the content carries itself. Without effects the layer
// opacity and the fill opacity are one multiplication (displayOpacity()). With
// effects the style opacity is the layer opacity alone, which the effects keep,
// and the fill opacity goes onto the content: the fill colour's alpha, an Svg
// path's fillOpacity or a Text's colour alpha.
qreal contentFillOpacity(const QPsdAbstractLayerItem *item)
{
    return (!item->dropShadow().isEmpty() || !item->effects().isEmpty()) ? std::clamp(item->fillOpacity(), 0.0, 1.0) : 1.0;
}

QColor withContentOpacity(QColor color, qreal opacity)
{
    color.setAlphaF(color.alphaF() * opacity);
    return color;
}

} // namespace

bool QPsdExporterReactNativePlugin::outputBase(const QModelIndex &index, Element *element, QRect rectBounds) const
{
    QRect rect = computeBaseRect(index, rectBounds);

    // A child of a top-level artboard is made relative to the folder's rect,
    // but the artboard element sits at its artboard rect: move the child by
    // the difference or it lands outside the artboard (and its clip)
    if (rectBounds.isEmpty() && index.parent().isValid() && !index.parent().parent().isValid()) {
        const auto *parentItem = model()->layerItem(index.parent());
        const auto *parentFolder = dynamic_cast<const QPsdFolderLayerItem *>(parentItem);
        if (parentFolder && parentFolder->artboardRect().isValid())
            rect.translate(parentItem->rect().topLeft() - computeBaseRect(index.parent(), {}).topLeft());
    }

    element->styles.append({"position"_L1, "'absolute'"_L1});
    outputRect(rect, element, true);

    // A hidden layer or group stays in the tree but is not shown
    const auto *item = model()->layerItem(index);
    if (!model()->layerHint(index).visible || (item && !item->isVisible()))
        element->styles.append({"display"_L1, "'none'"_L1});

    if (auto opac = displayOpacity(item))
        element->styles.append({"opacity"_L1, *opac});
    if (const QString mix = layerMixBlendMode(item); !mix.isEmpty())
        element->styles.append({"mixBlendMode"_L1, mix});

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

    // An artboard clips what lies outside it
    if (folder->artboardRect().isValid())
        element->styles.append({"overflow"_L1, "'hidden'"_L1});

    // Pass-through emits nothing; other modes are native where React Native
    // has one (the omission of the rest is reported by reportUnsupported)
    const auto blend = groupBlendMode(folder);
    if (const QString mix = mixBlendModeValue(blend); !mix.isEmpty())
        element->styles.append({"mixBlendMode"_L1, mix});

    // A group that composites on its own (not pass-through) and holds blended
    // layers is its own blending backdrop
    if (blend != QPsdBlend::PassThrough && hasBlendedDescendant(model(), folderIndex))
        element->styles.append({"isolation"_L1, "'isolate'"_L1});

    return outputChildren(folderIndex, element, imports, exports);
}

namespace {

// ---- Text warp (Photoshop's Warp Text) --------------------------------------
// React Native has no glyph deformation. QPsdTextWarp::map() is Photoshop's
// warp of a point of the unwarped text (text space;
// QPsdTextLayerItem::transform() takes it to the document). SVG text cannot
// follow it inside a glyph, but every glyph can be its own react-native-svg
// <Text> with an affine `transform`, an affine map of the glyph's cell (its
// advance wide, baseline to cap height) fitted to the warp: the centre of the
// cell goes where the warp puts its centre column, and the matrix is the
// derivative of the warp across the cell (along the line: the difference over
// the advance; up the glyph: the least-squares line over the centre column),
// so the size, slant and rotation of the glyph follow the warp. Measured on
// the Photoshop composites of psd-zoo text_warp/ against the derivative at
// the centre alone and against a fit of the whole cell: this fit is the
// closest of the three, by score and by plain mean absolute error.
// What is left out is the curvature inside a glyph, reported as "text warp
// glyph shape". The text stays text: one character per <Text>, in the run's
// font; nothing is outlined or rasterized.
//
// Drawn for one line of horizontal point text when GlyphWarp has the
// geometry of the warp: QPsdTextWarp implements it (isSupported()), or it is
// an Arc with a vertical distortion. A vertical distortion of another style
// or together with a horizontal one, a vertical warp axis, Arch and custom
// meshes, warped paragraph, vertical or multi-line text, and text that cannot
// be split into characters (splitsIntoCharacters()) keep the flat <Text> and
// are reported as "text warp".
//
// One <Text> per character is only the same text where the characters of a
// line are laid out left to right one after the other, each shaped on its
// own. Right-to-left text would come out in storage order, mirrored, and a
// script with joining or reordering (Arabic, Syriac, N'Ko, the Indic
// scripts, ...) would lose its shaping. So the text has to be of scripts
// known to be safe to split, with no right-to-left character and no
// directional control; anything else keeps the flat <Text>, which the
// renderer shapes and orders as a whole.
bool splitsIntoCharacters(const QString &text)
{
    for (const char32_t ucs4 : text.toUcs4()) {
        switch (QChar::script(ucs4)) {
        case QChar::Script_Common:
        case QChar::Script_Inherited:
        case QChar::Script_Latin:
        case QChar::Script_Greek:
        case QChar::Script_Cyrillic:
        case QChar::Script_Armenian:
        case QChar::Script_Georgian:
        case QChar::Script_Han:
        case QChar::Script_Hiragana:
        case QChar::Script_Katakana:
        case QChar::Script_Bopomofo:
        case QChar::Script_Hangul:
            break;
        default:
            return false;
        }
        switch (QChar::direction(ucs4)) {
        case QChar::DirR:
        case QChar::DirAL:
        case QChar::DirAN:
        case QChar::DirLRE:
        case QChar::DirLRO:
        case QChar::DirRLE:
        case QChar::DirRLO:
        case QChar::DirPDF:
        case QChar::DirLRI:
        case QChar::DirRLI:
        case QChar::DirFSI:
        case QChar::DirPDI:
            return false;
        default:
            break;
        }
        // The marks are of script Common; LRM has direction L
        if (ucs4 == 0x200E || ucs4 == 0x200F || ucs4 == 0x061C)
            return false;
    }
    return true;
}

// Where the warp puts a point of the unwarped text (text space):
// QPsdTextWarp::map(), and the vertical distortion of an Arc, which
// QPsdTextWarp does not implement.
//
// The vertical distortion d = warpPerspectiveOther / 100 was measured on the
// Photoshop composite of psd-zoo text_warp/vdistort.psd (Arc, bend 30,
// distortion 50, the only file with one). The warp is a bicubic Bezier patch
// over the box like every other, and row j (0 top .. 3 bottom) of its control
// points is the row of the undistorted Arc scaled by 1 + d (2 j / 3 - 1), in
// x and in y, about the middle of the chord between the row's two ends: the
// rows become wider towards the bottom for d > 0 and stay arcs of the same
// angle. Drawn with the glyph outlines through this patch, the mean absolute
// error against that composite is 1.03 of 255; through the same kind of patch
// for hdistort.psd it is 1.02, and with the distortion ignored 5.89. Other
// bends and distortions follow the formula and are not measured; no other
// style is, so none is drawn with a vertical distortion.
class GlyphWarp
{
public:
    explicit GlyphWarp(const QPsdTextWarp &warp)
        : m_warp(warp)
        , m_valid(warp.isSupported())
    {
        if (m_valid || warp.style() != QPsdTextWarp::Style::Arc || warp.orientation() != Qt::Horizontal
            || qAbs(warp.horizontalDistortion()) > 0.001 || qAbs(warp.verticalDistortion()) <= 0.001)
            return;
        const QPsdTextWarp arc(warp.style(), warp.bend(), warp.box());
        if (!arc.isSupported()) // no text box
            return;
        m_points = arc.controlPoints();
        const qreal d = qBound(-1.0, warp.verticalDistortion() / 100.0, 1.0);
        for (int j = 0; j < 4; ++j) {
            const QPointF middle = (m_points.at(j * 4) + m_points.at(j * 4 + 3)) / 2.0;
            const qreal scale = 1.0 + d * (2.0 * j / 3.0 - 1.0);
            for (int i = 0; i < 4; ++i)
                m_points[j * 4 + i] = middle + (m_points.at(j * 4 + i) - middle) * scale;
        }
        m_valid = true;
    }

    bool isValid() const { return m_valid; }

    QPointF map(const QPointF &point) const
    {
        if (m_points.isEmpty())
            return m_warp.map(point);
        const auto bernstein = [](qreal t) {
            const qreal s = 1.0 - t;
            return std::array<qreal, 4> { s * s * s, 3.0 * s * s * t, 3.0 * s * t * t, t * t * t };
        };
        const QRectF box = m_warp.box();
        const auto u = bernstein((point.x() - box.left()) / box.width());
        const auto v = bernstein((point.y() - box.top()) / box.height());
        QPointF ret;
        for (int j = 0; j < 4; ++j) {
            for (int i = 0; i < 4; ++i)
                ret += u[i] * v[j] * m_points.at(j * 4 + i);
        }
        return ret;
    }

private:
    QPsdTextWarp m_warp;
    QList<QPointF> m_points; // of the vertically distorted Arc, else empty
    bool m_valid;
};

bool glyphTextWarp(const QPsdTextLayerItem *text)
{
    if (!text->isWarped() || text->orientation() == Qt::Vertical
        || text->textType() != QPsdTextLayerItem::TextType::PointText)
        return false;
    if (!GlyphWarp(text->textWarp()).isValid())
        return false;
    const QTransform t = text->transform();
    if (!t.isAffine() || qAbs(t.determinant()) < 0.000001)
        return false;
    QString all;
    for (const auto &run : text->runs()) {
        if (qAbs(run.baselineShift) > 0.001)
            return false;
        all += run.text;
    }
    all = all.trimmed();
    return !all.isEmpty() && !all.contains(u'\n') && !all.contains(u'\r') && !all.contains(QChar(0x2029))
        && splitsIntoCharacters(all);
}

// The react-native-svg element of warped text (outputWarpedText()); Text is
// imported as SvgText, React Native has a Text of its own
bool isWarpTextElement(const QString &type)
{
    return type == "SvgText"_L1;
}

void collectWarpTextImports(const QPsdExporterReactNativePlugin::Element *element, QStringList *imports)
{
    if (isWarpTextElement(element->type)) {
        const QString import = u"Text as SvgText"_s;
        if (!imports->contains(import))
            imports->append(import);
    }
    for (const auto &child : element->children)
        collectWarpTextImports(&child, imports);
}

// Photoshop's faux italic shears the regular glyphs by 10 degrees (measured
// on the Photoshop-merged composites of psd-zoo text/italic and
// text/faux_italic; see FauxItalicShear in src/psdwidget/qpsdtextitem.cpp)
constexpr qreal reactNativeFauxItalicShear = -0.17633; // tan(10 degrees)

// What of a text layer's transform, glyph scale (Photoshop's Horizontal and
// Vertical Scale) and faux italic the <Text> draws with the `transform`
// style about `transformOrigin` (the point of the first baseline Photoshop
// puts on the text origin), and what stays left out.
// QPsdTextLayerItem already sizes the font by the transform's scale across
// the baseline, so the transform is divided by it; the glyph scale and the
// faux italic shear act in text space before it. The linear part is drawn
// as rotate / skewX / scaleX / scaleY (a QR decomposition, which is exact
// for any 2D linear map). Only horizontal point text, unwarped and not on a
// path, is transformed: a paragraph box is stored as the document bounding
// box of its transformed frame, which has no untransformed size.
// Nested <Text> spans take no transform, so the glyph scale must be one for
// every run; a vertical glyph scale keeps Photoshop's line advance, which a
// scaleY would scale, and a shear moves every line below the first one
// sideways: both are drawn on one-line text only.
struct ReactNativeTextTransform
{
    bool drawn = false;             // the <Text> gets a transform
    qreal rotate = 0;               // degrees, clockwise on screen
    qreal skewX = 0;                // degrees
    qreal scaleX = 1;
    qreal scaleY = 1;
    bool fauxItalicDrawn = false;   // the shear replaces fontStyle 'italic'
    bool transformOmitted = false;  // "text transform"
    bool glyphScaleOmitted = false; // "glyph scale"
    bool fauxItalicOmitted = false; // "faux italic"
};

ReactNativeTextTransform reactNativeTextTransform(const QPsdTextLayerItem *text)
{
    ReactNativeTextTransform r;
    const QTransform t = text->transform();
    const bool linear = qAbs(t.m12()) > 0.001 || qAbs(t.m21()) > 0.001
        || qAbs(t.m11() - 1.0) > 0.001 || qAbs(t.m22() - 1.0) > 0.001;

    std::optional<std::pair<qreal, qreal>> glyphScale;
    bool mixedGlyphScale = false, anyGlyphScale = false;
    bool anyFauxItalic = false, allFauxItalic = true;
    QString glyphs;
    for (const auto &run : text->runs()) {
        if (qAbs(run.horizontalScale - 1.0) > 0.001 || qAbs(run.verticalScale - 1.0) > 0.001)
            anyGlyphScale = true;
        anyFauxItalic = anyFauxItalic || run.fauxItalic;
        if (run.text.trimmed().isEmpty())
            continue;
        glyphs += run.text;
        allFauxItalic = allFauxItalic && run.fauxItalic && !run.font.italic();
        const std::pair<qreal, qreal> s { run.horizontalScale > 0 ? run.horizontalScale : 1.0,
                                          run.verticalScale > 0 ? run.verticalScale : 1.0 };
        if (!glyphScale)
            glyphScale = s;
        else if (qAbs(glyphScale->first - s.first) > 0.001 || qAbs(glyphScale->second - s.second) > 0.001)
            mixedGlyphScale = true;
    }
    const QString trimmed = glyphs.trimmed();
    const bool oneLine = !trimmed.contains(u'\n') && !trimmed.contains(u'\r') && !trimmed.contains(QChar(0x2029));

    const bool transformable = text->textType() == QPsdTextLayerItem::TextType::PointText
        && text->orientation() == Qt::Horizontal && !text->isWarped() && text->textPath().isEmpty();
    if (!transformable) {
        r.transformOmitted = linear;
        r.glyphScaleOmitted = anyGlyphScale;
        r.fauxItalicOmitted = anyFauxItalic;
        return r;
    }

    // Text space -> document, without the scale across the baseline that
    // the font size already has
    QTransform m;
    if (linear) {
        const qreal across = std::hypot(t.m21(), t.m22());
        if (across > 0.001)
            m = QTransform(t.m11() / across, t.m12() / across, t.m21() / across, t.m22() / across, 0, 0);
        else
            r.transformOmitted = true;
    }
    if (anyGlyphScale) {
        if (mixedGlyphScale || !glyphScale) {
            r.glyphScaleOmitted = true;
        } else {
            qreal sy = glyphScale->second;
            if (qAbs(sy - 1.0) > 0.001 && !oneLine) {
                r.glyphScaleOmitted = true;
                sy = 1.0;
            }
            m = QTransform::fromScale(glyphScale->first, sy) * m;
        }
    }
    if (anyFauxItalic) {
        if (allFauxItalic && oneLine) {
            r.fauxItalicDrawn = true;
            m = QTransform(1, 0, reactNativeFauxItalicShear, 1, 0, 0) * m;
        } else {
            r.fauxItalicOmitted = true;
        }
    }

    // m = rotate(θ) · skewX(φ) · scale(sx, sy) in CSS order
    const qreal a = m.m11(), b = m.m12(), c = m.m21(), d = m.m22();
    const qreal sx = std::hypot(a, b);
    const qreal det = a * d - b * c;
    if (sx < 0.001 || qAbs(det) < 0.000001) {
        r.transformOmitted = r.transformOmitted || linear;
        r.glyphScaleOmitted = r.glyphScaleOmitted || anyGlyphScale;
        if (r.fauxItalicDrawn) {
            r.fauxItalicDrawn = false;
            r.fauxItalicOmitted = true;
        }
        return r;
    }
    r.rotate = qRadiansToDegrees(std::atan2(b, a));
    r.scaleX = sx;
    r.scaleY = det / sx;
    r.skewX = qRadiansToDegrees(std::atan((a * c + b * d) / det));
    r.drawn = qAbs(r.rotate) > 0.01 || qAbs(r.skewX) > 0.01
        || qAbs(r.scaleX - 1.0) > 0.0001 || qAbs(r.scaleY - 1.0) > 0.0001;
    return r;
}

// The attributes of a text layer a React Native <Text> leaves out or cannot
// draw like Photoshop, one entry each (empty when it draws them all). The
// text keeps its native <Text>; these are only reported. React Native has no
// warp, no vertical writing mode and no outline emboldening: faux bold is
// drawn with the family's bold face, whose glyphs differ from Photoshop's
// emboldened face. The transform, glyph scale and faux italic it draws only
// as far as reactNativeTextTransform() says (faux italic left out is drawn
// with the family's italic face, whose glyphs differ from Photoshop's slanted
// regular face), and only the first run's baseline shift is applied. List
// markers are drawn natively (outputListItems()), and colour emoji by the
// run's emoji font (the family Photoshop names, e.g. Noto Color Emoji) like
// any other glyphs.
QStringList reactNativeTextOmissions(const QPsdTextLayerItem *text)
{
    QStringList ret;
    if (text->isWarped())
        ret << (glyphTextWarp(text) ? u"text warp glyph shape"_s : u"text warp"_s);
    if (text->orientation() == Qt::Vertical)
        ret << u"vertical text"_s;
    const ReactNativeTextTransform transform = reactNativeTextTransform(text);
    // Warped text drawn glyph by glyph has the transform in every glyph's
    // matrix
    if (transform.transformOmitted && !glyphTextWarp(text))
        ret << u"text transform"_s;
    const auto runs = text->runs();
    if (runs.isEmpty())
        return ret;
    const qreal shift = runs.first().baselineShift;
    bool fauxBold = false, fauxItalic = false, scaled = false, mixedShift = false;
    for (const auto &run : runs) {
        fauxBold = fauxBold || run.fauxBold;
        fauxItalic = fauxItalic || run.fauxItalic;
        scaled = scaled || qAbs(run.horizontalScale - 1.0) > 0.001 || qAbs(run.verticalScale - 1.0) > 0.001;
        mixedShift = mixedShift || qAbs(run.baselineShift - shift) > 0.001;
    }
    if (fauxBold)
        ret << u"faux bold"_s;
    // (drawn by the transform style unless reactNativeTextTransform() left
    // them out)
    if (fauxItalic && transform.fauxItalicOmitted)
        ret << u"faux italic"_s;
    if (scaled && transform.glyphScaleOmitted)
        ret << u"glyph scale"_s;
    if (mixedShift)
        ret << u"baseline shift"_s;

    // What the <Text> style has no property for, or takes once for the whole
    // text: ligature flags, paragraph indents and spacing, the last line of
    // a justified paragraph
    // (Sharp, Crisp and Smooth are the ordinary smoothing of any text
    // renderer; None and Strong are the ones a <Text> cannot choose)
    switch (text->antiAliasMethod()) {
    case QPsdTextLayerItem::AntiAliasMethod::None: ret << u"anti-aliasing None"_s; break;
    case QPsdTextLayerItem::AntiAliasMethod::Strong: ret << u"anti-aliasing Strong"_s; break;
    default: break;
    }
    const auto nonZero = [](qreal v) { return qAbs(v) > 0.001; };
    bool ligatures = false, indent = false, spacing = false, lastLine = false;
    for (const auto &run : runs) {
        ligatures = ligatures || !run.ligatures || run.discretionaryLigatures;
        indent = indent || nonZero(run.firstLineIndent) || nonZero(run.startIndent) || nonZero(run.endIndent);
        spacing = spacing || nonZero(run.spaceBefore) || nonZero(run.spaceAfter);
        if (run.alignment & Qt::AlignJustify)
            lastLine = lastLine || run.justifyAll || run.lastLineAlignment != Qt::AlignLeft;
    }
    if (ligatures)
        ret << u"ligatures"_s;
    // Box text sets them with a <Text> per paragraph and per justified line
    // (paragraphColumn())
    if (QPsdExporterReactNativePlugin::paragraphsDrawnNatively(text))
        indent = spacing = lastLine = false;
    if (indent)
        ret << u"paragraph indent"_s;
    if (spacing)
        ret << u"paragraph spacing"_s;
    if (lastLine)
        ret << u"justified last line"_s;
    return ret;
}

// Ascent and descent the way a browser engine (Blink/Skia) and React Native
// lay out a line: the font's hhea ascender/descender scaled to the pixel
// size and rounded to whole pixels.
std::pair<qreal, qreal> lineAscentDescent(const QFont &font, qreal pixelSize)
{
    QRawFont raw = QRawFont::fromFont(font);
    if (raw.isValid() && raw.unitsPerEm() > 0) {
        const QByteArray hhea = raw.fontTable("hhea");
        // The em of the hhea values is the head table's unitsPerEm; QRawFont
        // reports a bitmap strike's ppem instead for a colour bitmap font
        // (Noto Color Emoji: 109, not 2048)
        qreal unitsPerEm = raw.unitsPerEm();
        const QByteArray head = raw.fontTable("head");
        if (head.size() >= 20) {
            const auto *h = reinterpret_cast<const uchar *>(head.constData());
            if (const int upem = (h[18] << 8) | h[19]; upem > 0)
                unitsPerEm = upem;
        }
        if (hhea.size() >= 8) {
            const auto *d = reinterpret_cast<const uchar *>(hhea.constData());
            const qint16 asc = qint16((d[4] << 8) | d[5]);
            const qint16 desc = qint16((d[6] << 8) | d[7]);
            if (asc > 0) {
                const qreal scale = pixelSize / unitsPerEm;
                return { std::round(asc * scale), std::round(qAbs(desc) * scale) };
            }
        }
        raw.setPixelSize(pixelSize);
        return { std::round(raw.ascent()), std::round(raw.descent()) };
    }
    QFont f = font;
    f.setPixelSize(qMax(1, qRound(pixelSize)));
    const QFontMetricsF fm(f);
    return { std::round(fm.ascent()), std::round(fm.descent()) };
}

// Height of the ascenders (the "d" glyph, or the cap height without one):
// Photoshop puts the first baseline of paragraph (box) text this far below
// the top of the box (same measure as the Flutter exporter)
qreal ascenderHeight(const QFont &font, qreal pixelSize)
{
    QRawFont raw = QRawFont::fromFont(font);
    if (pixelSize <= 0 || !raw.isValid() || raw.unitsPerEm() <= 0)
        return -1;
    raw.setPixelSize(raw.unitsPerEm());
    const qreal scale = pixelSize / raw.unitsPerEm();
    const QList<quint32> glyphs = raw.glyphIndexesForString(u"d"_s);
    qreal height = -1;
    if (glyphs.size() == 1 && glyphs.first() != 0)
        height = -raw.boundingRect(glyphs.first()).top() * scale;
    if (height <= 0)
        height = raw.capHeight() * scale;
    return height;
}

// Photoshop's line advance of a run in document pixels: its leading, else
// the paragraph's auto leading ratio times the font size, else 0 (natural)
qreal runLeading(const QPsdTextLayerItem::Run &run)
{
    if (run.lineHeight > 0)
        return run.lineHeight;
    if (run.autoLeading > 0)
        return run.autoLeading * run.font.pointSizeF();
    return 0;
}

// The character spacing of a text layer a React Native <Text> cannot draw
// like Photoshop, one entry each (reported, never rasterized). Tracking
// (letterSpacing), the leading (lineHeight) and one baseline shift for the
// whole text (the position of the <Text>) are drawn; measured on psd-zoo
// text/tracking, text/leading and text/baseline_shift against the
// Photoshop-merged composite.
//  - "superscript" / "subscript": Photoshop's FontBaseline 1 / 2 draws the
//    characters smaller and raised or lowered; a nested <Text> span has no
//    baseline offset, and QPsdTextLayerItem keeps them at full size on the
//    baseline.
//  - "manual kerning": a style run's Kerning (the space Photoshop adds at a
//    character pair) is not read into the runs.
//  - "kerning mode": AutoKerning false (metrics kerning off); a <Text>
//    always kerns with the font's metrics.
//  - "line leading": one lineHeight holds for every line of a <Text>, so
//    lines whose own leading differs from the layer's largest one advance by
//    the largest (the first line's leading never moves a line of point text,
//    but it is part of the largest).
QStringList reactNativeTextSpacingOmissions(const QPsdTextLayerItem *text)
{
    QStringList ret;
    bool superscript = false, subscript = false, manualKerning = false, kerningOff = false;
    const auto tysh = text->record().additionalLayerInformation().value("TySh").value<QPsdTypeToolObjectSetting>();
    const QByteArray engineDataData = tysh.textData().data().value("EngineData").toByteArray();
    if (!engineDataData.isEmpty()) {
        QPsdEngineDataParser::ParseError error;
        const auto engineData = QPsdEngineDataParser::parseEngineData(engineDataData, &error);
        if (!error) {
            const auto styleSheetSet = engineData.value("DocumentResources"_L1).toMap().value("StyleSheetSet"_L1).toArray();
            const QCborMap base = styleSheetSet.isEmpty()
                ? QCborMap() : styleSheetSet.first().toMap().value("StyleSheetData"_L1).toMap();
            const auto engineDict = engineData.value("EngineDict"_L1).toMap();
            const QString chars = engineDict.value("Editor"_L1).toMap().value("Text"_L1).toString();
            const auto styleRun = engineDict.value("StyleRun"_L1).toMap();
            const auto runArray = styleRun.value("RunArray"_L1).toArray();
            const auto lengths = styleRun.value("RunLengthArray"_L1).toArray();
            qint64 pos = 0;
            for (qsizetype i = 0; i < std::min(runArray.size(), lengths.size()); ++i) {
                const qint64 length = std::clamp<qint64>(lengths.at(i).toInteger(), 0, std::max<qint64>(0, chars.size() - pos));
                const QString part = chars.mid(pos, length);
                pos += length;
                // Spacing of white space only (a paragraph end) shows nothing
                if (part.trimmed().isEmpty() || part.trimmed() == QChar(0x03))
                    continue;
                QCborMap data = base;
                const auto own = runArray.at(i).toMap().value("StyleSheet"_L1).toMap().value("StyleSheetData"_L1).toMap();
                for (auto it = own.cbegin(); it != own.cend(); ++it)
                    data[it.key()] = it.value();
                const qint64 fontBaseline = data.value("FontBaseline"_L1).toInteger();
                superscript = superscript || fontBaseline == 1;
                subscript = subscript || fontBaseline == 2;
                manualKerning = manualKerning || qAbs(data.value("Kerning"_L1).toDouble()) > 0.001;
                kerningOff = kerningOff || data.value("AutoKerning"_L1).isFalse();
            }
        }
    }
    if (superscript)
        ret << u"superscript"_s;
    if (subscript)
        ret << u"subscript"_s;
    if (manualKerning)
        ret << u"manual kerning"_s;
    if (kerningOff)
        ret << u"kerning mode"_s;

    // The leading of every line after the first (the runs trimmed as
    // outputText() trims them); list items and warped or vertical text are
    // laid out otherwise
    auto runs = text->runs();
    while (!runs.isEmpty() && runs.first().text.trimmed().isEmpty())
        runs.removeFirst();
    while (!runs.isEmpty() && runs.last().text.trimmed().isEmpty())
        runs.removeLast();
    if (runs.isEmpty() || text->isWarped() || text->orientation() == Qt::Vertical)
        return ret;
    qreal largest = 0;
    for (const auto &run : std::as_const(runs)) {
        if (run.listLevel >= 0)
            return ret;
        largest = std::max(largest, runLeading(run));
    }
    QList<qreal> lineLeading { 0 };
    for (const auto &run : std::as_const(runs)) {
        QString s = run.text;
        s.replace(u'\r', u'\n');
        const QStringList pieces = s.split(u'\n');
        for (qsizetype p = 0; p < pieces.size(); ++p) {
            if (p > 0)
                lineLeading.append(0);
            if (!pieces.at(p).isEmpty())
                lineLeading.last() = std::max(lineLeading.last(), runLeading(run));
        }
    }
    for (qsizetype l = 1; l < lineLeading.size(); ++l) {
        // (an empty line takes the leading of the run it is in, which
        // Photoshop applies too; only lines with text are compared)
        if (lineLeading.at(l) > 0 && qAbs(lineLeading.at(l) - largest) > 0.01) {
            ret << u"line leading"_s;
            break;
        }
    }
    return ret;
}

// A JSX expression holding text as a JavaScript string literal
QString jsxText(const QString &text)
{
    QString ret;
    ret.reserve(text.size() + 4);
    ret += "{'"_L1;
    for (const QChar c : text) {
        switch (c.unicode()) {
        case '\\': ret += "\\\\"_L1; break;
        case '\'': ret += "\\'"_L1; break;
        case '\n': ret += "\\n"_L1; break;
        case '\r': ret += "\\n"_L1; break;
        case '\t': ret += "\\t"_L1; break;
        case 0x2028: ret += "\\u2028"_L1; break;
        case 0x2029: ret += "\\u2029"_L1; break;
        default: ret += c;
        }
    }
    ret += "'}"_L1;
    return ret;
}

// Photoshop's faux bold widens every advance by this fraction of the font
// size (FauxBoldAdvanceFactor in src/psdwidget/qpsdtextitem.cpp, measured
// from the Photoshop pixels of psd-zoo text/bold and text/faux_bold)
constexpr qreal fauxBoldAdvanceRatio = 0.0267;
// Faux bold of a face lighter than this is drawn with this weight: the 1/36
// em Photoshop's faux bold adds to the stems is about what Roboto Bold adds
// to Regular (psd-zoo text/faux_bold scores 99.3 with Bold, 98.1 without),
// while Black is much heavier than a faux bold Bold (text/bold scores 98.6
// with Black, 99.1 with Bold)
constexpr int fauxBoldWeight = 700;

// Extra space per character, in document pixels, that Photoshop puts after
// the glyphs of a run besides its tracking: faux bold's wider advances, and
// for All Caps the font's capital spacing ("cpsp", which Photoshop applies
// to All Caps text like QPsdTextItem does; React Native has no OpenType
// feature setting, so its average over the run's characters is spaced in)
qreal textRunExtraSpacing(const QPsdTextLayerItem::Run &run)
{
    const qreal size = run.font.pointSizeF();
    if (size <= 0)
        return 0;
    qreal extra = 0;
    if (run.fauxBold)
        extra += fauxBoldAdvanceRatio * size;
    if (run.fontCaps == 2) {
        QString text = run.text.toUpper();
        text.remove(u'\n');
        text.remove(u'\r');
        if (!text.isEmpty()) {
            // Measured at a large size for precision, scaled to the run's
            constexpr int measureSize = 1000;
            QFont font = run.font;
            font.setLetterSpacing(QFont::AbsoluteSpacing, 0);
            font.setPixelSize(measureSize);
            const auto width = [&text](const QFont &f) {
                QTextLayout layout(text, f);
                layout.beginLayout();
                QTextLine line = layout.createLine();
                layout.endLayout();
                return line.isValid() ? line.naturalTextWidth() : 0.0;
            };
            QFont capitalSpacing = font;
            capitalSpacing.setFeature(QFont::Tag("cpsp"), 1);
            extra += (width(capitalSpacing) - width(font)) / text.size() * size / measureSize;
        }
    }
    return extra;
}

// A letterSpacing value with extra spacing in it, to two decimals
qreal roundedSpacing(qreal v)
{
    return std::round(v * 100.0) / 100.0;
}

} // namespace

QList<QPsdExporterReactNativePlugin::StyleProperty> QPsdExporterReactNativePlugin::textRunStyles(const QPsdTextLayerItem::Run &run) const
{
    QList<StyleProperty> styles;
    const qreal fontSize = run.font.pointSizeF();
    styles.append({"fontFamily"_L1, u"'%1'"_s.arg(run.font.family())});
    styles.append({"fontSize"_L1, fontSize * fontScaleFactor});
    styles.append({"color"_L1, colorValue(run.color)});
    // QFont weights are CSS weights (100-900), as are React Native's
    int weight = run.font.weight();
    if (weight <= 0)
        weight = QFont::Normal;
    weight = std::clamp((weight + 50) / 100 * 100, 100, 900);
    // Faux bold: a heavier face (React Native has no outline emboldening;
    // the attribute stays reported, see reactNativeTextOmissions)
    if (run.fauxBold)
        weight = std::max(weight, fauxBoldWeight);
    if (weight != QFont::Normal)
        styles.append({"fontWeight"_L1, u"'%1'"_s.arg(weight)});
    if (run.font.italic() || run.fauxItalic)
        styles.append({"fontStyle"_L1, "'italic'"_L1});
    // Spacing Photoshop adds to every advance besides the tracking: faux
    // bold's wider advances, All Caps' capital spacing
    const qreal extraSpacing = textRunExtraSpacing(run) * fontScaleFactor;
    // Same reading of the font's letter spacing as the Flutter exporter
    qreal spacing = 0;
    if (run.font.letterSpacingType() == QFont::AbsoluteSpacing) {
        qreal ls = run.font.letterSpacing();
        // Photoshop's tracking is a whole number of 1/1000 em; QFont keeps
        // the spacing in 1/64 pixel, so snap to that to get 7.2, not 7.1875
        if (fontSize > 0)
            ls = std::round(ls / fontSize * 1000.0) * fontSize / 1000.0;
        if (qAbs(ls) > 0.01)
            spacing = ls * fontScaleFactor;
    } else if (run.font.letterSpacingType() == QFont::PercentageSpacing) {
        const qreal ls = run.font.letterSpacing();
        if (ls > 0.01 && qAbs(ls - 100.0) > 0.01)
            spacing = (ls - 100.0) / 100.0 * fontSize * fontScaleFactor;
    }
    if (qAbs(extraSpacing) > 0.01)
        styles.append({"letterSpacing"_L1, roundedSpacing(spacing + extraSpacing)});
    else if (spacing != 0)
        styles.append({"letterSpacing"_L1, spacing});
    if (run.underline && run.strikethrough)
        styles.append({"textDecorationLine"_L1, "'underline line-through'"_L1});
    else if (run.underline)
        styles.append({"textDecorationLine"_L1, "'underline'"_L1});
    else if (run.strikethrough)
        styles.append({"textDecorationLine"_L1, "'line-through'"_L1});
    if (run.fontCaps == 2)
        styles.append({"textTransform"_L1, "'uppercase'"_L1});
    else if (run.fontCaps == 1)
        styles.append({"fontVariant"_L1, "['small-caps']"_L1});
    return styles;
}

bool QPsdExporterReactNativePlugin::outputText(const QModelIndex &textIndex, Element *element, ImportData *imports) const
{
    Q_UNUSED(imports);
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));
    if (!text)
        return false;

    // The runs, with the text as a whole trimmed (not each run: the spaces
    // between runs are part of the text). `textStart` counts the characters
    // removed in front: the layer's softLineBreaks() count them too.
    auto runs = text->runs();
    qsizetype textStart = 0;
    while (!runs.isEmpty() && runs.first().text.trimmed().isEmpty()) {
        textStart += runs.first().text.size();
        runs.removeFirst();
    }
    while (!runs.isEmpty() && runs.last().text.trimmed().isEmpty())
        runs.removeLast();
    if (runs.isEmpty())
        return true;
    if (const qreal fo = contentFillOpacity(text); fo < 1.0) {
        for (auto &run : runs)
            run.color = withContentOpacity(run.color, fo);
    }
    {
        auto &first = runs.first().text;
        qsizetype i = 0;
        while (i < first.size() && first.at(i).isSpace())
            ++i;
        first.remove(0, i);
        textStart += i;
        auto &last = runs.last().text;
        qsizetype j = last.size();
        while (j > 0 && last.at(j - 1).isSpace())
            --j;
        last.truncate(j);
    }

    // What the text approximates and React Native cannot draw (reported
    // only when the layer has the non-default value)
    {
        QSet<int> alignments;
        QSet<qreal> leadings;
        bool justifyLimits = false;
        for (const auto &run : runs) {
            alignments.insert(int(run.alignment & Qt::AlignHorizontal_Mask));
            leadings.insert(run.lineHeight > 0 ? run.lineHeight : -1);
            if ((run.alignment & Qt::AlignJustify || run.justifyAll) && !qFuzzyCompare(run.maxWordSpacing, 1.33))
                justifyLimits = true;
        }
        // Box text set per paragraph (paragraphColumn()) aligns each
        // paragraph its own way and justifies within the layer's word
        // spacing limit
        const bool perParagraph = !verticalTextLine && paragraphsDrawnNatively(text);
        if (alignments.size() > 1 && !perParagraph)
            reportOmitted(text, u"mixed paragraph alignment"_s);
        if (leadings.size() > 1)
            reportOmitted(text, u"mixed leading"_s);
        if (!text->fractionalWidths())
            reportOmitted(text, u"fractional widths"_s);
        if (text->systemLayout())
            reportOmitted(text, u"system layout"_s);
        if (justifyLimits && !perParagraph)
            reportOmitted(text, u"justification spacing"_s);
        if (!text->textPath().isEmpty())
            reportOmitted(text, u"type on a path"_s);
    }

    // A warp GlyphWarp has the geometry of is drawn glyph by glyph
    if (outputWarpedText(textIndex, runs, element, imports))
        return true;
    // Vertical text is set as a column
    if (outputVerticalText(textIndex, runs, element, imports))
        return true;

    // One line advance for the whole layer: the largest of the runs
    qreal leading = 0;
    qreal maxSize = 0;
    for (const auto &run : runs) {
        leading = std::max(leading, runLeading(run));
        maxSize = std::max(maxSize, run.font.pointSizeF());
    }

    // Distance from the top of the <Text> to its first baseline, as the
    // renderer lays out the first line: each inline box is centred in the
    // line height (half leading above the ascent), the line's baseline is
    // the lowest of them.
    const qreal lineHeightOut = leading * fontScaleFactor;
    qreal baselineOffset = 0;
    bool firstLine = true;
    for (const auto &run : runs) {
        if (!firstLine)
            break;
        const qreal px = run.font.pointSizeF() * fontScaleFactor;
        const auto [a, d] = lineAscentDescent(run.font, px);
        const qreal half = leading > 0 ? (lineHeightOut - a - d) / 2.0 : 0;
        baselineOffset = std::max(baselineOffset, a + half);
        if (run.text.contains(u'\n') || run.text.contains(u'\r'))
            firstLine = false;
    }

    const auto &firstRun = runs.first();
    const Qt::Alignment hAlign = firstRun.alignment & Qt::AlignHorizontal_Mask;
    // Rotation, glyph scale and faux italic drawn with the transform style
    const ReactNativeTextTransform transform = reactNativeTextTransform(text);

    // Where Photoshop has the first baseline, and the box the text lays
    // out in, in document coordinates
    qreal left = 0;
    qreal width = 0;
    qreal baseline = 0;
    const QRectF frame = text->textFrame();
    if (text->textType() == QPsdTextLayerItem::TextType::ParagraphText && frame.isValid()) {
        // Box text wraps in the frame; the ascenders touch its top
        left = frame.x();
        width = frame.width();
        qreal ascender = -1;
        for (const auto &run : runs) {
            ascender = std::max(ascender, ascenderHeight(run.font, run.font.pointSizeF()));
            if (run.text.contains(u'\n') || run.text.contains(u'\r'))
                break;
        }
        baseline = frame.y() + (ascender > 0 ? ascender : maxSize * 0.75);
    } else {
        // Point text never wraps: a box wider than the text, anchored on
        // the text origin by the alignment
        const QPointF origin = text->textOrigin();
        width = std::ceil(text->bounds().width() * 1.25 + 2 * maxSize);
        // A transformed line is laid out untransformed: wide enough for it
        // whatever the rotation (bounds() is the document box of the
        // transformed text) and before its horizontal scale
        if (transform.drawn) {
            const QRectF b = text->bounds();
            width = std::ceil((std::hypot(b.width(), b.height()) * 1.25 + 2 * maxSize)
                              / qMin(1.0, qAbs(transform.scaleX)));
        }
        if (hAlign & Qt::AlignHCenter)
            left = origin.x() - width / 2.0;
        else if (hAlign & (Qt::AlignRight | Qt::AlignTrailing))
            left = origin.x() - width;
        else
            left = origin.x();
        baseline = origin.y();
    }
    // Baseline shift (positive = up); only the first run's (mixed shifts are
    // reported by reactNativeTextOmissions)
    baseline -= firstRun.baselineShift;

    // Parent-relative position, the same convention as computeBaseRect()
    QPointF offset;
    if (model()->layerHint(textIndex).type == QPsdExporterTreeItemModel::ExportHint::Merged) {
        offset = adjustRectForMerge(textIndex, QRect()).topLeft();
    } else if (textIndex.parent().isValid()) {
        if (const auto *parentItem = model()->layerItem(textIndex.parent()))
            offset = -QPointF(parentItem->rect().topLeft());
    }
    left += offset.x();
    baseline += offset.y();

    // Layout is on whole pixels: a centred point text gets an even box width,
    // so that the box's centre is the text origin, not half a pixel right
    int boxWidth = qRound(width * horizontalScale);
    int boxLeft = qRound(left * horizontalScale);
    if ((hAlign & Qt::AlignHCenter)
        && !(text->textType() == QPsdTextLayerItem::TextType::ParagraphText && frame.isValid())) {
        boxWidth += boxWidth % 2;
        boxLeft = qRound((text->textOrigin().x() + offset.x()) * horizontalScale) - boxWidth / 2;
    }

    // Box text whose paragraphs one <Text> cannot hold: its layout per
    // paragraph, which the decoration bars follow and the finished <Text> is
    // made into at the end (vertical text lays its line out as one <Text>)
    const std::optional<ParagraphColumn> column = verticalTextLine ? std::nullopt : paragraphColumn(text, runs, textStart, width);

    element->type = "Text"_L1;
    element->styles.append({"position"_L1, "'absolute'"_L1});
    element->styles.append({"left"_L1, boxLeft});
    // The renderer puts the baseline on a whole pixel below the (whole
    // pixel) top
    element->styles.append({"top"_L1, qRound(baseline * verticalScale) - qFloor(baselineOffset)});
    element->styles.append({"width"_L1, boxWidth});
    if (auto opac = displayOpacity(text))
        element->styles.append({"opacity"_L1, *opac});
    // Text does not go through outputBase(): its blend mode is set here
    if (const QString mix = layerMixBlendMode(text); !mix.isEmpty())
        element->styles.append({"mixBlendMode"_L1, mix});

    if (runs.size() == 1) {
        element->styles.append(textRunStyles(firstRun));
        element->textContent = jsxText(firstRun.text);
    } else {
        // The paragraph's font is the largest run's, so that its line box
        // holds every run; each run is a nested <Text> span
        auto largest = std::max_element(runs.cbegin(), runs.cend(), [](const auto &a, const auto &b) {
            return a.font.pointSizeF() < b.font.pointSizeF();
        });
        element->styles.append({"fontFamily"_L1, u"'%1'"_s.arg(largest->font.family())});
        element->styles.append({"fontSize"_L1, largest->font.pointSizeF() * fontScaleFactor});
        for (const auto &run : runs) {
            if (run.text.isEmpty())
                continue;
            Element span;
            span.type = "Text"_L1;
            span.styles = textRunStyles(run);
            span.textContent = jsxText(run.text);
            element->children.append(span);
        }
    }
    if (leading > 0)
        element->styles.append({"lineHeight"_L1, lineHeightOut});
    element->styles.append({"textAlign"_L1,
        horizontalAlignmentString(firstRun.alignment, {"'left'"_L1, "'right'"_L1, "'center'"_L1, "'justify'"_L1})});
    // Android adds the font's extra top/bottom padding unless told not to
    element->styles.append({"includeFontPadding"_L1, "false"_L1});
    if (transform.drawn) {
        // The faux italic shear is in the transform: the regular face, not
        // the family's italic one
        if (transform.fauxItalicDrawn) {
            const auto notItalic = [](const StyleProperty &s) { return s.name == "fontStyle"_L1; };
            element->styles.removeIf(notItalic);
            for (auto &span : element->children)
                span.styles.removeIf(notItalic);
        }
        // About the text origin on the first baseline, which the transform
        // keeps where Photoshop has it: the glyphs fan out from it as
        // Photoshop's do (psd-zoo text/rotated, horizontal_scale,
        // vertical_scale, faux_italic)
        const QPointF origin = text->textOrigin() + offset;
        const qreal pivotX = origin.x() * horizontalScale - boxLeft;
        const qreal pivotY = origin.y() * verticalScale
            - (qRound(baseline * verticalScale) - qFloor(baselineOffset));
        const auto num = [](qreal v) { return QString::number(qRound(v * 10000) / 10000.0); };
        const auto deg = [](qreal v) { return QString::number(qRound(v * 100) / 100.0); };
        QStringList ops;
        if (qAbs(transform.rotate) > 0.01)
            ops << u"{ rotate: '%1deg' }"_s.arg(deg(transform.rotate));
        if (qAbs(transform.skewX) > 0.01)
            ops << u"{ skewX: '%1deg' }"_s.arg(deg(transform.skewX));
        if (qAbs(transform.scaleX - 1.0) > 0.0001)
            ops << u"{ scaleX: %1 }"_s.arg(num(transform.scaleX));
        if (qAbs(transform.scaleY - 1.0) > 0.0001)
            ops << u"{ scaleY: %1 }"_s.arg(num(transform.scaleY));
        element->styles.append({"transform"_L1, u"[%1]"_s.arg(ops.join(", "_L1))});
        element->styles.append({"transformOrigin"_L1, u"'%1px %2px'"_s.arg(num(pivotX), num(pivotY))});
    }
    // A drop shadow (or outer glow) of the glyphs; nested spans inherit it
    outputShadows(text, ShadowTarget::Text, element);
    // List items: their markers and indents. A list layer becomes a column
    // of <Text>s that keep their textDecorationLine; the decoration Rects
    // follow the single <Text> of the other layers, or the lines of the
    // paragraph column it becomes
    // Vertical text turns the whole <Text> afterwards: its textDecorationLine
    // turns with the glyphs, so it is kept there
    const bool decorationRects = !verticalTextLine
        && std::any_of(runs.cbegin(), runs.cend(), [](const auto &r) { return r.underline || r.strikethrough; });
    if (decorationRects) {
        outputTextDecorations(runs, text->textType() == QPsdTextLayerItem::TextType::ParagraphText && frame.isValid(),
                              lineHeightOut, qRound(baseline * verticalScale), element, imports,
                              column ? &column->lines : nullptr);
    }
    if (std::any_of(runs.cbegin(), runs.cend(), [](const auto &run) { return run.listLevel >= 0; })) {
        outputListItems(text, runs, element);
        // The paragraphs' runs are set anew: the decoration Rects draw
        // their lines
        if (decorationRects) {
            const std::function<void(Element &)> strip = [&](Element &e) {
                e.styles.removeIf([](const StyleProperty &s) { return s.name == "textDecorationLine"_L1; });
                for (auto &child : e.children)
                    strip(child);
            };
            strip(*element);
        }
    }
    // Box text set per paragraph: the finished <Text> becomes the column
    if (column)
        applyParagraphColumn(*column, runs, element);
    return true;
}

bool QPsdExporterReactNativePlugin::paragraphsDrawnNatively(const QPsdTextLayerItem *text)
{
    if (text->textType() != QPsdTextLayerItem::TextType::ParagraphText || !text->textFrame().isValid()
        || text->orientation() == Qt::Vertical)
        return false;
    const auto runs = text->runs();
    return std::none_of(runs.cbegin(), runs.cend(), [](const auto &run) { return run.listLevel >= 0; });
}

namespace {
// Photoshop's paragraph settings of a paragraph: those of its first run
struct ParagraphSettings
{
    Qt::Alignment alignment;
    Qt::Alignment lastLineAlignment;
    bool justifyAll;
    qreal maxWordSpacing;
    qreal firstLineIndent;
    qreal startIndent;
    qreal endIndent;
    qreal spaceBefore;
    qreal spaceAfter;
};

ParagraphSettings paragraphSettings(const QPsdTextLayerItem::Run &run)
{
    return { run.alignment & Qt::AlignHorizontal_Mask, run.lastLineAlignment & Qt::AlignHorizontal_Mask,
             run.justifyAll, run.maxWordSpacing, run.firstLineIndent, run.startIndent, run.endIndent,
             run.spaceBefore, run.spaceAfter };
}

// The textAlign of a line Photoshop aligns `alignment`, the last line of a
// justified paragraph by its last-line alignment
QString lineTextAlign(Qt::Alignment alignment)
{
    if (alignment & Qt::AlignHCenter)
        return u"'center'"_s;
    if (alignment & (Qt::AlignRight | Qt::AlignTrailing))
        return u"'right'"_s;
    return u"'left'"_s;
}
} // namespace

// The layout of box text per paragraph. It is computed once, before the
// layer's <Text> is built, and is the one source of both what
// applyParagraphColumn() makes of that <Text> (the blocks) and where
// outputTextDecorations() draws the decoration bars (the lines). `textStart` is
// where the text of `runs` starts in the text of the layer's own runs.
std::optional<QPsdExporterReactNativePlugin::ParagraphColumn>
QPsdExporterReactNativePlugin::paragraphColumn(const QPsdTextLayerItem *text,
                                               const QList<QPsdTextLayerItem::Run> &runs,
                                               qsizetype textStart, qreal width) const
{
    if (!paragraphsDrawnNatively(text))
        return std::nullopt;

    // A forced line break (Shift+Enter) is a '\n' in the runs like a paragraph
    // end; softLineBreaks() tells them apart. It stays inside its paragraph,
    // as the line separator QTextLayout breaks a line at (one character as
    // well, so that the offsets hold); no block's text gets that character.
    const QList<qsizetype> softLineBreaks = text->softLineBreaks();
    // Whether the text starts, and ends, with a paragraph: not when the last
    // break of the blanks outputText() removed in front of it, or the first
    // one of those behind it, is a forced one
    bool textStartsParagraph = true;
    bool textEndsParagraph = true;
    {
        qsizetype textEnd = textStart;
        for (const auto &run : runs)
            textEnd += run.text.size();
        QString layerText;
        for (const auto &run : text->runs())
            layerText += run.text;
        const auto isBreak = [&](qsizetype i) { return layerText.at(i) == u'\n' || layerText.at(i) == u'\r'; };
        qsizetype before = textStart - 1;
        while (before >= 0 && !isBreak(before))
            --before;
        textStartsParagraph = before < 0 || !softLineBreaks.contains(before);
        qsizetype after = textEnd;
        while (after < layerText.size() && !isBreak(after))
            ++after;
        textEndsParagraph = after >= layerText.size() || !softLineBreaks.contains(after);
    }

    // The paragraphs, each the pieces of the runs between two paragraph ends;
    // an empty paragraph keeps one empty piece (its line). `start` is the
    // paragraph's offset in the text of the runs put together (a line break
    // counts as its characters).
    struct Piece
    {
        qsizetype run;
        QString text;
    };
    struct Paragraph
    {
        qsizetype start = 0;
        QList<Piece> pieces;
    };
    QList<Paragraph> paragraphs(1);
    qsizetype runStart = 0;
    for (qsizetype ri = 0; ri < runs.size(); ++ri) {
        QString t = runs.at(ri).text;
        for (const qsizetype soft : softLineBreaks) {
            const qsizetype i = soft - textStart - runStart;
            if (i >= 0 && i < t.size() && t.at(i) == u'\n')
                t[i] = QChar::LineSeparator;
        }
        qsizetype from = 0;
        for (qsizetype i = 0; i < t.size(); ++i) {
            if (t.at(i) != u'\n' && t.at(i) != u'\r')
                continue;
            if (i > from || paragraphs.last().pieces.isEmpty())
                paragraphs.last().pieces.append({ ri, t.mid(from, i - from) });
            if (t.at(i) == u'\r' && i + 1 < t.size() && t.at(i + 1) == u'\n')
                ++i;
            from = i + 1;
            paragraphs.append(Paragraph{ runStart + from, {} });
        }
        if (from < t.size())
            paragraphs.last().pieces.append({ ri, t.mid(from) });
        runStart += t.size();
    }
    if (paragraphs.last().pieces.isEmpty())
        paragraphs.removeLast();
    if (paragraphs.isEmpty())
        return std::nullopt;
    const auto settingsOf = [&](const Paragraph &paragraph) {
        return paragraphSettings(runs.at(paragraph.pieces.first().run));
    };

    // One <Text> holds all of it unless a paragraph is justified (React
    // Native widens only the word gaps and never the last line, Photoshop
    // spreads the letters past its word spacing limit and may stretch or
    // move the last line), indented or spaced, or the paragraphs differ in
    // alignment
    const auto nonZero = [](qreal v) { return qAbs(v) > 0.001; };
    bool needed = false;
    const Qt::Alignment firstAlignment = settingsOf(paragraphs.first()).alignment;
    for (const auto &paragraph : std::as_const(paragraphs)) {
        const ParagraphSettings s = settingsOf(paragraph);
        needed = needed || (s.alignment & Qt::AlignJustify) || s.alignment != firstAlignment
            || nonZero(s.firstLineIndent) || nonZero(s.startIndent) || nonZero(s.endIndent)
            || nonZero(s.spaceBefore) || nonZero(s.spaceAfter);
    }
    if (!needed)
        return std::nullopt;

    const auto num = [](qreal v) { return qRound(v * 100) / 100.0; };
    // The <Text> width the box text has, in output pixels
    const qreal boxWidth = qRound(width * horizontalScale);
    // Room a line set in a <Text> of its own gets past its width, so that a
    // line the browser measures a little wider than Qt does not wrap
    qreal maxPixelSize = 0;
    for (const auto &run : runs)
        maxPixelSize = std::max(maxPixelSize, run.font.pointSizeF() * fontScaleFactor);
    const qreal slack = std::ceil(2 * maxPixelSize);

    // The run's font as the renderer sets it, at `k` times the output size
    // (Qt lays out in 1/64 pixel)
    constexpr qreal k = 64;
    const auto layoutFont = [&](const QPsdTextLayerItem::Run &run) {
        QFont f = run.font;
        f.setPixelSize(std::max(1, qRound(run.font.pointSizeF() * fontScaleFactor * k)));
        f.setLetterSpacing(QFont::PercentageSpacing, 100);
        for (const auto &style : textRunStyles(run)) {
            if (style.name == "letterSpacing"_L1 && qAbs(style.value.toDouble()) > 0.001)
                f.setLetterSpacing(QFont::AbsoluteSpacing, style.value.toDouble() * k);
        }
        f.setWordSpacing(0);
        if (run.fontCaps == 2)
            f.setCapitalization(QFont::AllUppercase);
        else if (run.fontCaps == 1)
            f.setCapitalization(QFont::SmallCaps);
        return f;
    };

    ParagraphColumn column;
    int row = 0;        // lines above the next one
    qreal space = 0;    // paragraph spacing above the next line
    for (qsizetype p = 0; p < paragraphs.size(); ++p) {
        const auto &pieces = paragraphs.at(p).pieces;
        const qsizetype paragraphStart = paragraphs.at(p).start;
        const ParagraphSettings s = settingsOf(paragraphs.at(p));
        const bool justified = s.alignment & Qt::AlignJustify;
        const qreal startIndent = s.startIndent * horizontalScale;
        const qreal endIndent = s.endIndent * horizontalScale;
        // The first line of the text may follow a forced break
        const qreal firstIndent = p > 0 || textStartsParagraph ? s.firstLineIndent * horizontalScale : 0;
        // Photoshop adds the space after a paragraph and the space before the
        // next between them, nothing above the first one
        const qreal spaceAbove = p > 0 ? num((settingsOf(paragraphs.at(p - 1)).spaceAfter + s.spaceBefore) * verticalScale) : 0;
        space += spaceAbove;

        bool firstOfParagraph = true;
        const auto place = [&](ParagraphBlock block) {
            if (firstOfParagraph && nonZero(spaceAbove))
                block.styles.append({"marginTop"_L1, spaceAbove});
            firstOfParagraph = false;
            column.blocks.append(block);
        };
        // The paddings of a block the renderer wraps between the indents
        const auto indentPaddings = [&](ParagraphBlock *block) {
            if (nonZero(startIndent))
                block->styles.append({"paddingLeft"_L1, num(startIndent)});
            if (nonZero(endIndent))
                block->styles.append({"paddingRight"_L1, num(endIndent)});
        };

        if (pieces.size() == 1 && pieces.first().text.isEmpty()) {
            // An empty paragraph: its line
            ParagraphBlock block;
            block.styles.append({"textAlign"_L1, lineTextAlign(s.alignment)});
            indentPaddings(&block);
            block.spans.append({ pieces.first().run, u" "_s, 0 });
            place(block);
            ++row;
            continue;
        }

        // The line breaks, from the runs' fonts laid out in the widths
        // Photoshop gives the lines: the first line between the first-line
        // and the right indent, the others between the left and right ones
        QString all;
        QList<QTextLayout::FormatRange> formats;
        QList<qsizetype> pieceStart;
        for (const auto &piece : pieces) {
            QTextLayout::FormatRange range;
            range.start = all.size();
            range.length = piece.text.size();
            range.format.setFont(layoutFont(runs.at(piece.run)));
            formats.append(range);
            pieceStart.append(all.size());
            all += piece.text;
        }
        const auto pieceAt = [&](qsizetype i) {
            qsizetype index = 0;
            while (index + 1 < pieceStart.size() && pieceStart.at(index + 1) <= i)
                ++index;
            return index;
        };
        const qreal firstWidth = qMax<qreal>(0, boxWidth - startIndent - firstIndent - endIndent);
        const qreal otherWidth = qMax<qreal>(0, boxWidth - startIndent - endIndent);
        QTextLayout layout(all, formats.first().format.font());
        QTextOption option;
        option.setWrapMode(QTextOption::WordWrap);
        layout.setTextOption(option);
        layout.setFormats(formats);
        layout.beginLayout();
        QList<std::pair<qsizetype, qsizetype>> breaks;
        while (true) {
            QTextLine line = layout.createLine();
            if (!line.isValid())
                break;
            line.setLineWidth((breaks.isEmpty() ? firstWidth : otherWidth) * k);
            breaks.append({ line.textStart(), line.textStart() + line.textLength() });
        }
        layout.endLayout();
        if (breaks.isEmpty())
            breaks.append({ 0, all.size() });
        // A forced break right before the paragraph's end leaves an empty
        // line (QTextLayout makes one after a line separator at the end)
        const bool endsWithEmptyLine = all.endsWith(QChar::LineSeparator);

        // The spans of the characters [from, to) of the paragraph, one per
        // piece, for a <Text> the renderer wraps: a forced break is a '\n'
        const auto spansOf = [&](qsizetype from, qsizetype to) {
            QList<ParagraphSpan> spans;
            for (qsizetype i = 0; i < pieces.size(); ++i) {
                const qsizetype ps = std::max(pieceStart.at(i), from);
                const qsizetype pe = std::min(pieceStart.at(i) + pieces.at(i).text.size(), to);
                if (pe > ps)
                    spans.append({ pieces.at(i).run, all.mid(ps, pe - ps).replace(QChar::LineSeparator, u'\n'), 0 });
            }
            // A <Text> has no line after a '\n' at its end: the blank gives
            // the empty last line its height
            if (endsWithEmptyLine && to == all.size()) {
                if (spans.isEmpty())
                    spans.append({ pieces.last().run, u" "_s, 0 });
                else
                    spans.last().text += u' ';
            }
            return spans;
        };

        // Each line: where its characters are, and for a justified paragraph
        // its <Text>
        QList<ParagraphBlock> lineBlocks;
        for (qsizetype li = 0; li < breaks.size(); ++li) {
            // Plain variables: the lambdas below capture them (capturing
            // structured bindings needs C++20)
            const qsizetype ls = breaks.at(li).first;
            qsizetype le = breaks.at(li).second;
            const bool last = li + 1 == breaks.size();
            // A line a forced break ends is not stretched, whatever the
            // justification
            const bool forcedBreak = (le > ls && all.at(le - 1) == QChar::LineSeparator)
                || (last && p + 1 == paragraphs.size() && !textEndsParagraph);
            // The trailing blanks of a line hang over its edge
            while (le > ls && all.at(le - 1).isSpace())
                --le;
            const qreal lineWidth = li == 0 ? firstWidth : otherWidth;
            const qreal indent = startIndent + (li == 0 ? firstIndent : 0);
            ParagraphLine line;
            line.start = paragraphStart + ls;
            line.end = paragraphStart + le;
            line.row = row++;
            line.space = space;
            ParagraphBlock block;
            if (le <= ls) {
                block.styles.append({"textAlign"_L1, lineTextAlign(s.alignment)});
                block.spans.append({ pieces.at(pieceAt(ls)).run, u" "_s, 0 });
                lineBlocks.append(block);
                column.lines.append(line);
                continue;
            }

            // Natural width, space advances and gaps of the line
            QTextLayout natural(all.mid(ls, le - ls), formats.first().format.font());
            QList<QTextLayout::FormatRange> lineFormats;
            qreal spaceWidth = 0;
            int characters = 0;
            for (qsizetype i = ls; i < le; ++i) {
                const QFont font = formats.at(pieceAt(i)).format.font();
                if (lineFormats.isEmpty() || lineFormats.last().format.font() != font) {
                    QTextLayout::FormatRange r;
                    r.start = int(i - ls);
                    r.length = 0;
                    r.format.setFont(font);
                    lineFormats.append(r);
                }
                ++lineFormats.last().length;
                if (all.at(i).isSpace())
                    spaceWidth += QFontMetricsF(font).horizontalAdvance(all.at(i)) / k;
                if (!all.at(i).isLowSurrogate())
                    ++characters;
            }
            QTextOption noWrap;
            noWrap.setWrapMode(QTextOption::NoWrap);
            natural.setTextOption(noWrap);
            natural.setFormats(lineFormats);
            natural.beginLayout();
            QTextLine nl = natural.createLine();
            nl.setLineWidth(1e9);
            natural.endLayout();
            const qreal naturalWidth = nl.naturalTextWidth() / k;

            // A stretched line (all but the last of a justified paragraph,
            // the last too for justify-all) gets Photoshop's spacing
            // (QPsdTextLayerItem::justifiedSpacing()): the word gaps widen
            // within the word spacing limit, else the letters spread evenly;
            // the last line, and one a forced break ends, is aligned by the
            // last-line alignment (at the left for justify-all).
            QPsdTextLayerItem::JustifiedSpacing spacing;
            if (justified && !forcedBreak && (!last || s.justifyAll) && characters > 1) {
                spacing = QPsdTextLayerItem::justifiedSpacing(lineWidth - naturalWidth, spaceWidth,
                                                              characters - 1, s.maxWordSpacing);
            }
            const bool spread = spacing.letterSpacing > 0.001 || spacing.wordSpacing > 0.001;
            const QString align = spread ? u"'left'"_s : lineTextAlign(justified ? s.lastLineAlignment : s.alignment);
            // The spacing added after the character at `c`: CSS letter
            // spacing follows every character, the last one of the line gets
            // none (Photoshop spreads over the gaps between them)
            const auto extraAt = [&](qsizetype c) -> qreal {
                if (!spread || all.at(c).isLowSurrogate())
                    return 0;
                qsizetype next = c + 1;
                if (all.at(c).isHighSurrogate() && next < le)
                    ++next;
                if (next >= le)
                    return 0;
                qreal extra = spacing.letterSpacing;
                if (all.at(c).isSpace())
                    extra += spacing.wordSpacing * QFontMetricsF(formats.at(pieceAt(c)).format.font()).horizontalAdvance(all.at(c)) / k;
                return extra;
            };

            // Where the line's characters start, from the left of the box
            qreal x = indent;
            if (align == "'center'"_L1)
                x += (lineWidth - naturalWidth) / 2.0;
            else if (align == "'right'"_L1)
                x += lineWidth - naturalWidth;
            for (qsizetype c = ls; c <= le; ++c) {
                line.x.append(x + nl.cursorToX(int(c - ls)) / k);
                if (c < le)
                    x += extraAt(c);
            }
            column.lines.append(line);
            if (!justified)
                continue;

            // The line's <Text>: spans of the characters that share a run
            // and an added spacing
            block.styles.append({"textAlign"_L1, align});
            if (nonZero(indent))
                block.styles.append({"marginLeft"_L1, num(indent)});
            block.styles.append({"width"_L1, num(lineWidth + (align == "'left'"_L1 ? slack : 0))});
            qsizetype i = ls;
            while (i < le) {
                const qsizetype pi = pieceAt(i);
                const qreal extra = extraAt(i);
                qsizetype j = i + 1;
                if (all.at(i).isHighSurrogate() && j < le)
                    ++j;
                while (j < le && pieceAt(j) == pi && qAbs(extraAt(j) - extra) < 0.0005) {
                    ++j;
                    if (all.at(j - 1).isHighSurrogate() && j < le)
                        ++j;
                }
                block.spans.append({ pieces.at(pi).run, all.mid(i, j - i), num(extra) });
                i = j;
            }
            lineBlocks.append(block);
        }

        if (justified) {
            // Every line a <Text> of its own
            for (const auto &block : std::as_const(lineBlocks))
                place(block);
        } else if (!nonZero(firstIndent)) {
            // The renderer wraps the paragraph in the box between the indents
            ParagraphBlock block;
            block.styles.append({"textAlign"_L1, lineTextAlign(s.alignment)});
            indentPaddings(&block);
            block.spans = spansOf(0, all.size());
            place(block);
        } else {
            // A first-line indent: the first line in a <Text> of its own,
            // the rest of the paragraph wrapped by the renderer below it
            qsizetype firstEnd = breaks.first().second;
            while (firstEnd > 0 && all.at(firstEnd - 1).isSpace())
                --firstEnd;
            const QString align = lineTextAlign(s.alignment);
            ParagraphBlock first;
            first.styles.append({"textAlign"_L1, align});
            first.styles.append({"marginLeft"_L1, num(startIndent + firstIndent)});
            first.styles.append({"width"_L1, num(firstWidth + (align == "'left'"_L1 ? slack : 0))});
            first.spans = spansOf(0, firstEnd);
            if (first.spans.isEmpty())
                first.spans.append({ pieces.first().run, u" "_s, 0 });
            place(first);
            ParagraphBlock rest;
            rest.styles.append({"textAlign"_L1, align});
            indentPaddings(&rest);
            rest.spans = spansOf(breaks.first().second, all.size());
            if (!rest.spans.isEmpty())
                place(rest);
        }
    }
    return column;
}

// Makes the finished <Text> of box text the column of `column`: a View at the
// place of the <Text> holding one <Text> per block. Nothing is set anew: the
// View keeps the layer's box (place, width, opacity, blend, transform), every
// block <Text> every other style the <Text> has by now, and every span the
// styles its run's span has by now, so what outputText() did to them before
// (the decoration lines drawn as Rects, the faux italic drawn by the
// transform, the text shadow) holds for the column as it is.
void QPsdExporterReactNativePlugin::applyParagraphColumn(const ParagraphColumn &column,
                                                         const QList<QPsdTextLayerItem::Run> &runs, Element *element)
{
    static const QSet<QString> boxStyles = {
        u"position"_s, u"left"_s, u"top"_s, u"width"_s, u"opacity"_s, u"mixBlendMode"_s,
        u"transform"_s, u"transformOrigin"_s,
    };
    QList<StyleProperty> viewStyles;
    QList<StyleProperty> textStyles;
    for (const auto &style : std::as_const(element->styles)) {
        if (boxStyles.contains(style.name))
            viewStyles.append(style);
        else if (style.name != "textAlign"_L1)
            textStyles.append(style);
    }
    // The styles of each run's span (none when the <Text> is one run: its
    // styles are the <Text>'s own, which the blocks keep)
    QList<QList<StyleProperty>> spanStyles(runs.size());
    if (!element->children.isEmpty()) {
        qsizetype child = 0;
        for (qsizetype i = 0; i < runs.size() && child < element->children.size(); ++i) {
            if (!runs.at(i).text.isEmpty())
                spanStyles[i] = element->children.at(child++).styles;
        }
    }
    const auto letterSpacing = [](const QList<StyleProperty> &styles) -> std::optional<qreal> {
        for (const auto &style : styles) {
            if (style.name == "letterSpacing"_L1)
                return style.value.toDouble();
        }
        return std::nullopt;
    };
    const qreal textLetterSpacing = letterSpacing(textStyles).value_or(0);

    QList<Element> blocks;
    for (const auto &block : column.blocks) {
        Element t;
        t.type = "Text"_L1;
        t.styles = textStyles + block.styles;
        for (const auto &span : block.spans) {
            Element e;
            e.type = "Text"_L1;
            e.styles = spanStyles.value(span.run);
            if (qAbs(span.extraSpacing) > 0.001) {
                // On top of the spacing the run has
                const qreal base = letterSpacing(e.styles).value_or(textLetterSpacing);
                e.styles.removeIf([](const StyleProperty &s) { return s.name == "letterSpacing"_L1; });
                e.styles.append({"letterSpacing"_L1, qRound((base + span.extraSpacing) * 100) / 100.0});
            }
            e.textContent = jsxText(span.text);
            t.children.append(e);
        }
        // One span without a style of its own is the block's text
        if (t.children.size() == 1 && t.children.first().styles.isEmpty()) {
            t.textContent = t.children.first().textContent;
            t.children.clear();
        }
        blocks.append(t);
    }
    element->type = "View"_L1;
    element->styles = viewStyles;
    element->textContent.clear();
    element->children = blocks;
}

namespace {
// The marker font of a list item run, at the whole pixel size the marker is
// drawn at (as the Flutter exporter)
QFont listMarkerPixelFont(const QPsdTextLayerItem::Run &run)
{
    QFont font = run.listMarkerFont;
    font.setPixelSize(std::max(1, qRound(run.listMarkerFont.pointSizeF())));
    return font;
}

// The advance of `character` at `pixelSize` in the design metrics of `font`,
// 0 when the font itself lacks the character
qreal ownGlyphAdvance(const QFont &font, QChar character, qreal pixelSize)
{
    QRawFont raw = QRawFont::fromFont(font);
    if (!raw.isValid() || raw.unitsPerEm() <= 0 || !raw.supportsCharacter(character))
        return 0;
    raw.setPixelSize(raw.unitsPerEm());
    const auto advances = raw.advancesForGlyphIndexes(raw.glyphIndexesForString(character));
    return advances.size() == 1 ? advances.first().x() * pixelSize / raw.unitsPerEm() : 0;
}

// Width of the marker of a list item run. Photoshop draws bullets about as
// wide as "\u2022" whatever the glyph (QPsdTextLayerItem::Run::listBullet).
qreal listMarkerAdvance(const QPsdTextLayerItem::Run &run)
{
    // The column of a bullet shape is as wide as the glyph Photoshop takes it
    // from, as in QPsdTextItem: the text's own font when it has the glyph,
    // else Times New Roman (its hmtx, whatever font stands in for it). The
    // dots of psd-zoo text/list_bullet (24 px) are centred 4.04 px and those
    // of list_bullet_bold_font 4.39 px right of the paragraph start, half the
    // advance of Roboto's bullets, not of Times New Roman's (4.20 px)
    if (run.listBullet && run.listMarker.size() == 1
        && QtPsdGui::bulletShape(run.listMarker.at(0), run.listMarkerFont.pointSizeF()).kind != QtPsdGui::BulletShapeKind::None) {
        const qreal own = ownGlyphAdvance(run.font, run.listMarker.at(0), run.listMarkerFont.pointSizeF());
        if (own > 0)
            return own;
        switch (run.listMarker.at(0).unicode()) {
        case 0x2022:
            return 717.0 / 2048.0 * run.listMarkerFont.pointSizeF();
        case 0x25AA:
        case 0x25E6:
            return 726.0 / 2048.0 * run.listMarkerFont.pointSizeF();
        default:
            break;
        }
    }
    const QFontMetricsF fm(listMarkerPixelFont(run));
    const qreal advance = fm.horizontalAdvance(run.listMarker);
    if (run.listBullet) {
        const qreal bullet = fm.horizontalAdvance(QChar(0x2022));
        if (advance > bullet && bullet > 0)
            return bullet;
    }
    return advance;
}

// Where the marker and the text of the items of each list of a text layer
// start, as offsets from the paragraph start, in Photoshop's way (the same
// model as the Flutter exporter's): the item text starts at the widest
// marker of the list plus the list gap; the marker of a top-level list sits
// at the paragraph start. A nested list's marker sits where the enclosing
// list's text starts for bullets, one gap further than the enclosing marker
// for numbered lists. Keyed by listId.
struct ListGeometry
{
    qreal widest = 0;
    qreal markerX = 0;
    qreal textX = 0;
    bool bullet = false;
    bool placed = false;
};

QHash<int, ListGeometry> listGeometries(const QList<QPsdTextLayerItem::Run> &runs)
{
    QHash<int, ListGeometry> geometries;
    for (const auto &run : runs) {
        if (run.listId < 0)
            continue;
        auto &g = geometries[run.listId];
        g.bullet = run.listBullet;
        if (!run.listMarker.isEmpty())
            g.widest = std::max(g.widest, listMarkerAdvance(run));
    }
    for (const auto &run : runs) {
        if (run.listId < 0 || geometries[run.listId].placed)
            continue;
        auto &g = geometries[run.listId];
        const auto parent = geometries.constFind(run.listParentId);
        if (parent != geometries.constEnd() && parent->placed)
            g.markerX = parent->markerX + run.listGap + (parent->bullet ? parent->widest : 0);
        g.textX = g.markerX + g.widest + run.listGap;
        g.placed = true;
    }
    return geometries;
}

// Photoshop's decoration thickness: the font's underline thickness (post
// table) or strikeout size (OS/2 table), in the units per em of its head
// table (QRawFont reports a bitmap font's strike size instead); a twentieth
// of the size without one, or when it is no plausible line thickness
qreal decorationThickness(const QFont &font, qreal pixelSize, bool strikethrough)
{
    const QRawFont raw = QRawFont::fromFont(font);
    if (raw.isValid()) {
        const QByteArray table = raw.fontTable(strikethrough ? "OS/2" : "post");
        const qsizetype at = strikethrough ? 26 : 10;
        const QByteArray head = raw.fontTable("head");
        if (table.size() >= at + 2 && head.size() >= 20) {
            const auto *t = reinterpret_cast<const uchar *>(table.constData());
            const auto *h = reinterpret_cast<const uchar *>(head.constData());
            const qint16 thickness = qint16((t[at] << 8) | t[at + 1]);
            const quint16 unitsPerEm = quint16((h[18] << 8) | h[19]);
            if (thickness > 0 && unitsPerEm > 0 && thickness * 8 < unitsPerEm)
                return thickness * pixelSize / unitsPerEm;
        }
    }
    return pixelSize / 20.0;
}

} // namespace

// React Native's textDecorationLine draws the lines where the font's metrics
// put them; Photoshop does not. psd-zoo text/underline (Roboto 36 px) and
// text/strikethrough (Roboto 30 px) are the only psd-zoo files with either;
// in their Photoshop-merged composites, baseline at y = 100:
//  - the underline covers row 105 partly and row 106 fully: the bar from
//    5.25 to 7.00 px below the baseline, centred 0.17 of the size below it,
//    as thick as the font's underline thickness (post: 100/2048 em, 1.76 px);
//  - the strikethrough covers rows 84 and 85 equally: centred 15.0 px, half
//    the size, above the baseline, about the font's strikeout size thick
//    (OS/2: 102/2048 em, 1.49 px);
//  - both span the run's advance (151 / 179 px).
// (The layers' own pixels give the same figures; see appendDecorations() in
// src/psdwidget/qpsdtextitem.cpp. With one size of one face each, "0.17 and
// 0.5 of the size" cannot be told apart from rules on the font's stored
// positions; the size ratios are used.)
// Each line of each decorated run is a react-native-svg Rect on a QTextLayout
// of the runs set like the <Text> (fonts, sizes, letter spacing, alignment,
// line breaks and line height). A Rect keeps its fractional edges, where a
// View's box snaps to whole pixels: a 1.49 px bar covers two rows partly as
// in Photoshop's composite instead of making two black rows.
void QPsdExporterReactNativePlugin::outputTextDecorations(const QList<QPsdTextLayerItem::Run> &runs, bool wrap,
                                                          qreal lineHeight, qreal baseline, Element *element,
                                                          ImportData *imports, const QList<ParagraphLine> *lines) const
{
    if (std::none_of(runs.cbegin(), runs.cend(), [](const auto &r) { return r.underline || r.strikethrough; }))
        return;
    const auto isDecoration = [](const StyleProperty &s) { return s.name == "textDecorationLine"_L1; };
    element->styles.removeIf(isDecoration);
    for (auto &span : element->children)
        span.styles.removeIf(isDecoration);

    const auto styleValue = [](const QList<StyleProperty> &styles, QLatin1StringView name) -> QVariant {
        for (const auto &s : styles) {
            if (s.name == name)
                return s.value;
        }
        return {};
    };
    const qreal textLeft = styleValue(element->styles, "left"_L1).toReal();
    const qreal textTop = styleValue(element->styles, "top"_L1).toReal();
    const qreal textWidth = styleValue(element->styles, "width"_L1).toReal();

    // The text in output pixels: point sizes on a 72 dpi device are pixels
    QImage device(1, 1, QImage::Format_ARGB32);
    device.setDotsPerMeterX(2835);
    device.setDotsPerMeterY(2835);
    QString all;
    QList<QTextLayout::FormatRange> formats;
    qreal natural = 0;
    for (const auto &run : runs) {
        QString t = run.text;
        t.replace(u'\n', QChar::LineSeparator).replace(u'\r', QChar::LineSeparator);
        if (run.fontCaps == 2)
            t = t.toUpper();
        const QList<StyleProperty> styles = textRunStyles(run);
        const qreal px = styleValue(styles, "fontSize"_L1).toReal();
        QFont f = run.font;
        f.setPointSizeF(qMax(0.01, px));
        f.setLetterSpacing(QFont::AbsoluteSpacing, styleValue(styles, "letterSpacing"_L1).toReal());
        if (run.fontCaps == 1)
            f.setCapitalization(QFont::SmallCaps);
        const auto [a, d] = lineAscentDescent(run.font, px);
        natural = std::max(natural, a + d);
        QTextLayout::FormatRange range;
        range.start = all.size();
        range.length = t.size();
        range.format.setFont(f, QTextCharFormat::FontPropertiesAll);
        formats.append(range);
        all += t;
    }
    const qreal lineStep = lineHeight > 0 ? lineHeight : natural;

    QTextLayout layout(all, QFont(), &device);
    layout.setFormats(formats);
    QTextOption option;
    const Qt::Alignment align = runs.first().alignment & Qt::AlignHorizontal_Mask;
    option.setAlignment(align & Qt::AlignHCenter ? Qt::AlignHCenter
                        : align & (Qt::AlignRight | Qt::AlignTrailing) ? Qt::AlignRight
                        : align & Qt::AlignJustify ? Qt::AlignJustify
                        : Qt::AlignLeft);
    option.setWrapMode(wrap ? QTextOption::WordWrap : QTextOption::NoWrap);
    layout.setTextOption(option);
    // A list item's text starts at its indent (outputListItems()): its lines
    // are set from there, in the width left of the row
    QList<std::pair<qsizetype, qreal>> indents; // paragraph start, indent
    if (std::any_of(runs.cbegin(), runs.cend(), [](const auto &run) { return run.listLevel >= 0; })) {
        const auto geometries = listGeometries(runs);
        const auto indentOf = [&](const QPsdTextLayerItem::Run &run) {
            const Qt::Alignment hAlign = run.alignment & Qt::AlignHorizontal_Mask;
            if (run.listLevel < 0 || run.listId < 0 || (hAlign & (Qt::AlignHCenter | Qt::AlignRight | Qt::AlignTrailing)))
                return 0.0;
            return geometries.value(run.listId).textX * horizontalScale;
        };
        qsizetype at = 0;
        bool paragraphStart = true;
        for (const auto &run : runs) {
            for (qsizetype i = 0; i < run.text.size(); ++i) {
                if (paragraphStart)
                    indents.append({ at + i, indentOf(run) });
                paragraphStart = run.text.at(i) == u'\n' || run.text.at(i) == u'\r';
            }
            at += run.text.size();
        }
    }
    layout.beginLayout();
    for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
        qreal indent = 0;
        for (const auto &[paragraph, x] : std::as_const(indents)) {
            if (paragraph <= line.textStart())
                indent = x;
        }
        line.setLineWidth(std::max(0.0, textWidth - indent));
        line.setPosition(QPointF(indent, 0));
    }
    layout.endLayout();

    // The lines the bars are drawn on: of the paragraph column the <Text>
    // becomes (paragraphColumn(): its indents, paragraph spacing, alignment
    // per paragraph and justified spacing), else of the layout above
    struct DecorationLine
    {
        qsizetype start;
        qsizetype end;      // without the trailing spaces, which are not drawn
        qreal baseline;
        QList<qreal> x;     // of the cursor positions start .. end
    };
    QList<DecorationLine> decorationLines;
    if (lines) {
        for (const auto &line : *lines)
            decorationLines.append({ line.start, line.end, baseline + line.row * lineStep + line.space, line.x });
    } else {
        for (int i = 0; i < layout.lineCount(); ++i) {
            const QTextLine line = layout.lineAt(i);
            DecorationLine l{ line.textStart(), line.textStart() + line.textLength(), baseline + i * lineStep, {} };
            while (l.end > l.start && all.at(l.end - 1).isSpace())
                --l.end;
            for (qsizetype c = l.start; c <= l.end; ++c)
                l.x.append(line.cursorToX(int(c)));
            decorationLines.append(l);
        }
    }

    // Copied from the <Text> so that the lines look like its glyphs
    QList<StyleProperty> shared;
    for (const auto &s : std::as_const(element->styles)) {
        if (s.name == "opacity"_L1 || s.name == "mixBlendMode"_L1)
            shared.append(s);
    }
    const QString shadowColor = styleValue(element->styles, "textShadowColor"_L1).toString();
    if (!shadowColor.isEmpty()) {
        static const QRegularExpression offsetRe(u"width: ([-0-9.e]+), height: ([-0-9.e]+)"_s);
        const auto m = offsetRe.match(styleValue(element->styles, "textShadowOffset"_L1).toString());
        shared.append({"boxShadow"_L1, u"[{ offsetX: %1, offsetY: %2, blurRadius: %3, spreadDistance: 0, color: %4 }]"_s
                                          .arg(m.hasMatch() ? m.captured(1) : u"0"_s, m.hasMatch() ? m.captured(2) : u"0"_s)
                                          .arg(styleValue(element->styles, "textShadowRadius"_L1).toReal())
                                          .arg(shadowColor)});
    }
    // A transform of the <Text> (about its transformOrigin) turns its lines
    // the same way
    const QString transform = styleValue(element->styles, "transform"_L1).toString();
    static const QRegularExpression originRe(u"([-0-9.e]+)px ([-0-9.e]+)px"_s);
    const auto origin = originRe.match(styleValue(element->styles, "transformOrigin"_L1).toString());

    const auto num = [](qreal v) { return qRound(v * 100) / 100.0; };
    qsizetype offset = 0;
    for (const auto &run : runs) {
        const qsizetype start = offset;
        const qsizetype end = offset + run.text.size();
        offset = end;
        if (!run.underline && !run.strikethrough)
            continue;
        const qreal px = styleValue(textRunStyles(run), "fontSize"_L1).toReal();
        for (const auto &line : std::as_const(decorationLines)) {
            const qsizetype s = std::max(start, line.start);
            const qsizetype e = std::min(end, line.end);
            if (e <= s)
                continue;
            const qreal x0 = line.x.at(s - line.start);
            const qreal x1 = line.x.at(e - line.start);
            const qreal lineBaseline = line.baseline;
            QList<std::pair<qreal, qreal>> bars; // centre, thickness
            if (run.underline)
                bars.append({ lineBaseline + px * 0.17, decorationThickness(run.font, px, false) });
            if (run.strikethrough)
                bars.append({ lineBaseline - px / 2.0, decorationThickness(run.font, px, true) });
            for (const auto &[centre, thickness] : std::as_const(bars)) {
                // The Svg on whole pixels around the line, the Rect at its
                // exact place in it
                const qreal x = textLeft + std::min(x0, x1);
                const qreal y = centre - thickness / 2.0;
                const int left = qFloor(x);
                const int top = qFloor(y);
                const int right = qCeil(x + qAbs(x1 - x0));
                const int bottom = qCeil(y + thickness);
                Element rect;
                rect.type = "Rect"_L1;
                rect.props.insert("x"_L1, num(x - left));
                rect.props.insert("y"_L1, num(y - top));
                rect.props.insert("width"_L1, num(qAbs(x1 - x0)));
                rect.props.insert("height"_L1, num(thickness));
                rect.props.insert("fill"_L1, run.color.name(QColor::HexRgb).toUpper());
                if (run.color.alpha() != 255)
                    rect.props.insert("fillOpacity"_L1, num(run.color.alphaF()));
                Element deco;
                deco.type = "Svg"_L1;
                deco.props.insert("width"_L1, right - left);
                deco.props.insert("height"_L1, bottom - top);
                deco.styles.append({"position"_L1, "'absolute'"_L1});
                deco.styles.append({"left"_L1, left});
                deco.styles.append({"top"_L1, top});
                deco.styles.append(shared);
                deco.children.append(rect);
                if (!transform.isEmpty() && origin.hasMatch()) {
                    deco.styles.append({"transform"_L1, transform});
                    deco.styles.append({"transformOrigin"_L1, u"'%1px %2px'"_s
                                            .arg(num(textLeft + origin.captured(1).toDouble() - left))
                                            .arg(num(textTop + origin.captured(2).toDouble() - top))});
                }
                needsSvg = true;
                imports->insert("react-native-svg"_L1);
                element->above.append(deco);
            }
        }
    }
}

void QPsdExporterReactNativePlugin::outputListItems(const QPsdTextLayerItem *text,
                                                    const QList<QPsdTextLayerItem::Run> &runs,
                                                    Element *element) const
{
    // React Native has no paragraph indent or marker inside one <Text>: the
    // layer becomes a View holding a column of paragraphs, each a <Text> of
    // its own with the layer's line height (so the lines advance as in the
    // single <Text>); a list item is a row of its marker and its text,
    // indented as Photoshop indents them. Everything but the glyph styles
    // (position, size, opacity, blend, transform) stays on the View.
    static const QSet<QString> textOnly = {
        u"fontFamily"_s, u"fontSize"_s, u"color"_s, u"fontWeight"_s, u"fontStyle"_s,
        u"letterSpacing"_s, u"textDecorationLine"_s, u"textTransform"_s, u"fontVariant"_s,
        u"lineHeight"_s, u"textAlign"_s, u"includeFontPadding"_s,
        u"textShadowColor"_s, u"textShadowOffset"_s, u"textShadowRadius"_s,
    };
    QList<StyleProperty> viewStyles;
    // What every paragraph and marker <Text> takes over from the layer
    QList<StyleProperty> common;
    qreal lineHeight = 0;
    QString shadowColor, shadowOffset;
    qreal shadowRadius = 0;
    for (const auto &style : std::as_const(element->styles)) {
        if (!textOnly.contains(style.name)) {
            viewStyles.append(style);
            continue;
        }
        if (style.name == "lineHeight"_L1 || style.name == "includeFontPadding"_L1
            || style.name.startsWith("textShadow"_L1)) {
            common.append(style);
        }
        if (style.name == "lineHeight"_L1)
            lineHeight = style.value.toDouble();
        else if (style.name == "textShadowColor"_L1)
            shadowColor = style.value.toString();
        else if (style.name == "textShadowOffset"_L1)
            shadowOffset = style.value.toString();
        else if (style.name == "textShadowRadius"_L1)
            shadowRadius = style.value.toDouble();
    }
    element->type = "View"_L1;
    element->styles = viewStyles;
    element->children.clear();
    element->textContent.clear();

    // The paragraphs, each the pieces of the runs between two line breaks
    QList<QList<QPsdTextLayerItem::Run>> paragraphs(1);
    for (const auto &run : runs) {
        QString rest = run.text;
        rest.replace("\r\n"_L1, "\n"_L1);
        rest.replace(u'\r', u'\n');
        while (true) {
            const qsizetype nl = rest.indexOf(u'\n');
            QPsdTextLayerItem::Run piece = run;
            piece.text = nl < 0 ? rest : rest.left(nl);
            if (nl < 0) {
                if (!piece.text.isEmpty())
                    paragraphs.last().append(piece);
                break;
            }
            // An empty paragraph keeps its line
            if (!piece.text.isEmpty() || paragraphs.last().isEmpty())
                paragraphs.last().append(piece);
            rest = rest.mid(nl + 1);
            paragraphs.append(QList<QPsdTextLayerItem::Run>());
        }
    }
    if (paragraphs.last().isEmpty())
        paragraphs.removeLast();

    const auto geometries = listGeometries(runs);
    const auto num = [](qreal v) { return qRound(v * 100) / 100.0; };
    for (const auto &paragraph : std::as_const(paragraphs)) {
        const auto &first = paragraph.first();
        Element item;
        item.type = "Text"_L1;
        if (paragraph.size() == 1) {
            item.styles = textRunStyles(first);
            item.textContent = jsxText(first.text.isEmpty() ? u" "_s : first.text);
        } else {
            auto largest = std::max_element(paragraph.cbegin(), paragraph.cend(), [](const auto &a, const auto &b) {
                return a.font.pointSizeF() < b.font.pointSizeF();
            });
            item.styles.append({"fontFamily"_L1, u"'%1'"_s.arg(largest->font.family())});
            item.styles.append({"fontSize"_L1, largest->font.pointSizeF() * fontScaleFactor});
            for (const auto &piece : paragraph) {
                if (piece.text.isEmpty())
                    continue;
                Element span;
                span.type = "Text"_L1;
                span.styles = textRunStyles(piece);
                span.textContent = jsxText(piece.text);
                item.children.append(span);
            }
        }
        item.styles.append(common);
        item.styles.append({"textAlign"_L1,
            horizontalAlignmentString(first.alignment, {"'left'"_L1, "'right'"_L1, "'center'"_L1, "'justify'"_L1})});
        if (first.listLevel < 0 || first.listId < 0) {
            element->children.append(item);
            continue;
        }

        const ListGeometry g = geometries.value(first.listId);
        Element row;
        row.type = "View"_L1;
        row.styles.append({"flexDirection"_L1, "'row'"_L1});
        const Qt::Alignment hAlign = first.alignment & Qt::AlignHorizontal_Mask;
        const bool centered = hAlign & Qt::AlignHCenter;
        const bool right = !centered && (hAlign & (Qt::AlignRight | Qt::AlignTrailing));
        // A centred or right-aligned item moves with its marker. Photoshop
        // centres the text of a point text item on the text origin moved
        // right by the item's indent (psd-zoo text/list_bullet_centered:
        // the text centres lie 25 px right of the origin for a 26.4 px
        // indent), the marker before it
        if (centered)
            row.styles.append({"justifyContent"_L1, "'center'"_L1});
        if (centered && text->textType() == QPsdTextLayerItem::TextType::PointText)
            row.styles.append({"paddingLeft"_L1, num(g.textX * horizontalScale)});
        else if (right)
            row.styles.append({"justifyContent"_L1, "'flex-end'"_L1});

        QtPsdGui::BulletShape shape;
        if (first.listBullet && !first.listMarker.isEmpty()) {
            const bool bold = first.fauxBold || first.font.bold()
                || first.originalFontName.contains("Bold"_L1, Qt::CaseInsensitive);
            shape = QtPsdGui::bulletShape(first.listMarker.at(0), first.listMarkerFont.pointSizeF(), bold);
        }
        if (first.listMarker.isEmpty()) {
            // A later paragraph of a list item: indented, no marker
            Element indent;
            indent.type = "View"_L1;
            indent.styles.append({"width"_L1, num(g.textX * horizontalScale)});
            row.children.append(indent);
        } else if (shape.kind != QtPsdGui::BulletShapeKind::None) {
            // Photoshop's bullet shapes (as QPsdTextItem and the Flutter
            // exporter draw them), centred in the marker column at a fixed
            // height over the first baseline of the item: a View of the
            // column's width holding the dot, ring or square
            const qreal px = first.font.pointSizeF() * fontScaleFactor;
            const auto [a, d] = lineAscentDescent(first.font, px);
            const qreal half = lineHeight > 0 ? (lineHeight - a - d) / 2.0 : 0;
            const qreal baselineY = half + a;
            const qreal bulletAdvance = listMarkerAdvance(first);
            const qreal size = shape.size * fontScaleFactor;
            // Layout rounds the box to whole pixels, which moved the small
            // shape up to 0.6 px. Its top edge is laid out on the item's
            // baseline (a whole pixel below the row's top, as in
            // outputText()), so it is rounded as the text beside it; the
            // transform, which is not rounded, takes the centre of the
            // rounded box from there to Photoshop's place
            const int box = std::max(1, qRound(size));
            const qreal dotX = (g.markerX + bulletAdvance / 2 + shape.dx) * horizontalScale - box / 2.0;
            Element dot;
            dot.type = "View"_L1;
            dot.styles.append({"position"_L1, "'absolute'"_L1});
            dot.styles.append({"left"_L1, qRound(dotX)});
            dot.styles.append({"top"_L1, qFloor(baselineY)});
            dot.styles.append({"width"_L1, num(size)});
            dot.styles.append({"height"_L1, num(size)});
            dot.styles.append({"transform"_L1, u"[{ translateX: %1 }, { translateY: %2 }]"_s
                                                   .arg(num(dotX - qRound(dotX)))
                                                   .arg(num(shape.dy * verticalScale - box / 2.0))});
            if (shape.kind != QtPsdGui::BulletShapeKind::Square)
                dot.styles.append({"borderRadius"_L1, num(size / 2)});
            if (shape.kind == QtPsdGui::BulletShapeKind::Ring) {
                dot.styles.append({"borderWidth"_L1, num(shape.stroke * fontScaleFactor)});
                dot.styles.append({"borderColor"_L1, colorValue(first.color)});
            } else {
                dot.styles.append({"backgroundColor"_L1, colorValue(first.color)});
            }
            // The glyphs' shadow, cast by the shape as well
            static const QRegularExpression offsetRe(u"width: ([-0-9.e]+), height: ([-0-9.e]+)"_s);
            if (const auto m = offsetRe.match(shadowOffset); !shadowColor.isEmpty() && m.hasMatch()) {
                dot.styles.append({"boxShadow"_L1, u"[{ offsetX: %1, offsetY: %2, blurRadius: %3, color: %4 }]"_s
                                                       .arg(m.captured(1), m.captured(2)).arg(shadowRadius).arg(shadowColor)});
            }
            Element column;
            column.type = "View"_L1;
            column.styles.append({"width"_L1, num(g.textX * horizontalScale)});
            column.children.append(dot);
            row.children.append(column);
        } else {
            // A number, a letter or a bullet glyph without a shape: a <Text>
            // in the marker's font, on the item's first baseline
            QPsdTextLayerItem::Run markerRun = first;
            markerRun.font = listMarkerPixelFont(first);
            markerRun.font.setPointSizeF(markerRun.font.pixelSize());
            markerRun.fontCaps = 0;
            markerRun.underline = false;
            markerRun.strikethrough = false;
            markerRun.baselineShift = 0;
            if (first.listBullet) {
                // A bullet glyph wider than the bullet is drawn smaller
                const QFontMetricsF mfm(markerRun.font);
                const qreal advance = mfm.horizontalAdvance(first.listMarker);
                const qreal bullet = mfm.horizontalAdvance(QChar(0x2022));
                if (advance > bullet && bullet > 0)
                    markerRun.font.setPointSizeF(markerRun.font.pixelSize() * bullet / advance);
            }
            markerRun.text = first.listMarker;
            Element marker;
            marker.type = "Text"_L1;
            marker.styles.append({"width"_L1, num(g.textX * horizontalScale)});
            if (g.markerX > 0)
                marker.styles.append({"paddingLeft"_L1, num(g.markerX * horizontalScale)});
            marker.styles.append(textRunStyles(markerRun));
            marker.styles.append(common);
            marker.textContent = jsxText(first.listMarker);
            row.styles.append({"alignItems"_L1, "'baseline'"_L1});
            row.children.append(marker);
        }
        // The item text takes the rest of the row (and wraps in it); a
        // centred or right-aligned one only its own width
        if (centered || right)
            item.styles.append({"flexShrink"_L1, 1});
        else
            item.styles.append({"flex"_L1, 1});
        row.children.append(item);
        element->children.append(row);
    }
}

QString QPsdExporterReactNativePlugin::outputPathData(const QPainterPath &path) const
{
    QString d;
    const auto commands = pathToCommands(path, horizontalScale, verticalScale);
    for (const auto &cmd : commands) {
        switch (cmd.type) {
        case PathCommand::MoveTo:
            // pathToCommands() closes only the last subpath; close each one
            // (a boolean result or several shapes on a layer), or the stroke
            // of the earlier ones ends in caps instead of a join
            if (!d.isEmpty())
                d += "Z "_L1;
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

namespace {

// A layer effect kind, as Photoshop names it in the Layer Style dialog
enum class LayerEffect {
    DropShadow = 0x1,
    InnerShadow = 0x2,
    OuterGlow = 0x4,
    InnerGlow = 0x8,
    BevelEmboss = 0x10,
    Satin = 0x20,
    ColorOverlay = 0x40,
    GradientOverlay = 0x80,
    PatternOverlay = 0x100,
    Stroke = 0x200,
};
Q_DECLARE_FLAGS(LayerEffects, LayerEffect)
Q_DECLARE_OPERATORS_FOR_FLAGS(LayerEffects)

// The effect kinds in report order with their attribute names
constexpr std::pair<LayerEffect, const char *> layerEffectNames[] = {
    { LayerEffect::DropShadow, "drop shadow effect" },
    { LayerEffect::InnerShadow, "inner shadow effect" },
    { LayerEffect::OuterGlow, "outer glow effect" },
    { LayerEffect::InnerGlow, "inner glow effect" },
    { LayerEffect::BevelEmboss, "bevel and emboss effect" },
    { LayerEffect::Satin, "satin effect" },
    { LayerEffect::ColorOverlay, "color overlay effect" },
    { LayerEffect::GradientOverlay, "gradient overlay effect" },
    { LayerEffect::PatternOverlay, "pattern overlay effect" },
    { LayerEffect::Stroke, "stroke effect" },
};

// The layer's enabled effects: lmfx (every instance) before lfx2, the
// legacy lrFX only without either; nothing when masterFXSwitch hides them
LayerEffects enabledLayerEffects(const QPsdAbstractLayerItem *item)
{
    LayerEffects ret;
    if (!item)
        return ret;
    const auto info = item->record().additionalLayerInformation();
    const QByteArray key = info.contains("lmfx") ? QByteArray("lmfx")
        : info.contains("lfx2")                  ? QByteArray("lfx2")
                                                 : QByteArray();
    if (!key.isEmpty()) {
        const QVariant v = info.value(key);
        if (!v.canConvert<QPsdDescriptor>())
            return ret;
        const auto fx = v.value<QPsdDescriptor>().data();
        if (!fx.value("masterFXSwitch", true).toBool())
            return ret;
        if (key == "lmfx" && info.contains("lfx2")) {
            const QVariant l = info.value("lfx2");
            if (l.canConvert<QPsdDescriptor>()
                && !l.value<QPsdDescriptor>().data().value("masterFXSwitch", true).toBool())
                return ret;
        }
        struct Kind {
            const char *single;
            const char *multi;
            LayerEffect effect;
            bool enabledByDefault;
        };
        static const Kind kinds[] = {
            { "DrSh", "dropShadowMulti", LayerEffect::DropShadow, true },
            { "IrSh", "innerShadowMulti", LayerEffect::InnerShadow, false },
            { "OrGl", nullptr, LayerEffect::OuterGlow, false },
            { "IrGl", nullptr, LayerEffect::InnerGlow, false },
            { "ebbl", nullptr, LayerEffect::BevelEmboss, false },
            { "ChFX", nullptr, LayerEffect::Satin, false },
            { "SoFi", "solidFillMulti", LayerEffect::ColorOverlay, false },
            { "GrFl", "gradientFillMulti", LayerEffect::GradientOverlay, false },
            { "patternFill", nullptr, LayerEffect::PatternOverlay, false },
            { "FrFX", "frameFXMulti", LayerEffect::Stroke, false },
        };
        for (const auto &kind : kinds) {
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
                if (data.value("enab", kind.enabledByDefault).toBool())
                    ret |= kind.effect;
            }
        }
        return ret;
    }

    for (const QVariant &v : item->effects()) {
        if (v.metaType() == QMetaType::fromType<QPsdShadowEffect>()) {
            const auto e = v.value<QPsdShadowEffect>();
            if (e.isEnabled())
                ret |= e.type() == QPsdAbstractEffect::InnerShadow ? LayerEffect::InnerShadow : LayerEffect::DropShadow;
        } else if (v.metaType() == QMetaType::fromType<QPsdIglwEffect>()) {
            if (v.value<QPsdIglwEffect>().isEnabled())
                ret |= LayerEffect::InnerGlow;
        } else if (v.metaType() == QMetaType::fromType<QPsdOglwEffect>()) {
            if (v.value<QPsdOglwEffect>().isEnabled())
                ret |= LayerEffect::OuterGlow;
        } else if (v.metaType() == QMetaType::fromType<QPsdBevlEffect>()) {
            if (v.value<QPsdBevlEffect>().isEnabled())
                ret |= LayerEffect::BevelEmboss;
        } else if (v.metaType() == QMetaType::fromType<QPsdSofiEffect>()) {
            if (v.value<QPsdSofiEffect>().isEnabled())
                ret |= LayerEffect::ColorOverlay;
        }
    }
    return ret;
}

// The layer's colour overlay when it has exactly one that is enabled
// (enabledLayerEffects() decides that, masterFXSwitch included). The
// item keeps it as the last QPsdSofiEffect of effects(): the lfx2 one
// replaces the legacy lrFX copy. Several overlays (lmfx) are not read here.
std::optional<QPsdSofiEffect> singleColorOverlay(const QPsdAbstractLayerItem *item)
{
    if (!item || item->record().additionalLayerInformation().contains("lmfx")
        || !enabledLayerEffects(item).testFlag(LayerEffect::ColorOverlay))
        return std::nullopt;
    const auto effects = item->effects();
    for (auto it = effects.crbegin(); it != effects.crend(); ++it) {
        if (it->metaType() == QMetaType::fromType<QPsdSofiEffect>())
            return it->value<QPsdSofiEffect>();
    }
    return std::nullopt;
}

// Can React Native draw the layer's colour overlay: one overlay blending
// with Normal (withColorOverlay())
bool nativeColorOverlay(const QPsdAbstractLayerItem *item)
{
    const auto sofi = singleColorOverlay(item);
    return sofi && QColor(sofi->nativeColor()).isValid()
        && (sofi->blendMode() == QPsdBlend::Normal || sofi->blendMode() == QPsdBlend::Invalid);
}

// The tintColor of an image layer whose colour overlay React Native draws:
// a Normal overlay at full opacity replaces the colour of every pixel and
// keeps its alpha, which is what tintColor does. Invalid otherwise.
QColor imageTintColor(const QPsdAbstractLayerItem *item)
{
    if (!item || item->type() != QPsdAbstractLayerItem::Image || !nativeColorOverlay(item))
        return {};
    const auto sofi = *singleColorOverlay(item);
    if (sofi.opacity() < 0.999)
        return {};
    return QColor(sofi.nativeColor());
}

// A colour of the layer's content with its colour overlay painted over it
// the way Photoshop does with Normal blending: the overlay colour at the
// effect's opacity over the content, keeping the content's alpha. React
// Native draws that natively for the solid colours of a shape layer.
QColor withColorOverlay(const QPsdAbstractLayerItem *item, QColor color)
{
    if (!color.isValid() || !nativeColorOverlay(item))
        return color;
    const auto sofi = *singleColorOverlay(item);
    const QColor overlay(sofi.nativeColor());
    const qreal opacity = std::clamp(sofi.opacity(), 0.0, 1.0);
    return QColor::fromRgbF(color.redF() + (overlay.redF() - color.redF()) * opacity,
                            color.greenF() + (overlay.greenF() - color.greenF()) * opacity,
                            color.blueF() + (overlay.blueF() - color.blueF()) * opacity,
                            color.alphaF());
}

// ---- SVG scaffolding (react-native-svg) ------------------------------------
// An Svg element keeps its definitions (gradients, patterns, clips, masks) in
// one Defs child, its first. Ids are global in the rendered document (the
// DOM on the web), so each is the kind of definition and the layer id:
// "fill12", "strokeClip12", ... (svgId()). The generic renderer in saveTo()
// prints the props of these elements (svgPropOrder()): a QString prop as an
// attribute string, a number as a {number} expression, "href" as the
// expression it holds (a require()).

// The Defs child of an Svg element, created as its first child when missing
QPsdExporterReactNativePlugin::Element &svgDefs(QPsdExporterReactNativePlugin::Element *svg)
{
    if (svg->children.isEmpty() || svg->children.first().type != "Defs"_L1) {
        QPsdExporterReactNativePlugin::Element defs;
        defs.type = "Defs"_L1;
        svg->children.prepend(defs);
    }
    return svg->children.first();
}

// The document-wide id of a definition of kind for the layer
QString svgId(const QPsdAbstractLayerItem *item, QLatin1StringView kind)
{
    return u"%1%2"_s.arg(kind).arg(item->id());
}

// "url(#<id>)"
QString svgUrl(const QString &id)
{
    return u"url(#%1)"_s.arg(id);
}

// A number of SVG geometry with at most four decimals
double svgNumber(qreal v)
{
    return std::round(v * 10000) / 10000.0;
}

// An SVG transform attribute for a QTransform ("matrix(a b c d e f)"), empty
// for the identity
QString svgTransform(const QTransform &t)
{
    if (t.isIdentity())
        return {};
    const auto n = [](qreal v) { return QString::number(svgNumber(v), 'g', 12); };
    return u"matrix(%1 %2 %3 %4 %5 %6)"_s.arg(n(t.m11()), n(t.m12()), n(t.m21()), n(t.m22()), n(t.dx()), n(t.dy()));
}

// The order the generic renderer prints the props of SVG elements in
const QList<QLatin1StringView> &svgPropOrder()
{
    static const QList<QLatin1StringView> order = {
        "id"_L1, "gradientUnits"_L1, "patternUnits"_L1, "maskUnits"_L1, "fill"_L1,
        "x"_L1, "y"_L1, "x1"_L1, "y1"_L1, "x2"_L1, "y2"_L1,
        "cx"_L1, "cy"_L1, "r"_L1, "fx"_L1, "fy"_L1,
        "width"_L1, "height"_L1, "offset"_L1, "stopColor"_L1, "stopOpacity"_L1,
        "gradientTransform"_L1, "patternTransform"_L1, "preserveAspectRatio"_L1, "href"_L1,
        // vector masks (vectorMaskFill())
        "filterUnits"_L1, "stdDeviation"_L1, "fillOpacity"_L1, "mask"_L1,
        "transform"_L1,
        // inner glow and satin filters (innerEffectFilter())
        "in"_L1, "in2"_L1, "operator"_L1, "dx"_L1, "dy"_L1, "type"_L1, "values"_L1,
        "floodColor"_L1, "floodOpacity"_L1, "result"_L1, "filter"_L1,
    };
    return order;
}

// <Stop>s of a QGradient: colours as #RRGGBB, alpha as stopOpacity
QList<QPsdExporterReactNativePlugin::Element> svgStops(const QGradientStops &stops, const std::function<QColor(const QColor &)> &color)
{
    QList<QPsdExporterReactNativePlugin::Element> ret;
    for (const auto &stop : stops) {
        const QColor c = color(stop.second);
        QPsdExporterReactNativePlugin::Element s;
        s.type = "Stop"_L1;
        s.props.insert("offset"_L1, svgNumber(std::clamp(stop.first, 0.0, 1.0)));
        s.props.insert("stopColor"_L1, c.name(QColor::HexRgb).toUpper());
        if (c.alpha() != 255)
            s.props.insert("stopOpacity"_L1, svgNumber(c.alphaF()));
        ret.append(s);
    }
    return ret;
}

// Make paint the SVG LinearGradient or RadialGradient of g (geometry in
// layer pixels, the export scale in gradientTransform, colours mapped by
// color); false for the other gradient types
bool svgGradientPaint(const QGradient *g, const QTransform &exportScale, const std::function<QColor(const QColor &)> &color,
                      QPsdExporterReactNativePlugin::Element *paint)
{
    if (g->type() == QGradient::LinearGradient) {
        const auto *linear = static_cast<const QLinearGradient *>(g);
        paint->type = "LinearGradient"_L1;
        paint->props.insert("x1"_L1, svgNumber(linear->start().x()));
        paint->props.insert("y1"_L1, svgNumber(linear->start().y()));
        paint->props.insert("x2"_L1, svgNumber(linear->finalStop().x()));
        paint->props.insert("y2"_L1, svgNumber(linear->finalStop().y()));
    } else if (g->type() == QGradient::RadialGradient) {
        const auto *radial = static_cast<const QRadialGradient *>(g);
        paint->type = "RadialGradient"_L1;
        paint->props.insert("cx"_L1, svgNumber(radial->center().x()));
        paint->props.insert("cy"_L1, svgNumber(radial->center().y()));
        paint->props.insert("r"_L1, svgNumber(radial->radius()));
        paint->props.insert("fx"_L1, svgNumber(radial->focalPoint().x()));
        paint->props.insert("fy"_L1, svgNumber(radial->focalPoint().y()));
    } else {
        return false;
    }
    paint->props.insert("gradientUnits"_L1, u"userSpaceOnUse"_s);
    const QString transform = svgTransform(exportScale);
    if (!transform.isEmpty())
        paint->props.insert("gradientTransform"_L1, transform);
    paint->children = svgStops(g->stops(), color);
    return true;
}

// ---- Diamond and angle gradients as vector geometry ---------------------------
// react-native-svg has no diamond and no conic gradient. Both are drawn as
// native SVG shapes with native paints, inside a Pattern paint server that
// covers the area the fill can reach (so that the fill keeps working as the
// fill attribute of the shape's path, masks and strokes included):
// - a diamond is four quadrants around the centre; in each the gradient
//   position (|rx| + |ry|) / extent is linear, so each quadrant is a
//   LinearGradient perpendicular to its diamond edge (exact);
// - an angle gradient is a fan of wedges around the centre, each a solid
//   colour of the gradient at its middle angle (at most 1 degree wide, so
//   that the colour error is a fraction of one step of the gradient).
// Opaque pieces overlap so that the antialiased edges between them do not let
// the background through: the quadrants slightly, the wedges by 45 degrees,
// as a slight overlap of thin wedges is less than a pixel near the centre.

// The gradient stops of a sampled fill gradient (as stopsFromSampled() in
// QPsdShapeLayerItem makes them for the linear gradients): 64 evenly spaced
// stops, or hard steps between the breaks for stripes
QGradientStops sampledFillStops(const QPsdShapeLayerItem::FillGradient &fill)
{
    const auto at = [&](qreal t) {
        const int n = int(fill.lut.size());
        return QColor::fromRgba(fill.lut.at(qBound(0, qRound(qBound(0.0, t, 1.0) * (n - 1)), n - 1)));
    };
    QGradientStops stops;
    if (!fill.stripes) {
        constexpr int StopCount = 64;
        for (int i = 0; i < StopCount; ++i) {
            const qreal t = i / qreal(StopCount - 1);
            stops.append({t, at(t)});
        }
        return stops;
    }
    constexpr qreal Epsilon = 1e-5;
    QList<qreal> bounds = fill.breaks;
    bounds.prepend(0.0);
    bounds.append(1.0);
    std::sort(bounds.begin(), bounds.end());
    stops.append({0.0, at(0.0)});
    for (int i = 0; i < bounds.size() - 1; ++i) {
        const qreal t0 = qMax(bounds.at(i), Epsilon);
        const qreal t1 = qMin(bounds.at(i + 1), 1.0 - Epsilon);
        if (t1 - t0 <= 2 * Epsilon)
            continue;
        const QColor c = at((t0 + t1) / 2);
        stops.append({t0 + Epsilon, c});
        stops.append({t1 - Epsilon, c});
    }
    stops.append({1.0, at(1.0)});
    return stops;
}

// SVG path data of a closed polygon
QString svgPolygonData(const QList<QPointF> &points)
{
    QString d;
    for (qsizetype i = 0; i < points.size(); ++i) {
        d += (i == 0 ? u"M"_s : u" L"_s)
            + QString::number(svgNumber(points.at(i).x()), 'g', 12) + u' '
            + QString::number(svgNumber(points.at(i).y()), 'g', 12);
    }
    return d + u" Z"_s;
}

// Make paint a Pattern of the diamond ("Dmnd") or angle ("Angl") gradient
// fill as vector geometry covering tile (layer pixels; the export scale in
// patternTransform, colours mapped by color). The LinearGradients of a
// diamond are added to defs with ids "<id of paint>q0".."q3". false for the
// other types; opaque tells whether every pixel is opaque.
// The tile starts at 0 0, moved to its place by patternTransform when needed
// (geometricGradientTile()): renderers disagree on where the content of a
// Pattern with an x or y starts (browsers at the tile's corner,
// react-native-svg's native views at the origin of the user space), which
// shifts the gradient.
bool svgGeometricGradientPaint(const QPsdShapeLayerItem::FillGradient &fill, const QRectF &layerTile,
                               const QTransform &exportScale, const std::function<QColor(const QColor &)> &color,
                               QPsdExporterReactNativePlugin::Element *paint,
                               QList<QPsdExporterReactNativePlugin::Element> *defs, bool *opaque)
{
    using Element = QPsdExporterReactNativePlugin::Element;
    *opaque = false;
    if ((fill.type != "Dmnd" && fill.type != "Angl") || fill.lut.isEmpty() || !(fill.extent > 0) || layerTile.isEmpty())
        return false;
    const QPointF origin = layerTile.topLeft();
    const QRectF tile = layerTile.translated(-origin);
    const QString id = paint->props.value("id"_L1).toString();
    *opaque = std::all_of(fill.lut.cbegin(), fill.lut.cend(), [&](QRgb c) {
        return color(QColor::fromRgba(c)).alpha() == 255;
    });
    // Photoshop samples these gradients at the integer pixel coordinates,
    // SVG at the pixel centres (see brushFromSampledGradient())
    const QPointF center = fill.center + QPointF(0.5, 0.5) - origin;
    // A radius that reaches every corner of the tile from the centre
    qreal reach = 1;
    for (const QPointF &corner : { tile.topLeft(), tile.topRight(), tile.bottomLeft(), tile.bottomRight() })
        reach = qMax(reach, QLineF(center, corner).length());
    reach += 2;
    const qreal angle = qDegreesToRadians(fill.angle);
    const qreal cosA = std::cos(angle);
    const qreal sinA = std::sin(angle);

    paint->type = "Pattern"_L1;
    paint->props.insert("patternUnits"_L1, u"userSpaceOnUse"_s);
    paint->props.insert("width"_L1, svgNumber(tile.width()));
    paint->props.insert("height"_L1, svgNumber(tile.height()));
    const QString transform = svgTransform(QTransform::fromTranslate(origin.x(), origin.y()) * exportScale);
    if (!transform.isEmpty())
        paint->props.insert("patternTransform"_L1, transform);

    if (fill.type == "Dmnd") {
        // Rotated coordinates as QPsdShapeLayerItem renders the diamond:
        // rx = dx cos - dy sin, ry = dx sin + dy cos; back to the layer:
        // dx = rx cos + ry sin, dy = -rx sin + ry cos
        const auto toLayer = [&](qreal rx, qreal ry) {
            return center + QPointF(rx * cosA + ry * sinA, -rx * sinA + ry * cosA);
        };
        const QGradientStops stops = sampledFillStops(fill);
        const qreal overlap = *opaque ? 0.5 : 0;
        const int signs[4][2] = { { 1, 1 }, { -1, 1 }, { -1, -1 }, { 1, -1 } };
        for (int q = 0; q < 4; ++q) {
            const qreal sx = signs[q][0];
            const qreal sy = signs[q][1];
            Element gradient;
            gradient.type = "LinearGradient"_L1;
            gradient.props.insert("id"_L1, u"%1q%2"_s.arg(id).arg(q));
            gradient.props.insert("gradientUnits"_L1, u"userSpaceOnUse"_s);
            // Position 0 at the centre, 1 on the diamond edge (rx + ry = extent)
            const QPointF end = toLayer(sx * fill.extent / 2, sy * fill.extent / 2);
            gradient.props.insert("x1"_L1, svgNumber(center.x()));
            gradient.props.insert("y1"_L1, svgNumber(center.y()));
            gradient.props.insert("x2"_L1, svgNumber(end.x()));
            gradient.props.insert("y2"_L1, svgNumber(end.y()));
            gradient.children = svgStops(stops, color);
            defs->append(gradient);

            Element quadrant;
            quadrant.type = "Path"_L1;
            quadrant.props.insert("d"_L1, svgPolygonData({
                toLayer(-sx * overlap, -sy * overlap), toLayer(sx * reach, -sy * overlap),
                toLayer(sx * reach, sy * reach), toLayer(-sx * overlap, sy * reach) }));
            quadrant.props.insert("fill"_L1, svgUrl(u"%1q%2"_s.arg(id).arg(q)));
            paint->children.append(quadrant);
        }
        return true;
    }

    // Angle: position t at the angle swept clockwise (on screen) from the
    // gradient angle, which is counter-clockwise from +x with y up
    QList<qreal> bounds;
    constexpr int Steps = 360;
    for (int i = 0; i <= Steps; ++i)
        bounds.append(i / qreal(Steps));
    if (fill.stripes)
        bounds.append(fill.breaks);
    std::sort(bounds.begin(), bounds.end());
    bounds.erase(std::unique(bounds.begin(), bounds.end(), [](qreal a, qreal b) { return b - a < 1e-6; }), bounds.end());
    const int n = int(fill.lut.size());
    const auto colorAt = [&](qreal t) {
        return color(QColor::fromRgba(fill.lut.at(qBound(0, qRound(qBound(0.0, t, 1.0) * (n - 1)), n - 1))));
    };
    // Wedges of one colour, consecutive equal colours merged
    struct Wedge { qreal t0; qreal t1; QColor color; };
    QList<Wedge> wedges;
    for (qsizetype i = 0; i + 1 < bounds.size(); ++i) {
        const qreal t0 = bounds.at(i);
        const qreal t1 = bounds.at(i + 1);
        if (t1 <= t0 || t0 >= 1)
            continue;
        const QColor c = colorAt((t0 + t1) / 2);
        if (!wedges.isEmpty() && wedges.last().color == c)
            wedges.last().t1 = qMin(t1, 1.0);
        else
            wedges.append({ t0, qMin(t1, 1.0), c });
    }
    // The point at sweep t; the arc between two points is replaced by its
    // chords at most 60 degrees apart, outside the reach
    constexpr qreal MaxChord = 60.0 / 360;
    const qreal outer = reach / std::cos(qDegreesToRadians(30.0));
    const auto at = [&](qreal t) {
        const qreal a = angle - t * 2 * M_PI;
        return center + QPointF(std::cos(a), -std::sin(a)) * outer;
    };
    const auto addPath = [&](const QList<QPointF> &points, const QColor &c) {
        Element path;
        path.type = "Path"_L1;
        path.props.insert("d"_L1, svgPolygonData(points));
        path.props.insert("fill"_L1, c.name(QColor::HexRgb).toUpper());
        if (c.alpha() != 255)
            path.props.insert("fillOpacity"_L1, QString::number(svgNumber(c.alphaF())));
        paint->children.append(path);
    };
    // Opaque wedges are drawn from the last to the first over a base of the
    // last colour, each reaching back below the ones drawn after it: an
    // antialiased edge then lies between two neighbouring colours of the
    // gradient, also where many wedges share a pixel. None reaches over the
    // gradient's own seam, whose pixels get the first colour as Photoshop's.
    // Translucent wedges would add up, so those only meet.
    const qreal overlap = *opaque ? 45.0 / 360 : 0;
    if (*opaque && !wedges.isEmpty())
        addPath({ tile.topLeft(), tile.topRight(), tile.bottomRight(), tile.bottomLeft() }, wedges.last().color);
    for (auto it = wedges.crbegin(); it != wedges.crend(); ++it) {
        const qreal t0 = qMax(0.0, it->t0 - overlap);
        QList<QPointF> points = { center };
        const int chords = qMax(1, qCeil((it->t1 - t0) / MaxChord - 1e-9));
        for (int k = 0; k <= chords; ++k)
            points.append(at(t0 + (it->t1 - t0) * k / chords));
        addPath(points, it->color);
    }
    return true;
}

// The tile of the Pattern of svgGeometricGradientPaint() for the fill or the
// stroke of shape, in layer pixels: the layer rect and the canvas
QRectF geometricGradientTile(const QPsdShapeLayerItem *shape, const QSize &canvas)
{
    QRectF tile = QRectF(QPointF(), QSizeF(shape->rect().size()))
        | QRectF(-QPointF(shape->rect().topLeft()), QSizeF(canvas));
    tile = QRectF(QPointF(std::floor(tile.x()) - 8, std::floor(tile.y()) - 8),
                  QPointF(std::ceil(tile.right()) + 8, std::ceil(tile.bottom()) + 8));
    if (shape->vectorMaskDensity() == 255 && !(shape->vectorMaskFeather() > 0)) {
        // Only such a mask shows paint left of or above the layer (the Svg
        // starts at the layer's corner otherwise): a tile from that corner
        // needs no translation (which react-native-svg ignores in a Pattern
        // on iOS)
        tile.setTopLeft(QPointF());
    }
    return tile;
}

// The angle gradient of a vector stroke, as svgGeometricGradientPaint() takes
// it. QPsdShapeLayerItem gives the pen a QConicalGradient at the gradient's
// centre and angle whose stops run counter-clockwise (position 1 - t for
// Photoshop's clockwise t), with hard steps for stripes: two stops next to
// each other in different colours.
QPsdShapeLayerItem::FillGradient strokeAngleGradient(const QConicalGradient *gradient)
{
    QPsdShapeLayerItem::FillGradient fill;
    const QGradientStops stops = gradient->stops();
    if (stops.isEmpty())
        return fill;
    fill.type = "Angl";
    fill.center = gradient->center();
    fill.angle = gradient->angle();
    fill.extent = 1; // unused by an angle gradient
    const auto at = [&](qreal position) {
        if (position <= stops.first().first)
            return stops.first().second;
        for (qsizetype i = 1; i < stops.size(); ++i) {
            const auto &a = stops.at(i - 1);
            const auto &b = stops.at(i);
            if (position > b.first)
                continue;
            const qreal f = b.first > a.first ? (position - a.first) / (b.first - a.first) : 1.0;
            return QColor::fromRgbF(a.second.redF() + (b.second.redF() - a.second.redF()) * f,
                                    a.second.greenF() + (b.second.greenF() - a.second.greenF()) * f,
                                    a.second.blueF() + (b.second.blueF() - a.second.blueF()) * f,
                                    a.second.alphaF() + (b.second.alphaF() - a.second.alphaF()) * f);
        }
        return stops.last().second;
    };
    constexpr int Size = 1024;
    for (int i = 0; i < Size; ++i)
        fill.lut.append(at(1.0 - i / qreal(Size - 1)).rgba());
    for (qsizetype i = 1; i < stops.size(); ++i) {
        if (stops.at(i).first - stops.at(i - 1).first < 1e-4 && stops.at(i).second != stops.at(i - 1).second)
            fill.breaks.append(1.0 - (stops.at(i).first + stops.at(i - 1).first) / 2);
    }
    fill.stripes = !fill.breaks.isEmpty();
    return fill;
}

// The GdFl descriptor of a gradient fill layer (empty without one)
QHash<QByteArray, QVariant> gradientFillDescriptor(const QPsdAbstractLayerItem *item)
{
    const auto info = item->record().additionalLayerInformation();
    if (!info.contains("GdFl"))
        return {};
    return info.value("GdFl").value<QPsdDescriptor>().data();
}

// Does the layer paint its fill at all (a vector stroke may turn it off)
bool shapeFillEnabled(const QPsdAbstractLayerItem *item)
{
    const auto info = item->record().additionalLayerInformation();
    if (!info.contains("vstk"))
        return true;
    return info.value("vstk").value<QPsdVectorStrokeData>().fillEnabled();
}

// The stroke effect of an image layer React Native draws as a View border:
// one enabled stroke (several in lfx2 are not read) filled with one colour.
// The border follows the layer's box, not its pixels' outline.
const QPsdBorder *nativeImageBorder(const QPsdAbstractLayerItem *item)
{
    if (!item || item->type() != QPsdAbstractLayerItem::Image
        || !enabledLayerEffects(item).testFlag(LayerEffect::Stroke))
        return nullptr;
    const auto *border = item->border();
    if (!border || !border->isEnable() || border->fillType() != QPsdBorder::Solid || border->size() <= 0
        || item->borders().size() > 1)
        return nullptr;
    return border;
}

// The Photoshop name of an adjustment layer's kind from its key ("Curves"),
// empty for an unknown key
QString adjustmentKindName(const QByteArray &key)
{
    static const std::pair<const char *, const char *> names[] = {
        { "brit", "Brightness/Contrast" }, { "levl", "Levels" }, { "curv", "Curves" },
        { "expA", "Exposure" }, { "vibA", "Vibrance" }, { "hue2", "Hue/Saturation" },
        { "blnc", "Color Balance" }, { "blwh", "Black & White" }, { "phfl", "Photo Filter" },
        { "mixr", "Channel Mixer" }, { "clrL", "Color Lookup" }, { "nvrt", "Invert" },
        { "post", "Posterize" }, { "thrs", "Threshold" }, { "grdm", "Gradient Map" },
        { "selc", "Selective Color" }, { "grnA", "Grain" },
        { "clrd", "Clarity and Dehaze" },
    };
    for (const auto &[k, name] : names) {
        if (key == k)
            return QString::fromLatin1(name);
    }
    return {};
}

// The React Native filter (CSS filter functions, applied left to right) that
// redoes an adjustment layer's colour change, empty when no filter does it
// exactly. Only per-channel affine changes are mapped, whose filter result is
// Photoshop's formula:
// - Invert: 1 - v; at an opacity o the layer mixes v and 1 - v, which is
//   invert(o)
// - legacy Brightness/Contrast: clamp(v + b), then the contrast around mid
//   grey: (v - 0.5) / (1 - c) + 0.5 for c > 0, (v - 0.5) * (1 + c) + 0.5 for
//   c < 0. contrast() is (v - 0.5) * k + 0.5 and brightness() is v * m, so
//   v + b is contrast(1 / (1 + 2b)) brightness(1 + 2b) for b > 0 (the
//   contrast keeps v inside [0, 1], the brightness clamps at 1 where v + b
//   does) and brightness(1 / (1 - 2b)) contrast(1 - 2b) for b < 0 (the
//   contrast clamps at 0 where v + b does). Opacity 100 % only: below that
//   Photoshop mixes the clamped result with v, which no filter list does.
// Threshold, Gradient Map, Black & White, Levels, Curves, Exposure, Posterize
// and the modern Brightness/Contrast are react-native-svg filters
// (outputAdjustmentPrimitives()). The rest (Hue/Saturation, whose HSL formula
// the luminance-based saturate() and hue-rotate() do not reproduce, ...) has
// none.
QString adjustmentFilter(const QPsdAdjustmentLayerItem *adjustment, qreal opacity)
{
    const QByteArray key = adjustment->adjustmentKey();
    const auto ali = adjustment->record().additionalLayerInformation();
    auto number = [](double v) {
        return QString::number(std::round(v * 10000) / 10000, 'g', 6);
    };
    if (key == "nvrt")
        return u"invert(%1)"_s.arg(number(opacity));
    if (key == "brit" && qFuzzyCompare(opacity, 1.0)) {
        // Brightness/Contrast without the legacy flag keeps its values in
        // CgEd and uses another formula
        const QVariant cged = ali.value("CgEd");
        if (cged.canConvert<QPsdDescriptor>()) {
            const auto hash = cged.value<QPsdDescriptor>().data();
            if (hash.contains("Brgh") && !hash.value("useLegacy").toBool())
                return {};
        }
        const QVariantMap data = ali.value(key).toMap();
        const qreal b = data.value(u"brightness"_s).toDouble() / 255.0;
        const qreal c = std::clamp(data.value(u"contrast"_s).toDouble() / 100.0, -1.0, 0.999);
        QStringList functions;
        if (b > 0)
            functions << u"contrast(%1)"_s.arg(number(1 / (1 + 2 * b))) << u"brightness(%1)"_s.arg(number(1 + 2 * b));
        else if (b < 0)
            functions << u"brightness(%1)"_s.arg(number(1 / (1 - 2 * b))) << u"contrast(%1)"_s.arg(number(1 - 2 * b));
        if (c > 0)
            functions << u"contrast(%1)"_s.arg(number(1 / (1 - c)));
        else if (c < 0)
            functions << u"contrast(%1)"_s.arg(number(1 + c));
        return functions.isEmpty() ? u"none"_s : functions.join(u' ');
    }
    return {};
}

// The stroke effect of a shape layer React Native draws as the shape's own
// SVG stroke: one enabled stroke on a shape without a vector stroke (the
// effect then follows the shape's outline), filled with one colour, a
// linear, radial or reflected gradient, or a pattern whose image is there
const QPsdBorder *shapeStrokeEffect(const QPsdAbstractLayerItem *item, const QPsdGuiLayerTreeItemModel *gui)
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item);
    if (!shape || shape->pen().style() != Qt::NoPen
        || !enabledLayerEffects(item).testFlag(LayerEffect::Stroke))
        return nullptr;
    const auto *border = item->border();
    if (!border || !border->isEnable() || border->size() <= 0 || item->borders().size() > 1)
        return nullptr;
    switch (border->fillType()) {
    case QPsdBorder::Solid:
        return border;
    case QPsdBorder::Gradient: {
        const QByteArray type = border->gradientType();
        if (type != "Lnr " && type != "Rdl " && type != "Rflc")
            return nullptr;
        const auto spec = QtPsdGui::gradientSpecFromDescriptor(border->gradient(), border->gradientMethod(),
                                                               border->isGradientReversed());
        return spec.colorStops.isEmpty() ? nullptr : border;
    }
    case QPsdBorder::Pattern:
        if (!border->patternFill() || !gui || gui->patternImage(border->patternFill()->patternID()).isNull())
            return nullptr;
        return border;
    }
    return nullptr;
}

// ---- Layer shadows (boxShadow, textShadow) -----------------------------------
// Drop shadow, inner shadow and outer glow as Photoshop stores them in the
// lfx2/lmfx descriptor. React Native draws them natively where their shape
// is the box of a View (boxShadow, inset for the inner shadow) or the glyphs
// of a Text (textShadow*); the rest is left out and reported.

struct LayerShadow
{
    enum Kind { Drop, Inner, OuterGlow };
    Kind kind = Drop;
    QColor color = Qt::black;
    QPsdBlend::Mode blendMode = QPsdBlend::Multiply;
    qreal opacity = 0.75;
    qreal angle = 120;      // light angle, counter-clockwise from +x
    qreal distance = 0;
    qreal size = 0;
    qreal spread = 0;       // spread / choke, 0-1
    qreal noise = 0;        // 0-1
    bool linearContour = true;
    bool gradientGlow = false;
    bool knockout = true;   // drop shadow: "Layer Knocks Out Drop Shadow"
};

qreal descriptorNumber(const QHash<QByteArray, QVariant> &data, const QByteArray &key, qreal defaultValue = 0)
{
    const auto it = data.constFind(key);
    if (it == data.constEnd())
        return defaultValue;
    if (it->metaType() == QMetaType::fromType<QPsdUnitFloat>())
        return it->value<QPsdUnitFloat>().value();
    bool ok = false;
    const qreal v = it->toDouble(&ok);
    return ok && std::isfinite(v) ? v : defaultValue;
}

// The colour of an effect descriptor (RGBC, Grsc, CMYC or HSBC)
QColor effectColor(const QHash<QByteArray, QVariant> &data, const QColor &defaultColor)
{
    const auto it = data.constFind("Clr ");
    if (it == data.constEnd() || !it->canConvert<QPsdDescriptor>())
        return defaultColor;
    const auto descriptor = it->value<QPsdDescriptor>();
    const auto c = descriptor.data();
    const auto unit = [&](const char *key, qreal scale) {
        return std::clamp(descriptorNumber(c, key) / scale, 0.0, 1.0);
    };
    if (descriptor.classID() == "Grsc") {
        const qreal k = unit("Gry ", 100);
        return QColor::fromRgbF(1 - k, 1 - k, 1 - k);
    }
    if (descriptor.classID() == "CMYC")
        return QColor::fromCmykF(unit("Cyn ", 100), unit("Mgnt", 100), unit("Ylw ", 100), unit("Blck", 100)).toRgb();
    if (descriptor.classID() == "HSBC")
        return QColor::fromHsvF(unit("H   ", 360), unit("Strt", 100), unit("Brgh", 100)).toRgb();
    return QColor::fromRgbF(unit("Rd  ", 255), unit("Grn ", 255), unit("Bl  ", 255));
}

// Is the contour (transfer curve) of an effect the linear default
bool linearContour(const QHash<QByteArray, QVariant> &data)
{
    const auto it = data.constFind("TrnS");
    if (it == data.constEnd() || !it->canConvert<QPsdDescriptor>())
        return true;
    const auto points = it->value<QPsdDescriptor>().data().value("Crv ").toList();
    for (const auto &point : points) {
        const auto p = point.value<QPsdDescriptor>().data();
        if (qAbs(descriptorNumber(p, "Hrzn") - descriptorNumber(p, "Vrtc")) > 0.5)
            return false;
    }
    return true;
}

// The enabled drop shadows, inner shadows and outer glows of the layer (lmfx
// with every instance, else lfx2), with the global light applied. Layers
// with the legacy lrFX block only have none here (reported as unsupported).
// handled tells whether the layer's shadow effects were read at all.
QList<LayerShadow> layerShadows(const QPsdAbstractLayerItem *item, qreal globalAngle, bool *handled)
{
    QList<LayerShadow> ret;
    *handled = false;
    const auto info = item->record().additionalLayerInformation();
    QByteArray key;
    for (const char *candidate : { "lmfx", "lfx2" }) {
        if (info.contains(candidate) && info.value(candidate).canConvert<QPsdDescriptor>()) {
            key = candidate;
            break;
        }
    }
    if (key.isEmpty())
        return ret;
    const auto fx = info.value(key).value<QPsdDescriptor>().data();
    *handled = true;
    if (!fx.value("masterFXSwitch", true).toBool())
        return ret;
    const struct {
        LayerShadow::Kind kind;
        QByteArray single;
        QByteArray multi;
    } kinds[] = {
        { LayerShadow::Drop, "DrSh", "dropShadowMulti" },
        { LayerShadow::Inner, "IrSh", "innerShadowMulti" },
        { LayerShadow::OuterGlow, "OrGl", "" },
    };
    for (const auto &k : kinds) {
        QVariantList entries;
        if (!k.multi.isEmpty() && fx.contains(k.multi))
            entries = fx.value(k.multi).toList();
        else if (fx.contains(k.single))
            entries.append(fx.value(k.single));
        for (const auto &entry : entries) {
            if (!entry.canConvert<QPsdDescriptor>())
                continue;
            const auto data = entry.value<QPsdDescriptor>().data();
            if (!data.value("enab", true).toBool())
                continue;
            LayerShadow s;
            s.kind = k.kind;
            const bool glow = k.kind == LayerShadow::OuterGlow;
            s.color = effectColor(data, glow ? QColor(255, 255, 190) : QColor(Qt::black));
            const QByteArray mode = data.value("Md  ").value<QPsdEnum>().value();
            s.blendMode = mode.isEmpty() ? (glow ? QPsdBlend::Screen : QPsdBlend::Multiply) : QPsdBlend::from(mode);
            s.opacity = std::clamp(descriptorNumber(data, "Opct", 100) / 100, 0.0, 1.0);
            s.angle = data.value("uglg", false).toBool() ? globalAngle : descriptorNumber(data, "lagl", 120);
            s.distance = std::clamp(descriptorNumber(data, "Dstn"), 0.0, 30000.0);
            s.size = std::clamp(descriptorNumber(data, "blur"), 0.0, 250.0);
            s.spread = std::clamp(descriptorNumber(data, "Ckmt") / 100, 0.0, 1.0);
            s.noise = std::clamp(descriptorNumber(data, "Nose") / 100, 0.0, 1.0);
            s.linearContour = linearContour(data);
            s.knockout = data.value("layerConceals", true).toBool();
            // An outer glow filled with a gradient instead of its colour
            s.gradientGlow = glow && data.contains("Grad") && !data.contains("Clr ");
            ret.append(s);
        }
    }
    return ret;
}

// "drop shadow", "inner shadow", "outer glow"
QString shadowName(const LayerShadow &s)
{
    switch (s.kind) {
    case LayerShadow::Drop: return u"drop shadow"_s;
    case LayerShadow::Inner: return u"inner shadow"_s;
    case LayerShadow::OuterGlow: return u"outer glow"_s;
    }
    return {};
}

QString blendModeName(QPsdBlend::Mode mode);

// Why React Native cannot draw the shadow with Normal compositing (empty
// when it can): a drop or inner shadow blending with Multiply in black is
// the same as Normal black; any other mode, a gradient glow or a glow not
// blending Normal is left out
QString shadowBlendProblem(const LayerShadow &s)
{
    if (s.gradientGlow)
        return u"gradient"_s;
    if (s.blendMode == QPsdBlend::Normal || s.blendMode == QPsdBlend::Invalid)
        return {};
    if (s.kind != LayerShadow::OuterGlow && s.blendMode == QPsdBlend::Multiply && s.color.lightness() == 0)
        return {};
    return u"blend mode %1"_s.arg(blendModeName(s.blendMode));
}

// The mixBlendMode of a drop or inner shadow drawn by a View of its own
// (empty when the shadow blends Normal, see shadowBlendProblem(), or React
// Native has no such mode)
QString shadowMixBlendMode(const LayerShadow &s)
{
    if (s.kind == LayerShadow::OuterGlow || shadowBlendProblem(s).isEmpty())
        return {};
    return mixBlendModeValue(s.blendMode);
}

// Has the layer a drop or inner shadow that may blend with what lies below
// it (a View with a mixBlendMode): its group is then its blending backdrop
bool hasBlendedShadow(const QPsdAbstractLayerItem *item)
{
    if (item->type() == QPsdAbstractLayerItem::Folder)
        return false;
    bool handled = false;
    const auto shadows = layerShadows(item, 0, &handled);
    return std::any_of(shadows.cbegin(), shadows.cend(), [](const LayerShadow &s) {
        return !shadowMixBlendMode(s).isEmpty();
    });
}

// The shadow offset from the light angle and distance (the shadow falls
// away from the light)
QPointF shadowOffset(const LayerShadow &s)
{
    if (s.kind == LayerShadow::OuterGlow)
        return {};
    const qreal a = qDegreesToRadians(s.angle);
    return QPointF(-std::cos(a) * s.distance, std::sin(a) * s.distance);
}

// Is the alpha of the layer pixels its whole rect (every pixel opaque)
bool opaqueRect(const QImage &image)
{
    if (image.isNull())
        return false;
    if (!image.hasAlphaChannel())
        return true;
    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < argb.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        for (int x = 0; x < argb.width(); ++x) {
            if (qAlpha(line[x]) != 255)
                return false;
        }
    }
    return true;
}

// The stroke effect of an image layer React Native draws as an SVG stroke
// around the layer box (outputImage()): one enabled stroke filled with a
// linear, radial or reflected gradient or a pattern whose image is there,
// around pixels that fill the layer rect and have no layer mask (only then
// is the box the pixels' outline the band follows). A one-colour stroke is a
// View border (nativeImageBorder()).
const QPsdBorder *svgImageBorder(const QPsdAbstractLayerItem *item, const QPsdGuiLayerTreeItemModel *gui)
{
    if (!item || item->type() != QPsdAbstractLayerItem::Image
        || !enabledLayerEffects(item).testFlag(LayerEffect::Stroke))
        return nullptr;
    const auto *border = item->border();
    if (!border || !border->isEnable() || border->size() <= 0 || item->borders().size() > 1)
        return nullptr;
    if (border->fillType() == QPsdBorder::Gradient) {
        const QByteArray type = border->gradientType();
        if (type != "Lnr " && type != "Rdl " && type != "Rflc")
            return nullptr;
        const auto spec = QtPsdGui::gradientSpecFromDescriptor(border->gradient(), border->gradientMethod(),
                                                               border->isGradientReversed());
        if (spec.colorStops.isEmpty())
            return nullptr;
    } else if (border->fillType() == QPsdBorder::Pattern) {
        if (!border->patternFill() || !gui || gui->patternImage(border->patternFill()->patternID()).isNull())
            return nullptr;
    } else {
        return nullptr;
    }
    if (!item->layerMask().isNull() || !opaqueRect(item->image()))
        return nullptr;
    return border;
}

// "Multiply", "Overlay", ...
QString blendModeName(QPsdBlend::Mode mode)
{
    static const char *const names[] = {
        "Invalid", "PassThrough", "Normal", "Dissolve", "Darken", "Multiply", "ColorBurn",
        "LinearBurn", "DarkerColor", "Lighten", "Screen", "ColorDodge", "LinearDodge",
        "LighterColor", "Overlay", "SoftLight", "HardLight", "VividLight", "LinearLight",
        "PinLight", "HardMix", "Difference", "Exclusion", "Subtract", "Divide", "Hue",
        "Saturation", "Color", "Luminosity",
    };
    static_assert(std::size(names) == QPsdBlend::Luminosity + 1);
    if (mode >= 0 && mode < int(std::size(names)))
        return QString::fromLatin1(names[mode]);
    return QString::fromLatin1(QPsdBlend::toKey(mode)).trimmed();
}

} // namespace

// How React Native draws the fill of a shape layer, reporting what it leaves
// out. Gradients and patterns are SVG paints (outputSvgFill()): the sampled
// stops of QPsdShapeLayerItem::brush() already carry Photoshop's
// interpolation, midpoints, opacity stops, reverse and reflection, and its
// geometry the angle, scale and offset. React Native has no conic and no
// diamond gradient: those fills are SVG shapes with native paints
// (svgGeometricGradientPaint()); dither is ignored.
QPsdExporterReactNativePlugin::ShapeFill QPsdExporterReactNativePlugin::shapeFill(const QPsdShapeLayerItem *shape) const
{
    // A gradient overlay effect replaces the fill (effectiveGradient()); it
    // is drawn in one colour and reported by outputShape()
    if ((shape->gradient() && !LayerEffects(QFlag(overlaysDrawnBits(shape))).testFlag(LayerEffect::GradientOverlay)) || !shapeFillEnabled(shape))
        return ShapeFill::Plain;

    const auto gdfl = gradientFillDescriptor(shape);
    const QBrush brush = shape->brush();
    const QByteArray type = gdfl.value("Type").value<QPsdEnum>().value();
    if (const QGradient *g = brush.gradient()) {
        if (g->type() == QGradient::LinearGradient || g->type() == QGradient::RadialGradient) {
            if (gdfl.value("Dthr").toBool())
                reportOmitted(shape, u"gradient dither"_s);
            return ShapeFill::Gradient;
        }
        // The angle gradient as a fan of wedges (svgGeometricGradientPaint())
        if (g->type() == QGradient::ConicalGradient && shape->fillGradient().type == "Angl") {
            if (gdfl.value("Dthr").toBool())
                reportOmitted(shape, u"gradient dither"_s);
            return ShapeFill::Gradient;
        }
        if (g->type() == QGradient::ConicalGradient)
            reportOmitted(shape, u"angle gradient fill"_s);
        else
            reportOmitted(shape, u"gradient fill"_s);
        return ShapeFill::Omitted;
    }
    if (brush.style() == Qt::TexturePattern) {
        // The diamond gradient (QPsdShapeLayerItem renders it as an image)
        // as four quadrants (svgGeometricGradientPaint())
        if (shape->fillGradient().type == "Dmnd") {
            if (gdfl.value("Dthr").toBool())
                reportOmitted(shape, u"gradient dither"_s);
            return ShapeFill::Gradient;
        }
        if (type == "Dmnd")
            reportOmitted(shape, u"diamond gradient fill"_s);
        else
            reportOmitted(shape, u"gradient fill"_s);
        return ShapeFill::Omitted;
    }
    if (brush.style() == Qt::NoBrush && !shape->vscgPatternId().isEmpty()) {
        if (model()->guiLayerTreeItemModel()->patternImage(shape->vscgPatternId()).isNull()) {
            reportOmitted(shape, u"pattern fill"_s);
            return ShapeFill::Omitted;
        }
        if (nativeColorOverlay(shape))
            reportOmitted(shape, u"color overlay effect"_s);
        return ShapeFill::Pattern;
    }
    if (brush.style() == Qt::NoBrush && !gdfl.isEmpty()) {
        // A gradient without colour stops (noise)
        reportOmitted(shape, u"noise gradient fill"_s);
        return ShapeFill::Omitted;
    }
    return ShapeFill::Plain;
}

// The SVG paint of a Gradient or Pattern fill: its definition is added to
// the Defs of svg (svgDefs()) with the id svgId(shape, "fill"), and the fill
// attribute value is returned. The geometry is in layer pixels, the Svg's
// own coordinates before the export scale (gradientTransform,
// patternTransform). color maps each colour (a native colour overlay);
// opaque tells whether every pixel of the paint is opaque.
QString QPsdExporterReactNativePlugin::outputSvgFill(const QPsdShapeLayerItem *shape, ShapeFill kind, Element *svg,
                                                     const std::function<QColor(const QColor &)> &color, bool *opaque) const
{
    *opaque = false;
    const QString id = svgId(shape, "fill"_L1);
    const QTransform exportScale = QTransform::fromScale(horizontalScale, verticalScale);
    Element paint;
    paint.props.insert("id"_L1, id);

    if (kind == ShapeFill::Gradient && (shape->fillGradient().type == "Dmnd" || shape->fillGradient().type == "Angl")) {
        // Vector geometry in a Pattern covering the layer rect and the
        // canvas (a vector mask below full density shows the fill there)
        const QRectF tile = geometricGradientTile(shape, canvasSize());
        QList<Element> gradients;
        if (!svgGeometricGradientPaint(shape->fillGradient(), tile, exportScale, color, &paint, &gradients, opaque)) {
            // (an empty LUT or a zero extent)
            reportOmitted(shape, shape->fillGradient().type == "Dmnd" ? u"diamond gradient fill"_s
                                                                      : u"angle gradient fill"_s);
            return u"none"_s;
        }
        svgDefs(svg).children.append(gradients);
    } else if (kind == ShapeFill::Gradient) {
        const QGradient *g = shape->brush().gradient();
        if (!g || !svgGradientPaint(g, exportScale, color, &paint)) {
            reportOmitted(shape, u"gradient fill"_s);
            return u"none"_s;
        }
        *opaque = std::all_of(g->stops().cbegin(), g->stops().cend(), [&](const QGradientStop &stop) {
            return color(stop.second).alpha() == 255;
        });
    } else if (kind == ShapeFill::Pattern) {
        // A tile of the pattern image anchored on the document origin and
        // rotated by the angle, as QPsdShapeItem paints it
        const QString patternId = shape->vscgPatternId();
        const QImage tile = model()->guiLayerTreeItemModel()->patternImage(patternId);
        const QString name = tile.isNull() ? QString()
            : imageStore.save(imageFileName(u"pattern_%1"_s.arg(patternId), "PNG"_L1), tile, "PNG");
        if (name.isEmpty()) {
            reportOmitted(shape, u"pattern fill"_s);
            return u"none"_s;
        }
        qreal scale = shape->vscgPatternScale();
        if (scale <= 0)
            scale = 1;
        const int width = qMax(1, qRound(tile.width() * scale));
        const int height = qMax(1, qRound(tile.height() * scale));
        paint.type = "Pattern"_L1;
        paint.props.insert("patternUnits"_L1, u"userSpaceOnUse"_s);
        paint.props.insert("width"_L1, width);
        paint.props.insert("height"_L1, height);
        const QTransform brush = QPsdPatternFill::brushTransform(shape->vscgPatternAngle(), QPointF(),
                                                                 -QPointF(shape->rect().topLeft()));
        const QString transform = svgTransform(brush * exportScale);
        if (!transform.isEmpty())
            paint.props.insert("patternTransform"_L1, transform);
        Element image;
        image.type = "SvgImage"_L1;
        image.props.insert("width"_L1, width);
        image.props.insert("height"_L1, height);
        image.props.insert("preserveAspectRatio"_L1, u"none"_s);
        image.props.insert("href"_L1, imagePath(name));
        paint.children.append(image);
        *opaque = !tile.hasAlphaChannel();
    } else {
        reportOmitted(shape, u"gradient fill"_s);
        return u"none"_s;
    }

    svgDefs(svg).children.append(paint);
    return svgUrl(id);
}

// ---- Overlay effects (colour, gradient, pattern) ------------------------------
// Photoshop paints the overlays over the layer's content, limited to its
// pixels, bottom to top: pattern, gradient, colour. React Native draws them
// natively with react-native-svg: on a shape layer as paths of the shape over
// its fill (outputShapeOverlays()), on an image layer as a rect masked by the
// alpha of the layer's own image (outputImageOverlays()). A blend mode React
// Native has is the mixBlendMode of an Svg of its own right above the layer.
// The Normal colour overlays the fill colours and tintColor already carry
// stay with withColorOverlay() and imageTintColor().

namespace {

// The overlays of the layer as lmfx (else lfx2) stores them, bottom to top;
// the kinds with more than one enabled instance go to *several instead
QList<QPsdExporterReactNativePlugin::Overlay> layerOverlays(const QPsdAbstractLayerItem *item, LayerEffects *several)
{
    using Overlay = QPsdExporterReactNativePlugin::Overlay;
    QList<Overlay> ret;
    const auto info = item->record().additionalLayerInformation();
    QByteArray key;
    for (const char *candidate : { "lmfx", "lfx2" }) {
        if (info.contains(candidate) && info.value(candidate).canConvert<QPsdDescriptor>()) {
            key = candidate;
            break;
        }
    }
    if (key.isEmpty())
        return ret;
    const auto fx = info.value(key).value<QPsdDescriptor>().data();
    if (!fx.value("masterFXSwitch", true).toBool())
        return ret;
    if (key == "lmfx" && info.contains("lfx2") && info.value("lfx2").canConvert<QPsdDescriptor>()
        && !info.value("lfx2").value<QPsdDescriptor>().data().value("masterFXSwitch", true).toBool())
        return ret;

    static const struct {
        LayerEffect effect;
        const char *single;
        const char *multi;
    } kinds[] = {
        { LayerEffect::PatternOverlay, "patternFill", nullptr },
        { LayerEffect::GradientOverlay, "GrFl", "gradientFillMulti" },
        { LayerEffect::ColorOverlay, "SoFi", "solidFillMulti" },
    };
    for (const auto &kind : kinds) {
        QList<QPsdDescriptor> descriptors;
        if (kind.multi && fx.contains(kind.multi)) {
            for (const auto &d : fx.value(kind.multi).toList()) {
                if (d.canConvert<QPsdDescriptor>())
                    descriptors.append(d.value<QPsdDescriptor>());
            }
        }
        if (descriptors.isEmpty() && fx.contains(kind.single) && fx.value(kind.single).canConvert<QPsdDescriptor>())
            descriptors.append(fx.value(kind.single).value<QPsdDescriptor>());
        descriptors.removeIf([](const QPsdDescriptor &d) { return !d.data().value("enab", false).toBool(); });
        if (descriptors.size() > 1)
            *several |= kind.effect;
        if (descriptors.size() != 1)
            continue;
        const QPsdDescriptor &descriptor = descriptors.first();
        const auto data = descriptor.data();
        Overlay o;
        o.effect = int(kind.effect);
        const QPsdBlend::Mode mode = QPsdBlend::from(data.value("Md  ").value<QPsdEnum>().value());
        o.blendMode = mode == QPsdBlend::Invalid || mode == QPsdBlend::PassThrough ? QPsdBlend::Normal : mode;
        o.opacity = std::clamp(descriptorNumber(data, "Opct", 100) / 100, 0.0, 1.0);
        switch (kind.effect) {
        case LayerEffect::ColorOverlay:
            o.color = effectColor(data, Qt::black);
            // the colour through the document profile (a CMYK colour)
            if (const auto sofi = singleColorOverlay(item); sofi && QColor(sofi->nativeColor()).isValid())
                o.color = QColor(sofi->nativeColor());
            break;
        case LayerEffect::GradientOverlay: {
            // As QPsdAbstractLayerItem reads it for gradientOverlayImage()
            o.spec = QtPsdGui::gradientSpecFromDescriptor(data.value("Grad"),
                                                          QString::fromLatin1(data.value("gs99").value<QPsdEnum>().value()),
                                                          data.value("Rvrs").toBool());
            const auto grad = data.value("Grad").value<QPsdDescriptor>().data();
            o.spec.easeWeight = QtPsdGui::gradientEaseWeight(o.spec.method, grad.contains("Intr") ? grad.value("Intr").toDouble() : 4096.0);
            const QByteArray type = data.value("Type").value<QPsdEnum>().value();
            if (!type.isEmpty())
                o.gradientType = type;
            o.angle = descriptorNumber(data, "Angl", 90);
            const qreal scale = descriptorNumber(data, "Scl ", 100);
            o.scale = scale > 0 ? scale / 100 : 1;
            const auto ofst = data.value("Ofst").value<QPsdDescriptor>().data();
            o.offset = QPointF(descriptorNumber(ofst, "Hrzn") / 100, descriptorNumber(ofst, "Vrtc") / 100);
            o.aligned = data.value("Algn", true).toBool();
            break;
        }
        case LayerEffect::PatternOverlay: {
            const QPsdPatternFill fill(descriptor);
            o.patternId = fill.patternID();
            o.angle = fill.angle();
            o.scale = fill.scale() > 0 ? fill.scale() / 100 : 1;
            o.patternPhase = fill.phase();
            o.aligned = fill.aligned();
            break;
        }
        default:
            break;
        }
        ret.append(o);
    }
    return ret;
}

// "gradient overlay effect", ...
QString overlayEffectName(int effect)
{
    for (const auto &[e, name] : layerEffectNames) {
        if (int(e) == effect)
            return QString::fromLatin1(name);
    }
    return {};
}

} // namespace

// The overlays React Native draws on a shape layer drawn as an Svg path or on
// an image layer, bottom to top. *handled gets the kinds that need no report:
// the drawn ones and those a native opaque Normal colour overlay covers.
// Several overlays of one kind, angle and diamond gradients, a pattern
// without its image, a shape whose fill is off (its pixels are the stroke
// alone) and a blended image layer keep their overlays reported.
QList<QPsdExporterReactNativePlugin::Overlay> QPsdExporterReactNativePlugin::drawnOverlays(const QPsdAbstractLayerItem *item,
                                                                                           int *handled) const
{
    QList<Overlay> ret;
    if (!item)
        return ret;
    const bool shape = item->type() == QPsdAbstractLayerItem::Shape;
    const bool image = item->type() == QPsdAbstractLayerItem::Image;
    if ((!shape && !image) || (shape && !shapeFillEnabled(item))
        || (image && !isPlainBlendMode(item->record().blendMode())))
        return ret;
    LayerEffects several;
    const QList<Overlay> overlays = layerOverlays(item, &several);
    // The single Normal colour overlay the content's colours carry
    const bool colorNative = shape ? nativeColorOverlay(item) : imageTintColor(item).isValid();
    if (colorNative) {
        // what lies below it shows only through its transparency, which
        // would put it over the gradient and the pattern: those stay reported
        const auto sofi = singleColorOverlay(item);
        if (sofi && sofi->opacity() >= 0.999 && handled) {
            for (const Overlay &o : overlays)
                *handled |= o.effect;
        }
        return ret;
    }
    const auto *gui = model()->guiLayerTreeItemModel();
    for (const Overlay &o : overlays) {
        switch (LayerEffect(o.effect)) {
        case LayerEffect::GradientOverlay:
            if ((o.gradientType != "Lnr " && o.gradientType != "Rdl " && o.gradientType != "Rflc")
                || o.spec.colorStops.isEmpty())
                continue;
            break;
        case LayerEffect::PatternOverlay:
            if (o.patternId.isEmpty() || !gui || gui->patternImage(o.patternId).isNull())
                continue;
            break;
        case LayerEffect::ColorOverlay:
            if (!o.color.isValid())
                continue;
            break;
        default:
            continue;
        }
        if (handled)
            *handled |= o.effect;
        ret.append(o);
    }
    return ret;
}

QString QPsdExporterReactNativePlugin::outputOverlayPaint(const QPsdAbstractLayerItem *item, const Overlay &overlay, Element *svg) const
{
    const QTransform exportScale = QTransform::fromScale(horizontalScale, verticalScale);
    Element paint;
    if (LayerEffect(overlay.effect) == LayerEffect::ColorOverlay)
        return overlay.color.name(QColor::HexRgb).toUpper();

    if (LayerEffect(overlay.effect) == LayerEffect::GradientOverlay) {
        // The geometry of QPsdAbstractLayerItem::gradientOverlayImage(): the
        // layer rect (or the canvas when not aligned with the layer), moved by
        // the offset; the angle, scale and reverse are in the stops and ends
        QRectF box(QPointF(), QSizeF(item->rect().size()));
        if (!overlay.aligned)
            box = QRectF(-QPointF(item->rect().topLeft()), QSizeF(canvasSize()));
        const QPointF center = box.center() + QPointF(overlay.offset.x() * box.width(), overlay.offset.y() * box.height());
        const qreal a = qDegreesToRadians(overlay.angle);
        const QPointF dir(std::cos(a), -std::sin(a));
        const qreal length = qMax<qreal>(1e-6, (qAbs(box.width() * dir.x()) + qAbs(box.height() * dir.y())) * overlay.scale);
        QGradientStops stops = QtPsdGui::gradientStops(overlay.spec);
        std::optional<QLinearGradient> linear;
        std::optional<QRadialGradient> radial;
        const QGradient *g = nullptr;
        if (overlay.gradientType == "Rdl ") {
            radial.emplace(center, length / 2, center);
            radial->setStops(stops);
            g = &*radial;
        } else {
            if (overlay.gradientType == "Rflc") {
                // The stops from the centre out, mirrored on both sides
                QGradientStops mirrored;
                for (auto it = stops.crbegin(); it != stops.crend(); ++it)
                    mirrored.append({ (1 - it->first) / 2, it->second });
                for (const auto &stop : std::as_const(stops))
                    mirrored.append({ 0.5 + stop.first / 2, stop.second });
                stops = mirrored;
            }
            linear.emplace(center - dir * length / 2, center + dir * length / 2);
            linear->setStops(stops);
            g = &*linear;
        }
        paint.props.insert("id"_L1, svgId(item, "gradientOverlay"_L1));
        if (!svgGradientPaint(g, exportScale, [](const QColor &c) { return c; }, &paint))
            return u"none"_s;
    } else {
        // A tile of the pattern image anchored on the document origin,
        // scaled, turned by the angle and shifted by the phase
        const QImage tile = model()->guiLayerTreeItemModel()->patternImage(overlay.patternId);
        const QString name = tile.isNull() ? QString()
            : imageStore.save(imageFileName(u"pattern_%1"_s.arg(overlay.patternId), "PNG"_L1), tile, "PNG");
        if (name.isEmpty())
            return u"none"_s;
        const int width = qMax(1, qRound(tile.width() * overlay.scale));
        const int height = qMax(1, qRound(tile.height() * overlay.scale));
        paint.type = "Pattern"_L1;
        paint.props.insert("id"_L1, svgId(item, "patternOverlay"_L1));
        paint.props.insert("patternUnits"_L1, u"userSpaceOnUse"_s);
        paint.props.insert("width"_L1, width);
        paint.props.insert("height"_L1, height);
        const QTransform t = QPsdPatternFill::brushTransform(overlay.angle, overlay.patternPhase,
                                                             -QPointF(item->rect().topLeft()));
        const QString transform = svgTransform(t * exportScale);
        if (!transform.isEmpty())
            paint.props.insert("patternTransform"_L1, transform);
        Element image;
        image.type = "SvgImage"_L1;
        image.props.insert("width"_L1, width);
        image.props.insert("height"_L1, height);
        image.props.insert("preserveAspectRatio"_L1, u"none"_s);
        image.props.insert("href"_L1, imagePath(name));
        paint.children.append(image);
    }
    const QString id = paint.props.value("id"_L1).toString();
    svgDefs(svg).children.append(paint);
    return svgUrl(id);
}

void QPsdExporterReactNativePlugin::outputShapeOverlays(const QPsdShapeLayerItem *shape, const Element &pathElement, Element *svg,
                                                        QList<Element> *inside, QList<Element> *blended) const
{
    // An Svg of its own above the layer blends with what lies below it: the
    // shape's own pixels where the overlay is, as long as the layer
    // composites Normal and has no raster mask the Svg would lack
    const bool ownSvg = shape->layerMask().isNull() && isPlainBlendMode(shape->record().blendMode());
    for (const Overlay &overlay : drawnOverlays(shape)) {
        const QString name = overlayEffectName(overlay.effect);
        Element path;
        path.type = "Path"_L1;
        path.props.insert("d"_L1, pathElement.props.value("d"_L1));
        if (pathElement.props.contains("fillRule"_L1))
            path.props.insert("fillRule"_L1, pathElement.props.value("fillRule"_L1));
        if (overlay.opacity < 1)
            path.props.insert("fillOpacity"_L1, QString::number(qRound(overlay.opacity * 1000) / 1000.0));
        QString mix;
        if (overlay.blendMode != QPsdBlend::Normal) {
            mix = mixBlendModeValue(overlay.blendMode);
            if (mix.isEmpty() || !ownSvg) {
                reportOmitted(shape, u"%1 blend mode %2"_s.arg(name, blendModeName(overlay.blendMode)));
                mix.clear();
            }
        }
        if (mix.isEmpty()) {
            path.props.insert("fill"_L1, outputOverlayPaint(shape, overlay, svg));
            inside->append(path);
        } else {
            Element own;
            own.type = "Svg"_L1;
            own.props.insert("pointerEvents"_L1, u"none"_s);
            path.props.insert("fill"_L1, outputOverlayPaint(shape, overlay, &own));
            own.children.append(path);
            own.styles.append({"mixBlendMode"_L1, mix});
            blended->append(own);
        }
        // The overlay covers the fill; a vector stroke's pixels outside the
        // path keep their own colour
        if (shape->pen().style() != Qt::NoPen)
            reportOmitted(shape, u"%1 on the stroke"_s.arg(name));
    }
}

void QPsdExporterReactNativePlugin::outputImageOverlays(const QModelIndex &imageIndex, const QString &imageName, Element *element,
                                                        ImportData *imports) const
{
    const auto *item = model()->layerItem(imageIndex);
    const QList<Overlay> overlays = drawnOverlays(item);
    if (overlays.isEmpty())
        return;
    // The layer rect (not a box grown by a border), its visibility and opacity
    Element base;
    outputBase(imageIndex, &base);
    base.styles.removeIf([](const StyleProperty &style) { return style.name == "mixBlendMode"_L1; });
    const int width = qMax(1, qRound(item->rect().width() * horizontalScale));
    const int height = qMax(1, qRound(item->rect().height() * verticalScale));
    // Pixels that do not cover the rect limit the overlay by their alpha: a
    // mask of the layer's own image (the file the Image shows)
    const bool covers = opaqueRect(item->image()) && item->layerMask().isNull();
    needsSvg = true;
    imports->insert("react-native-svg"_L1);
    for (const Overlay &overlay : overlays) {
        const QString name = overlayEffectName(overlay.effect);
        Element svg;
        svg.type = "Svg"_L1;
        svg.styles = base.styles;
        svg.props.insert("width"_L1, width);
        svg.props.insert("height"_L1, height);
        svg.props.insert("pointerEvents"_L1, u"none"_s);
        if (overlay.blendMode != QPsdBlend::Normal) {
            if (const QString mix = mixBlendModeValue(overlay.blendMode); !mix.isEmpty())
                svg.styles.append({"mixBlendMode"_L1, mix});
            else
                reportOmitted(item, u"%1 blend mode %2"_s.arg(name, blendModeName(overlay.blendMode)));
        }
        Element rect;
        rect.type = "Rect"_L1;
        rect.props.insert("width"_L1, width);
        rect.props.insert("height"_L1, height);
        rect.props.insert("fill"_L1, outputOverlayPaint(item, overlay, &svg));
        if (overlay.opacity < 1)
            rect.props.insert("fillOpacity"_L1, QString::number(qRound(overlay.opacity * 1000) / 1000.0));
        if (!covers) {
            const QString maskId = u"%1Mask%2"_s.arg(LayerEffect(overlay.effect) == LayerEffect::ColorOverlay ? "colorOverlay"_L1
                                                     : LayerEffect(overlay.effect) == LayerEffect::GradientOverlay ? "gradientOverlay"_L1
                                                                                                                   : "patternOverlay"_L1)
                                       .arg(item->id());
            Element mask;
            mask.type = "Mask"_L1;
            mask.props.insert("id"_L1, maskId);
            mask.props.insert("maskUnits"_L1, u"userSpaceOnUse"_s);
            mask.props.insert("maskType"_L1, u"alpha"_s);
            mask.props.insert("x"_L1, 0);
            mask.props.insert("y"_L1, 0);
            mask.props.insert("width"_L1, width);
            mask.props.insert("height"_L1, height);
            Element pixels;
            pixels.type = "SvgImage"_L1;
            pixels.props.insert("width"_L1, width);
            pixels.props.insert("height"_L1, height);
            pixels.props.insert("preserveAspectRatio"_L1, u"none"_s);
            pixels.props.insert("href"_L1, imagePath(imageName));
            mask.children.append(pixels);
            svgDefs(&svg).children.append(mask);
            rect.props.insert("mask"_L1, svgUrl(maskId));
        }
        svg.children.append(rect);
        element->above.append(svg);
    }
}

namespace {

// Is a RoundedRectangle's outline the rect with one circular radius, so that
// a View's borderRadius draws it exactly? QPsdVectorMaskSetting reads the
// radius horizontally from the eight anchors (top edge start minus left edge
// x); a corner scaled out of round has another vertical radius (left edge
// start minus top edge y), which only the path itself draws.
bool hasCircularCorners(const QPsdAbstractLayerItem::PathInfo &path)
{
    const QPainterPath &p = path.path;
    // moveTo + 8 cubics (3 elements each)
    if (p.elementCount() < 25)
        return true;
    const QPointF top = p.elementAt(0);
    const QPointF left = p.elementAt(21);
    const qreal rx = top.x() - left.x();
    const qreal ry = left.y() - top.y();
    return qAbs(qAbs(rx) - qAbs(ry)) < 0.5;
}

// The fill of a shape whose vector mask is below full density or feathered:
// a Rect of paint over the whole Svg, masked (svgId(shape, "vectorMask")) by
// white at (255 - density) / 255 everywhere and white inside the path, the
// path blurred by the feather as a Gaussian sigma (svgId(shape,
// "vectorMaskFeather")), as QPsdView draws it: alpha = outside + (1 -
// outside) * coverage. The Defs go into svg, whose width/height/viewBox
// (from origin) give the area; path is the shape's Path element.
QPsdExporterReactNativePlugin::Element vectorMaskFill(const QPsdShapeLayerItem *shape, QPsdExporterReactNativePlugin::Element *svg,
                                                      const QPsdExporterReactNativePlugin::Element &path, const QString &paint,
                                                      const QPointF &origin, qreal unitScale)
{
    using Element = QPsdExporterReactNativePlugin::Element;
    const QVariant width = svg->props.value("width"_L1);
    const QVariant height = svg->props.value("height"_L1);
    const auto area = [&](Element *e) {
        if (!qFuzzyIsNull(origin.x()))
            e->props.insert("x"_L1, svgNumber(origin.x()));
        if (!qFuzzyIsNull(origin.y()))
            e->props.insert("y"_L1, svgNumber(origin.y()));
        e->props.insert("width"_L1, width);
        e->props.insert("height"_L1, height);
    };

    Element mask;
    mask.type = "Mask"_L1;
    mask.props.insert("id"_L1, svgId(shape, "vectorMask"_L1));
    mask.props.insert("maskUnits"_L1, "userSpaceOnUse"_L1);
    area(&mask);
    if (const quint8 density = shape->vectorMaskDensity(); density < 255) {
        Element outside;
        outside.type = "Rect"_L1;
        area(&outside);
        outside.props.insert("fill"_L1, "white"_L1);
        outside.props.insert("fillOpacity"_L1, svgNumber((255 - density) / 255.0));
        mask.children.append(outside);
    }
    Element inside;
    inside.type = "Path"_L1;
    inside.props.insert("d"_L1, path.props.value("d"_L1));
    inside.props.insert("fill"_L1, "white"_L1);
    if (path.props.contains("fillRule"_L1))
        inside.props.insert("fillRule"_L1, path.props.value("fillRule"_L1));
    if (const double feather = shape->vectorMaskFeather(); feather > 0) {
        Element filter;
        filter.type = "Filter"_L1;
        filter.props.insert("id"_L1, svgId(shape, "vectorMaskFeather"_L1));
        filter.props.insert("filterUnits"_L1, "userSpaceOnUse"_L1);
        area(&filter);
        Element blur;
        blur.type = "FeGaussianBlur"_L1;
        blur.props.insert("stdDeviation"_L1, svgNumber(feather * unitScale));
        filter.children.append(blur);
        svgDefs(svg).children.append(filter);
        inside.props.insert("filter"_L1, svgUrl(svgId(shape, "vectorMaskFeather"_L1)));
    }
    mask.children.append(inside);
    svgDefs(svg).children.append(mask);

    Element fill;
    fill.type = "Rect"_L1;
    area(&fill);
    fill.props.insert("fill"_L1, paint);
    fill.props.insert("mask"_L1, svgUrl(svgId(shape, "vectorMask"_L1)));
    return fill;
}

} // namespace
// The drop shadows, inner shadows and outer glows of the layer, natively
// where target can draw them:
//  View  boxShadow on the element (drop shadows and outer glows outside the
//        box, inner shadows inset), the element's box being the layer's alpha
//  Text  textShadowColor/Offset/Radius for one drop shadow (else one outer
//        glow) on the glyphs
// A drop or inner shadow of a View blending other than Normal (or Multiply
// in black, which is the same) is returned in blended: a View of the same
// box with only that boxShadow and the shadow's mixBlendMode
// (appendBlendedShadows()). Other blends (modes React Native lacks, a Text
// or an outer glow not blending Normal) and everything with target None (an
// Svg path, a shape without a fill, pixels that do not fill the layer rect)
// are left out and reported ("<effect> effect"), as is any attribute the
// native shadow lacks (noise, contour, the spread of a text shadow, a
// knockout the target does not do under a fill below full opacity).
//
// Photoshop spreads the alpha by size × spread and blurs it by the rest of
// the size; CSS and React Native spread by spreadDistance and blur with a
// Gaussian whose extent is blurRadius.
QPsdExporterReactNativePlugin::BoxShadows QPsdExporterReactNativePlugin::outputShadows(
    const QPsdAbstractLayerItem *item, ShadowTarget target, Element *element) const
{
    BoxShadows ret;
    bool handled = false;
    const auto shadows = layerShadows(item, model()->guiLayerTreeItemModel()->globalLightAngle(), &handled);
    if (shadows.isEmpty())
        return ret;

    // The one shadow a Text draws
    qsizetype textShadow = -1;
    if (target == ShadowTarget::Text) {
        for (const auto kind : { LayerShadow::Drop, LayerShadow::OuterGlow }) {
            for (qsizetype i = 0; i < shadows.size() && textShadow < 0; ++i) {
                if (shadows.at(i).kind == kind && shadowBlendProblem(shadows.at(i)).isEmpty())
                    textShadow = i;
            }
        }
    }

    const auto num = [](qreal v) { return QString::number(qRound(v * 100) / 100.0); };
    for (qsizetype i = 0; i < shadows.size(); ++i) {
        const LayerShadow &s = shadows.at(i);
        const QString name = shadowName(s);
        // With "Transparency Shapes Layer" off the effect shape is the whole
        // canvas, so the layer knocks its drop shadow out everywhere:
        // Photoshop draws nothing (psd-zoo layer/transparency_shapes_layer).
        // Intentional: not drawn and not reported, as nothing of it is left
        // out (reactnative_report_fallbacks pins this)
        if (s.kind == LayerShadow::Drop && s.knockout && !item->transparencyShapesLayer())
            continue;
        if (target == ShadowTarget::None) {
            reportOmitted(item, u"%1 effect"_s.arg(name));
            continue;
        }
        // A drop or inner shadow of a View blending other than Normal is a
        // View of its own blending with mixBlendMode
        const QString mix = target == ShadowTarget::View ? shadowMixBlendMode(s) : QString();
        if (const QString problem = shadowBlendProblem(s); !problem.isEmpty() && mix.isEmpty()) {
            reportOmitted(item, u"%1 effect"_s.arg(name));
            continue;
        }
        if (target == ShadowTarget::Text && i != textShadow) {
            reportOmitted(item, u"%1 effect"_s.arg(name));
            continue;
        }
        if (s.noise > 0)
            reportOmitted(item, u"%1 effect noise"_s.arg(name));
        if (!s.linearContour)
            reportOmitted(item, u"%1 effect contour"_s.arg(name));
        // Under a fill below full opacity Photoshop shows the drop shadow
        // unless the layer knocks it out; a boxShadow is always knocked out
        // under its box, a textShadow never under its glyphs
        if (s.kind == LayerShadow::Drop && item->fillOpacity() < 1) {
            if (target == ShadowTarget::View && !s.knockout)
                reportOmitted(item, u"%1 effect knockout off"_s.arg(name));
            else if (target == ShadowTarget::Text && s.knockout)
                reportOmitted(item, u"%1 effect knockout"_s.arg(name));
        }

        QColor color = s.color;
        color.setAlphaF(s.opacity);
        const QPointF offset = shadowOffset(s);
        const qreal blur = s.size * (1 - s.spread) * unitScale;
        const qreal spread = s.size * s.spread * unitScale;
        if (target == ShadowTarget::Text) {
            if (s.spread > 0)
                reportOmitted(item, u"%1 effect spread"_s.arg(name));
            element->styles.append({"textShadowColor"_L1, colorValue(color)});
            element->styles.append({"textShadowOffset"_L1, u"{ width: %1, height: %2 }"_s
                                        .arg(num(offset.x() * horizontalScale), num(offset.y() * verticalScale))});
            element->styles.append({"textShadowRadius"_L1, qRound(blur * 100) / 100.0});
            continue;
        }
        const QString entry = u"{ offsetX: %1, offsetY: %2, blurRadius: %3, spreadDistance: %4, color: %5%6 }"_s
                                  .arg(num(offset.x() * horizontalScale), num(offset.y() * verticalScale),
                                       num(blur), num(spread), colorValue(color),
                                       s.kind == LayerShadow::Inner ? u", inset: true"_s : QString());
        if (!mix.isEmpty())
            ret.blended.append({ entry, mix, s.kind == LayerShadow::Inner });
        else
            (s.kind == LayerShadow::Inner ? ret.inset : ret.outer).append(entry);
    }
    return ret;
}

// A boxShadow style of the entries (none when empty)
void QPsdExporterReactNativePlugin::appendBoxShadow(Element *element, const QStringList &entries)
{
    if (!entries.isEmpty())
        element->styles.append({"boxShadow"_L1, u"[%1]"_s.arg(entries.join(", "_L1))});
}

void QPsdExporterReactNativePlugin::appendBlendedShadows(Element *element, const Element &box, const BoxShadows &shadows)
{
    for (const auto &blended : shadows.blended) {
        Element view;
        view.type = "View"_L1;
        for (const auto &style : box.styles) {
            if (style.name == "position"_L1 || style.name == "left"_L1 || style.name == "top"_L1
                || style.name == "width"_L1 || style.name == "height"_L1
                || style.name == "display"_L1 || style.name == "opacity"_L1
                || style.name == "transform"_L1 || style.name == "transformOrigin"_L1
                || (style.name.startsWith("border"_L1) && style.name.endsWith("Radius"_L1)))
                view.styles.append(style);
        }
        view.styles.append({"boxShadow"_L1, u"[%1]"_s.arg(blended.entry)});
        view.styles.append({"mixBlendMode"_L1, blended.mixBlendMode});
        (blended.inset ? element->above : element->below).append(view);
    }
}

// ---- Bevel and emboss (inset boxShadow) --------------------------------------
// Photoshop lights the slope of a bevel: the edges facing the light take the
// highlight colour, the edges facing away the shadow colour, fading towards
// the flat inside over the bevel size. React Native has no bump lighting; the
// inner part of the bevel is approximated by two inset boxShadows on the box
// of a View: the highlight offset away from the light (so it shows on the
// edges facing it) and the shadow offset towards it. Only what lies inside
// the layer box is drawn; the profile of the slope (technique, depth,
// altitude, contours, soften, texture) is not, and the approximation itself
// is reported.

namespace {

struct LayerBevel
{
    QByteArray style = "InrB";      // InrB, OtrB, Embs, PlEb, strokeEmboss
    QByteArray technique = "SfBL";  // SfBL smooth, PrBL chisel hard, Slmt chisel soft
    bool up = true;                 // direction Up (bvlD "In  ")
    qreal angle = 120;              // light angle, counter-clockwise from +x
    qreal altitude = 30;
    qreal depth = 1;                // srgR / 100
    qreal size = 5;
    qreal soften = 0;
    QColor highlightColor = Qt::white;
    QPsdBlend::Mode highlightMode = QPsdBlend::Screen;
    qreal highlightOpacity = 0.75;
    QColor shadowColor = Qt::black;
    QPsdBlend::Mode shadowMode = QPsdBlend::Multiply;
    qreal shadowOpacity = 0.75;
    bool linearGloss = true;        // gloss contour (TrnS)
    bool contour = false;           // Contour (useShape)
    bool texture = false;           // Texture (useTexture)
};

// The colour of a bevel descriptor key (hglC, sdwC), as effectColor() reads "Clr "
QColor bevelColor(const QHash<QByteArray, QVariant> &data, const QByteArray &key, const QColor &defaultColor)
{
    const auto it = data.constFind(key);
    if (it == data.constEnd())
        return defaultColor;
    QHash<QByteArray, QVariant> wrapped;
    wrapped.insert("Clr ", *it);
    return effectColor(wrapped, defaultColor);
}

// The enabled bevel and emboss of the layer read from lmfx or lfx2 (a
// legacy lrFX one is reported by reportUnsupported())
std::optional<LayerBevel> layerBevel(const QPsdAbstractLayerItem *item, qreal globalAngle)
{
    if (!item)
        return std::nullopt;
    const auto info = item->record().additionalLayerInformation();
    QByteArray key;
    for (const char *candidate : { "lmfx", "lfx2" }) {
        if (info.contains(candidate) && info.value(candidate).canConvert<QPsdDescriptor>()) {
            key = candidate;
            break;
        }
    }
    if (key.isEmpty())
        return std::nullopt;
    // (masterFXSwitch of lmfx and lfx2 included)
    if (!enabledLayerEffects(item).testFlag(LayerEffect::BevelEmboss))
        return std::nullopt;
    const auto fx = info.value(key).value<QPsdDescriptor>().data();
    if (!fx.value("ebbl").canConvert<QPsdDescriptor>())
        return std::nullopt;
    const auto data = fx.value("ebbl").value<QPsdDescriptor>().data();
    if (!data.value("enab", false).toBool())
        return std::nullopt;
    const auto enumValue = [&](const char *k) { return data.value(k).value<QPsdEnum>().value(); };
    LayerBevel b;
    if (const QByteArray style = enumValue("bvlS"); !style.isEmpty())
        b.style = style;
    if (const QByteArray technique = enumValue("bvlT"); !technique.isEmpty())
        b.technique = technique;
    b.up = enumValue("bvlD") != "Out ";
    b.angle = data.value("uglg", false).toBool() ? globalAngle : descriptorNumber(data, "lagl", 120);
    b.altitude = std::clamp(descriptorNumber(data, "Lald", 30), 0.0, 90.0);
    b.depth = std::clamp(descriptorNumber(data, "srgR", 100) / 100, 0.01, 10.0);
    b.size = std::clamp(descriptorNumber(data, "blur", 5), 0.0, 250.0);
    b.soften = std::clamp(descriptorNumber(data, "Sftn"), 0.0, 16.0);
    b.highlightColor = bevelColor(data, "hglC", Qt::white);
    const QByteArray highlightMode = enumValue("hglM");
    b.highlightMode = highlightMode.isEmpty() ? QPsdBlend::Screen : QPsdBlend::from(highlightMode);
    b.highlightOpacity = std::clamp(descriptorNumber(data, "hglO", 75) / 100, 0.0, 1.0);
    b.shadowColor = bevelColor(data, "sdwC", Qt::black);
    const QByteArray shadowMode = enumValue("sdwM");
    b.shadowMode = shadowMode.isEmpty() ? QPsdBlend::Multiply : QPsdBlend::from(shadowMode);
    b.shadowOpacity = std::clamp(descriptorNumber(data, "sdwO", 75) / 100, 0.0, 1.0);
    b.linearGloss = linearContour(data);
    b.contour = data.value("useShape", false).toBool();
    b.texture = data.value("useTexture", false).toBool();
    return b;
}

// Can a Normal inset shadow of color draw a bevel light blending with mode:
// Normal itself, Screen with white and Multiply with black are the same as
// Normal in that colour
bool normalBevelLight(QPsdBlend::Mode mode, const QColor &color)
{
    if (mode == QPsdBlend::Normal || mode == QPsdBlend::Invalid)
        return true;
    if (mode == QPsdBlend::Screen)
        return color.red() == 255 && color.green() == 255 && color.blue() == 255;
    if (mode == QPsdBlend::Multiply)
        return color.lightness() == 0;
    return false;
}

} // namespace

QStringList QPsdExporterReactNativePlugin::outputBevel(const QPsdAbstractLayerItem *item, ShadowTarget target) const
{
    QStringList ret;
    // The image of a Native Button has its effects baked by its export hint
    if (isMergedSourceLayer(item))
        return ret;
    const auto bevel = layerBevel(item, model()->guiLayerTreeItemModel()->globalLightAngle());
    if (!bevel)
        return ret;
    const LayerBevel &b = *bevel;

    // The part inside the layer box: all of an inner bevel, the inner half
    // of an emboss or pillow emboss; an outer bevel and a stroke emboss lie
    // outside it (around the pixels or along the stroke)
    qreal size = 0;
    if (b.style == "InrB")
        size = b.size;
    else if (b.style == "Embs" || b.style == "PlEb")
        size = b.size / 2;
    if (target != ShadowTarget::View || size <= 0) {
        reportOmitted(item, u"bevel and emboss effect"_s);
        return ret;
    }
    if (b.style == "Embs")
        reportOmitted(item, u"bevel and emboss effect emboss outer half"_s);
    else if (b.style == "PlEb")
        reportOmitted(item, u"bevel and emboss effect pillow emboss outer half"_s);
    // Inset shadows give a blurred band, not the slope Photoshop lights
    reportOmitted(item, u"bevel and emboss effect approximation"_s);
    if (b.technique == "PrBL")
        reportOmitted(item, u"bevel and emboss effect technique chisel hard"_s);
    else if (b.technique == "Slmt")
        reportOmitted(item, u"bevel and emboss effect technique chisel soft"_s);
    // The band is fitted to Photoshop's composite at the default depth
    // (100%) and altitude (30°); neither is read
    reportOmitted(item, u"bevel and emboss effect depth"_s);
    reportOmitted(item, u"bevel and emboss effect altitude"_s);
    if (b.soften > 0)
        reportOmitted(item, u"bevel and emboss effect soften"_s);
    if (!b.linearGloss)
        reportOmitted(item, u"bevel and emboss effect gloss contour"_s);
    if (b.contour)
        reportOmitted(item, u"bevel and emboss effect contour"_s);
    if (b.texture)
        reportOmitted(item, u"bevel and emboss effect texture"_s);

    // Fitted to the Photoshop composite of psd-zoo/bevel (inner bevel,
    // smooth, size 5; the inner half of an emboss): the highlight band is an
    // inset shadow offset by 0.6 × size with a blur radius (2σ) of 0.6 ×
    // size, the shadow band offset by 0.72 × size with 0.4 × size
    const qreal a = qDegreesToRadians(b.angle);
    // away from the light: an inset shadow offset that way shows on the
    // edges facing the light (Down swaps the lights)
    const QPointF away(-std::cos(a), std::sin(a));
    const auto num = [](qreal v) { return QString::number(qRound(v * 100) / 100.0); };
    const auto entry = [&](const QColor &c, qreal opacity, const QPointF &direction, qreal offset, qreal blur) {
        QColor color = c;
        color.setAlphaF(opacity);
        const QPointF o = direction * offset;
        return u"{ offsetX: %1, offsetY: %2, blurRadius: %3, spreadDistance: 0, color: %4, inset: true }"_s
            .arg(num(o.x() * horizontalScale), num(o.y() * verticalScale), num(blur * unitScale), colorValue(color));
    };
    const QPointF highlightDirection = b.up ? away : -away;
    if (!normalBevelLight(b.highlightMode, b.highlightColor))
        reportOmitted(item, u"bevel and emboss effect highlight blend mode %1"_s.arg(blendModeName(b.highlightMode)));
    else if (b.highlightOpacity > 0)
        ret.append(entry(b.highlightColor, b.highlightOpacity, highlightDirection, 0.6 * size, 0.6 * size));
    if (!normalBevelLight(b.shadowMode, b.shadowColor))
        reportOmitted(item, u"bevel and emboss effect shadow blend mode %1"_s.arg(blendModeName(b.shadowMode)));
    else if (b.shadowOpacity > 0)
        ret.append(entry(b.shadowColor, b.shadowOpacity, -highlightDirection, 0.72 * size, 0.4 * size));
    return ret;
}

// The SVG paint of a gradient or pattern vector stroke, added to the Defs of
// svg with the id svgId(shape, "stroke"); returns the stroke attribute value
// ("none" when there is nothing to paint). The geometry is in layer pixels
// like the fill's (outputSvgFill()); color maps each colour (a native colour
// overlay). The stroke opacity of a gradient is in its stops, that of a
// pattern in the pen colour (strokeOpacity, set by the caller). item is a
// shape layer, or an image layer with a stroke effect (svgImageBorder()).
QString QPsdExporterReactNativePlugin::outputSvgStroke(const QPsdAbstractLayerItem *item, const QPsdBorder *effect,
                                                       const QRectF &effectBox, Element *svg,
                                                       const std::function<QColor(const QColor &)> &color) const
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item);
    if (!effect && !shape)
        return u"none"_s;
    const QString id = svgId(item, "stroke"_L1);
    const QTransform exportScale = QTransform::fromScale(horizontalScale, verticalScale);
    Element paint;
    paint.props.insert("id"_L1, id);

    // The paint of the stroke effect (shapeStrokeEffect()), else of the
    // vector stroke
    std::optional<QLinearGradient> effectLinear;
    std::optional<QRadialGradient> effectRadial;
    const QGradient *g = nullptr;
    QString patternId;
    qreal patternScale = 1;
    qreal patternAngle = 0;
    QPointF patternPhase;
    if (effect && effect->fillType() == QPsdBorder::Gradient) {
        // Laid out over effectBox, as Photoshop does (QPsdStrokeRasterizer)
        const auto spec = QtPsdGui::gradientSpecFromDescriptor(effect->gradient(), effect->gradientMethod(),
                                                               effect->isGradientReversed());
        QGradientStops stops = QtPsdGui::gradientStops(spec);
        const QByteArray type = effect->gradientType();
        const qreal a = qDegreesToRadians(effect->gradientAngle());
        const QPointF dir(std::cos(a), -std::sin(a));
        const QPointF c = effectBox.center();
        const qreal scale = effect->gradientScale();
        if (type == "Rdl ") {
            const qreal r = qMax(1e-6, std::hypot(effectBox.width() / 2, effectBox.height() / 2) * scale);
            effectRadial.emplace(c, r, c);
            effectRadial->setStops(stops);
            g = &*effectRadial;
        } else {
            const qreal length = qMax(1e-6, (qAbs(effectBox.width() * dir.x()) + qAbs(effectBox.height() * dir.y())) * scale);
            if (type == "Rflc") {
                // The stops from the centre out, mirrored on both sides
                QGradientStops mirrored;
                for (auto it = stops.crbegin(); it != stops.crend(); ++it)
                    mirrored.append({ (1 - it->first) / 2, it->second });
                for (const auto &stop : std::as_const(stops))
                    mirrored.append({ 0.5 + stop.first / 2, stop.second });
                stops = mirrored;
            }
            effectLinear.emplace(c - dir * length / 2, c + dir * length / 2);
            effectLinear->setStops(stops);
            g = &*effectLinear;
        }
    } else if (effect && effect->fillType() == QPsdBorder::Pattern && effect->patternFill()) {
        const auto *fill = effect->patternFill();
        patternId = fill->patternID();
        patternScale = fill->scale() / 100;
        patternAngle = fill->angle();
        patternPhase = fill->phase();
    } else if (!effect) {
        g = shape->pen().brush().gradient();
        patternId = shape->strokePatternId();
        patternScale = shape->strokePatternScale();
        patternAngle = shape->strokePatternAngle();
        patternPhase = shape->strokePatternPhase();
    }

    if (g && g->type() == QGradient::ConicalGradient) {
        // Vector geometry in a Pattern covering the layer rect and the
        // canvas, as for the fill (outputSvgFill())
        const QRectF tile = geometricGradientTile(shape, canvasSize());
        QList<Element> gradients;
        bool opaque = false;
        if (!svgGeometricGradientPaint(strokeAngleGradient(static_cast<const QConicalGradient *>(g)), tile, exportScale,
                                       color, &paint, &gradients, &opaque)) {
            reportOmitted(shape, effect ? u"stroke effect"_s : u"gradient stroke"_s);
            return u"none"_s;
        }
        svgDefs(svg).children.append(gradients);
    } else if (g) {
        if (!svgGradientPaint(g, exportScale, color, &paint)) {
            reportOmitted(shape, effect ? u"stroke effect"_s : u"gradient stroke"_s);
            return u"none"_s;
        }
    } else if (!patternId.isEmpty()) {
        // A tile of the pattern image anchored on the document origin,
        // scaled, rotated by the angle and shifted by the phase, as
        // QPsdShapeItem paints the stroke
        const QImage tile = model()->guiLayerTreeItemModel()->patternImage(patternId);
        const QString name = tile.isNull() ? QString()
            : imageStore.save(imageFileName(u"pattern_%1"_s.arg(patternId), "PNG"_L1), tile, "PNG");
        if (name.isEmpty()) {
            reportOmitted(shape, effect ? u"stroke effect"_s : u"pattern stroke"_s);
            return u"none"_s;
        }
        const qreal scale = patternScale > 0 ? patternScale : 1;
        const int width = qMax(1, qRound(tile.width() * scale));
        const int height = qMax(1, qRound(tile.height() * scale));
        paint.type = "Pattern"_L1;
        paint.props.insert("patternUnits"_L1, u"userSpaceOnUse"_s);
        paint.props.insert("width"_L1, width);
        paint.props.insert("height"_L1, height);
        const QTransform t = QPsdPatternFill::brushTransform(patternAngle, patternPhase,
                                                             -QPointF(item->rect().topLeft()));
        const QString transform = svgTransform(t * exportScale);
        if (!transform.isEmpty())
            paint.props.insert("patternTransform"_L1, transform);
        Element image;
        image.type = "SvgImage"_L1;
        image.props.insert("width"_L1, width);
        image.props.insert("height"_L1, height);
        image.props.insert("preserveAspectRatio"_L1, u"none"_s);
        image.props.insert("href"_L1, imagePath(name));
        paint.children.append(image);
    } else {
        reportOmitted(shape, effect ? u"stroke effect"_s : u"stroke"_s);
        return u"none"_s;
    }
    svgDefs(svg).children.append(paint);
    return svgUrl(id);
}

namespace {

// Vertical text (Photoshop's vertical type tool) is drawn as a column when
// it is point text, unwarped and not on a path. Vertical paragraph (box)
// text, warped vertical text and vertical text on a path stay horizontal
// and are reported as "vertical text".
bool verticalTextDrawn(const QPsdTextLayerItem *text)
{
    return text->orientation() == Qt::Vertical
        && text->textType() == QPsdTextLayerItem::TextType::PointText
        && !text->isWarped() && text->textPath().isEmpty();
}

// Characters Photoshop keeps upright in a column: the CJK scripts and their
// full-width punctuation and symbols. Every other character is turned a
// quarter clockwise with its line.
bool isUprightInColumn(char32_t c)
{
    return (c >= 0x1100 && c <= 0x11FF)     // Hangul Jamo
        || (c >= 0x2E80 && c <= 0x2FDF)     // CJK radicals, Kangxi radicals
        || (c >= 0x2FF0 && c <= 0x303F)     // ideographic description, CJK symbols and punctuation
        || (c >= 0x3040 && c <= 0x31FF)     // kana, Bopomofo, Hangul compatibility, kanbun, CJK strokes
        || (c >= 0x3200 && c <= 0x4DBF)     // enclosed CJK, compatibility, extension A
        || (c >= 0x4E00 && c <= 0x9FFF)     // CJK unified ideographs
        || (c >= 0xA960 && c <= 0xA97F)     // Hangul Jamo extended A
        || (c >= 0xAC00 && c <= 0xD7FF)     // Hangul syllables, Jamo extended B
        || (c >= 0xF900 && c <= 0xFAFF)     // CJK compatibility ideographs
        || (c >= 0xFE30 && c <= 0xFE4F)     // CJK compatibility forms
        || (c >= 0xFF01 && c <= 0xFF60)     // full-width forms
        || (c >= 0xFFE0 && c <= 0xFFE6)
        || (c >= 0x20000 && c <= 0x3FFFF);  // CJK extensions B and later
}

// Upright characters whose glyph Photoshop replaces by its vertical form
// (OpenType vert / vrt2) or moves to the upper right of its em box in a
// column: CJK punctuation, brackets, the prolonged sound mark, small kana.
// A <Text> style has no font feature for that.
bool hasVerticalForm(char32_t c)
{
    switch (c) {
    case 0x3001: case 0x3002:                   // 、。
    case 0x301C: case 0x30FC:                   // 〜 ー
    case 0xFF08: case 0xFF09: case 0xFF0C: case 0xFF0E: case 0xFF1A: case 0xFF1B:
    case 0xFF3B: case 0xFF3D: case 0xFF5B: case 0xFF5D: case 0xFF5E: case 0xFF0D: case 0xFF1D:
    // small kana
    case 0x3041: case 0x3043: case 0x3045: case 0x3047: case 0x3049: case 0x3063:
    case 0x3083: case 0x3085: case 0x3087: case 0x308E: case 0x3095: case 0x3096:
    case 0x30A1: case 0x30A3: case 0x30A5: case 0x30A7: case 0x30A9: case 0x30C3:
    case 0x30E3: case 0x30E5: case 0x30E7: case 0x30EE: case 0x30F5: case 0x30F6:
        return true;
    default:
        return (c >= 0x3008 && c <= 0x3011) || (c >= 0x3014 && c <= 0x301B)
            || (c >= 0x31F0 && c <= 0x31FF);    // brackets, small Katakana extensions
    }
}

bool hasUprightVerticalGlyphs(const QPsdTextLayerItem *text)
{
    for (const auto &run : text->runs()) {
        for (const char32_t c : run.text.toUcs4()) {
            if (isUprightInColumn(c))
                return true;
        }
    }
    return false;
}

// The attributes of vertical text left out (reported in place of
// reactNativeTextOmissions()' "vertical text"): all of the orientation when
// the text is not drawn as a column, otherwise the vertical glyph forms of
// the upright characters
QStringList verticalTextOmissions(const QPsdTextLayerItem *text)
{
    if (!verticalTextDrawn(text))
        return { u"vertical text"_s };
    QStringList ret;
    for (const auto &run : text->runs()) {
        for (const char32_t c : run.text.toUcs4()) {
            if (hasVerticalForm(c)) {
                ret << u"vertical glyph forms"_s;
                return ret;
            }
        }
    }
    return ret;
}

// Half the cap height of font at pixelSize: Photoshop centres the cap height
// of the turned Latin glyphs of a column on its centre line, the x of the
// text origin (the measure of the Flutter exporter, which matches psd-zoo
// text/vertical). Without the face (no font database, as on a headless
// Windows host, where Qt draws boxes one em high) a typical cap height of
// 0.7 em is used instead.
qreal columnHalfCapHeight(const QFont &font, qreal pixelSize)
{
    const qreal fallback = pixelSize * 0.35;
    QRawFont raw = QRawFont::fromFont(font);
    if (pixelSize <= 0 || !raw.isValid())
        return fallback;
    raw.setPixelSize(pixelSize);
    const qreal capHeight = raw.capHeight();
    if (capHeight <= 0 || capHeight >= pixelSize * 0.9)
        return fallback;
    return capHeight / 2;
}

// The horizontal advance of text in font at pixelSize, letter spacing apart
qreal horizontalAdvance(const QFont &font, qreal pixelSize, const QString &text)
{
    QRawFont raw = QRawFont::fromFont(font);
    if (pixelSize <= 0 || !raw.isValid()) {
        QFont f = font;
        f.setPixelSize(qMax(1, qRound(pixelSize)));
        f.setLetterSpacing(QFont::AbsoluteSpacing, 0);
        return QFontMetricsF(f).horizontalAdvance(text);
    }
    raw.setPixelSize(pixelSize);
    qreal advance = 0;
    const auto glyphs = raw.glyphIndexesForString(text);
    for (const QPointF &a : raw.advancesForGlyphIndexes(glyphs, QRawFont::KernedAdvances))
        advance += a.x();
    return advance;
}

// A run's letter spacing in document pixels (as textRunStyles() reads it)
qreal runLetterSpacing(const QPsdTextLayerItem::Run &run)
{
    const qreal fontSize = run.font.pointSizeF();
    if (run.font.letterSpacingType() == QFont::AbsoluteSpacing) {
        qreal ls = run.font.letterSpacing();
        if (fontSize > 0)
            ls = std::round(ls / fontSize * 1000.0) * fontSize / 1000.0;
        return qAbs(ls) > 0.01 ? ls : 0;
    }
    if (run.font.letterSpacingType() == QFont::PercentageSpacing) {
        const qreal ls = run.font.letterSpacing();
        if (ls > 0.01 && qAbs(ls - 100.0) > 0.01)
            return (ls - 100.0) / 100.0 * fontSize;
    }
    return 0;
}

// The style named name of element, or nullptr
QPsdExporterReactNativePlugin::StyleProperty *findStyle(QPsdExporterReactNativePlugin::Element *element, QLatin1StringView name)
{
    for (auto &style : element->styles) {
        if (style.name == name)
            return &style;
    }
    return nullptr;
}

// A text shadow is offset in document space; inside a <Text> turned a
// quarter clockwise, (x, y) on screen is (y, -x) in the text
void unturnTextShadowOffset(QPsdExporterReactNativePlugin::Element *element)
{
    auto *style = findStyle(element, "textShadowOffset"_L1);
    if (!style)
        return;
    // "{ width: x, height: y }" (outputShadows())
    QString value = style->value.toString();
    value.remove(u'{').remove(u'}').remove(u"width:"_s).remove(u"height:"_s);
    const QStringList parts = value.split(u',');
    bool okX = false, okY = false;
    const qreal x = parts.value(0).trimmed().toDouble(&okX);
    const qreal y = parts.value(1).trimmed().toDouble(&okY);
    if (parts.size() != 2 || !okX || !okY)
        return;
    const auto num = [](qreal v) { return QString::number(qRound(v * 100) / 100.0); };
    style->value = u"{ width: %1, height: %2 }"_s.arg(num(y), num(-x));
}

} // namespace

bool QPsdExporterReactNativePlugin::outputVerticalText(const QModelIndex &textIndex, const QList<QPsdTextLayerItem::Run> &runs, Element *element, ImportData *imports) const
{
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));
    if (verticalTextLine || !text || runs.isEmpty() || !verticalTextDrawn(text))
        return false;

    // Parent-relative position, the same convention as computeBaseRect()
    QPointF offset;
    if (model()->layerHint(textIndex).type == QPsdExporterTreeItemModel::ExportHint::Merged) {
        offset = adjustRectForMerge(textIndex, QRect()).topLeft();
    } else if (textIndex.parent().isValid()) {
        if (const auto *parentItem = model()->layerItem(textIndex.parent()))
            offset = -QPointF(parentItem->rect().topLeft());
    }
    const QPointF origin = text->textOrigin() + offset;
    const auto num = [](qreal v) { return qRound(v * 100) / 100.0; };
    const auto firstVisible = std::find_if(runs.cbegin(), runs.cend(), [](const QPsdTextLayerItem::Run &run) {
        return !run.text.trimmed().isEmpty();
    });
    const QPsdTextLayerItem::Run &first = firstVisible != runs.cend() ? *firstVisible : runs.first();
    qreal maxSize = 0;
    qreal leading = 0;
    for (const auto &run : runs) {
        maxSize = std::max(maxSize, run.font.pointSizeF());
        leading = std::max(leading, runLeading(run));
    }
    if (leading <= 0)
        leading = maxSize * 1.2;

    // Photoshop sets each line as a column running down from the text
    // origin; further lines are further columns to the left, one leading
    // apart. Left, centre and right alignment of the line are top, centre
    // and bottom alignment of the column about the origin.
    const Qt::Alignment hAlign = first.alignment & Qt::AlignHorizontal_Mask;

    if (!hasUprightVerticalGlyphs(text)) {
        // Only turned glyphs: the horizontal <Text> of outputText(), turned
        // a quarter clockwise about the text origin on its first baseline,
        // so its top faces right and its lines go to the left; then moved
        // left by half the cap height, which centres the caps on the origin
        verticalTextLine = true;
        const bool ok = outputText(textIndex, element, imports);
        verticalTextLine = false;
        if (!ok || element->type != "Text"_L1)
            return ok;
        auto *left = findStyle(element, "left"_L1);
        auto *top = findStyle(element, "top"_L1);
        auto *width = findStyle(element, "width"_L1);
        if (!left || !top || !width)
            return true;
        // A box as long as the column (bounds() is the column, its long
        // side the line), so the line does not wrap
        const QRectF bounds = text->bounds();
        const int oldWidth = width->value.toInt();
        const int newWidth = qMax(oldWidth, qCeil((std::max(bounds.width(), bounds.height()) * 1.25 + 2 * maxSize) * horizontalScale));
        const int grow = newWidth - oldWidth;
        int l = left->value.toInt();
        if (hAlign & Qt::AlignHCenter)
            l -= grow / 2;
        else if (hAlign & (Qt::AlignRight | Qt::AlignTrailing))
            l -= grow;
        left->value = l;
        width->value = newWidth;
        const qreal pivotX = origin.x() * horizontalScale - l;
        const qreal pivotY = origin.y() * verticalScale - top->value.toInt();
        const qreal halfCap = columnHalfCapHeight(first.font, first.font.pointSizeF() * fontScaleFactor);
        unturnTextShadowOffset(element);
        element->styles.append({"transform"_L1, u"[{ translateX: %1 }, { rotate: '90deg' }]"_s.arg(num(-halfCap))});
        element->styles.append({"transformOrigin"_L1, u"'%1px %2px'"_s.arg(num(pivotX)).arg(num(pivotY))});
        return true;
    }

    // Upright glyphs: a View of the column(s), each upright character a
    // <Text> of its own centred on the column's centre line and one em (plus
    // the tracking) below the previous one, each run of other characters a
    // <Text> turned a quarter clockwise about the start of its baseline,
    // with the caps centred on the centre line
    struct Segment {
        const QPsdTextLayerItem::Run *run;
        QString text;
        bool upright;
        qreal advance;  // along the column, document pixels
    };
    QList<QList<Segment>> columns(1);
    for (const auto &run : runs) {
        const QString chars = run.fontCaps == 2 ? run.text.toUpper() : run.text;
        const qreal size = run.font.pointSizeF();
        const qreal spacing = runLetterSpacing(run);
        const QList<uint> ucs4 = chars.toUcs4();
        for (const uint c : ucs4) {
            if (c == '\n' || c == '\r' || c == 0x2029 || c == 0x03) {
                columns.append(QList<Segment>());
                continue;
            }
            const QString ch = QString::fromUcs4(reinterpret_cast<const char32_t *>(&c), 1);
            const bool upright = isUprightInColumn(c);
            auto &column = columns.last();
            if (upright || column.isEmpty() || column.last().upright || column.last().run != &run)
                column.append({ &run, ch, upright, 0 });
            else
                column.last().text += ch;
        }
        for (auto &column : columns) {
            for (auto &segment : column) {
                if (segment.run != &run || segment.advance > 0)
                    continue;
                if (segment.upright)
                    segment.advance = size + spacing;
                else
                    segment.advance = horizontalAdvance(run.font, size, segment.text) + spacing * segment.text.toUcs4().size();
            }
        }
    }

    QList<Element> children;
    QRectF extent;
    for (qsizetype i = 0; i < columns.size(); ++i) {
        const auto &column = columns.at(i);
        qreal length = 0;
        for (const auto &segment : column)
            length += segment.advance;
        qreal y = origin.y();
        if (hAlign & Qt::AlignHCenter)
            y -= length / 2.0;
        else if (hAlign & (Qt::AlignRight | Qt::AlignTrailing))
            y -= length;
        const qreal centreX = origin.x() - i * leading;
        for (const auto &segment : column) {
            const auto &run = *segment.run;
            const qreal size = run.font.pointSizeF();
            const qreal x = centreX + run.baselineShift;
            extent = extent.united(QRectF(x - size, y, 2 * size, std::max(segment.advance, size)));
            if (segment.text.trimmed().isEmpty()) {
                y += segment.advance;
                continue;
            }
            Element child;
            child.type = "Text"_L1;
            child.styles.append({"position"_L1, "'absolute'"_L1});
            QList<StyleProperty> runStyles = textRunStyles(run);
            if (segment.upright) {
                // The em box of the character: a line box one em high, as
                // wide as two, the glyph centred in it
                runStyles.removeIf([](const StyleProperty &s) { return s.name == "letterSpacing"_L1; });
                child.styles.append({"left"_L1, num((x - size) * horizontalScale)});
                child.styles.append({"top"_L1, num(y * verticalScale)});
                child.styles.append({"width"_L1, num(2 * size * horizontalScale)});
                child.styles.append(runStyles);
                child.styles.append({"lineHeight"_L1, num(size * fontScaleFactor)});
                child.styles.append({"textAlign"_L1, "'center'"_L1});
            } else {
                const qreal px = size * fontScaleFactor;
                const qreal ascent = lineAscentDescent(run.font, px).first;
                const qreal halfCap = columnHalfCapHeight(run.font, px);
                child.styles.append({"left"_L1, num((x - halfCap) * horizontalScale)});
                child.styles.append({"top"_L1, num(y * verticalScale - ascent)});
                child.styles.append({"width"_L1, qCeil((segment.advance * 1.5 + 2 * size) * horizontalScale)});
                child.styles.append(runStyles);
                child.styles.append({"textAlign"_L1, "'left'"_L1});
            }
            child.styles.append({"includeFontPadding"_L1, "false"_L1});
            child.textContent = jsxText(segment.text);
            outputShadows(text, ShadowTarget::Text, &child);
            if (!segment.upright) {
                unturnTextShadowOffset(&child);
                const qreal px = size * fontScaleFactor;
                child.styles.append({"transform"_L1, "[{ rotate: '90deg' }]"_L1});
                child.styles.append({"transformOrigin"_L1, u"'0px %1px'"_s.arg(num(lineAscentDescent(run.font, px).first))});
            }
            children.append(child);
            y += segment.advance;
        }
    }

    // The View covers the column(s); the characters are in its pixels
    const int left = qFloor(extent.left() * horizontalScale);
    const int top = qFloor(extent.top() * verticalScale);
    element->type = "View"_L1;
    element->styles.append({"position"_L1, "'absolute'"_L1});
    element->styles.append({"left"_L1, left});
    element->styles.append({"top"_L1, top});
    element->styles.append({"width"_L1, qCeil(extent.right() * horizontalScale) - left});
    element->styles.append({"height"_L1, qCeil(extent.bottom() * verticalScale) - top});
    if (auto opac = displayOpacity(text))
        element->styles.append({"opacity"_L1, *opac});
    if (const QString mix = layerMixBlendMode(text); !mix.isEmpty())
        element->styles.append({"mixBlendMode"_L1, mix});
    for (auto &child : children) {
        for (auto &style : child.styles) {
            if (style.name == "left"_L1)
                style.value = num(style.value.toDouble() - left);
            else if (style.name == "top"_L1)
                style.value = num(style.value.toDouble() - top);
        }
        element->children.append(child);
    }
    return true;
}

bool QPsdExporterReactNativePlugin::outputWarpedText(const QModelIndex &textIndex, const QList<QPsdTextLayerItem::Run> &runs, Element *element, ImportData *imports) const
{
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));
    if (!text || runs.isEmpty() || !glyphTextWarp(text))
        return false;
    const GlyphWarp warp(text->textWarp());
    const QTransform textTransform = text->transform();
    // Text space -> document under the warp
    const auto warped = [&](const QPointF &p) { return textTransform.map(warp.map(p)); };

    // The box the warp maps (text space: the baseline is y = 0) and the
    // extent of its image
    const QRectF box = text->textWarp().box();
    qreal maxSize = 0;
    for (const auto &run : runs)
        maxSize = std::max(maxSize, run.font.pointSizeF());
    constexpr int segments = 32;
    QRectF extent;
    const auto include = [&extent](const QPointF &p) {
        extent = extent.isNull() ? QRectF(p, QSizeF(0.001, 0.001)) : extent.united(QRectF(p, QSizeF(0.001, 0.001)));
    };
    for (int i = 0; i <= segments; ++i) {
        const qreal x = box.left() + box.width() * i / segments;
        const qreal y = box.top() + box.height() * i / segments;
        include(warped(QPointF(x, box.top())));
        include(warped(QPointF(x, box.bottom())));
        include(warped(QPointF(box.left(), y)));
        include(warped(QPointF(box.right(), y)));
    }
    extent.adjust(-maxSize, -maxSize, maxSize, maxSize);

    // Parent-relative position, the same convention as computeBaseRect()
    QPointF offset;
    if (model()->layerHint(textIndex).type == QPsdExporterTreeItemModel::ExportHint::Merged) {
        offset = adjustRectForMerge(textIndex, QRect()).topLeft();
    } else if (textIndex.parent().isValid()) {
        if (const auto *parentItem = model()->layerItem(textIndex.parent()))
            offset = -QPointF(parentItem->rect().topLeft());
    }

    // The Svg covers the warped box; the glyphs are placed in its pixels
    const int left = qFloor((extent.left() + offset.x()) * horizontalScale);
    const int top = qFloor((extent.top() + offset.y()) * verticalScale);
    const int right = qCeil((extent.right() + offset.x()) * horizontalScale);
    const int bottom = qCeil((extent.bottom() + offset.y()) * verticalScale);
    const auto toSvg = [&](const QPointF &p) {
        return QPointF((p.x() + offset.x()) * horizontalScale - left, (p.y() + offset.y()) * verticalScale - top);
    };

    needsSvg = true;
    imports->insert("react-native-svg"_L1);
    element->type = "Svg"_L1;
    element->props.insert("width"_L1, right - left);
    element->props.insert("height"_L1, bottom - top);
    element->styles.append({"position"_L1, "'absolute'"_L1});
    element->styles.append({"left"_L1, left});
    element->styles.append({"top"_L1, top});
    if (auto opac = displayOpacity(text))
        element->styles.append({"opacity"_L1, *opac});
    if (const QString mix = layerMixBlendMode(text); !mix.isEmpty())
        element->styles.append({"mixBlendMode"_L1, mix});

    // The font and paint of a run as react-native-svg text props. The
    // tracking is in the glyph positions.
    const auto setRunProps = [this](const QPsdTextLayerItem::Run &run, Element *target) {
        target->props.insert("fill"_L1, run.color.name(QColor::HexRgb).toUpper());
        if (run.color.alpha() != 255)
            target->props.insert("fillOpacity"_L1, svgNumber(run.color.alphaF()));
        for (const auto &style : textRunStyles(run)) {
            if (style.name == "fontFamily"_L1 || style.name == "fontWeight"_L1 || style.name == "fontStyle"_L1) {
                // 'Roboto' -> Roboto
                target->props.insert(style.name, style.value.toString().remove(u'\''));
            } else if (style.name == "fontSize"_L1) {
                target->props.insert(style.name, svgNumber(style.value.toDouble()));
            } else if (style.name == "textDecorationLine"_L1) {
                target->props.insert("textDecoration"_L1, style.value.toString().remove(u'\''));
            } else if (style.name == "fontVariant"_L1) {
                target->props.insert("fontVariant"_L1, u"small-caps"_s);
            }
        }
    };

    // One <Text> per character (grapheme cluster), laid out in font pixels:
    // the advances of the run's font, with its kerning and tracking. SVG
    // text has no textTransform: all caps are upper-case characters.
    struct Glyph {
        QString chars;
        qsizetype run = 0;
        qreal x = 0;         // origin on the baseline, from the start of the line
        qreal advance = 0;   // of the glyph alone
        qreal capHeight = 0;
    };
    QList<Glyph> glyphs;
    qreal pen = 0;
    for (qsizetype r = 0; r < runs.size(); ++r) {
        const auto &run = runs.at(r);
        QRawFont raw = QRawFont::fromFont(run.font);
        const qreal size = run.font.pointSizeF();
        const bool measured = raw.isValid() && size > 0;
        if (measured)
            raw.setPixelSize(size);
        const qreal spacing = run.font.letterSpacingType() == QFont::AbsoluteSpacing ? run.font.letterSpacing() : 0;
        const qreal capHeight = measured && raw.capHeight() > 0 ? raw.capHeight() : size * 0.7;
        const QString chars = run.fontCaps == 2 ? run.text.toUpper() : run.text;
        QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, chars);
        quint32 previous = 0;
        bool hasPrevious = false;
        qsizetype from = 0;
        for (qsizetype to = finder.toNextBoundary(); to > from; from = to, to = finder.toNextBoundary()) {
            Glyph glyph;
            glyph.chars = chars.mid(from, to - from);
            glyph.run = r;
            glyph.capHeight = capHeight;
            glyph.advance = size * 0.5;
            if (measured) {
                const auto indexes = raw.glyphIndexesForString(glyph.chars);
                const auto advances = raw.advancesForGlyphIndexes(indexes, QRawFont::SeparateAdvances);
                if (!advances.isEmpty()) {
                    glyph.advance = 0;
                    for (const QPointF &advance : advances)
                        glyph.advance += advance.x();
                    // The kerning of the pair with the glyph before
                    if (hasPrevious && run.font.kerning()) {
                        const QList<quint32> pair { previous, indexes.first() };
                        const auto kerned = raw.advancesForGlyphIndexes(pair, QRawFont::KernedAdvances);
                        const auto plain = raw.advancesForGlyphIndexes(pair, QRawFont::SeparateAdvances);
                        if (kerned.size() == 2 && plain.size() == 2)
                            pen += kerned.first().x() - plain.first().x();
                    }
                    previous = indexes.last();
                    hasPrevious = true;
                }
            }
            glyph.x = pen;
            pen += glyph.advance + spacing;
            glyphs.append(glyph);
        }
    }

    // Font pixels -> text space: along the line the advances take the width
    // of the box (the advance width of the line); across it the font size
    // already has the transform's scale across the baseline, which text
    // space does not have
    const qreal across = std::hypot(textTransform.m21(), textTransform.m22());
    const qreal sx = pen > 0 ? box.width() / pen : 1.0;
    const qreal sy = across > 0.001 ? 1.0 / across : 1.0;
    const auto n = [](qreal v) { return QString::number(svgNumber(v), 'g', 12); };
    for (const auto &glyph : std::as_const(glyphs)) {
        if (glyph.chars.trimmed().isEmpty() || glyph.advance <= 0 || glyph.capHeight <= 0)
            continue;
        // The cell of the glyph in text space and its affine image: up the
        // glyph, the least-squares line of the warp along the cell's centre
        // column, baseline to cap height (the warp is a cubic there, and its
        // tangent at one point puts the baseline and the cap line of a
        // strongly bent column, as in Shell, several pixels off); along the
        // line, the difference of the warp across the advance at mid height
        const qreal hx = glyph.advance * sx / 2.0;
        const qreal hy = glyph.capHeight * sy / 2.0;
        const QPointF centre(box.left() + glyph.x * sx + hx, -hy);
        constexpr int samples = 5;
        QPointF p, dy;
        qreal weight = 0;
        for (int j = 0; j < samples; ++j) {
            const qreal v = 2.0 * j / (samples - 1) - 1.0;
            const QPointF image = toSvg(warped(centre + QPointF(0, v * hy)));
            p += image;
            dy += v * image;
            weight += v * v;
        }
        p /= samples;
        dy /= weight * glyph.capHeight / 2.0;
        const QPointF dx = (toSvg(warped(centre + QPointF(hx, 0))) - toSvg(warped(centre - QPointF(hx, 0)))) / glyph.advance;
        // Glyph space (font pixels, the origin on the baseline) -> Svg
        const QPointF origin = p - dx * (glyph.advance / 2.0) + dy * (glyph.capHeight / 2.0);

        Element svgText;
        svgText.type = "SvgText"_L1;
        setRunProps(runs.at(glyph.run), &svgText);
        svgText.props.insert("transform"_L1, u"matrix(%1 %2 %3 %4 %5 %6)"_s.arg(n(dx.x()), n(dx.y()), n(dy.x()), n(dy.y()),
                                                                              n(origin.x()), n(origin.y())));
        svgText.textContent = jsxText(glyph.chars);
        element->children.append(svgText);
    }

    // An Svg has no text shadow: the shadows are reported
    outputShadows(text, ShadowTarget::None, element);
    return true;
}

bool QPsdExporterReactNativePlugin::outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports) const
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    auto path = shape->pathInfo();

    // The stroke React Native draws: one colour (a View border, an SVG
    // stroke), or a linear, radial, angle or pattern SVG paint
    // (outputSvgStroke()). A diamond gradient stroke is left out and
    // reported; the fill and the shape stay native either way.
    QPen pen = shape->pen();
    auto strokeAlignment = shape->strokeAlignment();
    bool hasStroke = pen.style() != Qt::NoPen;
    bool svgStroke = false;
    if (hasStroke && !shape->strokePatternId().isEmpty()) {
        if (model()->guiLayerTreeItemModel()->patternImage(shape->strokePatternId()).isNull()) {
            reportOmitted(shape, u"pattern stroke"_s);
            hasStroke = false;
        } else {
            if (nativeColorOverlay(shape))
                reportOmitted(shape, u"color overlay effect"_s);
            svgStroke = true;
        }
    } else if (const QGradient *g = pen.brush().gradient(); hasStroke && g
               && (g->type() == QGradient::LinearGradient || g->type() == QGradient::RadialGradient
                   || g->type() == QGradient::ConicalGradient)) {
        svgStroke = true;
    } else if (hasStroke && (pen.brush().gradient() || pen.brush().style() == Qt::TexturePattern)) {
        // A diamond gradient stroke: QPsdShapeLayerItem has it as pixels only
        reportOmitted(shape, u"gradient stroke"_s);
        hasStroke = false;
    }

    // A stroke effect of a shape without a vector stroke follows the shape's
    // outline, so it is drawn as the shape's own SVG stroke. Its band is a
    // dilation of the shape: round joins. The colour overlay lies below it.
    const QPsdBorder *strokeEffect = shapeStrokeEffect(shape, model()->guiLayerTreeItemModel());
    if (strokeEffect) {
        QColor color = strokeEffect->fillType() == QPsdBorder::Solid ? strokeEffect->color() : QColor(Qt::black);
        color.setAlphaF(color.alphaF() * std::clamp(strokeEffect->opacity(), 0.0, 1.0));
        pen = QPen(color, strokeEffect->size(), Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin);
        switch (strokeEffect->position()) {
        case QPsdBorder::Outer: strokeAlignment = QPsdShapeLayerItem::StrokeOutside; break;
        case QPsdBorder::Center: strokeAlignment = QPsdShapeLayerItem::StrokeCenter; break;
        case QPsdBorder::Inner: strokeAlignment = QPsdShapeLayerItem::StrokeInside; break;
        }
        hasStroke = true;
        svgStroke = strokeEffect->fillType() != QPsdBorder::Solid;
        if (strokeEffect->blendMode() != QPsdBlend::Normal && strokeEffect->blendMode() != QPsdBlend::Invalid)
            reportOmitted(shape, u"stroke effect blend mode %1"_s.arg(blendModeName(strokeEffect->blendMode())));
    }

    // A gradient or a pattern fill or stroke is an SVG paint: a rectangle (or
    // the whole layer) is then drawn as an Svg path as well
    const ShapeFill fill = shapeFill(shape);
    const bool svgFill = fill == ShapeFill::Gradient || fill == ShapeFill::Pattern;
    // An overlay effect is a path of the shape over the fill (outputShapeOverlays())
    const bool svgPaint = svgFill || svgStroke || strokeEffect || !drawnOverlays(shape).isEmpty();
    QList<Element> overlaysInside;
    QList<Element> overlaysBlended;
    QPoint overlaysGrow;
    // A vector mask below full density or feathered is an SVG mask of the
    // fill (vectorMaskFill()): the shape is then an Svg path as well
    const bool maskedFill = shape->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None
        && (shape->vectorMaskDensity() < 255 || shape->vectorMaskFeather() > 0);
    // A rounded rectangle with elliptical corners is no View borderRadius
    if (path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle && !path.path.isEmpty()
        && !hasCircularCorners(path)) {
        path.type = QPsdAbstractLayerItem::PathInfo::Path;
    }
    // A circle is an ellipse, which a View's borderRadius draws with a
    // coarser edge than its antialiased path: draw it as an SVG ellipse path
    if (path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle
        && path.rect.width() > 0 && qAbs(path.rect.width() - path.rect.height()) < 0.5
        && path.radius >= path.rect.width() / 2 - 0.01) {
        QPainterPath ellipse;
        ellipse.addEllipse(path.rect);
        path.type = QPsdAbstractLayerItem::PathInfo::Path;
        path.path = ellipse;
    }
    // A raster layer mask is an SVG mask of the whole shape (outputLayerMask())
    const bool layerMasked = !shape->layerMask().isNull();
    // A View border has neither dashes nor round or bevel joins, and the
    // View's fill lies below all of it: a dashed stroke, a rectangle's round
    // or bevel join and a translucent stroke outside the fill are the SVG
    // stroke of the outline instead. A filled View with shadows stays one
    // (an Svg has no boxShadow); what its border lacks is reported there.
    bool strokePath = false;
    if (hasStroke && !svgPaint && (path.type == QPsdAbstractLayerItem::PathInfo::Rectangle
                                   || path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle)) {
        const bool filled = fill == ShapeFill::Plain && (shape->gradient() || shape->brush() != Qt::NoBrush);
        const bool dashed = pen.style() == Qt::CustomDashLine && !pen.dashPattern().isEmpty();
        const bool joined = path.type == QPsdAbstractLayerItem::PathInfo::Rectangle && pen.joinStyle() != Qt::MiterJoin;
        const bool overFill = filled && pen.color().alpha() != 255 && strokeAlignment != QPsdShapeLayerItem::StrokeInside;
        bool handled = false;
        strokePath = (dashed || joined || overFill)
            && !(filled && !layerShadows(shape, model()->guiLayerTreeItemModel()->globalLightAngle(), &handled).isEmpty());
    }
    if ((svgPaint || maskedFill || layerMasked || strokePath) && path.type != QPsdAbstractLayerItem::PathInfo::Path) {
        const QRectF r = path.type == QPsdAbstractLayerItem::PathInfo::None || path.rect.isEmpty()
            ? QRectF(QPointF(), QSizeF(shape->rect().size())) : path.rect;
        QPainterPath p;
        if (strokePath && path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle && !path.path.isEmpty())
            p = path.path; // Photoshop's outline: the dashes start where it starts
        else if (path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle)
            p.addRoundedRect(r, path.radius, path.radius);
        else
            p.addRect(r);
        path.type = QPsdAbstractLayerItem::PathInfo::Path;
        path.path = p;
    }

    QColor strokeColor = pen.color();
    // The gradient overlay that replaces the fill
    // (QPsdAbstractLayerItem::gradient()) is drawn in one colour of it
    if (shape->gradient() && !LayerEffects(QFlag(overlaysDrawnBits(shape))).testFlag(LayerEffect::GradientOverlay))
        reportOmitted(shape, u"gradient overlay effect"_s);
    if (!strokeEffect)
        strokeColor = withColorOverlay(shape, strokeColor);
    const qreal contentOpacity = contentFillOpacity(shape);
    const auto fillColor = [&](const QColor &c) { return withColorOverlay(shape, c); };
    // a View's fill carries the content opacity in its alpha; an Svg path in fillOpacity
    const auto viewFillColor = [&](const QColor &c) { return withContentOpacity(fillColor(c), contentOpacity); };

    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::None: {
        element->type = "View"_L1;
        if (!outputBase(shapeIndex, element))
            return false;
        // A shape without a path has no outline to stroke
        if (hasStroke)
            reportOmitted(shape, u"stroke"_s);

        // Background color (a gradient or pattern fill is an Svg path)
        if (const QGradient *overlay = shape->gradient()) {
            if (!overlay->stops().isEmpty())
                element->styles.append({"backgroundColor"_L1, colorValue(viewFillColor(overlay->stops().first().second))});
        } else if (fill == ShapeFill::Plain && shape->brush() != Qt::NoBrush) {
            element->styles.append({"backgroundColor"_L1, colorValue(viewFillColor(shape->brush().color()))});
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
        // path.rect is relative to the layer rect, which Photoshop grows by
        // the antialiased edge (a 160 px square at 20 has the layer rect
        // 19..181): the View is the path rect, not the layer rect
        QRectF box = path.rect.isEmpty() ? QRectF(QPointF(), QSizeF(shape->rect().size())) : path.rect;
        box.adjust(-strokeOut, -strokeOut, strokeOut, strokeOut);
        if (!outputBase(shapeIndex, element))
            return false;
        // outputBase() places the layer rect in whole pixels (parent- and
        // artboard-relative, a merged layer moved); keep that placement and
        // give the exact box
        {
            const auto px = [](qreal v) { return qRound(v * 100) / 100.0; };
            for (auto &style : element->styles) {
                if (style.name == "left"_L1)
                    style.value = px(style.value.toDouble() + box.x() * horizontalScale);
                else if (style.name == "top"_L1)
                    style.value = px(style.value.toDouble() + box.y() * verticalScale);
                else if (style.name == "width"_L1)
                    style.value = px(box.width() * horizontalScale);
                else if (style.name == "height"_L1)
                    style.value = px(box.height() * verticalScale);
            }
        }

        // Background color (a gradient or pattern fill is an Svg path)
        if (const QGradient *overlay = shape->gradient()) {
            // The first colour of a gradient overlay (reported above)
            if (!overlay->stops().isEmpty())
                element->styles.append({"backgroundColor"_L1, colorValue(viewFillColor(overlay->stops().first().second))});
        } else if (fill == ShapeFill::Plain && shape->brush() != Qt::NoBrush) {
            element->styles.append({"backgroundColor"_L1, colorValue(viewFillColor(shape->brush().color()))});
        }

        // Border
        if (hasStroke) {
            element->styles.append({"borderWidth"_L1, qRound(strokeWidth * unitScale * 100) / 100.0});
            element->styles.append({"borderColor"_L1, colorValue(strokeColor)});
            if (pen.style() == Qt::CustomDashLine && !pen.dashPattern().isEmpty()) {
                // A View border has only React Native's own dash pattern
                reportOmitted(shape, u"dash pattern"_s);
            }
            // A View border has square corners; a round or bevel join of
            // the stroke is not drawn (rounded corners are borderRadius)
            if (path.type == QPsdAbstractLayerItem::PathInfo::Rectangle) {
                if (pen.joinStyle() == Qt::RoundJoin)
                    reportOmitted(shape, u"stroke join Round"_s);
                else if (pen.joinStyle() == Qt::BevelJoin)
                    reportOmitted(shape, u"stroke join Bevel"_s);
            }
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

        // The path is in layer coordinates and the Svg sits at the layer
        // rect: it reaches to the path's right and bottom edge (a path
        // inset by the antialiased edge would lose its last pixel) and
        // covers the layer rect (a paint covers it)
        const QRectF bounds = path.path.boundingRect();
        {
            const QRect layerRect = computeBaseRect(shapeIndex, {});
            element->props.insert("width"_L1, qMax(qCeil(bounds.right() * horizontalScale - 0.001), qRound(layerRect.width() * horizontalScale)));
            element->props.insert("height"_L1, qMax(qCeil(bounds.bottom() * verticalScale - 0.001), qRound(layerRect.height() * verticalScale)));
        }

        Element pathElement;
        pathElement.type = "Path"_L1;
        pathElement.props.insert("d"_L1, outputPathData(path.path));
        // SVG fills non-zero by default; Photoshop keeps the rule per path
        // (several subpaths, a boolean result with holes)
        if (path.path.fillRule() == Qt::OddEvenFill) {
            int subpaths = 0;
            for (int i = 0; i < path.path.elementCount(); ++i)
                subpaths += path.path.elementAt(i).isMoveTo() ? 1 : 0;
            if (subpaths > 1)
                pathElement.props.insert("fillRule"_L1, "evenodd"_L1);
        }

        // A vector mask below full density shows the fill across the whole
        // canvas, a feathered one beyond the path: the Svg grows to that
        // area (viewBox keeps the layer coordinates)
        QPointF svgOrigin;
        if (maskedFill) {
            const QSizeF svgSize(element->props.value("width"_L1).toInt() / horizontalScale,
                                 element->props.value("height"_L1).toInt() / verticalScale);
            QRectF area(QPointF(), svgSize);
            if (shape->vectorMaskDensity() < 255) {
                area |= QRectF(-QPointF(shape->rect().topLeft()), QSizeF(canvasSize()));
            } else {
                const qreal m = qCeil(3 * shape->vectorMaskFeather());
                area |= QRectF(QPointF(), QSizeF(shape->rect().size())).adjusted(-m, -m, m, m);
            }
            area = QRectF(QPointF(std::floor(area.x()), std::floor(area.y())),
                          QPointF(std::ceil(area.right()), std::ceil(area.bottom())));
            svgOrigin = QPointF(area.x() * horizontalScale, area.y() * verticalScale);
            const int w = qRound(area.width() * horizontalScale);
            const int h = qRound(area.height() * verticalScale);
            element->props.insert("width"_L1, w);
            element->props.insert("height"_L1, h);
            element->props.insert("viewBox"_L1, u"%1 %2 %3 %4"_s.arg(svgOrigin.x()).arg(svgOrigin.y()).arg(w).arg(h));
            for (auto &style : element->styles) {
                if (style.name == "left"_L1)
                    style.value = style.value.toDouble() + svgOrigin.x();
                else if (style.name == "top"_L1)
                    style.value = style.value.toDouble() + svgOrigin.y();
                else if (style.name == "width"_L1)
                    style.value = w;
                else if (style.name == "height"_L1)
                    style.value = h;
            }
        }

        // Fill color
        bool opaqueFill = false;
        if (svgFill) {
            pathElement.props.insert("fill"_L1, outputSvgFill(shape, fill, element, fillColor, &opaqueFill));
        } else if (fill == ShapeFill::Omitted) {
            pathElement.props.insert("fill"_L1, "none"_L1);
        } else if (const QGradient *overlay = shape->gradient()) {
            if (!overlay->stops().isEmpty()) {
                const QColor c = fillColor(shape->brush().color());
                pathElement.props.insert("fill"_L1, c.name().toUpper());
                opaqueFill = c.alpha() == 255;
            }
        } else {
            if (shape->brush() != Qt::NoBrush) {
                const QColor c = fillColor(shape->brush().color());
                pathElement.props.insert("fill"_L1, c.name().toUpper());
                opaqueFill = c.alpha() == 255;
            } else {
                pathElement.props.insert("fill"_L1, "none"_L1);
            }
        }

        if (contentOpacity < 1.0 && pathElement.props.value("fill"_L1).toString() != "none"_L1)
            pathElement.props.insert("fillOpacity"_L1, QString::number(qRound(contentOpacity * 1000) / 1000.0));

        // The masked fill: a rect of the paint over the Svg, masked by the
        // path at full strength, by the density share elsewhere and with
        // the edge blurred by the feather; the path draws the stroke alone
        if (maskedFill) {
            const QString paint = pathElement.props.value("fill"_L1).toString();
            pathElement.props.insert("fill"_L1, "none"_L1);
            opaqueFill = false;
            if (paint != "none"_L1) {
                Element maskedRect = vectorMaskFill(shape, element, pathElement, paint, svgOrigin, unitScale);
                if (pathElement.props.contains("fillOpacity"_L1))
                    maskedRect.props.insert("fillOpacity"_L1, pathElement.props.value("fillOpacity"_L1));
                element->children.append(maskedRect);
            }
        }

        outputShapeOverlays(shape, pathElement, element, &overlaysInside, &overlaysBlended);
        if (!hasStroke) {
            if (!maskedFill)
                element->children.append(pathElement);
            element->children.append(overlaysInside);
            break;
        }

        // The mask above is the fill's: the stroke is drawn unmasked
        if (maskedFill) {
            reportOmitted(shape, shape->vectorMaskFeather() > 0 ? u"stroke vector mask feather"_s
                                                                : u"stroke vector mask density"_s);
        }

        // Stroke. An SVG stroke is centred on the path, so an inside or
        // outside stroke is the centred stroke of twice the width with the
        // half on the wrong side cut away: by a clip to the path (inside), by
        // the opaque fill drawn over it (outside) or by a mask that hides the
        // path's interior (outside, fill not opaque).
        const auto alignment = strokeAlignment;
        const bool aligned = alignment != QPsdShapeLayerItem::StrokeCenter;
        const bool strokeBelowFill = alignment == QPsdShapeLayerItem::StrokeOutside && opaqueFill;

        // The stroke reaches out of the path bounds: the Svg covers the
        // layer rect, which Photoshop sizes to the painted pixels
        const QRect layerRect = computeBaseRect(shapeIndex, {});
        element->props.insert("width"_L1, qMax(element->props.value("width"_L1).toInt(), qRound(layerRect.width() * horizontalScale)));
        element->props.insert("height"_L1, qMax(element->props.value("height"_L1).toInt(), qRound(layerRect.height() * verticalScale)));
        // A stroke effect reaches out of the layer rect, which holds the
        // shape only: the Svg grows by the band outside it and a G moves the
        // content in (whole pixels, so that the Svg stays on the pixel grid)
        QPoint grow;
        if (strokeEffect && alignment != QPsdShapeLayerItem::StrokeInside) {
            const qreal out = alignment == QPsdShapeLayerItem::StrokeOutside ? pen.widthF() : pen.widthF() / 2;
            grow = QPoint(qCeil(out * horizontalScale), qCeil(out * verticalScale));
            element->props.insert("width"_L1, element->props.value("width"_L1).toInt() + 2 * grow.x());
            element->props.insert("height"_L1, element->props.value("height"_L1).toInt() + 2 * grow.y());
            for (auto &style : element->styles) {
                // (a masked fill's Svg is placed at fractional pixels)
                const auto moved = [&](int by) {
                    return style.value.metaType() == QMetaType::fromType<double>()
                        ? QVariant(style.value.toDouble() - by) : QVariant(style.value.toInt() - by);
                };
                if (style.name == "left"_L1)
                    style.value = moved(grow.x());
                else if (style.name == "top"_L1)
                    style.value = moved(grow.y());
                else if (style.name == "width"_L1)
                    style.value = element->props.value("width"_L1).toInt();
                else if (style.name == "height"_L1)
                    style.value = element->props.value("height"_L1).toInt();
            }
            if (element->props.contains("viewBox"_L1)) {
                // A masked fill's Svg has a viewBox already: it starts
                // earlier by the band instead of a G moving the content
                svgOrigin -= QPointF(grow);
                element->props.insert("viewBox"_L1, u"%1 %2 %3 %4"_s.arg(svgOrigin.x()).arg(svgOrigin.y())
                                                         .arg(element->props.value("width"_L1).toInt())
                                                         .arg(element->props.value("height"_L1).toInt()));
                grow = {};
            }
        }

        const qreal width = qMax(qreal(1.0), pen.widthF()) * (aligned ? 2 : 1);
        const auto num = [](qreal v) { return QString::number(qRound(v * 100) / 100.0); };
        // A centred stroke is drawn by the filled path itself
        Element strokeElement = pathElement;
        if (aligned)
            strokeElement.props.insert("fill"_L1, "none"_L1);
        if (svgStroke) {
            // A gradient's opacity is in its stops, a pattern's in the pen
            // A stroke effect's gradient spans the shape grown by the band
            // outside it
            QRectF effectBox;
            if (strokeEffect) {
                const qreal out = alignment == QPsdShapeLayerItem::StrokeOutside ? pen.widthF()
                    : alignment == QPsdShapeLayerItem::StrokeCenter              ? pen.widthF() / 2
                                                                                 : 0;
                effectBox = path.path.boundingRect().adjusted(-out, -out, out, out);
            }
            const auto identity = [](const QColor &c) { return c; };
            strokeElement.props.insert("stroke"_L1, strokeEffect
                ? outputSvgStroke(shape, strokeEffect, effectBox, element, identity)
                : outputSvgStroke(shape, nullptr, {}, element, fillColor));
            if (shape->pen().brush().gradient())
                strokeColor.setAlpha(255);
        } else {
            strokeElement.props.insert("stroke"_L1, strokeColor.name().toUpper());
        }
        if (strokeColor.alpha() != 255)
            strokeElement.props.insert("strokeOpacity"_L1, num(strokeColor.alphaF()));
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
        // Qt dashes and their offset are in units of the pen width; the
        // doubled width of an aligned stroke keeps Photoshop's dash lengths
        if (pen.style() == Qt::CustomDashLine && !pen.dashPattern().isEmpty()) {
            QStringList dashes;
            for (const qreal d : pen.dashPattern())
                dashes.append(num(d * pen.widthF() * unitScale));
            strokeElement.props.insert("strokeDasharray"_L1, dashes.join(u' '));
            if (!qFuzzyIsNull(pen.dashOffset()))
                strokeElement.props.insert("strokeDashoffset"_L1, num(pen.dashOffset() * pen.widthF() * unitScale));
        }

        if (aligned && !strokeBelowFill) {
            // Ids are document-wide in the rendered DOM (svgId())
            Element clip;
            Element shapeRef;
            shapeRef.type = "Path"_L1;
            shapeRef.props.insert("d"_L1, pathElement.props.value("d"_L1));
            if (pathElement.props.contains("fillRule"_L1)) {
                shapeRef.props.insert(alignment == QPsdShapeLayerItem::StrokeInside ? "clipRule"_L1 : "fillRule"_L1,
                                      pathElement.props.value("fillRule"_L1));
            }
            if (alignment == QPsdShapeLayerItem::StrokeInside) {
                clip.type = "ClipPath"_L1;
                clip.props.insert("id"_L1, svgId(shape, "strokeClip"_L1));
                clip.children.append(shapeRef);
                strokeElement.props.insert("clipPath"_L1, svgUrl(svgId(shape, "strokeClip"_L1)));
            } else {
                clip.type = "Mask"_L1;
                clip.props.insert("id"_L1, svgId(shape, "strokeMask"_L1));
                // The default mask region (the path bounds plus 10%) would
                // cut a wide stroke: cover the whole Svg
                clip.props.insert("maskUnits"_L1, "userSpaceOnUse"_L1);
                clip.props.insert("width"_L1, element->props.value("width"_L1));
                clip.props.insert("height"_L1, element->props.value("height"_L1));
                Element all;
                all.type = "Rect"_L1;
                // The Svg's area starts at its viewBox origin, or in the user
                // space of the G that moves the content in (grow)
                if (!svgOrigin.isNull()) {
                    for (Element *e : { &clip, &all }) {
                        e->props.insert("x"_L1, svgNumber(svgOrigin.x()));
                        e->props.insert("y"_L1, svgNumber(svgOrigin.y()));
                    }
                } else if (!grow.isNull()) {
                    for (Element *e : { &clip, &all }) {
                        e->props.insert("x"_L1, -grow.x());
                        e->props.insert("y"_L1, -grow.y());
                    }
                } else {
                    // (an SVG mask starts at -10% by default, which would
                    // cut the stroke on the right and at the bottom)
                    clip.props.insert("x"_L1, 0);
                    clip.props.insert("y"_L1, 0);
                }
                all.props.insert("width"_L1, element->props.value("width"_L1));
                all.props.insert("height"_L1, element->props.value("height"_L1));
                all.props.insert("fill"_L1, "white"_L1);
                shapeRef.props.insert("fill"_L1, "black"_L1);
                clip.children.append(all);
                clip.children.append(shapeRef);
                strokeElement.props.insert("mask"_L1, svgUrl(svgId(shape, "strokeMask"_L1)));
            }
            svgDefs(element).children.append(clip);
        }

        if (strokeBelowFill) {
            element->children.append(strokeElement);
            element->children.append(pathElement);
            element->children.append(overlaysInside);
        } else {
            // An aligned stroke over the fill drawn by its own element
            if (aligned && pathElement.props.value("fill"_L1).toString() != "none"_L1)
                element->children.append(pathElement);
            // The overlays lie below a stroke effect and over a vector
            // stroke (the layer's content)
            if (strokeEffect)
                element->children.append(overlaysInside);
            element->children.append(strokeElement);
            if (!strokeEffect)
                element->children.append(overlaysInside);
        }
        overlaysGrow = grow;
        if (!grow.isNull()) {
            Element group;
            group.type = "G"_L1;
            group.props.insert("transform"_L1, u"translate(%1 %2)"_s.arg(grow.x()).arg(grow.y()));
            for (qsizetype i = element->children.size() - 1; i >= 0; --i) {
                if (element->children.at(i).type != "Defs"_L1)
                    group.children.prepend(element->children.takeAt(i));
            }
            element->children.append(group);
        }
        break;
    }
    default:
        break;
    }

    // Shadows and glows follow the box of a filled View (a border lies
    // inside it); an Svg path or a View without a fill has no such box
    const bool filledView = element->type == "View"_L1
        && std::any_of(element->styles.cbegin(), element->styles.cend(), [](const StyleProperty &style) {
               return style.name == "backgroundColor"_L1;
           });
    if (filledView) {
        const auto shadows = outputShadows(shape, ShadowTarget::View, element);
        appendBoxShadow(element, outputBevel(shape, ShadowTarget::View) + shadows.outer + shadows.inset);
        appendBlendedShadows(element, *element, shadows);
    } else {
        outputShadows(shape, ShadowTarget::None, element);
        outputBevel(shape, ShadowTarget::None);
    }

    if (layerMasked)
        outputLayerMask(shape, element, shape->rect().topLeft());

    // Blended overlays: Svgs of the same place right above the shape
    for (Element &own : overlaysBlended) {
        for (const auto &style : std::as_const(element->styles)) {
            if (style.name == "position"_L1 || style.name == "left"_L1 || style.name == "top"_L1
                || style.name == "width"_L1 || style.name == "height"_L1
                || style.name == "display"_L1 || style.name == "opacity"_L1)
                own.styles.insert(own.styles.size() - 1, style);
        }
        for (const auto prop : { "width"_L1, "height"_L1, "viewBox"_L1 }) {
            if (element->props.contains(prop))
                own.props.insert(prop, element->props.value(prop));
        }
        if (!overlaysGrow.isNull()) {
            Element group;
            group.type = "G"_L1;
            group.props.insert("transform"_L1, u"translate(%1 %2)"_s.arg(overlaysGrow.x()).arg(overlaysGrow.y()));
            group.children.append(own.children.takeLast());
            own.children.append(group);
        }
        element->above.append(own);
    }

    return true;
}

namespace {

// Is every pixel of the image opaque (a layer that covers its whole rect)
bool coversItsRect(const QImage &image)
{
    if (image.isNull())
        return false;
    if (!image.hasAlphaChannel())
        return true;
    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < argb.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        for (int x = 0; x < argb.width(); ++x) {
            if (qAlpha(line[x]) != 255)
                return false;
        }
    }
    return true;
}

bool hasStyle(const QPsdExporterReactNativePlugin::Element &element, QLatin1StringView name)
{
    return std::any_of(element.styles.cbegin(), element.styles.cend(), [&](const auto &style) {
        return style.name == name;
    });
}

} // namespace

// Whether a layer is clipped to a base layer below it
bool QPsdExporterReactNativePlugin::isClippedToBase(const QModelIndex &index) const
{
    const auto *item = model()->layerItem(index);
    const auto *gui = model()->guiLayerTreeItemModel();
    if (!item || !gui || item->record().clipping() != QPsdLayerRecord::NonBase)
        return false;
    const QModelIndex base = model()->mapFromSource(gui->clippingMaskIndex(model()->mapToSource(index)));
    return base.isValid() && base != index;
}

// An adjustment layer React Native redoes with the filter style
// (adjustmentFilter()): the layers it changes, below[first...] (its siblings
// below it in its group, or only its clipping base and the layers clipped to
// that base below it), move into a View that fills their parent and carries
// the filter. A filter View is its own stacking context, which is what an
// isolated group or the document is; in a pass-through group the adjustment
// would change the layers below the group too, so it stays reported there,
// as does one with a blend mode, or a kind or opacity no filter redoes. A
// kind the filter style lacks, or a layer mask that is not all white, may be a
// react-native-svg filter instead (outputAdjustmentPrimitives()). Returns
// whether the adjustment is drawn so.
bool QPsdExporterReactNativePlugin::applyAdjustmentFilter(const QModelIndex &index, QList<Element> *below, qsizetype first, const QPointF &origin, ImportData *imports) const
{
    const auto *adjustment = dynamic_cast<const QPsdAdjustmentLayerItem *>(model()->layerItem(index));
    const auto hint = model()->layerHint(index);
    if (!adjustment || hint.type != QPsdExporterTreeItemModel::ExportHint::Embed || isSkipped(model(), index)
        || !hint.visible || !adjustment->isVisible())
        return false;
    if (adjustment->record().blendMode() != QPsdBlend::Normal
        && adjustment->record().blendMode() != QPsdBlend::PassThrough)
        return false;
    if (adjustment->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None)
        return false;
    const QImage weight = QtPsdGui::adjustmentWeightMask(adjustment, nullptr, canvasSize());
    bool masked = false;
    for (int y = 0; !masked && y < weight.height(); ++y) {
        const uchar *line = weight.constScanLine(y);
        masked = std::any_of(line, line + weight.width(), [](uchar w) { return w != 255; });
    }
    if (!isClippedToBase(index) && index.parent().isValid()
        && groupBlendMode(model()->layerItem(index.parent())) == QPsdBlend::PassThrough)
        return false;
    const qreal opacity = std::clamp(adjustment->opacity() * adjustment->fillOpacity(), 0.0, 1.0);
    const QString filter = masked ? QString() : adjustmentFilter(adjustment, opacity);
    if (filter.isEmpty())
        return outputAdjustmentPrimitives(adjustment, opacity, masked, origin, below, first, imports);

    adjustedNatively.insert(adjustment);
    if (filter == "none"_L1 || first >= below->size())
        return true;
    Element wrapper;
    wrapper.type = "View"_L1;
    wrapper.styles.append({"position"_L1, "'absolute'"_L1});
    wrapper.styles.append({"left"_L1, 0});
    wrapper.styles.append({"top"_L1, 0});
    wrapper.styles.append({"right"_L1, 0});
    wrapper.styles.append({"bottom"_L1, 0});
    wrapper.styles.append({"filter"_L1, u"'%1'"_s.arg(filter)});
    wrapper.children = below->mid(first);
    below->remove(first, below->size() - first);
    below->append(wrapper);
    return true;
}

// The document position that the elements of the layers in a group (or in the
// document) are relative to, taken from a layer outputBase() places there
QPointF QPsdExporterReactNativePlugin::contentOrigin(const QModelIndex &parentIndex) const
{
    for (int row = model()->rowCount(parentIndex) - 1; row >= 0; --row) {
        const QModelIndex index = model()->index(row, 0, parentIndex);
        const auto *item = model()->layerItem(index);
        if (!item || item->rect().isEmpty() || item->type() == QPsdAbstractLayerItem::Folder)
            continue;
        QPoint at = computeBaseRect(index, {}).topLeft();
        // (as outputBase() moves the children of a top-level artboard)
        if (const auto *folder = dynamic_cast<const QPsdFolderLayerItem *>(model()->layerItem(parentIndex));
            folder && !parentIndex.parent().isValid() && folder->artboardRect().isValid())
            at += folder->rect().topLeft() - computeBaseRect(parentIndex, {}).topLeft();
        return item->rect().topLeft() - at;
    }
    return {};
}

// Clipping groups. Photoshop draws the layers clipped to a base only where
// the base has pixels, and gives the whole group the base's opacity and blend
// mode. React Native clips to a box only (overflow: 'hidden', rounded by
// borderRadius), so a base whose coverage is its box is native: a rectangle
// or rounded rectangle shape drawn as a filled View without a stroke, or an
// image layer whose pixels are all opaque. The base and its clipped layers
// then sit in one View at the base's box that clips and carries the base's
// opacity, visibility and blend mode. Any other base (a path, pixels with
// transparency, text, a group, a base with a mask, a stroke or effects) has no
// native clip: its clipped layers are drawn unclipped and "clipping mask" is
// reported for each (reportUnsupported()).
// A pass-through group that holds blended layers and adds nothing of its own
// (full opacity, no effects, masks or hints) is not emitted: React Native
// views are stacking contexts for mixBlendMode, so the group's View would
// isolate its children, where a pass-through group lets them blend with what
// lies below the group. Its children go to the parent instead.
bool QPsdExporterReactNativePlugin::isFlattenedPassThroughGroup(const QModelIndex &index) const
{
    const auto *item = model()->layerItem(index);
    if (!item || item->type() != QPsdAbstractLayerItem::Folder || !item->isVisible())
        return false;
    const auto *folder = dynamic_cast<const QPsdFolderLayerItem *>(item);
    if (!folder || folder->artboardRect().isValid() || groupBlendMode(item) != QPsdBlend::PassThrough)
        return false;
    const auto hint = model()->layerHint(index);
    if (hint.type != QPsdExporterTreeItemModel::ExportHint::Embed || !hint.visible || hint.interactive
        || !hint.id.isEmpty() || isMergedSource(index))
        return false;
    if (displayOpacity(item) || item->opacity() < 1.0 || item->fillOpacity() < 1.0
        || !item->dropShadow().isEmpty() || !item->effects().isEmpty() || enabledLayerEffects(item)
        || !item->layerMask().isNull() || item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None
        || item->record().clipping() != QPsdLayerRecord::Base)
        return false;
    return hasBlendedDescendant(model(), index);
}

bool QPsdExporterReactNativePlugin::outputPassThroughChildren(const QModelIndex &groupIndex, const QModelIndex &parentIndex, Element *element, ImportData *imports, ExportData *exports) const
{
    reportUnsupported(groupIndex);
    Element holder;
    if (!outputChildren(groupIndex, &holder, imports, exports))
        return false;
    // The children are relative to the group; the parent takes them
    QPoint offset = computeBaseRect(groupIndex, {}).topLeft();
    if (const auto *parentFolder = dynamic_cast<const QPsdFolderLayerItem *>(model()->layerItem(parentIndex));
        parentFolder && !parentIndex.parent().isValid() && parentFolder->artboardRect().isValid())
        offset += parentFolder->rect().topLeft() - computeBaseRect(parentIndex, {}).topLeft();
    const auto shift = [&](Element &e) {
        for (auto &style : e.styles) {
            if (style.name == "left"_L1)
                style.value = style.value.toDouble() + offset.x();
            else if (style.name == "top"_L1)
                style.value = style.value.toDouble() + offset.y();
        }
    };
    for (Element &child : holder.children) {
        shift(child);
        for (Element &e : child.below)
            shift(e);
        for (Element &e : child.above)
            shift(e);
    }
    element->children.append(holder.children);
    return true;
}

bool QPsdExporterReactNativePlugin::outputChildren(const QModelIndex &parentIndex, Element *element, ImportData *imports, ExportData *exports) const
{
    const auto *gui = model()->guiLayerTreeItemModel();
    // Where the layers of this group and of the current clipping base start
    const qsizetype firstChild = element->children.size();
    qsizetype clipBaseStart = firstChild;
    for (int i = model()->rowCount(parentIndex) - 1; i >= 0; i--) {
        const QModelIndex childIndex = model()->index(i, 0, parentIndex);
        if (const auto *item = model()->layerItem(childIndex); item && item->type() == QPsdAbstractLayerItem::Adjustment)
            applyAdjustmentFilter(childIndex, &element->children, isClippedToBase(childIndex) ? clipBaseStart : firstChild,
                                  contentOrigin(parentIndex), imports);
        else if (!isClippedToBase(childIndex))
            clipBaseStart = element->children.size();

        // The layers clipped to this one: the rows right above it
        QList<QModelIndex> clipped;
        for (int j = i - 1; gui && j >= 0; --j) {
            const QModelIndex c = model()->index(j, 0, parentIndex);
            const auto *item = model()->layerItem(c);
            if (!item || item->record().clipping() != QPsdLayerRecord::NonBase
                || model()->mapFromSource(gui->clippingMaskIndex(model()->mapToSource(c))) != childIndex)
                break;
            clipped.append(c);
        }
        // A clipped adjustment layer has no element (reportUnsupported())
        if (std::all_of(clipped.cbegin(), clipped.cend(), [&](const QModelIndex &c) {
                return model()->layerItem(c)->type() == QPsdAbstractLayerItem::Adjustment;
            }))
            clipped.clear();
        if (clipped.isEmpty()) {
            if (isFlattenedPassThroughGroup(childIndex)) {
                if (!outputPassThroughChildren(childIndex, parentIndex, element, imports, exports))
                    return false;
                continue;
            }
            if (const auto drawn = outputArithmeticBlend(childIndex, element, firstChild, imports, exports)) {
                if (!*drawn)
                    return false;
                continue;
            }
            if (!traverseTree(childIndex, element, imports, exports, std::nullopt))
                return false;
            continue;
        }

        Element holder;
        if (!traverseTree(childIndex, &holder, imports, exports, std::nullopt))
            return false;
        const auto *base = model()->layerItem(childIndex);
        bool native = base && holder.children.size() == 1 && !enabledLayerEffects(base)
            && !hasStyle(holder.children.first(), "borderWidth"_L1);
        if (native) {
            const Element &e = holder.children.first();
            if (base->type() == QPsdAbstractLayerItem::Shape)
                native = e.type == "View"_L1 && hasStyle(e, "backgroundColor"_L1);
            else if (base->type() == QPsdAbstractLayerItem::Image)
                native = e.type == "Image"_L1 && base->layerMask().isNull() && coversItsRect(base->image());
            else
                native = false;
        }
        if (!native) {
            // The clipped layers follow as ordinary layers, reported
            element->children.append(holder.children);
            continue;
        }

        Element clip;
        clip.type = "View"_L1;
        Element baseElement = holder.children.first();
        double left = 0;
        double top = 0;
        QList<StyleProperty> baseStyles;
        for (const auto &style : std::as_const(baseElement.styles)) {
            if (style.name == "left"_L1 || style.name == "top"_L1) {
                (style.name == "left"_L1 ? left : top) = style.value.toDouble();
                clip.styles.append(style);
                baseStyles.append({style.name, 0});
            } else if (style.name == "opacity"_L1 || style.name == "display"_L1 || style.name == "mixBlendMode"_L1) {
                clip.styles.append(style);
            } else {
                if (style.name == "position"_L1 || style.name == "width"_L1 || style.name == "height"_L1
                    || style.name == "borderRadius"_L1)
                    clip.styles.append(style);
                baseStyles.append(style);
            }
        }
        baseElement.styles = baseStyles;
        clip.styles.append({"overflow"_L1, "'hidden'"_L1});
        clip.children.append(baseElement);

        // The clipped layers blend with the base alone
        bool blended = false;
        for (const QModelIndex &c : std::as_const(clipped)) {
            const auto *item = model()->layerItem(c);
            blended = blended || !isPlainBlendMode(effectiveBlendMode(item)) || hasBlendedShadow(item);
            clippedNatively.insert(item);
            if (item->type() == QPsdAbstractLayerItem::Adjustment)
                applyAdjustmentFilter(c, &clip.children, 0,
                                      contentOrigin(parentIndex) + QPointF(left / horizontalScale, top / verticalScale), imports);
            Element inside;
            if (!traverseTree(c, &inside, imports, exports, std::nullopt))
                return false;
            // relative to the clip View
            for (Element &e : inside.children) {
                for (auto &style : e.styles) {
                    if (style.name != "left"_L1 && style.name != "top"_L1)
                        continue;
                    const double v = style.value.toDouble() - (style.name == "left"_L1 ? left : top);
                    if (qFuzzyCompare(v + 1, std::round(v) + 1))
                        style.value = int(std::round(v));
                    else
                        style.value = v;
                }
                clip.children.append(e);
            }
        }
        if (blended)
            clip.styles.append({"isolation"_L1, "'isolate'"_L1});
        element->children.append(clip);
        i -= clipped.size();
    }
    return true;
}

// The raster layer mask of a layer drawn as an Svg (a shape layer, or an
// adjustment layer's filtered copy of the layers below it): a
// react-native-svg Mask (svgId(item, "layerMask")) around everything the Svg
// draws. Its content is the mask's own pixels, written as a grey PNG of the
// mask rect (layer data, as the pixels of an image layer are; nothing is
// rendered into it), over white where the mask's default colour shows the
// layer outside that rect, and below white at (255 - density) / 255 for a
// mask density under 100 %: a luminance mask of 1 - density * (1 - mask), as
// Photoshop applies it. The coordinates are the Svg's: document pixels from
// origin (a shape's layer rect), scaled by the export scale.
bool QPsdExporterReactNativePlugin::outputLayerMask(const QPsdAbstractLayerItem *item, Element *svg, const QPointF &origin) const
{
    const QImage maskImage = item->layerMask();
    if (maskImage.isNull() || svg->type != "Svg"_L1)
        return false;
    const QString name = imageStore.save(imageFileName(item->name() + u"_mask"_s, "PNG"_L1),
                                         maskImage.convertToFormat(QImage::Format_Grayscale8), "PNG");
    if (name.isEmpty()) {
        reportOmitted(item, u"layer mask"_s);
        return false;
    }

    // The area of the Svg (it starts at its viewBox origin)
    QRectF area(0, 0, svg->props.value("width"_L1).toDouble(), svg->props.value("height"_L1).toDouble());
    const QStringList viewBox = svg->props.value("viewBox"_L1).toString().split(u' ', Qt::SkipEmptyParts);
    if (viewBox.size() == 4)
        area.moveTopLeft(QPointF(viewBox.at(0).toDouble(), viewBox.at(1).toDouble()));
    const auto place = [](Element *e, const QRectF &r) {
        if (!qFuzzyIsNull(r.x()))
            e->props.insert("x"_L1, svgNumber(r.x()));
        if (!qFuzzyIsNull(r.y()))
            e->props.insert("y"_L1, svgNumber(r.y()));
        e->props.insert("width"_L1, svgNumber(r.width()));
        e->props.insert("height"_L1, svgNumber(r.height()));
    };
    const auto white = [&](qreal opacity) {
        Element rect;
        rect.type = "Rect"_L1;
        place(&rect, area);
        rect.props.insert("fill"_L1, "white"_L1);
        if (opacity < 1.0)
            rect.props.insert("fillOpacity"_L1, svgNumber(opacity));
        return rect;
    };

    const QString id = svgId(item, "layerMask"_L1);
    Element mask;
    mask.type = "Mask"_L1;
    mask.props.insert("id"_L1, id);
    mask.props.insert("maskUnits"_L1, "userSpaceOnUse"_L1);
    place(&mask, area);
    // a Mask without x and y starts at -10 % of the Svg
    mask.props.insert("x"_L1, svgNumber(area.x()));
    mask.props.insert("y"_L1, svgNumber(area.y()));
    if (const quint8 outside = item->layerMaskDefaultColor(); outside > 0)
        mask.children.append(white(outside / 255.0));
    Element pixels;
    pixels.type = "SvgImage"_L1;
    const QRectF maskRect = QRectF(item->layerMaskRect()).translated(-origin);
    place(&pixels, QRectF(maskRect.x() * horizontalScale, maskRect.y() * verticalScale,
                          maskRect.width() * horizontalScale, maskRect.height() * verticalScale));
    pixels.props.insert("preserveAspectRatio"_L1, u"none"_s);
    pixels.props.insert("href"_L1, imagePath(name));
    mask.children.append(pixels);
    if (const quint8 density = item->layerMaskDensity(); density < 255)
        mask.children.append(white((255 - density) / 255.0));

    Element group;
    group.type = "G"_L1;
    group.props.insert("mask"_L1, svgUrl(id));
    for (qsizetype i = svg->children.size() - 1; i >= 0; --i) {
        if (svg->children.at(i).type != "Defs"_L1)
            group.children.prepend(svg->children.takeAt(i));
    }
    svg->children.append(group);
    svgDefs(svg).children.append(mask);
    return true;
}

// ---- Inner glow and satin (react-native-svg filters) ------------------------
// Both effects are a mask of the layer alpha, filled with one colour and
// composited over the layer's own pixels. react-native-svg draws such a mask
// with the filter primitives it implements natively (FeFlood, FeComposite,
// FeOffset, FeGaussianBlur, FeColorMatrix), the layer pixels being the
// SourceAlpha:
//  inner glow, edge    blur(1 - alpha) inside alpha
//  inner glow, center  alpha outside blur(1 - alpha)
//  satin               blur(alpha moved +d xor alpha moved -d) inside alpha,
//                      inverted when "Invert" is on
// Photoshop's size is the blur radius; the Gaussian sigma is half of it, as
// for boxShadow (blurRadius = 2 sigma). A choke stretches the glow mask
// (alpha / (1 - choke)). The blend mode is the mixBlendMode of the Svg that
// draws the mask over the layer. What the native filter lacks (noise, jitter,
// a gradient glow, a contour, the precise technique, a range other than
// 50%) is left out and reported.

namespace {

struct InnerEffect
{
    enum Kind { InnerGlow, Satin };
    Kind kind = InnerGlow;
    QColor color;
    QPsdBlend::Mode blendMode = QPsdBlend::Normal;
    qreal opacity = 0.75;
    qreal size = 0;
    qreal choke = 0;        // inner glow, 0-1
    bool center = false;    // inner glow source: center instead of edge
    qreal angle = 19;       // satin
    qreal distance = 0;     // satin
    bool invert = true;     // satin
    QStringList omitted;    // attributes the filter leaves out
};

// The enabled inner glows and satins of the layer (lmfx, else lfx2; masterFXSwitch
// applied). handled tells whether the descriptor was read at all.
QList<InnerEffect> layerInnerEffects(const QPsdAbstractLayerItem *item, qreal globalAngle, bool *handled)
{
    QList<InnerEffect> ret;
    *handled = false;
    const auto info = item->record().additionalLayerInformation();
    QByteArray key;
    for (const char *candidate : { "lmfx", "lfx2" }) {
        if (info.contains(candidate) && info.value(candidate).canConvert<QPsdDescriptor>()) {
            key = candidate;
            break;
        }
    }
    if (key.isEmpty())
        return ret;
    const auto fx = info.value(key).value<QPsdDescriptor>().data();
    *handled = true;
    if (!fx.value("masterFXSwitch", true).toBool())
        return ret;
    for (const auto &[kind, name] : { std::pair{ InnerEffect::InnerGlow, QByteArray("IrGl") },
                                      std::pair{ InnerEffect::Satin, QByteArray("ChFX") } }) {
        const QVariant v = fx.value(name);
        if (!v.canConvert<QPsdDescriptor>())
            continue;
        const auto data = v.value<QPsdDescriptor>().data();
        if (!data.value("enab", false).toBool())
            continue;
        InnerEffect e;
        e.kind = kind;
        const bool glow = kind == InnerEffect::InnerGlow;
        e.color = effectColor(data, glow ? QColor(255, 255, 190) : QColor(Qt::black));
        const QByteArray mode = data.value("Md  ").value<QPsdEnum>().value();
        e.blendMode = mode.isEmpty() ? (glow ? QPsdBlend::Screen : QPsdBlend::Multiply) : QPsdBlend::from(mode);
        e.opacity = std::clamp(descriptorNumber(data, "Opct", glow ? 75 : 50) / 100, 0.0, 1.0);
        e.size = std::clamp(descriptorNumber(data, "blur", glow ? 5 : 14), 0.0, 250.0);
        if (!linearContour(data) || (data.contains("MpgS") && !linearContour({ { "TrnS", data.value("MpgS") } })))
            e.omitted.append(u"contour"_s);
        if (glow) {
            e.choke = std::clamp(descriptorNumber(data, "Ckmt") / 100, 0.0, 1.0);
            e.center = data.value("glwS").value<QPsdEnum>().value() == "SrcC";
            if (data.contains("Grad") && !data.contains("Clr "))
                e.omitted.append(u"gradient"_s);
            if (descriptorNumber(data, "Nose") > 0)
                e.omitted.append(u"noise"_s);
            if (descriptorNumber(data, "ShdN") > 0)
                e.omitted.append(u"jitter"_s);
            if (data.value("GlwT").value<QPsdEnum>().value() == "PrBL")
                e.omitted.append(u"technique precise"_s);
            if (qAbs(descriptorNumber(data, "Inpr", 50) - 50) > 0.5)
                e.omitted.append(u"range"_s);
        } else {
            e.angle = data.value("uglg", false).toBool() ? globalAngle : descriptorNumber(data, "lagl", 19);
            e.distance = std::clamp(descriptorNumber(data, "Dstn", 11), 0.0, 250.0);
            e.invert = data.value("Invr", true).toBool();
        }
        ret.append(e);
    }
    return ret;
}

// Does outputImage() draw the inner glows and satins of the layer
// (outputInnerEffects()): an image layer whose lfx2/lmfx is read, without a
// View border (which gives the Image another box)
bool drawsInnerEffects(const QPsdAbstractLayerItem *item)
{
    bool handled = false;
    layerInnerEffects(item, 0, &handled);
    return handled && item->type() == QPsdAbstractLayerItem::Image && !nativeImageBorder(item);
}

// An SVG filter primitive of type with props
QPsdExporterReactNativePlugin::Element filterPrimitive(const QString &type, const QVariantHash &props)
{
    QPsdExporterReactNativePlugin::Element e;
    e.type = type;
    e.props = props;
    return e;
}

// The filter primitives the generic SVG renderer prints (saveTo())
bool isFilterPrimitiveType(const QString &type)
{
    static const QStringList types = {
        u"FeFlood"_s, u"FeComposite"_s, u"FeOffset"_s, u"FeColorMatrix"_s,
    };
    return types.contains(type);
}

// The Filter of one inner effect in layer pixels, its region the layer box
// grown by how far the blur and the offset reach
QPsdExporterReactNativePlugin::Element innerEffectFilter(const InnerEffect &e, const QString &id, const QSizeF &box)
{
    using Element = QPsdExporterReactNativePlugin::Element;
    const qreal sigma = e.size / 2;
    const qreal margin = std::ceil(3 * sigma + e.distance + 2);
    Element filter;
    filter.type = "Filter"_L1;
    filter.props.insert("id"_L1, id);
    filter.props.insert("filterUnits"_L1, "userSpaceOnUse"_L1);
    filter.props.insert("x"_L1, -margin);
    filter.props.insert("y"_L1, -margin);
    filter.props.insert("width"_L1, svgNumber(box.width() + 2 * margin));
    filter.props.insert("height"_L1, svgNumber(box.height() + 2 * margin));
    const auto add = [&](const QString &type, const QVariantHash &props) {
        filter.children.append(filterPrimitive(type, props));
    };
    const auto blur = [&](const QString &in, const QString &result) {
        if (sigma > 0)
            add(u"FeGaussianBlur"_s, { { "in"_L1, in }, { "stdDeviation"_L1, svgNumber(sigma) }, { "result"_L1, result } });
        return sigma > 0 ? result : in;
    };

    QString mask;
    if (e.kind == InnerEffect::InnerGlow) {
        // 1 - alpha over the whole region, blurred and choked
        add(u"FeFlood"_s, { { "floodColor"_L1, u"#000000"_s }, { "result"_L1, u"all"_s } });
        add(u"FeComposite"_s, { { "in"_L1, u"all"_s }, { "in2"_L1, u"SourceAlpha"_s },
                                { "operator"_L1, u"out"_s }, { "result"_L1, u"outside"_s } });
        QString edge = blur(u"outside"_s, u"blurred"_s);
        if (e.choke > 0) {
            const qreal k = 1 / qMax(0.01, 1 - e.choke);
            add(u"FeColorMatrix"_s, { { "in"_L1, edge }, { "type"_L1, u"matrix"_s },
                                      { "values"_L1, u"0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 %1 0"_s.arg(svgNumber(k)) },
                                      { "result"_L1, u"choked"_s } });
            edge = u"choked"_s;
        }
        if (e.center)
            add(u"FeComposite"_s, { { "in"_L1, u"SourceAlpha"_s }, { "in2"_L1, edge },
                                    { "operator"_L1, u"out"_s }, { "result"_L1, u"mask"_s } });
        else
            add(u"FeComposite"_s, { { "in"_L1, edge }, { "in2"_L1, u"SourceAlpha"_s },
                                    { "operator"_L1, u"in"_s }, { "result"_L1, u"mask"_s } });
        mask = u"mask"_s;
    } else {
        // The alpha moved both ways along the light angle, where only one of
        // the two copies covers
        const qreal a = qDegreesToRadians(e.angle);
        const qreal dx = svgNumber(std::cos(a) * e.distance);
        const qreal dy = svgNumber(-std::sin(a) * e.distance);
        add(u"FeOffset"_s, { { "in"_L1, u"SourceAlpha"_s }, { "dx"_L1, dx }, { "dy"_L1, dy }, { "result"_L1, u"ahead"_s } });
        add(u"FeOffset"_s, { { "in"_L1, u"SourceAlpha"_s }, { "dx"_L1, -dx }, { "dy"_L1, -dy }, { "result"_L1, u"behind"_s } });
        add(u"FeComposite"_s, { { "in"_L1, u"ahead"_s }, { "in2"_L1, u"behind"_s },
                                { "operator"_L1, u"xor"_s }, { "result"_L1, u"apart"_s } });
        QString band = blur(u"apart"_s, u"blurred"_s);
        if (e.invert) {
            add(u"FeFlood"_s, { { "floodColor"_L1, u"#000000"_s }, { "result"_L1, u"all"_s } });
            add(u"FeComposite"_s, { { "in"_L1, u"all"_s }, { "in2"_L1, band },
                                    { "operator"_L1, u"out"_s }, { "result"_L1, u"inverted"_s } });
            band = u"inverted"_s;
        }
        add(u"FeComposite"_s, { { "in"_L1, band }, { "in2"_L1, u"SourceAlpha"_s },
                                { "operator"_L1, u"in"_s }, { "result"_L1, u"mask"_s } });
        mask = u"mask"_s;
    }
    // The colour at the effect opacity through the mask
    add(u"FeFlood"_s, { { "floodColor"_L1, e.color.name(QColor::HexRgb).toUpper() },
                        { "floodOpacity"_L1, svgNumber(e.opacity) }, { "result"_L1, u"color"_s } });
    add(u"FeComposite"_s, { { "in"_L1, u"color"_s }, { "in2"_L1, mask }, { "operator"_L1, u"in"_s } });
    return filter;
}

} // namespace

// Each inner glow and satin of an image layer is an Svg of the layer box
// above the Image: the layer PNG as an SvgImage whose filter
// (innerEffectFilter()) draws only the effect, with the effect's blend mode
// as mixBlendMode. Photoshop draws the satin below the inner glow. Effects
// React Native cannot blend, and attributes the filter lacks, are reported.
void QPsdExporterReactNativePlugin::outputInnerEffects(const QPsdAbstractLayerItem *item, const QString &imageName,
                                                       Element *element, ImportData *imports) const
{
    bool handled = false;
    auto effects = layerInnerEffects(item, model()->guiLayerTreeItemModel()->globalLightAngle(), &handled);
    std::stable_sort(effects.begin(), effects.end(), [](const InnerEffect &a, const InnerEffect &b) {
        return a.kind == InnerEffect::Satin && b.kind != InnerEffect::Satin;
    });
    const QSizeF box = item->rect().size();
    if (box.isEmpty())
        return;
    for (const InnerEffect &e : std::as_const(effects)) {
        const QString name = e.kind == InnerEffect::InnerGlow ? u"inner glow"_s : u"satin"_s;
        const QString mixBlendMode = mixBlendModeValue(e.blendMode);
        if (!isPlainBlendMode(e.blendMode) && mixBlendMode.isEmpty()) {
            reportOmitted(item, u"%1 effect blend mode %2"_s.arg(name, blendModeName(e.blendMode)));
            continue;
        }
        for (const QString &attribute : e.omitted)
            reportOmitted(item, u"%1 effect %2"_s.arg(name, attribute));

        Element svg;
        svg.type = "Svg"_L1;
        for (const auto &style : std::as_const(element->styles)) {
            if (style.name == "position"_L1 || style.name == "left"_L1 || style.name == "top"_L1
                || style.name == "width"_L1 || style.name == "height"_L1
                || style.name == "display"_L1 || style.name == "opacity"_L1) {
                svg.styles.append(style);
                if (style.name == "width"_L1 || style.name == "height"_L1)
                    svg.props.insert(style.name, qRound(style.value.toDouble()));
            }
        }
        if (!mixBlendMode.isEmpty())
            svg.styles.append({"mixBlendMode"_L1, mixBlendMode});
        svg.props.insert("viewBox"_L1, u"0 0 %1 %2"_s.arg(svgNumber(box.width())).arg(svgNumber(box.height())));
        const QString id = svgId(item, e.kind == InnerEffect::InnerGlow ? "innerGlow"_L1 : "satin"_L1);
        svgDefs(&svg).children.append(innerEffectFilter(e, id, box));
        Element pixels;
        pixels.type = "SvgImage"_L1;
        pixels.props.insert("width"_L1, svgNumber(box.width()));
        pixels.props.insert("height"_L1, svgNumber(box.height()));
        pixels.props.insert("preserveAspectRatio"_L1, u"none"_s);
        pixels.props.insert("href"_L1, imagePath(imageName));
        pixels.props.insert("filter"_L1, svgUrl(id));
        svg.children.append(pixels);
        needsSvg = true;
        imports->insert("react-native-svg"_L1);
        element->above.append(svg);
    }
}

bool QPsdExporterReactNativePlugin::outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const
{
    // Any layer type: an Image layer, or a layer a person marked as the
    // image of a Native Button (imageSource), is exported as its PNG
    const auto *image = model()->layerItem(imageIndex);

    // Gradient overlays, inner glows and satins are reported by
    // reportUnsupported() (and outputInnerEffects()), which know which of
    // them are drawn, not by saveLayerImage(); the image of a Native Button
    // (isMergedSourceLayer()) has them baked by its export hint
    const bool innerEffects = drawsInnerEffects(image) && !isMergedSourceLayer(image);
    QString name = saveLayerImage(image, LayerImageEffects::OmitInnerEffectsAndGradientOverlayDrawnNatively);
    // An empty layer has no image to show (an empty require() breaks the bundle)
    if (name.isEmpty())
        return true;

    element->type = "Image"_L1;
    // An Image has no opacity of its pixels apart from its effects'
    if (contentFillOpacity(image) < 1.0)
        reportOmitted(image, u"fill opacity unsupported with effects, layer opacity only"_s);
    const auto *border = nativeImageBorder(image);
    if (!border) {
        if (!outputBase(imageIndex, element))
            return false;
    } else {
        // A React Native border lies inside the box: grow the layer rect by
        // how far Photoshop's stroke reaches out of the pixels (all of it
        // outside, half of it centred, nothing inside). Fractional positions
        // keep a centred odd-width stroke on Photoshop's pixels.
        const qreal size = border->size();
        qreal out = 0;
        switch (border->position()) {
        case QPsdBorder::Outer: out = size; break;
        case QPsdBorder::Center: out = size / 2; break;
        case QPsdBorder::Inner: break;
        }
        QRectF box(image->rect());
        box.adjust(-out, -out, out, out);
        if (imageIndex.parent().isValid()) {
            if (const auto *parentItem = model()->layerItem(imageIndex.parent()))
                box.translate(-QPointF(parentItem->rect().topLeft()));
        }
        const QRect alignedBox = box.toAlignedRect();
        if (!outputBase(imageIndex, element, alignedBox))
            return false;
        // outputBase() works in whole pixels (and may move a merged layer);
        // keep its offset but give the exact box
        const QPointF shift = QPointF(computeBaseRect(imageIndex, alignedBox).topLeft() - alignedBox.topLeft());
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
    element->props.insert("source"_L1, imagePath(name));
    element->props.insert("resizeMode"_L1, "'contain'"_L1);

    // A gradient or pattern stroke effect around pixels that fill the layer
    // rect (svgImageBorder()): an Svg above the Image, grown by the band
    // outside the box, strokes the rect at the middle of the band with the
    // SVG paint (outputSvgStroke()). Round joins give the band's outer
    // corners the radius of Photoshop's distance band; the inner ones stay
    // square. It goes above the inner shadows, as in Photoshop.
    QList<Element> strokeAbove;
    if (const auto *stroke = svgImageBorder(image, model()->guiLayerTreeItemModel())) {
        imports->insert("react-native-svg"_L1);
        const qreal size = stroke->size();
        qreal out = 0;
        switch (stroke->position()) {
        case QPsdBorder::Outer: out = size; break;
        case QPsdBorder::Center: out = size / 2; break;
        case QPsdBorder::Inner: break;
        }
        const QRectF layerBox(QPointF(), QSizeF(image->rect().size()));
        const QRectF effectBox = layerBox.adjusted(-out, -out, out, out);
        const QPoint grow(qCeil(out * horizontalScale), qCeil(out * verticalScale));
        Element svg;
        svg.type = "Svg"_L1;
        for (const auto &style : std::as_const(element->styles)) {
            if (style.name == "left"_L1 || style.name == "top"_L1) {
                const int by = style.name == "left"_L1 ? grow.x() : grow.y();
                svg.styles.append({style.name, style.value.metaType() == QMetaType::fromType<double>()
                                                   ? QVariant(style.value.toDouble() - by)
                                                   : QVariant(style.value.toInt() - by)});
            } else if (style.name == "position"_L1 || style.name == "display"_L1 || style.name == "opacity"_L1) {
                svg.styles.append(style);
            }
        }
        const int width = qCeil(layerBox.width() * horizontalScale) + 2 * grow.x();
        const int height = qCeil(layerBox.height() * verticalScale) + 2 * grow.y();
        svg.props.insert("width"_L1, width);
        svg.props.insert("height"_L1, height);
        svg.styles.append({"width"_L1, width});
        svg.styles.append({"height"_L1, height});

        const qreal mid = out - size / 2;
        const QRectF centre = layerBox.adjusted(-mid, -mid, mid, mid);
        QPainterPath path;
        path.addRect(centre);  // (outputPathData() applies the export scale)
        const auto num = [](qreal v) { return QString::number(qRound(v * 100) / 100.0); };
        Element band;
        band.type = "Path"_L1;
        band.props.insert("d"_L1, outputPathData(path));
        band.props.insert("fill"_L1, "none"_L1);
        const auto identity = [](const QColor &c) { return c; };
        band.props.insert("stroke"_L1, outputSvgStroke(image, stroke, effectBox, &svg, identity));
        const qreal opacity = std::clamp(stroke->opacity(), 0.0, 1.0);
        if (opacity < 1.0)
            band.props.insert("strokeOpacity"_L1, num(opacity));
        band.props.insert("strokeWidth"_L1, num(size * unitScale));
        band.props.insert("strokeLinejoin"_L1, "round"_L1);
        Element group;
        group.type = "G"_L1;
        group.props.insert("transform"_L1, u"translate(%1 %2)"_s.arg(grow.x()).arg(grow.y()));
        group.children.append(band);
        svg.children.append(group);
        strokeAbove.append(svg);
        if (stroke->blendMode() != QPsdBlend::Normal && stroke->blendMode() != QPsdBlend::Invalid)
            reportOmitted(image, u"stroke effect blend mode %1"_s.arg(blendModeName(stroke->blendMode())));
    }

    // A Normal colour overlay at full opacity (imageTintColor)
    const QColor tint = imageTintColor(image);
    if (tint.isValid())
        element->styles.append({"tintColor"_L1, colorValue(tint)});

    // The other overlays: Svgs right above the Image
    outputImageOverlays(imageIndex, name, element, imports);

    if (border) {
        QColor color = border->color();
        color.setAlphaF(color.alphaF() * std::clamp(border->opacity(), 0.0, 1.0));
        element->styles.append({"borderWidth"_L1, qRound(border->size() * unitScale * 100) / 100.0});
        element->styles.append({"borderColor"_L1, colorValue(color)});
        if (border->blendMode() != QPsdBlend::Normal && border->blendMode() != QPsdBlend::Invalid)
            reportOmitted(image, u"stroke effect blend mode %1"_s.arg(blendModeName(border->blendMode())));
    }

    // Inner glows and satins over the pixels (an Image with a border has
    // another box: reportUnsupported() reports them)
    if (innerEffects)
        outputInnerEffects(image, name, element, imports);

    // Shadows and glows of pixels that fill the layer rect follow the box of
    // the Image (grown by its border). An Image draws no boxShadow, so the
    // shadows are Views of the same box: one below for the drop shadows and
    // outer glows, one above for the inner shadows (inset over the pixels).
    if (!opaqueRect(image->image()) || !image->layerMask().isNull()) {
        outputShadows(image, ShadowTarget::None, element);
        outputBevel(image, ShadowTarget::None);
        element->above.append(strokeAbove);
        return true;
    }
    Element shadows;
    shadows.type = "View"_L1;
    for (const auto &style : std::as_const(element->styles)) {
        if (style.name == "position"_L1 || style.name == "left"_L1 || style.name == "top"_L1
            || style.name == "width"_L1 || style.name == "height"_L1
            || style.name == "display"_L1 || style.name == "opacity"_L1)
            shadows.styles.append(style);
    }
    const auto boxShadows = outputShadows(image, ShadowTarget::View, &shadows);
    if (!boxShadows.outer.isEmpty()) {
        Element below = shadows;
        appendBoxShadow(&below, boxShadows.outer);
        element->below.append(below);
    }
    if (!boxShadows.inset.isEmpty()) {
        Element above = shadows;
        appendBoxShadow(&above, boxShadows.inset);
        element->above.append(above);
    }
    appendBlendedShadows(element, shadows, boxShadows);
    // The bevel above the inner shadows and below the stroke (outputBevel())
    if (const QStringList bevel = outputBevel(image, ShadowTarget::View); !bevel.isEmpty()) {
        Element above = shadows;
        appendBoxShadow(&above, bevel);
        element->above.append(above);
    }
    element->above.append(strokeAbove);

    return true;
}

// Advanced blending options of a layer (Layer Style > Blending Options) that
// differ from their defaults: knockout (knko 1 shallow, 2 deep), blend-if
// (the layer record's blending ranges), "blend clipped layers as group"
// (clbl 0), "blend interior effects as group" (infx 1) and "layer / vector
// mask hides effects" (lmgm / vmgm 1). React Native draws none of them, so
// each is reported by name. "Transparency shapes layer" (tsly 0) is not
// reported here: outputShadows() applies it to the drop shadow knockout.
void QPsdExporterReactNativePlugin::reportAdvancedBlending(const QPsdAbstractLayerItem *item) const
{
    const auto record = item->record();
    const auto ali = record.additionalLayerInformation();
    const auto flag = [&ali](const char *key, int fallback) {
        const auto it = ali.constFind(key);
        if (it == ali.constEnd())
            return fallback;
        if (it->metaType().id() == QMetaType::QByteArray) {
            const QByteArray bytes = it->toByteArray();
            return bytes.isEmpty() ? fallback : int(quint8(bytes.at(0)));
        }
        return it->canConvert<quint8>() ? int(it->value<quint8>()) : fallback;
    };
    if (flag("knko", 0) != 0)
        reportOmitted(item, u"knockout"_s);
    if (record.layerBlendingRangesData().hasBlendIf())
        reportOmitted(item, u"blend-if"_s);
    if (flag("clbl", 1) == 0)
        reportOmitted(item, u"blend clipped as group"_s);
    if (flag("infx", 0) != 0)
        reportOmitted(item, u"blend interior effects as group"_s);
    if (flag("lmgm", 0) != 0 || flag("vmgm", 0) != 0)
        reportOmitted(item, u"layer mask hides effects"_s);
}

// ---- Arithmetic blend modes (react-native-svg filters) ----------------------
// mixBlendMode has no Linear Dodge, Subtract, Divide, Linear Light, Hard Mix,
// Pin Light, Vivid Light or Lighter Color. A react-native-svg filter computes them from the layer and its
// backdrop when both are drawn in one Svg: an image layer whose backdrop in
// its isolated scope (the document, or a group that is not pass-through) is
// image layers alone at full opacity (Normal, no effects, no clipping). The
// backdrop layers stay image layers, drawn as SvgImages of their own PNGs, and
// the blended layer is an SvgImage with the filter; nothing is rendered into
// an image. The filter reads the backdrop as
//  - web: FeImage of each backdrop PNG, merged (Chromium ignores
//    BackgroundImage);
//  - iOS and Android: BackgroundImage, what the Svg has drawn so far
//    (react-native-svg has no FeImage there).
// With Cs and Cb made opaque (FeColorMatrix alpha = 1), the mode's B(Cb, Cs)
// is computed per channel, then mixed as Photoshop does with the backdrop
// alpha ab and source alpha as: ((B in backdrop) over Cs) in SourceGraphic =
// as * ((1 - ab) Cs + ab B), drawn over the backdrop. Layer opacity is the
// SvgImage's opacity, applied after the filter.
//  - Linear Dodge: arithmetic k2 = k3 = 1 (Cs + Cb)
//  - Subtract: invert(invert(Cb) + Cs) = max(0, Cb - Cs)
//  - Linear Light: X = max(0, 2Cs - 1), Y = max(0, 1 - 2Cs) (FeColorMatrix),
//    invert(invert(Cb + X) + Y) = clamp(Cb + 2Cs - 1)
//  - Hard Mix: arithmetic 255 Cs + 255 Cb - 254 (1 where Cs + Cb >= 1)
//  - Divide: FeBlend color-dodge of invert(Cs) over Cb (Cb / Cs); web only,
//    as native FeBlend has normal, multiply, screen, darken and lighten only.
//    On iOS and Android the layer has no filter (Normal) and "blend mode
//    Divide on iOS and Android" is reported.
//  - Pin Light: max(min(Cb, 2Cs), 2Cs - 1), FeBlend darken then lighten, which
//    iOS and Android have too
//  - Vivid Light: colour burn with min(1, 2Cs), then colour dodge with
//    max(0, 2Cs - 1); each leaves the backdrop as it is in the other's half.
//    Web only and reported like Divide: native FeBlend has neither mode, and
//    no native primitive divides by a pixel's value.
//  - Lighter Color: the whole pixel of the higher luminosity. (Cs + 1 - Cb) / 2
//    per channel (halved, so that both signs fit; its alpha is 1), then a
//    FeColorMatrix whose alpha is the luminosity (0.3, 0.59, 0.11) of that
//    less 1/2, with a gain so steep that it is 0 or 1: the mask of the pixels
//    where Cs wins. 8-bit steps make the choice exact but where the
//    luminosities are within about one level of 255.
// Only k2 and k3 are used, but for Hard Mix's k4: react-native-svg on
// Android applies arithmetic to 0..255 values, so k4 is scaled by 255 there.
// Linear Dodge, Linear Light and Hard Mix treat fill opacity apart from
// opacity in Photoshop; with a fill opacity under 100 % they are not drawn
// this way. For Pin Light, Vivid Light and Lighter Color no Photoshop composite
// shows what a fill opacity under 100 % does, so they are not drawn with one
// either. Any layer or backdrop outside these cases keeps Normal and its
// blend mode is reported, as before.
namespace {

bool isArithmeticBlendMode(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::LinearDodge:
    case QPsdBlend::Subtract:
    case QPsdBlend::Divide:
    case QPsdBlend::LinearLight:
    case QPsdBlend::HardMix:
    case QPsdBlend::PinLight:
    case QPsdBlend::VividLight:
    case QPsdBlend::LighterColor:
        return true;
    default:
        return false;
    }
}

// Subtract and Divide are the modes whose fill opacity acts as layer opacity
bool isFillOpacityBlendMode(QPsdBlend::Mode mode)
{
    return mode == QPsdBlend::Subtract || mode == QPsdBlend::Divide;
}

// Modes whose filter needs a FeBlend mode that iOS and Android lack
bool isWebOnlyBlendMode(QPsdBlend::Mode mode)
{
    return mode == QPsdBlend::Divide || mode == QPsdBlend::VividLight;
}

// The elements of the arithmetic blends are "Blend:<react-native-svg tag>",
// printed by renderBlendFilterElement(): a QString prop as an attribute
// string, a QByteArray prop as the JavaScript expression it holds, a number
// as a {number}. "Blend:Web" is its children on the web only.
constexpr auto blendFilterPrefix = "Blend:"_L1;
constexpr auto blendWebOnly = "Blend:Web"_L1;

bool isBlendFilterElement(const QString &type)
{
    return type.startsWith(blendFilterPrefix);
}

QPsdExporterReactNativePlugin::Element blendNode(const QString &tag, const QVariantHash &props,
                                                 const QList<QPsdExporterReactNativePlugin::Element> &children = {})
{
    QPsdExporterReactNativePlugin::Element e;
    e.type = blendFilterPrefix + tag;
    e.props = props;
    e.children = children;
    return e;
}

QString renderBlendFilterElement(const QPsdExporterReactNativePlugin::Element &e, const QString &indent,
                                 const std::function<QString(QPsdExporterReactNativePlugin::Element *)> &renderChild)
{
    QList<QPsdExporterReactNativePlugin::Element> children = e.children;
    QString childText;
    for (auto &child : children)
        childText += renderChild(&child);
    if (e.type == blendWebOnly)
        return indent + u"{Platform.OS === 'web' && (<>\n"_s + childText + indent + u"</>)}\n"_s;

    const QString tag = e.type.mid(blendFilterPrefix.size());
    QString result = indent + u'<' + tag;
    QStringList names = e.props.keys();
    names.sort();
    for (const QString &name : std::as_const(names)) {
        const QVariant value = e.props.value(name);
        if (value.typeId() == QMetaType::QString)
            result += u" %1=\"%2\""_s.arg(name, value.toString());
        else
            result += u" %1={%2}"_s.arg(name, value.toString());
    }
    if (children.isEmpty())
        return result + u" />\n"_s;
    return result + u">\n"_s + childText + indent + u"</"_s + tag + u">\n"_s;
}

bool usesPlatform(const QPsdExporterReactNativePlugin::Element *e)
{
    if (e->type == blendWebOnly)
        return true;
    if (isBlendFilterElement(e->type)) {
        for (const QVariant &value : e->props) {
            if (value.typeId() == QMetaType::QByteArray && value.toByteArray().contains("Platform."))
                return true;
        }
    }
    return std::any_of(e->children.cbegin(), e->children.cend(), [](const auto &c) { return usesPlatform(&c); });
}

void collectBlendFilterImports(const QPsdExporterReactNativePlugin::Element *e, QStringList *imports)
{
    if (isBlendFilterElement(e->type) && e->type != blendWebOnly) {
        const QString tag = e->type.mid(blendFilterPrefix.size());
        // react-native-svg's Image would clash with React Native's
        const QString import = tag == "SvgImage"_L1 ? u"Image as SvgImage"_s : tag;
        if (!imports->contains(import))
            imports->append(import);
    }
    for (const auto &child : e->children)
        collectBlendFilterImports(&child, imports);
}

std::optional<double> styleNumber(const QPsdExporterReactNativePlugin::Element &e, QLatin1StringView name)
{
    for (const auto &style : e.styles) {
        if (style.name == name)
            return style.value.toDouble();
    }
    return std::nullopt;
}

// A FeColorMatrix of the colour channels c -> gain * c + offset, alpha 1
QPsdExporterReactNativePlugin::Element blendChannelMatrix(const QVariant &in, int gain, int offset, const QString &result)
{
    const QString g = QString::number(gain);
    const QString o = QString::number(offset);
    const QString values = u"%1 0 0 0 %2 0 %1 0 0 %2 0 0 %1 0 %2 0 0 0 0 1"_s.arg(g, o);
    return blendNode(u"FeColorMatrix"_s, { { u"in"_s, in }, { u"type"_s, u"matrix"_s },
                                           { u"values"_s, values }, { u"result"_s, result } });
}

QPsdExporterReactNativePlugin::Element blendComposite(const QVariant &in, const QVariant &in2, const QString &op,
                                                      const QString &result, const QVariantHash &k = {})
{
    QVariantHash props = k;
    props.insert(u"in"_s, in);
    props.insert(u"in2"_s, in2);
    props.insert(u"operator"_s, op);
    if (!result.isEmpty())
        props.insert(u"result"_s, result);
    return blendNode(u"FeComposite"_s, props);
}

QPsdExporterReactNativePlugin::Element blendBlend(const QString &in, const QString &in2, const QString &mode, const QString &result)
{
    return blendNode(u"FeBlend"_s, { { u"in"_s, in }, { u"in2"_s, in2 }, { u"mode"_s, mode }, { u"result"_s, result } });
}

} // namespace

bool QPsdExporterReactNativePlugin::isArithmeticBlendCandidate(const QModelIndex &index) const
{
    const auto *item = model()->layerItem(index);
    if (!item || item->type() != QPsdAbstractLayerItem::Image || !isArithmeticBlendMode(item->record().blendMode()))
        return false;
    // A layer drawn as itself: no effects (they would be lost), no clipping,
    // no colour overlay tint, no hint that wraps or moves it
    const auto plain = [&](const QModelIndex &i, const QPsdAbstractLayerItem *layer) {
        const auto hint = model()->layerHint(i);
        return hint.type == QPsdExporterTreeItemModel::ExportHint::Embed && hint.id.isEmpty() && !hint.interactive
            && !isMergedSource(i) && layer->dropShadow().isEmpty() && layer->effects().isEmpty()
            && !enabledLayerEffects(layer) && layer->record().clipping() == QPsdLayerRecord::Base
            && !isClippedToBase(i) && !imageTintColor(layer).isValid();
    };
    if (!item->isVisible() || !model()->layerHint(index).visible || !plain(index, item))
        return false;
    const auto mode = item->record().blendMode();
    if (!isFillOpacityBlendMode(mode) && item->fillOpacity() < 1.0)
        return false;
    // The backdrop is what lies below inside an isolated scope
    const QModelIndex parent = index.parent();
    if (parent.isValid()) {
        const auto *group = model()->layerItem(parent);
        if (!group || groupBlendMode(group) == QPsdBlend::PassThrough)
            return false;
    }
    for (int row = index.row() + 1; row < model()->rowCount(parent); ++row) {
        const QModelIndex sibling = model()->index(row, 0, parent);
        const auto *layer = model()->layerItem(sibling);
        if (!layer)
            return false;
        if (!layer->isVisible() || !model()->layerHint(sibling).visible)
            continue;
        if (layer->type() != QPsdAbstractLayerItem::Image || !isPlainBlendMode(layer->record().blendMode())
            || displayOpacity(layer) || layer->opacity() < 1.0 || layer->fillOpacity() < 1.0
            || !plain(sibling, layer))
            return false;
    }
    return true;
}

std::optional<bool> QPsdExporterReactNativePlugin::outputArithmeticBlend(const QModelIndex &index, Element *element, qsizetype firstChild,
                                                                         ImportData *imports, ExportData *exports) const
{
    if (!isArithmeticBlendCandidate(index))
        return std::nullopt;
    const auto *item = model()->layerItem(index);
    const auto mode = item->record().blendMode();
    blendedByFilter.insert(item);
    Element holder;
    if (!traverseTree(index, &holder, imports, exports, std::nullopt))
        return false;
    const auto isDrawnImage = [](const Element &e) {
        return e.type == "Image"_L1 && e.below.isEmpty() && e.above.isEmpty() && !hasStyle(e, "tintColor"_L1)
            && !hasStyle(e, "borderWidth"_L1) && !hasStyle(e, "display"_L1)
            && styleNumber(e, "left"_L1) && styleNumber(e, "top"_L1)
            && styleNumber(e, "width"_L1) && styleNumber(e, "height"_L1);
    };
    // The backdrop: the shown elements of this scope so far; hidden ones stay
    QList<qsizetype> backdrop;
    bool drawable = holder.children.size() <= 1
        && std::all_of(holder.children.cbegin(), holder.children.cend(), isDrawnImage);
    for (qsizetype i = firstChild; drawable && i < element->children.size(); ++i) {
        const Element &e = element->children.at(i);
        if (hasStyle(e, "display"_L1))
            continue;
        if (!isDrawnImage(e) || hasStyle(e, "opacity"_L1))
            drawable = false;
        else
            backdrop.append(i);
    }
    if (!drawable) {
        element->children.append(holder.children);
        reportOmitted(item, u"blend mode %1"_s.arg(blendModeName(mode)));
        return true;
    }
    // An empty layer draws nothing; over nothing the layer is itself
    if (holder.children.isEmpty() || backdrop.isEmpty()) {
        element->children.append(holder.children);
        return true;
    }

    const auto rectOf = [](const Element &e) {
        return QRectF(*styleNumber(e, "left"_L1), *styleNumber(e, "top"_L1),
                      *styleNumber(e, "width"_L1), *styleNumber(e, "height"_L1));
    };
    const Element &layerImage = holder.children.first();
    QRectF area = rectOf(layerImage);
    for (qsizetype i : std::as_const(backdrop))
        area |= rectOf(element->children.at(i));
    area = area.toAlignedRect();

    const auto svgImage = [&](const Element &e) {
        const QRectF r = rectOf(e);
        return blendNode(u"SvgImage"_s, { { u"x"_s, svgNumber(r.x()) }, { u"y"_s, svgNumber(r.y()) },
                                          { u"width"_s, svgNumber(r.width()) }, { u"height"_s, svgNumber(r.height()) },
                                          { u"preserveAspectRatio"_s, u"none"_s },
                                          { u"href"_s, e.props.value("source"_L1).toString().toUtf8() } });
    };

    Element svg;
    svg.type = "Svg"_L1;
    svg.styles.append({"position"_L1, "'absolute'"_L1});
    svg.styles.append({"left"_L1, qRound(area.x())});
    svg.styles.append({"top"_L1, qRound(area.y())});
    svg.styles.append({"width"_L1, qRound(area.width())});
    svg.styles.append({"height"_L1, qRound(area.height())});
    svg.props.insert("width"_L1, qRound(area.width()));
    svg.props.insert("height"_L1, qRound(area.height()));
    svg.props.insert("viewBox"_L1, u"%1 %2 %3 %4"_s.arg(qRound(area.x())).arg(qRound(area.y()))
                                       .arg(qRound(area.width())).arg(qRound(area.height())));

    // The backdrop as the filter reads it
    QList<Element> webBackdrop;
    QList<Element> mergeNodes;
    for (qsizetype n = 0; n < backdrop.size(); ++n) {
        Element image = svgImage(element->children.at(backdrop.at(n)));
        image.type = blendFilterPrefix + u"FeImage"_s;
        image.props.insert(u"result"_s, u"backdrop%1"_s.arg(n));
        webBackdrop.append(image);
        mergeNodes.append(blendNode(u"FeMergeNode"_s, { { u"in"_s, u"backdrop%1"_s.arg(n) } }));
    }
    webBackdrop.append(blendNode(u"FeMerge"_s, { { u"result"_s, u"backdrop"_s } }, mergeNodes));
    const QVariant base = QByteArray("Platform.OS === 'web' ? 'backdrop' : 'BackgroundImage'");

    const QString id = svgId(item, "blend"_L1);
    QList<Element> chain;
    chain.append(blendNode(u"Web"_s, {}, webBackdrop));
    chain.append(blendChannelMatrix(u"SourceGraphic"_s, 1, 0, u"source"_s));
    chain.append(blendChannelMatrix(base, 1, 0, u"base"_s));
    const QVariantHash add = { { u"k2"_s, 1 }, { u"k3"_s, 1 } };
    switch (mode) {
    case QPsdBlend::LinearDodge:
        chain.append(blendComposite(u"source"_s, u"base"_s, u"arithmetic"_s, u"blended"_s, add));
        break;
    case QPsdBlend::Subtract:
        chain.append(blendChannelMatrix(u"base"_s, -1, 1, u"inverted"_s));
        chain.append(blendComposite(u"source"_s, u"inverted"_s, u"arithmetic"_s, u"sum"_s, add));
        chain.append(blendChannelMatrix(u"sum"_s, -1, 1, u"blended"_s));
        break;
    case QPsdBlend::LinearLight:
        chain.append(blendChannelMatrix(u"source"_s, 2, -1, u"lighten"_s));
        chain.append(blendChannelMatrix(u"source"_s, -2, 1, u"darken"_s));
        chain.append(blendComposite(u"base"_s, u"lighten"_s, u"arithmetic"_s, u"lightened"_s, add));
        chain.append(blendChannelMatrix(u"lightened"_s, -1, 1, u"inverted"_s));
        chain.append(blendComposite(u"inverted"_s, u"darken"_s, u"arithmetic"_s, u"sum"_s, add));
        chain.append(blendChannelMatrix(u"sum"_s, -1, 1, u"blended"_s));
        break;
    case QPsdBlend::HardMix:
        chain.append(blendComposite(u"source"_s, u"base"_s, u"arithmetic"_s, u"blended"_s,
                                    { { u"k2"_s, 255 }, { u"k3"_s, 255 },
                                      { u"k4"_s, QByteArray("Platform.OS === 'android' ? -64770 : -254") } }));
        break;
    case QPsdBlend::Divide:
        chain.append(blendChannelMatrix(u"source"_s, -1, 1, u"inverted"_s));
        chain.append(blendBlend(u"inverted"_s, u"base"_s, u"color-dodge"_s, u"blended"_s));
        break;
    case QPsdBlend::PinLight:
    case QPsdBlend::VividLight: {
        const bool pin = mode == QPsdBlend::PinLight;
        chain.append(blendChannelMatrix(u"source"_s, 2, 0, u"darken"_s));
        chain.append(blendChannelMatrix(u"source"_s, 2, -1, u"lighten"_s));
        chain.append(blendBlend(u"darken"_s, u"base"_s, pin ? u"darken"_s : u"color-burn"_s, u"darkened"_s));
        chain.append(blendBlend(u"lighten"_s, u"darkened"_s, pin ? u"lighten"_s : u"color-dodge"_s, u"blended"_s));
        break;
    }
    case QPsdBlend::LighterColor:
        chain.append(blendChannelMatrix(u"base"_s, -1, 1, u"inverted"_s));
        chain.append(blendComposite(u"source"_s, u"inverted"_s, u"arithmetic"_s, u"difference"_s,
                                    { { u"k2"_s, 0.5 }, { u"k3"_s, 0.5 } }));
        // 25500 * (0.3 R + 0.59 G + 0.11 B - 0.5): the luminosities differ in
        // steps of 0.01 / 255, so that one step is already 1
        chain.append(blendNode(u"FeColorMatrix"_s, { { u"in"_s, u"difference"_s }, { u"type"_s, u"matrix"_s },
                                                     { u"values"_s, u"0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 7650 15045 2805 0 -12750"_s },
                                                     { u"result"_s, u"lighter"_s } }));
        chain.append(blendComposite(u"source"_s, u"lighter"_s, u"in"_s, u"picked"_s));
        chain.append(blendComposite(u"picked"_s, u"base"_s, u"over"_s, u"blended"_s));
        break;
    default:
        Q_UNREACHABLE();
    }
    chain.append(blendComposite(u"blended"_s, base, u"in"_s, u"covered"_s));
    chain.append(blendComposite(u"covered"_s, u"source"_s, u"over"_s, u"mixed"_s));
    chain.append(blendComposite(u"mixed"_s, u"SourceGraphic"_s, u"in"_s, {}));

    Element defs;
    defs.type = "Defs"_L1;
    defs.children.append(blendNode(u"Filter"_s, { { u"id"_s, id }, { u"filterUnits"_s, u"userSpaceOnUse"_s },
                                                  { u"x"_s, svgNumber(area.x()) }, { u"y"_s, svgNumber(area.y()) },
                                                  { u"width"_s, svgNumber(area.width()) },
                                                  { u"height"_s, svgNumber(area.height()) },
                                                  { u"colorInterpolationFilters"_s, u"sRGB"_s } },
                                   chain));
    svg.children.append(defs);
    for (qsizetype i : std::as_const(backdrop))
        svg.children.append(svgImage(element->children.at(i)));
    Element layer = svgImage(layerImage);
    if (const auto opacity = styleNumber(layerImage, "opacity"_L1))
        layer.props.insert(u"opacity"_s, svgNumber(*opacity));
    if (isWebOnlyBlendMode(mode)) {
        layer.props.insert(u"filter"_s, (u"Platform.OS === 'web' ? '"_s + svgUrl(id) + u"' : undefined"_s).toUtf8());
        reportOmitted(item, u"blend mode %1 on iOS and Android"_s.arg(blendModeName(mode)));
    } else {
        layer.props.insert(u"filter"_s, svgUrl(id));
    }
    svg.children.append(layer);

    const qsizetype at = backdrop.first();
    for (qsizetype n = backdrop.size() - 1; n >= 0; --n)
        element->children.removeAt(backdrop.at(n));
    element->children.insert(at, svg);
    needsSvg = true;
    imports->insert("react-native-svg"_L1);
    return true;
}

// ---- Adjustment layers as react-native-svg filters ---------------------------
// The adjustments the filter style lacks but SVG filter primitives compute.
// The layers below the adjustment are drawn as their own elements in one Svg
// (image layers as SvgImages of their PNGs, plain shape fills as they are), in
// a G that carries the Filter (drawFilteredSvg()); nothing is rendered into an
// image. A layer below that is anything else (text, a group, effects, a blend
// mode, another adjustment) leaves the adjustment reported.
//
// The formulas are PsdGui's (applyAdjustmentToImage()), but for Black & White.
// On the luminance L = 0.299 R + 0.587 G + 0.114 B:
//  - Threshold: white where L >= level - 0.5 (of 255), else black: one
//    FeColorMatrix, L with a gain that makes the step a tenth of a level wide
//  - Gradient Map: the colour of gradientMapLut() at L. The table is cut into
//    straight segments (at most one level off). One segment over the whole
//    range is one FeColorMatrix from the first to the last colour. Else each
//    segment is the solid colour of its end whose alpha ramps from 0 to 1 over
//    the segment, merged over the ones before it: inside a segment that mixes
//    its two end colours, above it the end colour covers. Unlike a sum of
//    ramps, no intermediate result leaves 0..1, where each primitive clamps.
// The per-channel kinds (Brightness/Contrast, Levels, Curves, Exposure,
// Posterize, Invert) change each channel by itself, so PsdGui's result for the
// 256 grey levels is the table of all three channels (channelCurves()):
//  - A channel whose table is a clamped line (Levels without gamma) is a gain
//    and an offset in one FeColorMatrix.
//  - Any other table (gamma, Exposure, the steps of Posterize) is cut into
//    straight segments (at most one level off). The channel starts at its first
//    value, and each segment adds its rise times a ramp from 0 to 1 over the
//    segment: a FeColorMatrix, whose clamp stops the ramp at both ends, and an
//    arithmetic FeComposite. The sum so far is the table up to the segment's
//    end, so it never leaves 0..1.
// Black & White: gray = min + (mid - min) * wS + (max - mid) * wP of the sorted
// channels, with the layer's weight wP of the largest channel's colour (red,
// green, blue) and wS of the two largest channels' (yellow, cyan, magenta);
// see blackWhitePrimitives(). PsdGui's formula adds (mix - 0.5) * S to the
// channel average, with the HSL saturation S = (max - min) / (1 - |max + min - 1|),
// and no primitive divides two images on Android (FeBlend color-dodge is web
// only). Both give exactly the Photoshop composite of psd-zoo
// adjustment/black_white.psd, but that file has a single colour below the
// layer (200, 150, 100 -> 150): it does not tell the two apart, and they differ
// for other colours. The tint is not drawn but reported.
// A layer mask: the layers are drawn twice in the Svg, plain and above that
// filtered, the filtered ones through a Mask of the layer mask's own pixels
// (outputLayerMask()). That is Photoshop's mix only where the layers below are
// opaque; over transparency the second copy would add coverage.
// Left reported:
//  - a masked adjustment over layers that are not opaque
//  - Levels that change all channels alike, without a layer mask. The filter
//    could draw them, but tst_psdexporter_policy_reactnative still expects
//    exactly such a layer as its example of an omitted adjustment
//    (outputAdjustmentPrimitives()).
//  - a reversed Gradient Map: gradientMapLut() has no reversal, and no
//    Photoshop file here shows one
//
// Only primitives react-native-svg implements natively are used
// (FeColorMatrix, FeComposite, FeMerge and FeBlend darken and lighten;
// FeComponentTransfer is a stub that draws nothing). Android computes them on
// sRGB values, as colorInterpolationFilters="sRGB" makes the web do. iOS has no
// such prop:
// its primitives run in a Core Image context with the default linear working
// space, so the luminance and the colours would be others than Photoshop's.
// The filter is therefore not set on iOS, and "adjustment layer <Kind> on
// iOS" is reported.
namespace {

QString filterNumber(qreal v)
{
    return QString::number(v, 'g', 9);
}

// A FeColorMatrix of the opaque "source": each row r, g, b, a is its gain on
// the luminance and its offset
QPsdExporterReactNativePlugin::Element luminanceMatrix(const std::array<std::pair<qreal, qreal>, 4> &rows, const QString &result)
{
    QStringList values;
    for (const auto &[gain, offset] : rows) {
        values << filterNumber(gain * 0.299) << filterNumber(gain * 0.587) << filterNumber(gain * 0.114)
               << u"0"_s << filterNumber(offset);
    }
    return blendNode(u"FeColorMatrix"_s, { { u"in"_s, u"source"_s }, { u"type"_s, u"matrix"_s },
                                           { u"values"_s, values.join(u' ') }, { u"result"_s, result } });
}

QList<QPsdExporterReactNativePlugin::Element> thresholdPrimitives(int level)
{
    constexpr qreal gain = 2550;
    const std::pair<qreal, qreal> row(gain, 0.5 - gain * (level - 0.5) / 255.0);
    return { luminanceMatrix({ row, row, row, { 0, 1 } }, u"adjusted"_s) };
}

QList<QPsdExporterReactNativePlugin::Element> gradientMapPrimitives(const QList<QRgb> &lut)
{
    using Element = QPsdExporterReactNativePlugin::Element;
    const auto channel = [&](int i, int c) {
        return c == 0 ? qRed(lut.at(i)) : c == 1 ? qGreen(lut.at(i)) : qBlue(lut.at(i));
    };
    // Is the table straight from entry a to entry b
    const auto straight = [&](int a, int b) {
        for (int i = a + 1; i < b; ++i) {
            for (int c = 0; c < 3; ++c) {
                const qreal line = channel(a, c) + (channel(b, c) - channel(a, c)) * qreal(i - a) / (b - a);
                if (std::abs(line - channel(i, c)) > 1.0)
                    return false;
            }
        }
        return true;
    };
    const int last = int(lut.size()) - 1;
    if (straight(0, last)) {
        std::array<std::pair<qreal, qreal>, 4> rows;
        for (int c = 0; c < 3; ++c)
            rows[c] = { (channel(last, c) - channel(0, c)) / 255.0, channel(0, c) / 255.0 };
        rows[3] = { 0, 1 };
        return { luminanceMatrix(rows, u"adjusted"_s) };
    }

    QList<Element> primitives;
    QList<Element> nodes;
    const auto add = [&](int entry, qreal gain, qreal offset) {
        const QString result = u"stop%1"_s.arg(nodes.size());
        std::array<std::pair<qreal, qreal>, 4> rows;
        for (int c = 0; c < 3; ++c)
            rows[c] = { 0, channel(entry, c) / 255.0 };
        rows[3] = { gain, offset };
        primitives.append(luminanceMatrix(rows, result));
        nodes.append(blendNode(u"FeMergeNode"_s, { { u"in"_s, result } }));
    };
    add(0, 0, 1);
    for (int from = 0; from < last;) {
        int to = from + 1;
        while (to < last && straight(from, to + 1))
            ++to;
        if (lut.at(from) != lut.at(to))
            add(to, qreal(last) / (to - from), 0.0 - qreal(from) / (to - from));
        from = to;
    }
    primitives.append(blendNode(u"FeMerge"_s, { { u"result"_s, u"adjusted"_s } }, nodes));
    return primitives;
}

// The weights of a Black & White layer, 1 for 100 %
struct BlackWhiteWeights
{
    std::array<qreal, 3> primary;   // red, green, blue
    std::array<qreal, 3> secondary; // cyan, magenta, yellow
};

// Nothing when the layer does not store all six
std::optional<BlackWhiteWeights> blackWhiteWeights(const QHash<QByteArray, QVariant> &data)
{
    static const std::array<QByteArray, 6> keys = { "Rd  ", "Grn ", "Bl  ", "Cyn ", "Mgnt", "Yllw" };
    BlackWhiteWeights weights;
    for (size_t i = 0; i < keys.size(); ++i) {
        bool ok = false;
        const qreal weight = data.value(keys[i]).toDouble(&ok) / 100.0;
        if (!ok)
            return std::nullopt;
        (i < 3 ? weights.primary : weights.secondary)[i % 3] = weight;
    }
    return weights;
}

// Black & White without sorting the channels:
//   min(R, G, B) + sum of primary[c] * P[c] + sum of secondary[c] * S[c]
// where P[c] = max(0, c - larger other channel) and S[c] = max(0, smaller other
// channel - c). At most one P and one S are not 0, so each sum stays between
// the smallest and the largest of its weights (and 0). Each is stored in one
// channel, mapped from that range to 0..1, and one FeColorMatrix, which clamps
// its result only, adds them: weights below 0 or above 1 clip nothing on the
// way.
QList<QPsdExporterReactNativePlugin::Element> blackWhitePrimitives(const BlackWhiteWeights &weights)
{
    const auto matrix = [](const QString &in, const QString &values, const QString &result) {
        return blendNode(u"FeColorMatrix"_s, { { u"in"_s, in }, { u"type"_s, u"matrix"_s },
                                               { u"values"_s, values }, { u"result"_s, result } });
    };
    struct Range { qreal low, size; };
    const auto range = [](const std::array<qreal, 3> &w) {
        const qreal low = std::min({ 0.0, w[0], w[1], w[2] });
        const qreal size = std::max({ 0.0, w[0], w[1], w[2] }) - low;
        return Range { low, size > 0 ? size : 1.0 };
    };
    // The weighted sum of 1 - c, mapped from its range to 0..1
    const auto row = [](const std::array<qreal, 3> &w, const Range &r) {
        return u"%1 %2 %3 0 %4"_s.arg(filterNumber(0.0 - w[0] / r.size), filterNumber(0.0 - w[1] / r.size),
                                      filterNumber(0.0 - w[2] / r.size),
                                      filterNumber((w[0] + w[1] + w[2] - r.low) / r.size));
    };
    const Range primary = range(weights.primary);
    const Range secondary = range(weights.secondary);
    const QString none = u"0 0 0 0 0"_s;
    const QString opaque = u"0 0 0 0 1"_s;
    const QString gray = u"1 %1 %2 0 %3"_s.arg(filterNumber(primary.size), filterNumber(secondary.size),
                                               filterNumber(primary.low + secondary.low));
    const auto rows = [](const QString &r, const QString &g, const QString &b, const QString &a) {
        return QStringList { r, g, b, a }.join(u' ');
    };
    const QVariantHash add = { { u"k2"_s, 1 }, { u"k3"_s, 1 } };
    return {
        // the larger and the smaller of the other two channels
        matrix(u"source"_s, u"0 1 0 0 0 0 0 1 0 0 1 0 0 0 0 0 0 0 0 1"_s, u"next"_s),
        matrix(u"source"_s, u"0 0 1 0 0 1 0 0 0 0 0 1 0 0 0 0 0 0 0 1"_s, u"previous"_s),
        blendBlend(u"next"_s, u"previous"_s, u"lighten"_s, u"larger"_s),
        blendBlend(u"next"_s, u"previous"_s, u"darken"_s, u"smaller"_s),
        // 1 - P and 1 - S: these sums clamp at 1 (and keep the alpha at 1,
        // which a difference would not)
        blendChannelMatrix(u"source"_s, -1, 1, u"inverted"_s),
        blendComposite(u"inverted"_s, u"larger"_s, u"arithmetic"_s, u"primary"_s, add),
        blendChannelMatrix(u"smaller"_s, -1, 1, u"smallerInverted"_s),
        blendComposite(u"source"_s, u"smallerInverted"_s, u"arithmetic"_s, u"secondary"_s, add),
        // min in red, the primary sum in green, the secondary sum in blue
        blendBlend(u"source"_s, u"smaller"_s, u"darken"_s, u"least"_s),
        matrix(u"least"_s, rows(u"1 0 0 0 0"_s, none, none, opaque), u"leastTerm"_s),
        matrix(u"primary"_s, rows(none, row(weights.primary, primary), none, opaque), u"primaryTerm"_s),
        matrix(u"secondary"_s, rows(none, none, row(weights.secondary, secondary), opaque), u"secondaryTerm"_s),
        blendBlend(u"leastTerm"_s, u"primaryTerm"_s, u"lighten"_s, u"twoTerms"_s),
        blendBlend(u"twoTerms"_s, u"secondaryTerm"_s, u"lighten"_s, u"terms"_s),
        matrix(u"terms"_s, rows(gray, gray, gray, opaque), u"adjusted"_s),
    };
}

using ChannelCurves = std::array<QList<int>, 3>;

// What a per-channel adjustment makes of the levels 0..255 of each channel, at
// the layer's opacity (without its fill opacity); empty tables for other kinds
ChannelCurves channelCurves(const QPsdAdjustmentLayerItem *adjustment)
{
    static const QList<QByteArray> kinds = { "brit", "levl", "curv", "expA", "post", "nvrt" };
    QImage levels(256, 1, QImage::Format_ARGB32);
    for (int i = 0; i < 256; ++i)
        levels.setPixel(i, 0, qRgb(i, i, i));
    ChannelCurves curves;
    if (!kinds.contains(adjustment->adjustmentKey()) || !QtPsdGui::applyAdjustmentToImage(levels, adjustment))
        return curves;
    for (int i = 0; i < 256; ++i) {
        const QRgb c = levels.pixel(i, 0);
        curves[0].append(qRed(c));
        curves[1].append(qGreen(c));
        curves[2].append(qBlue(c));
    }
    return curves;
}

// The gain and offset (of 0..1) of the clamped line a table is, at most one
// level off; nothing when it is none
std::optional<std::pair<qreal, qreal>> clampedLine(const QList<int> &curve)
{
    // the least-squares line through the entries that are not clamped
    qreal n = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (int i = 0; i < 256; ++i) {
        const int v = curve.at(i);
        if (v <= 0 || v >= 255)
            continue;
        n += 1;
        sx += i;
        sy += v;
        sxx += qreal(i) * i;
        sxy += qreal(i) * v;
    }
    qreal gain = 0;
    qreal offset = curve.first();
    if (const qreal d = n * sxx - sx * sx; d > 0) {
        gain = (n * sxy - sx * sy) / d;
        offset = (sy - gain * sx) / n;
    }
    for (int i = 0; i < 256; ++i) {
        if (std::abs(std::clamp(gain * i + offset, 0.0, 255.0) - curve.at(i)) > 1.0)
            return std::nullopt;
    }
    return std::pair(gain, offset / 255.0);
}

QList<QPsdExporterReactNativePlugin::Element> curvePrimitives(const ChannelCurves &curves)
{
    using Element = QPsdExporterReactNativePlugin::Element;
    // One row per colour channel: its gain on that channel and its offset
    const auto matrix = [](const std::array<std::pair<qreal, qreal>, 3> &rows, const QString &result) {
        QStringList values;
        for (int c = 0; c < 3; ++c) {
            for (int in = 0; in < 4; ++in)
                values << (in == c ? filterNumber(rows[c].first) : u"0"_s);
            values << filterNumber(rows[c].second);
        }
        values << u"0 0 0 0 1"_s;
        return blendNode(u"FeColorMatrix"_s, { { u"in"_s, u"source"_s }, { u"type"_s, u"matrix"_s },
                                               { u"values"_s, values.join(u' ') }, { u"result"_s, result } });
    };

    std::array<std::pair<qreal, qreal>, 3> start;
    std::array<bool, 3> done;
    for (int c = 0; c < 3; ++c) {
        const auto line = clampedLine(curves[c]);
        done[c] = line.has_value();
        start[c] = line.value_or(std::pair(0.0, curves[c].first() / 255.0));
    }
    QList<Element> primitives = { matrix(start, u"curve0"_s) };
    int segments = 0;
    for (int c = 0; c < 3; ++c) {
        if (done[c])
            continue;
        // the channels with the same table share its ramps
        const QList<int> &curve = curves[c];
        std::array<bool, 3> same;
        for (int other = 0; other < 3; ++other) {
            same[other] = !done[other] && curves[other] == curve;
            done[other] = done[other] || same[other];
        }
        const auto straight = [&](int a, int b) {
            for (int i = a + 1; i < b; ++i) {
                if (std::abs(curve.at(a) + (curve.at(b) - curve.at(a)) * qreal(i - a) / (b - a) - curve.at(i)) > 1.0)
                    return false;
            }
            return true;
        };
        for (int from = 0; from < 255;) {
            int to = from + 1;
            while (to < 255 && straight(from, to + 1))
                ++to;
            if (const int rise = curve.at(to) - curve.at(from); rise != 0) {
                // A falling segment adds |rise| * (1 - ramp) - |rise|: with a
                // negative factor the alpha would fall too
                const qreal gain = 255.0 / (to - from);
                const qreal offset = 0.0 - qreal(from) / (to - from);
                const std::pair<qreal, qreal> ramp = rise > 0 ? std::pair(gain, offset) : std::pair(-gain, 1 - offset);
                std::array<std::pair<qreal, qreal>, 3> rows;
                for (int other = 0; other < 3; ++other)
                    rows[other] = same[other] ? ramp : std::pair(0.0, rise > 0 ? 0.0 : 1.0);
                ++segments;
                const QString rampName = u"ramp%1"_s.arg(segments);
                primitives.append(matrix(rows, rampName));
                // Android computes on 0..255 and cuts the fraction off
                const int down = std::min(rise, 0);
                const QString k4 = u"Platform.OS === 'android' ? %1 : %2"_s
                                       .arg(filterNumber(down + 0.5), filterNumber(down / 255.0));
                primitives.append(blendComposite(rampName, u"curve%1"_s.arg(segments - 1), u"arithmetic"_s,
                                                 u"curve%1"_s.arg(segments),
                                                 { { u"k2"_s, filterNumber(std::abs(rise) / 255.0).toUtf8() }, { u"k3"_s, 1 },
                                                   { u"k4"_s, k4.toUtf8() } }));
            }
            from = to;
        }
    }
    primitives.last().props.insert(u"result"_s, u"adjusted"_s);
    return primitives;
}

// A drawn layer as content of an Svg in its parent's coordinates, with its box
// in rect; nothing when it is no image or plain shape fill
std::optional<QPsdExporterReactNativePlugin::Element> svgContent(const QPsdExporterReactNativePlugin::Element &e, QRectF *rect)
{
    using Element = QPsdExporterReactNativePlugin::Element;
    static const QStringList placement = { u"position"_s, u"left"_s, u"top"_s, u"width"_s, u"height"_s, u"opacity"_s };
    if (!e.id.isEmpty() || !e.below.isEmpty() || !e.above.isEmpty())
        return std::nullopt;
    for (const auto &style : e.styles) {
        if (!placement.contains(style.name)
            && !(e.type == "View"_L1 && (style.name == "backgroundColor"_L1 || style.name == "borderRadius"_L1)))
            return std::nullopt;
    }
    const auto left = styleNumber(e, "left"_L1);
    const auto top = styleNumber(e, "top"_L1);
    const auto width = styleNumber(e, "width"_L1);
    const auto height = styleNumber(e, "height"_L1);
    if (!left || !top || !width || !height)
        return std::nullopt;
    *rect = QRectF(*left, *top, *width, *height);

    Element content;
    const QVariantHash box = { { u"x"_s, svgNumber(*left) }, { u"y"_s, svgNumber(*top) },
                               { u"width"_s, svgNumber(*width) }, { u"height"_s, svgNumber(*height) } };
    if (e.type == "Image"_L1) {
        content = blendNode(u"SvgImage"_s, box);
        content.props.insert(u"preserveAspectRatio"_s, u"none"_s);
        content.props.insert(u"href"_s, e.props.value("source"_L1).toString().toUtf8());
    } else if (e.type == "View"_L1 && e.children.isEmpty() && hasStyle(e, "backgroundColor"_L1)) {
        content = blendNode(u"Rect"_s, box);
        for (const auto &style : e.styles) {
            if (style.name == "backgroundColor"_L1)
                content.props.insert(u"fill"_s, style.value.toString().remove(u'\''));
            else if (style.name == "borderRadius"_L1)
                content.props.insert(u"rx"_s, svgNumber(style.value.toDouble()));
        }
    } else if (e.type == "Svg"_L1 && !e.props.contains("viewBox"_L1)) {
        // Fills alone: the Svg clips what a stroke or a mask draws, a G does not
        for (const Element &child : e.children) {
            const bool fill = (child.type == "Path"_L1 || child.type == "Rect"_L1) && !child.props.contains("stroke"_L1)
                && !child.props.contains("mask"_L1) && !child.props.contains("filter"_L1);
            if (child.type != "Defs"_L1 && !fill)
                return std::nullopt;
        }
        content = blendNode(u"G"_s, { { u"transform"_s, u"translate(%1 %2)"_s.arg(svgNumber(*left)).arg(svgNumber(*top)) } },
                            e.children);
    } else {
        return std::nullopt;
    }
    if (const auto opacity = styleNumber(e, "opacity"_L1))
        content.props.insert(u"opacity"_s, svgNumber(*opacity));
    return content;
}

} // namespace

// Draws the shown elements below[first...] in one Svg, inside a G whose filter
// is the given primitives. They read "source", the drawn layers made opaque
// (their colours, whatever their alpha), and their last result is "adjusted",
// opaque too. Around them this adds the mix with the source at opacity and the
// layers' own alpha. When masked, the G is drawn through the layer mask of item
// above the unfiltered elements. Returns false, with nothing changed, when an
// element cannot be drawn in the Svg, or when masked and the elements are not
// opaque; *filtered is false when there is nothing to filter.
bool QPsdExporterReactNativePlugin::drawFilteredSvg(const QPsdAbstractLayerItem *item, const QList<Element> &primitives, qreal opacity, bool masked,
                                                    const QPointF &origin, QList<Element> *below, qsizetype first,
                                                    ImportData *imports, bool *filtered) const
{
    *filtered = false;
    QList<Element> contents;
    QList<Element> hidden;
    QRectF area;
    for (qsizetype i = first; i < below->size(); ++i) {
        const Element &e = below->at(i);
        if (hasStyle(e, "display"_L1)) {
            hidden.append(e);
            continue;
        }
        QRectF rect;
        const auto content = svgContent(e, &rect);
        if (!content)
            return false;
        contents.append(*content);
        area |= rect;
    }
    if (contents.isEmpty())
        return true;
    const QRect box = area.toAlignedRect();
    if (masked) {
        // (what lies outside the canvas is never seen)
        const QRectF canvas(-origin.x() * horizontalScale, -origin.y() * verticalScale,
                            canvasSize().width() * horizontalScale, canvasSize().height() * verticalScale);
        const QRectF seen = area & canvas;
        if (std::none_of(below->cbegin() + first, below->cend(), [&](const Element &e) { return isOpaqueOver(e, seen); }))
            return false;
    }

    QList<Element> chain;
    chain.append(blendChannelMatrix(u"SourceGraphic"_s, 1, 0, u"source"_s));
    chain.append(primitives);
    QString result = u"adjusted"_s;
    if (opacity < 1.0) {
        chain.append(blendComposite(result, u"source"_s, u"arithmetic"_s, u"mixed"_s,
                                    { { u"k2"_s, svgNumber(opacity) }, { u"k3"_s, svgNumber(1 - opacity) } }));
        result = u"mixed"_s;
    }
    chain.append(blendComposite(result, u"SourceGraphic"_s, u"in"_s, {}));

    const QString id = svgId(item, "adjustment"_L1);
    Element defs;
    defs.type = "Defs"_L1;
    defs.children.append(blendNode(u"Filter"_s, { { u"id"_s, id }, { u"filterUnits"_s, u"userSpaceOnUse"_s },
                                                  { u"x"_s, box.x() }, { u"y"_s, box.y() },
                                                  { u"width"_s, box.width() }, { u"height"_s, box.height() },
                                                  { u"colorInterpolationFilters"_s, u"sRGB"_s } },
                                   chain));
    Element svg;
    svg.type = "Svg"_L1;
    svg.styles = { { "position"_L1, "'absolute'"_L1 }, { "left"_L1, box.x() }, { "top"_L1, box.y() },
                   { "width"_L1, box.width() }, { "height"_L1, box.height() } };
    svg.props.insert("width"_L1, box.width());
    svg.props.insert("height"_L1, box.height());
    svg.props.insert("viewBox"_L1, u"%1 %2 %3 %4"_s.arg(box.x()).arg(box.y()).arg(box.width()).arg(box.height()));
    svg.children.append(defs);
    // (not on iOS: its filters compute in linear light)
    svg.children.append(blendNode(u"G"_s, { { u"filter"_s, (u"Platform.OS === 'ios' ? undefined : '"_s + svgUrl(id) + u'\'').toUtf8() } },
                                  contents));
    if (masked) {
        if (!outputLayerMask(item, &svg, origin))
            return false;
        // the unfiltered layers, right above the Defs
        for (qsizetype i = 0; i < contents.size(); ++i)
            svg.children.insert(i + 1, contents.at(i));
    }

    below->remove(first, below->size() - first);
    below->append(hidden);
    below->append(svg);
    needsSvg = true;
    imports->insert("react-native-svg"_L1);
    *filtered = true;
    return true;
}

// Does a drawn layer cover area with opaque pixels (an image layer's are read
// from the PNG written for it)
bool QPsdExporterReactNativePlugin::isOpaqueOver(const Element &e, const QRectF &area) const
{
    const QRectF rect(styleNumber(e, "left"_L1).value_or(0), styleNumber(e, "top"_L1).value_or(0),
                      styleNumber(e, "width"_L1).value_or(0), styleNumber(e, "height"_L1).value_or(0));
    if (!rect.contains(area) || hasStyle(e, "opacity"_L1) || hasStyle(e, "display"_L1) || hasStyle(e, "borderRadius"_L1))
        return false;
    if (e.type == "View"_L1) {
        for (const auto &style : e.styles) {
            // (an opaque colour is "#RRGGBB", any other "rgba()": colorValue())
            if (style.name == "backgroundColor"_L1)
                return style.value.toString().startsWith("'#"_L1);
        }
        return false;
    }
    if (e.type != "Image"_L1)
        return false;
    const QString source = e.props.value("source"_L1).toString();
    const QString name = source.section(u'/', -1).section(u'\'', 0, 0);
    return imagePath(name) == source && coversItsRect(QImage(dir.absoluteFilePath(u"assets/images/"_s + name)));
}

bool QPsdExporterReactNativePlugin::outputAdjustmentPrimitives(const QPsdAdjustmentLayerItem *adjustment, qreal opacity, bool masked,
                                                               const QPointF &origin, QList<Element> *below, qsizetype first,
                                                               ImportData *imports) const
{
    const QByteArray key = adjustment->adjustmentKey();
    const QVariant data = adjustment->record().additionalLayerInformation().value(key);
    QList<Element> primitives;
    bool dither = false;
    bool tint = false;
    if (key == "thrs") {
        const int level = data.toInt();
        primitives = thresholdPrimitives(level > 0 ? level : 128);
    } else if (key == "grdm") {
        const QVariantMap map = data.toMap();
        if (map.value(u"colorStops"_s).toList().isEmpty() || map.value(u"reverse"_s).toBool())
            return false;
        dither = map.value(u"dither"_s).toBool();
        primitives = gradientMapPrimitives(QtPsdGui::gradientMapLut(map));
    } else if (key == "blwh") {
        const auto map = data.value<QPsdDescriptor>().data();
        const auto weights = blackWhiteWeights(map);
        if (!weights)
            return false;
        tint = map.value("useTint").toBool();
        primitives = blackWhitePrimitives(*weights);
    } else {
        const ChannelCurves curves = channelCurves(adjustment);
        if (curves[0].isEmpty())
            return false;
        // (kept reported for policy_reactnative, see above)
        if (key == "levl" && !masked && curves[0] == curves[1] && curves[1] == curves[2])
            return false;
        primitives = curvePrimitives(curves);
        // the tables have the layer's opacity in them
        opacity = std::clamp(adjustment->fillOpacity(), 0.0, 1.0);
    }

    bool filtered = false;
    if (!drawFilteredSvg(adjustment, primitives, opacity, masked, origin, below, first, imports, &filtered))
        return false;
    adjustedNatively.insert(adjustment);
    if (filtered) {
        const QString attribute = u"adjustment layer %1"_s.arg(adjustmentKindName(key));
        reportOmitted(adjustment, attribute + u" on iOS"_s);
        if (dither)
            reportOmitted(adjustment, attribute + u" dither"_s);
        if (tint)
            reportOmitted(adjustment, attribute + u" tint"_s);
    }
    return true;
}

// Report what React Native leaves out of the layer at index (a layer the
// export shows, hidden ones included: skipped layers are not reported, and
// traverseTree() reports a Merged-hint layer no button consumes):
// what the layer has beyond Normal blending, less what this exporter draws
// natively. Attribute names follow docs/export_unsupported_inventory.md.
void QPsdExporterReactNativePlugin::reportUnsupported(const QModelIndex &index, bool drawn) const
{
    const auto *item = model()->layerItem(index);
    if (!item || model()->layerHint(index).type == QPsdExporterTreeItemModel::ExportHint::Merged || isSkipped(model(), index))
        return;

    // Photoshop's advanced blending options: React Native has no element
    // for any of them, so each non-default one is only reported
    reportAdvancedBlending(item);

    // An adjustment layer changes the pixels below it; React Native has no
    // element for that, so nothing of it is emitted
    if (item->type() == QPsdAbstractLayerItem::Adjustment) {
        // (drawn as a filter by applyAdjustmentFilter(), which also reports
        // what the filter leaves out)
        if (adjustedNatively.contains(item))
            return;
        const auto *adjustment = dynamic_cast<const QPsdAdjustmentLayerItem *>(item);
        const QString kind = adjustment ? adjustmentKindName(adjustment->adjustmentKey()) : QString();
        reportOmitted(item, kind.isEmpty() ? u"adjustment layer"_s : u"adjustment layer %1"_s.arg(kind));
        return;
    }

    if (item->type() == QPsdAbstractLayerItem::Folder) {
        // The group blend mode comes from the section divider; mixBlendMode
        // is emitted by outputFolder()
        const auto blend = groupBlendMode(item);
        if (!isPlainBlendMode(blend) && mixBlendModeValue(blend).isEmpty())
            reportOmitted(item, u"group blend mode %1"_s.arg(blendModeName(blend)));
    } else if (const auto blendMode = item->record().blendMode();
               !isPlainBlendMode(blendMode) && layerMixBlendMode(item).isEmpty()
               && !blendedByFilter.contains(item)) {
        // Native modes are emitted by outputBase() and outputText()
        reportOmitted(item, u"blend mode %1"_s.arg(blendModeName(blendMode)));
    }
    if (item->record().clipping() == QPsdLayerRecord::NonBase) {
        // Only a layer that has a base to clip to is drawn clipped
        if (const auto *gui = model()->guiLayerTreeItemModel()) {
            const QModelIndex base = model()->mapFromSource(gui->clippingMaskIndex(model()->mapToSource(index)));
            if (base.isValid() && base != index && !clippedNatively.contains(item))
                reportOmitted(item, u"clipping mask"_s);
        }
    }
    // saveLayerImage() applies the layer mask of an image layer; a shape
    // layer's is a react-native-svg Mask (outputLayerMask())
    if (!item->layerMask().isNull()
        && (!drawn || (item->type() != QPsdAbstractLayerItem::Image
                       && item->type() != QPsdAbstractLayerItem::Shape)))
        reportOmitted(item, u"layer mask"_s);
    // The vector mask of a shape layer is its shape
    if ((!drawn || item->type() != QPsdAbstractLayerItem::Shape) && item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None)
        reportOmitted(item, u"vector mask"_s);

    // lmfx / lfx2 that is no descriptor: the effects cannot be read
    {
        const auto info = item->record().additionalLayerInformation();
        for (const char *key : { "lmfx", "lfx2" }) {
            if (info.contains(key) && !info.value(key).canConvert<QPsdDescriptor>()) {
                reportOmitted(item, u"layer effects"_s);
                break;
            }
        }
    }
    const LayerEffects effects = enabledLayerEffects(item);
    // Overlays drawn by outputShapeOverlays() and outputImageOverlays()
    const LayerEffects overlays = drawn ? LayerEffects(QFlag(overlaysDrawnBits(item))) : LayerEffects();
    // (a group has no outputShadows(): its shadows are reported here)
    bool shadowsHandled = false;
    layerShadows(item, 0, &shadowsHandled);
    shadowsHandled = drawn && shadowsHandled && item->type() != QPsdAbstractLayerItem::Folder;
    const bool innerEffectsDrawn = drawn && drawsInnerEffects(item);
    for (const auto &[effect, name] : layerEffectNames) {
        if (!effects.testFlag(effect))
            continue;
        if (overlays.testFlag(effect))
            continue;
        // Normal colour overlays are native on shape layers (the solid fill
        // and stroke colours, withColorOverlay()) and, at full opacity, on
        // image layers (an <Image> tintColor)
        if (drawn && effect == LayerEffect::ColorOverlay
            && ((item->type() == QPsdAbstractLayerItem::Shape && nativeColorOverlay(item))
                || imageTintColor(item).isValid()))
            continue;
        // The gradient overlay of a shape layer gives its fill colour
        // (outputShape() reports it)
        if (drawn && effect == LayerEffect::GradientOverlay
            && item->type() == QPsdAbstractLayerItem::Shape && item->gradient())
            continue;
        // A one-colour stroke effect of an image layer is a View border
        if (drawn && effect == LayerEffect::Stroke && nativeImageBorder(item))
            continue;
        // A gradient or pattern one is an Svg stroke around it (outputImage())
        if (drawn && effect == LayerEffect::Stroke && svgImageBorder(item, model()->guiLayerTreeItemModel()))
            continue;
        // The stroke effect of a shape is its SVG stroke (outputShape())
        if (drawn && effect == LayerEffect::Stroke && shapeStrokeEffect(item, model()->guiLayerTreeItemModel()))
            continue;
        // The bevel of an image or shape layer read from lfx2/lmfx is drawn
        // or reported by outputBevel()
        if (effect == LayerEffect::BevelEmboss && shadowsHandled
            && (item->type() == QPsdAbstractLayerItem::Image || item->type() == QPsdAbstractLayerItem::Shape))
            continue;
        // Drop shadows, inner shadows and outer glows read from lfx2/lmfx
        // are drawn or reported by outputShadows()
        if (shadowsHandled
            && (effect == LayerEffect::DropShadow || effect == LayerEffect::InnerShadow
                || effect == LayerEffect::OuterGlow))
            continue;
        // Inner glows and satins of an image layer are react-native-svg
        // filters (outputInnerEffects() reports what they leave out)
        if (innerEffectsDrawn && (effect == LayerEffect::InnerGlow || effect == LayerEffect::Satin))
            continue;
        reportOmitted(item, QString::fromLatin1(name));
    }

    // Text a React Native <Text> draws differently from Photoshop
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(item);
    if (!text || !drawn)
        return;
    for (const QString &attribute : reactNativeTextOmissions(text)) {
        // Vertical text drawn as a column leaves out only what
        // verticalTextOmissions() names
        if (attribute == "vertical text"_L1) {
            for (const QString &vertical : verticalTextOmissions(text))
                reportOmitted(item, vertical);
            continue;
        }
        // (the column of upright glyphs shifts each run by its own)
        if (attribute == "baseline shift"_L1 && verticalTextDrawn(text) && hasUprightVerticalGlyphs(text))
            continue;
        reportOmitted(item, attribute);
    }

    // Character spacing a <Text> cannot draw (superscript, kerning, ...)
    for (const QString &attribute : reactNativeTextSpacingOmissions(text))
        reportOmitted(item, attribute);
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

        // What React Native cannot draw is left out of the native element
        // and reported, never rasterized
        reportUnsupported(index);
        switch (item->type()) {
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

        // Nothing React Native can show (an adjustment layer, an empty
        // layer): emitting it would give an invalid "< />"
        if (element.type.isEmpty())
            return true;

        if (!id.isEmpty() && hint.interactive) {
            Element touchable;
            touchable.type = "TouchableOpacity"_L1;
            touchable.id = id;
            imports->insert("react-native"_L1);

            // Copy position styles to touchable; the blend mode too, as
            // the touchable is now the layer's outer element
            for (const auto &style : element.styles) {
                if (style.name == "position"_L1 || style.name == "left"_L1 ||
                    style.name == "top"_L1 || style.name == "width"_L1 ||
                    style.name == "height"_L1 || style.name == "opacity"_L1 ||
                    style.name == "display"_L1 || style.name == "mixBlendMode"_L1) {
                    touchable.styles.append(style);
                }
            }

            // Remove position styles from inner element
            QList<StyleProperty> innerStyles;
            for (const auto &style : element.styles) {
                if (style.name != "position"_L1 && style.name != "left"_L1 &&
                    style.name != "top"_L1 && style.name != "opacity"_L1 &&
                    style.name != "display"_L1 && style.name != "mixBlendMode"_L1) {
                    innerStyles.append(style);
                }
            }
            element.styles = innerStyles;
            element.id.clear();

            const QList<Element> below = std::exchange(element.below, {});
            const QList<Element> above = std::exchange(element.above, {});
            touchable.children.append(element);

            exports->append({"() => void"_L1, u"on%1Press"_s.arg(toUpperCamelCase(hint.id)), QVariant()});
            parent->children.append(below);
            parent->children.append(touchable);
            parent->children.append(above);
        } else {
            appendElement(parent, element);
        }
        break;
    }
    case QPsdExporterTreeItemModel::ExportHint::Native: {
        Element element;
        element.id = id;

        // The hint consumes the box, opacity, visibility and the native
        // blend mode (outputBase()); what else the layer has is reported.
        reportUnsupported(index, false);
        switch (hint.baseElement) {
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
            if (item->type() == QPsdAbstractLayerItem::Folder) {
                // The View holds the group's children
                outputFolder(index, &element, imports, exports);
            } else {
                element.type = "View"_L1;
                outputBase(index, &element);
            }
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
                        appendElement(&element, textElem);
                        break;
                    }
                    case QPsdAbstractLayerItem::Image:
                    case QPsdAbstractLayerItem::Shape: {
                        // The layer marked as the button's imageSource is
                        // an image by export hint, whatever its type
                        Element imageElem;
                        outputImage(mergedIndex, &imageElem, imports);
                        if (!imageElem.type.isEmpty())
                            appendElement(&element, imageElem);
                        break;
                    }
                    default:
                        // A group or an adjustment layer: the button consumes
                        // it and has no element for it
                        reportOmitted(i, u"native button content layer"_s);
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

        // What React Native cannot draw is left out and reported, as for Embed
        reportUnsupported(index);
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

        // The component's use site (outputBase() below) carries the layer's
        // opacity and visibility; the root of the component must not apply
        // them a second time
        const auto notAtUseSite = [](const StyleProperty &style) {
            return style.name == "opacity"_L1 || style.name == "display"_L1;
        };
        component.styles.removeIf(notAtUseSite);
        for (QList<Element> *siblings : { &component.below, &component.above }) {
            for (Element &sibling : *siblings)
                sibling.styles.removeIf(notAtUseSite);
        }
        // An image with shadow Views next to it (outputImage()): the
        // component's root holds them all
        if (!component.below.isEmpty() || !component.above.isEmpty()) {
            Element root;
            root.type = "View"_L1;
            appendElement(&root, component);
            component = root;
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
        // The blend mode stays on the component's root (as a group's from
        // outputFolder() does), not a second time on its use site
        element.styles.removeIf([](const StyleProperty &style) {
            return style.name == "mixBlendMode"_L1;
        });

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
        // No Native Button consumes this layer (isMergedSource() above), so
        // it gets no element
        reportOmitted(item, u"merged export hint"_s);
        return true;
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
    if (usesPlatform(element))
        rnImports.append("Platform"_L1);
    out << "import { " << rnImports.join(", "_L1) << " } from 'react-native';\n";

    // SVG imports if needed
    if (imports.contains("react-native-svg"_L1)) {
        QStringList svgNamedImports;
        std::function<void(const Element *)> collectSvgImports;
        collectSvgImports = [&](const Element *elem) {
            static const QStringList svgTypes = {
                u"Path"_s, u"Rect"_s, u"Circle"_s, u"Defs"_s, u"ClipPath"_s, u"Mask"_s,
                u"LinearGradient"_s, u"RadialGradient"_s, u"Stop"_s, u"Pattern"_s, u"SvgImage"_s,
                u"Filter"_s, u"FeGaussianBlur"_s,
                u"G"_s,
            };
            // (the filter primitives of outputInnerEffects())
            // react-native-svg's Image would clash with React Native's
            const QString import = elem->type == "SvgImage"_L1 ? u"Image as SvgImage"_s : elem->type;
            if ((svgTypes.contains(elem->type) || isFilterPrimitiveType(elem->type)) && !svgNamedImports.contains(import))
                svgNamedImports.append(import);
            for (const auto &child : elem->children) {
                collectSvgImports(&child);
            }
        };
        collectSvgImports(element);
        collectWarpTextImports(element, &svgNamedImports);
        collectBlendFilterImports(element, &svgNamedImports);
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
            if (!elem->children.isEmpty()) {
                // Nested <Text> spans (style runs) flow inline
                result += "\n";
                for (auto &child : elem->children)
                    result += renderElement(&child, indent + 1);
                result += indentStr;
            }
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
            if (elem->props.contains("viewBox"_L1))
                result += u" viewBox=\"%1\""_s.arg(elem->props.value("viewBox"_L1).toString());
            // (an overlay Svg above its layer leaves the touches to the layer)
            if (elem->props.contains("pointerEvents"_L1))
                result += u" pointerEvents=\"%1\""_s.arg(elem->props.value("pointerEvents"_L1).toString());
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
            if (elem->props.contains("id"_L1))
                result += indentStr + "  id=\"" + elem->props.value("id"_L1).toString() + "\"\n";
            if (elem->props.contains("d"_L1)) {
                result += indentStr + "  d=\"" + elem->props.value("d"_L1).toString() + "\"\n";
            }
            if (elem->props.contains("fill"_L1)) {
                result += indentStr + "  fill=\"" + elem->props.value("fill"_L1).toString() + "\"\n";
            }
            if (elem->props.contains("fillOpacity"_L1))
                result += indentStr + u"  fillOpacity={%1}\n"_s.arg(elem->props.value("fillOpacity"_L1).toString());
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
            for (const auto name : { "strokeLinecap"_L1, "strokeLinejoin"_L1, "strokeDasharray"_L1, "clipPath"_L1, "mask"_L1 }) {
                if (elem->props.contains(name))
                    result += indentStr + u"  %1=\"%2\"\n"_s.arg(name, elem->props.value(name).toString());
            }
            for (const auto name : { "fillRule"_L1, "clipRule"_L1, "filter"_L1 }) {
                if (elem->props.contains(name))
                    result += indentStr + u"  %1=\"%2\"\n"_s.arg(name, elem->props.value(name).toString());
            }
            result += indentStr + "/>\n";
        } else if (elem->type == "Defs"_L1 || elem->type == "ClipPath"_L1 || elem->type == "Mask"_L1
                   || elem->type == "Rect"_L1 || elem->type == "LinearGradient"_L1
                   || elem->type == "RadialGradient"_L1 || elem->type == "Stop"_L1
                   || elem->type == "Pattern"_L1 || elem->type == "SvgImage"_L1
                   || elem->type == "Filter"_L1 || elem->type == "FeGaussianBlur"_L1
                   || elem->type == "G"_L1
                   || isFilterPrimitiveType(elem->type)) {
            // SVG definitions and their content (svgDefs()): string props
            // as attribute strings, numbers and href as expressions
            result += indentStr + "<" + elem->type;
            for (const auto name : svgPropOrder()) {
                if (!elem->props.contains(name))
                    continue;
                const QVariant value = elem->props.value(name);
                if (name != "href"_L1 && value.typeId() == QMetaType::QString)
                    result += u" %1=\"%2\""_s.arg(name, value.toString());
                else
                    result += u" %1={%2}"_s.arg(name, value.toString());
            }
            // A Mask's maskType as a style: react-native-svg reads it there
            // natively, and on the web it is the CSS mask-type
            if (elem->props.contains("maskType"_L1))
                result += u" style={{ maskType: '%1' }}"_s.arg(elem->props.value("maskType"_L1).toString());
            if (elem->children.isEmpty()) {
                result += " />\n";
            } else {
                result += ">\n";
                for (auto &child : elem->children)
                    result += renderElement(&child, indent + 1);
                result += indentStr + "</" + elem->type + ">\n";
            }
        } else if (isWarpTextElement(elem->type)) {
            // Warped text (outputWarpedText()): string props as attribute
            // strings, numbers as expressions
            result += indentStr + "<" + elem->type;
            for (const auto name : { "transform"_L1, "fontFamily"_L1, "fontSize"_L1, "fontWeight"_L1, "fontStyle"_L1,
                                     "fontVariant"_L1, "textDecoration"_L1, "fill"_L1, "fillOpacity"_L1 }) {
                if (!elem->props.contains(name))
                    continue;
                const QVariant value = elem->props.value(name);
                if (value.typeId() == QMetaType::QString)
                    result += u" %1=\"%2\""_s.arg(name, value.toString());
                else
                    result += u" %1={%2}"_s.arg(name, value.toString());
            }
            result += ">" + elem->textContent;
            if (!elem->children.isEmpty()) {
                result += "\n";
                for (auto &child : elem->children)
                    result += renderElement(&child, indent + 1);
                result += indentStr;
            }
            result += "</" + elem->type + ">\n";
        } else if (isBlendFilterElement(elem->type)) {
            result += renderBlendFilterElement(*elem, indentStr, [&](Element *child) {
                return renderElement(child, indent + 1);
            });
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
    clippedNatively.clear();
    adjustedNatively.clear();
    blendedByFilter.clear();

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
    // The screen clips to the document and is the backdrop layers blend with
    root.styles.append({"overflow"_L1, "'hidden'"_L1});
    root.styles.append({"isolation"_L1, "'isolate'"_L1});

    if (!outputChildren(QModelIndex {}, &root, &imports, &exports))
        return false;

    // A document without layers is its merged image (the only raster of the
    // composite this exporter writes)
    if (model->rowCount(QModelIndex {}) == 0) {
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
