// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdexporterplugin.h>
#include <QtPsdExporter/qpsdimagestore.h>

#include <QtCore/QCborMap>
#include <QtCore/QDir>
#include <QtCore/QQueue>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>

#include <QtGui/QBrush>
#include <QtGui/QConicalGradient>
#include <QtGui/QLinearGradient>
#include <QtGui/QRadialGradient>
#include <QtGui/QFontMetricsF>
#include <QtGui/QPen>
#include <QtGui/QRawFont>

#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/qpsdbevleffect.h>
#include <QtPsdCore/qpsddescriptor.h>
#include <QtPsdCore/qpsdenum.h>
#include <QtPsdCore/qpsdiglweffect.h>
#include <QtPsdCore/qpsdoglweffect.h>
#include <QtPsdCore/qpsdshadoweffect.h>
#include <QtPsdCore/qpsdvectorstrokedata.h>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdPatternFill>

QT_BEGIN_NAMESPACE

// What React Native cannot draw stays unsupported: the layer keeps its own
// native element and only the attribute is left out, reported through
// QPsdExporterPlugin::reportUnsupported() (a warning and a line of
// unsupported_attributes.txt naming the layer and the attribute). An
// adjustment layer has no element: it is reported and nothing is emitted.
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
    QList<StyleProperty> textRunStyles(const QPsdTextLayerItem::Run &run) const;
    bool outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports) const;
    // How the fill of a shape layer is drawn (shapeFill())
    enum class ShapeFill {
        Plain,      // a colour (backgroundColor, an SVG fill colour) or none
        Gradient,   // an SVG LinearGradient or RadialGradient
        Pattern,    // an SVG Pattern of the pattern image
        Omitted,    // left out (reported)
    };
    ShapeFill shapeFill(const QPsdShapeLayerItem *shape) const;
    QString outputSvgFill(const QPsdShapeLayerItem *shape, ShapeFill kind, Element *svg,
                          const std::function<QColor(const QColor &)> &color, bool *opaque) const;
    bool outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const;
    void reportUnsupported(const QModelIndex &index) const;
    // One omitted attribute of item (QPsdExporterPlugin::reportUnsupported())
    void reportOmitted(const QPsdAbstractLayerItem *item, const QString &attribute) const
    {
        QPsdExporterPlugin::reportUnsupported(item, attribute);
    }
    QString outputPathData(const QPainterPath &path) const;
    // Layer masks and clipping drawn as react-native-svg masks (rn-masks)
    QModelIndex nativeClipBase(const QModelIndex &index) const;
    bool needsSvgMasks(const QModelIndex &index) const;
    void outputSvgMasks(const QModelIndex &index, Element *svg, const QPointF &origin = {}) const;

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

// True when the layer and all its ancestors are shown by the export
bool isShown(const QPsdExporterTreeItemModel *model, const QModelIndex &index)
{
    for (QModelIndex i = index; i.isValid(); i = i.parent()) {
        const auto hint = model->layerHint(i);
        const auto *layer = model->layerItem(i);
        if (hint.type == QPsdExporterTreeItemModel::ExportHint::Skip || !hint.visible || !layer || !layer->isVisible())
            return false;
    }
    return true;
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

// A layer or group a child of which blends with something other than Normal
bool hasBlendedDescendant(const QPsdExporterTreeItemModel *model, const QModelIndex &folder)
{
    for (int i = 0; i < model->rowCount(folder); ++i) {
        const QModelIndex child = model->index(i, 0, folder);
        const auto *item = model->layerItem(child);
        if (!item || !item->isVisible())
            continue;
        if (!isPlainBlendMode(effectiveBlendMode(item)))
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

    for (int i = model()->rowCount(folderIndex) - 1; i >= 0; i--) {
        QModelIndex childIndex = model()->index(i, 0, folderIndex);
        if (!traverseTree(childIndex, element, imports, exports, std::nullopt))
            return false;
    }
    return true;
}

namespace {

bool isEmojiCodePoint(char32_t c)
{
    return (c >= 0x1F000 && c <= 0x1FAFF) || (c >= 0x2600 && c <= 0x27BF);
}

// The attributes of a text layer a React Native <Text> leaves out or cannot
// draw like Photoshop, one entry each (empty when it draws them all). The
// text keeps its native <Text>; these are only reported. React Native has no
// warp, no vertical writing mode, no transform of the text, no glyph scaling,
// no faux bold, no list markers and no colour emoji font in a style; faux
// italic is drawn with the family's italic face, whose glyphs differ from
// Photoshop's slanted regular face, and only the first run's baseline shift
// is applied.
QStringList reactNativeTextOmissions(const QPsdTextLayerItem *text)
{
    QStringList ret;
    if (text->isWarped())
        ret << u"text warp"_s;
    if (text->orientation() == Qt::Vertical)
        ret << u"vertical text"_s;
    const QTransform t = text->transform();
    if (qAbs(t.m12()) > 0.001 || qAbs(t.m21()) > 0.001
        || qAbs(t.m11() - 1.0) > 0.001 || qAbs(t.m22() - 1.0) > 0.001)
        ret << u"text transform"_s;
    const auto runs = text->runs();
    if (runs.isEmpty())
        return ret;
    const qreal shift = runs.first().baselineShift;
    bool fauxBold = false, fauxItalic = false, scaled = false, mixedShift = false, list = false, emoji = false;
    for (const auto &run : runs) {
        fauxBold = fauxBold || run.fauxBold;
        fauxItalic = fauxItalic || run.fauxItalic;
        scaled = scaled || qAbs(run.horizontalScale - 1.0) > 0.001 || qAbs(run.verticalScale - 1.0) > 0.001;
        mixedShift = mixedShift || qAbs(run.baselineShift - shift) > 0.001;
        list = list || run.listLevel >= 0;
        if (!emoji) {
            for (const char32_t c : run.text.toUcs4()) {
                if (isEmojiCodePoint(c)) {
                    emoji = true;
                    break;
                }
            }
        }
    }
    if (fauxBold)
        ret << u"faux bold"_s;
    if (fauxItalic)
        ret << u"faux italic"_s;
    if (scaled)
        ret << u"glyph scale"_s;
    if (mixedShift)
        ret << u"baseline shift"_s;
    if (list)
        ret << u"list marker"_s;
    if (emoji)
        ret << u"color emoji glyphs"_s;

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
        if (hhea.size() >= 8) {
            const auto *d = reinterpret_cast<const uchar *>(hhea.constData());
            const qint16 asc = qint16((d[4] << 8) | d[5]);
            const qint16 desc = qint16((d[6] << 8) | d[7]);
            if (asc > 0) {
                const qreal scale = pixelSize / raw.unitsPerEm();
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
    if (weight != QFont::Normal)
        styles.append({"fontWeight"_L1, u"'%1'"_s.arg(weight)});
    if (run.font.italic() || run.fauxItalic)
        styles.append({"fontStyle"_L1, "'italic'"_L1});
    // Same reading of the font's letter spacing as the Flutter exporter
    if (run.font.letterSpacingType() == QFont::AbsoluteSpacing) {
        qreal ls = run.font.letterSpacing();
        // Photoshop's tracking is a whole number of 1/1000 em; QFont keeps
        // the spacing in 1/64 pixel, so snap to that to get 7.2, not 7.1875
        if (fontSize > 0)
            ls = std::round(ls / fontSize * 1000.0) * fontSize / 1000.0;
        if (qAbs(ls) > 0.01)
            styles.append({"letterSpacing"_L1, ls * fontScaleFactor});
    } else if (run.font.letterSpacingType() == QFont::PercentageSpacing) {
        const qreal ls = run.font.letterSpacing();
        if (ls > 0.01 && qAbs(ls - 100.0) > 0.01)
            styles.append({"letterSpacing"_L1, (ls - 100.0) / 100.0 * fontSize * fontScaleFactor});
    }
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
    // between runs are part of the text)
    auto runs = text->runs();
    while (!runs.isEmpty() && runs.first().text.trimmed().isEmpty())
        runs.removeFirst();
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
        auto &last = runs.last().text;
        qsizetype j = last.size();
        while (j > 0 && last.at(j - 1).isSpace())
            --j;
        last.truncate(j);
    }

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

    element->type = "Text"_L1;
    element->styles.append({"position"_L1, "'absolute'"_L1});
    element->styles.append({"left"_L1, qRound(left * horizontalScale)});
    // The renderer puts the baseline on a whole pixel below the (whole
    // pixel) top
    element->styles.append({"top"_L1, qRound(baseline * verticalScale) - qFloor(baselineOffset)});
    element->styles.append({"width"_L1, qRound(width * horizontalScale)});
    if (auto opac = displayOpacity(text))
        element->styles.append({"opacity"_L1, *opac});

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
    return true;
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
        // layer masks and clipping (outputSvgMasks()); style is an expression
        "clipPath"_L1, "style"_L1,
        // vector masks (vectorMaskFill())
        "filterUnits"_L1, "stdDeviation"_L1, "fillOpacity"_L1, "mask"_L1,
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
    };
    for (const auto &[k, name] : names) {
        if (key == k)
            return QString::fromLatin1(name);
    }
    return {};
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
// diamond gradient, so those fills are left out; dither is ignored.
QPsdExporterReactNativePlugin::ShapeFill QPsdExporterReactNativePlugin::shapeFill(const QPsdShapeLayerItem *shape) const
{
    // A gradient overlay effect replaces the fill (effectiveGradient()); it
    // is drawn in one colour and reported by outputShape()
    if (shape->gradient() || !shapeFillEnabled(shape))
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
        if (g->type() == QGradient::ConicalGradient)
            reportOmitted(shape, u"angle gradient fill"_s);
        else
            reportOmitted(shape, u"gradient fill"_s);
        return ShapeFill::Omitted;
    }
    if (brush.style() == Qt::TexturePattern) {
        // The diamond gradient (QPsdShapeLayerItem renders it as an image)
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

    if (kind == ShapeFill::Gradient) {
        const QGradient *g = shape->brush().gradient();
        if (!g)
            return u"none"_s;
        paint.props.insert("gradientUnits"_L1, u"userSpaceOnUse"_s);
        if (g->type() == QGradient::LinearGradient) {
            const auto *linear = static_cast<const QLinearGradient *>(g);
            paint.type = "LinearGradient"_L1;
            paint.props.insert("x1"_L1, svgNumber(linear->start().x()));
            paint.props.insert("y1"_L1, svgNumber(linear->start().y()));
            paint.props.insert("x2"_L1, svgNumber(linear->finalStop().x()));
            paint.props.insert("y2"_L1, svgNumber(linear->finalStop().y()));
        } else {
            const auto *radial = static_cast<const QRadialGradient *>(g);
            paint.type = "RadialGradient"_L1;
            paint.props.insert("cx"_L1, svgNumber(radial->center().x()));
            paint.props.insert("cy"_L1, svgNumber(radial->center().y()));
            paint.props.insert("r"_L1, svgNumber(radial->radius()));
            paint.props.insert("fx"_L1, svgNumber(radial->focalPoint().x()));
            paint.props.insert("fy"_L1, svgNumber(radial->focalPoint().y()));
        }
        const QString transform = svgTransform(exportScale);
        if (!transform.isEmpty())
            paint.props.insert("gradientTransform"_L1, transform);
        paint.children = svgStops(g->stops(), color);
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
        return u"none"_s;
    }

    svgDefs(svg).children.append(paint);
    return svgUrl(id);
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

bool QPsdExporterReactNativePlugin::outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports) const
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    auto path = shape->pathInfo();

    // A gradient or a pattern fill is an SVG paint: a rectangle (or the
    // whole layer) is then drawn as an Svg path as well
    const ShapeFill fill = shapeFill(shape);
    const bool svgPaint = fill == ShapeFill::Gradient || fill == ShapeFill::Pattern;
    // A vector mask below full density or feathered is an SVG mask of the
    // fill (vectorMaskFill()): the shape is then an Svg path as well
    const bool maskedFill = shape->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None
        && (shape->vectorMaskDensity() < 255 || shape->vectorMaskFeather() > 0);
    // A rounded rectangle with elliptical corners is no View borderRadius
    if (path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle && !path.path.isEmpty()
        && !hasCircularCorners(path)) {
        path.type = QPsdAbstractLayerItem::PathInfo::Path;
    }
    // A layer mask or a clip is an SVG mask of the shape (outputSvgMasks())
    const bool svgMasks = needsSvgMasks(shapeIndex);
    if ((svgPaint || maskedFill || svgMasks) && path.type != QPsdAbstractLayerItem::PathInfo::Path) {
        const QRectF r = path.type == QPsdAbstractLayerItem::PathInfo::None || path.rect.isEmpty()
            ? QRectF(QPointF(), QSizeF(shape->rect().size())) : path.rect;
        QPainterPath p;
        if (path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle)
            p.addRoundedRect(r, path.radius, path.radius);
        else
            p.addRect(r);
        path.type = QPsdAbstractLayerItem::PathInfo::Path;
        path.path = p;
    }

    // The stroke React Native draws: one colour (a View border, an SVG
    // stroke). A gradient or pattern stroke is left out and reported; the
    // fill and the shape stay native either way.
    const QPen pen = shape->pen();
    bool hasStroke = pen.style() != Qt::NoPen;
    QColor strokeColor = pen.color();
    if (hasStroke && !shape->strokePatternId().isEmpty()) {
        reportOmitted(shape, u"pattern stroke"_s);
        hasStroke = false;
    } else if (hasStroke && (pen.brush().gradient() || pen.brush().style() == Qt::TexturePattern)) {
        reportOmitted(shape, u"gradient stroke"_s);
        hasStroke = false;
    }
    // The gradient overlay that replaces the fill
    // (QPsdAbstractLayerItem::gradient()) is drawn in one colour of it
    if (shape->gradient())
        reportOmitted(shape, u"gradient overlay effect"_s);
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
        if (svgPaint) {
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

        if (!hasStroke) {
            if (!maskedFill)
                element->children.append(pathElement);
            break;
        }

        // Stroke. An SVG stroke is centred on the path, so an inside or
        // outside stroke is the centred stroke of twice the width with the
        // half on the wrong side cut away: by a clip to the path (inside), by
        // the opaque fill drawn over it (outside) or by a mask that hides the
        // path's interior (outside, fill not opaque).
        const auto alignment = shape->strokeAlignment();
        const bool aligned = alignment != QPsdShapeLayerItem::StrokeCenter;
        const bool strokeBelowFill = alignment == QPsdShapeLayerItem::StrokeOutside && opaqueFill;

        // The stroke reaches out of the path bounds: the Svg covers the
        // layer rect, which Photoshop sizes to the painted pixels
        const QRect layerRect = computeBaseRect(shapeIndex, {});
        element->props.insert("width"_L1, qMax(element->props.value("width"_L1).toInt(), qRound(layerRect.width() * horizontalScale)));
        element->props.insert("height"_L1, qMax(element->props.value("height"_L1).toInt(), qRound(layerRect.height() * verticalScale)));

        const qreal width = qMax(qreal(1.0), pen.widthF()) * (aligned ? 2 : 1);
        const auto num = [](qreal v) { return QString::number(qRound(v * 100) / 100.0); };
        // A centred stroke is drawn by the filled path itself
        Element strokeElement = pathElement;
        if (aligned)
            strokeElement.props.insert("fill"_L1, "none"_L1);
        strokeElement.props.insert("stroke"_L1, strokeColor.name().toUpper());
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
                // The Svg's area starts at its viewBox origin
                if (!svgOrigin.isNull()) {
                    for (Element *e : { &clip, &all }) {
                        e->props.insert("x"_L1, svgNumber(svgOrigin.x()));
                        e->props.insert("y"_L1, svgNumber(svgOrigin.y()));
                    }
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
        } else {
            // An aligned stroke over the fill drawn by its own element
            if (aligned && pathElement.props.value("fill"_L1).toString() != "none"_L1)
                element->children.append(pathElement);
            element->children.append(strokeElement);
        }
        break;
    }
    default:
        break;
    }

    // (the area of an Svg grown for a masked fill starts at its viewBox origin)
    if (svgMasks && element->type == "Svg"_L1) {
        const QStringList viewBox = element->props.value("viewBox"_L1).toString().split(u' ');
        outputSvgMasks(shapeIndex, element,
                       viewBox.size() == 4 ? QPointF(viewBox.at(0).toDouble(), viewBox.at(1).toDouble()) : QPointF());
    }

    return true;
}

bool QPsdExporterReactNativePlugin::outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const
{
    // Any layer type: an Image layer, or a layer a person marked as the
    // image of a Native Button (imageSource), is exported as its PNG
    const auto *image = model()->layerItem(imageIndex);

    QString name = saveLayerImage(image);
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
    // A clipped image is a react-native-svg Image in an Svg at the layer's
    // box (preserveAspectRatio meet: contain), masked by its base
    // (outputSvgMasks(); nativeClipBase() keeps the bordered and tinted
    // images, which only a React Native Image draws, out)
    if (needsSvgMasks(imageIndex)) {
        needsSvg = true;
        imports->insert("react-native-svg"_L1);
        element->type = "Svg"_L1;
        QVariant width, height;
        for (const auto &style : std::as_const(element->styles)) {
            if (style.name == "width"_L1)
                width = style.value;
            else if (style.name == "height"_L1)
                height = style.value;
        }
        element->props.insert("width"_L1, width);
        element->props.insert("height"_L1, height);
        Element svgImage;
        svgImage.type = "SvgImage"_L1;
        svgImage.props.insert("width"_L1, width);
        svgImage.props.insert("height"_L1, height);
        svgImage.props.insert("href"_L1, imagePath(name));
        element->children.append(svgImage);
        outputSvgMasks(imageIndex, element);
        return true;
    }

    element->props.insert("source"_L1, imagePath(name));
    element->props.insert("resizeMode"_L1, "'contain'"_L1);

    // A Normal colour overlay at full opacity (imageTintColor)
    const QColor tint = imageTintColor(image);
    if (tint.isValid())
        element->styles.append({"tintColor"_L1, colorValue(tint)});

    if (border) {
        QColor color = border->color();
        color.setAlphaF(color.alphaF() * std::clamp(border->opacity(), 0.0, 1.0));
        element->styles.append({"borderWidth"_L1, qRound(border->size() * unitScale * 100) / 100.0});
        element->styles.append({"borderColor"_L1, colorValue(color)});
        if (border->blendMode() != QPsdBlend::Normal && border->blendMode() != QPsdBlend::Invalid)
            reportOmitted(image, u"stroke effect blend mode %1"_s.arg(blendModeName(border->blendMode())));
    }

    return true;
}

namespace {

// The fill outline of a shape layer in its layer coordinates (what a clip to
// it keeps): the whole layer, the path rect (rounded) or the path
QPainterPath shapeOutline(const QPsdShapeLayerItem *shape)
{
    const auto path = shape->pathInfo();
    const QRectF layer(QPointF(), QSizeF(shape->rect().size()));
    QPainterPath p;
    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
        p.addRect(path.rect.isEmpty() ? layer : path.rect);
        break;
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
        if (!path.path.isEmpty() && !hasCircularCorners(path))
            p = path.path;
        else
            p.addRoundedRect(path.rect.isEmpty() ? layer : path.rect, path.radius, path.radius);
        break;
    case QPsdAbstractLayerItem::PathInfo::Path:
        p = path.path;
        break;
    default:
        p.addRect(layer);
        break;
    }
    return p;
}

} // namespace

// The base the layer at index is drawn clipped to (outputSvgMasks()), or an
// invalid index when it is not clipped or the clip is left out (reported):
// an image or shape layer (a bordered or tinted image is a React Native
// Image only) clipped to a shown image layer (its pixels' alpha) or to a
// shown shape layer that paints only its fill (the fill outline). A text
// layer or group on either side has no native clip.
QModelIndex QPsdExporterReactNativePlugin::nativeClipBase(const QModelIndex &index) const
{
    const auto *item = model()->layerItem(index);
    if (!item || item->record().clipping() != QPsdLayerRecord::NonBase)
        return {};
    const auto *gui = model()->guiLayerTreeItemModel();
    if (!gui)
        return {};
    const QModelIndex base = model()->mapFromSource(gui->clippingMaskIndex(model()->mapToSource(index)));
    if (!base.isValid() || base == index || base.parent() != index.parent() || !isShown(model(), base))
        return {};

    switch (item->type()) {
    case QPsdAbstractLayerItem::Shape:
        break;
    case QPsdAbstractLayerItem::Image:
        if (nativeImageBorder(item) || imageTintColor(item).isValid())
            return {};
        break;
    default:
        return {};
    }

    const auto *baseItem = model()->layerItem(base);
    switch (baseItem->type()) {
    case QPsdAbstractLayerItem::Image:
        if (baseItem->rect().isEmpty())
            return {};
        return base;
    case QPsdAbstractLayerItem::Shape: {
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(baseItem);
        if (!shape || shape->pen().style() != Qt::NoPen || !shape->layerMask().isNull()
            || shape->vectorMaskDensity() < 255 || shape->vectorMaskFeather() > 0
            || enabledLayerEffects(shape).testFlag(LayerEffect::Stroke))
            return {};
        return base;
    }
    default:
        return {};
    }
}

// Does the layer's element need SVG masks: a shape layer's layer mask, a
// native clip of an image or shape layer
bool QPsdExporterReactNativePlugin::needsSvgMasks(const QModelIndex &index) const
{
    const auto *item = model()->layerItem(index);
    if (!item)
        return false;
    if (item->type() == QPsdAbstractLayerItem::Shape && !item->layerMask().isNull())
        return true;
    return nativeClipBase(index).isValid();
}

// The layer mask and the clip of the layer at index as react-native-svg
// masks of the Svg element svg, whose area starts at origin (its viewBox
// origin) and has its width/height props: the content (everything but the
// Defs) moves into a G masked by the layer mask, inside a G masked by the
// clip.
//  - Layer mask (a shape layer's): a luminance Mask of the mask's default
//    colour over the Svg area, the mask image (the layer's mask channel, as
//    QPsdAbstractLayerItem::layerMask() decodes it) at the mask rect and,
//    below full density, white at (255 - density) / 255 over both
//    (1 - density * (1 - mask), as Photoshop applies it).
//  - Clip to an image base: an alpha Mask (style maskType; the maskType
//    prop alone is lost on the web) of the base's own image at the base's
//    box. Clip to a shape base: a ClipPath of its fill outline.
void QPsdExporterReactNativePlugin::outputSvgMasks(const QModelIndex &index, Element *svg, const QPointF &origin) const
{
    const auto *item = model()->layerItem(index);
    const QVariant width = svg->props.value("width"_L1);
    const QVariant height = svg->props.value("height"_L1);
    const auto area = [&](Element *e) {
        e->props.insert("x"_L1, svgNumber(origin.x()));
        e->props.insert("y"_L1, svgNumber(origin.y()));
        e->props.insert("width"_L1, width);
        e->props.insert("height"_L1, height);
    };
    // The layer's position as outputBase() places it
    const QPoint layerTopLeft = computeBaseRect(index, {}).topLeft();

    const auto wrap = [&](const QString &prop, const QString &id) {
        Element g;
        g.type = "G"_L1;
        g.props.insert(prop, svgUrl(id));
        for (const Element &child : std::as_const(svg->children)) {
            if (child.type == "Defs"_L1)
                continue;
            g.children.append(child);
        }
        svg->children.erase(std::remove_if(svg->children.begin(), svg->children.end(),
                                           [](const Element &e) { return e.type != "Defs"_L1; }),
                            svg->children.end());
        svg->children.append(g);
    };

    // Layer mask of a shape layer
    if (item->type() == QPsdAbstractLayerItem::Shape && !item->layerMask().isNull()) {
        const QString id = svgId(item, "layerMask"_L1);
        Element mask;
        mask.type = "Mask"_L1;
        mask.props.insert("id"_L1, id);
        mask.props.insert("maskUnits"_L1, "userSpaceOnUse"_L1);
        area(&mask);
        // What lies outside the mask rect (black, the empty mask, adds nothing)
        if (const quint8 defaultColor = item->layerMaskDefaultColor(); defaultColor > 0) {
            Element outside;
            outside.type = "Rect"_L1;
            area(&outside);
            outside.props.insert("fill"_L1, QColor(defaultColor, defaultColor, defaultColor).name().toUpper());
            mask.children.append(outside);
        }
        const QString name = imageStore.save(imageFileName(item->name() + u"_mask"_s, "PNG"_L1),
                                             item->layerMask(), "PNG");
        if (!name.isEmpty()) {
            const QRect maskRect = item->layerMaskRect().translated(-item->rect().topLeft());
            Element image;
            image.type = "SvgImage"_L1;
            image.props.insert("x"_L1, svgNumber(maskRect.x() * horizontalScale));
            image.props.insert("y"_L1, svgNumber(maskRect.y() * verticalScale));
            image.props.insert("width"_L1, svgNumber(maskRect.width() * horizontalScale));
            image.props.insert("height"_L1, svgNumber(maskRect.height() * verticalScale));
            image.props.insert("preserveAspectRatio"_L1, "none"_L1);
            image.props.insert("href"_L1, imagePath(name));
            mask.children.append(image);
        }
        if (const quint8 density = item->layerMaskDensity(); density < 255) {
            Element share;
            share.type = "Rect"_L1;
            area(&share);
            share.props.insert("fill"_L1, "white"_L1);
            share.props.insert("fillOpacity"_L1, svgNumber((255 - density) / 255.0));
            mask.children.append(share);
        }
        svgDefs(svg).children.append(mask);
        wrap("mask"_L1, id);
    }

    // Clip to the base layer
    const QModelIndex base = nativeClipBase(index);
    if (!base.isValid())
        return;
    const auto *baseItem = model()->layerItem(base);
    const QPointF offset(computeBaseRect(base, {}).topLeft() - layerTopLeft);
    const QString id = svgId(item, "clip"_L1);
    if (baseItem->type() == QPsdAbstractLayerItem::Image) {
        const QString name = saveLayerImage(baseItem);
        Element mask;
        mask.type = "Mask"_L1;
        mask.props.insert("id"_L1, id);
        mask.props.insert("maskUnits"_L1, "userSpaceOnUse"_L1);
        area(&mask);
        mask.props.insert("style"_L1, "{ maskType: 'alpha' }"_L1);
        // A base without pixels hides the clipped layer: the mask stays empty
        if (!name.isEmpty()) {
            Element image;
            image.type = "SvgImage"_L1;
            image.props.insert("x"_L1, svgNumber(offset.x() * horizontalScale));
            image.props.insert("y"_L1, svgNumber(offset.y() * verticalScale));
            image.props.insert("width"_L1, qRound(baseItem->rect().width() * horizontalScale));
            image.props.insert("height"_L1, qRound(baseItem->rect().height() * verticalScale));
            image.props.insert("href"_L1, imagePath(name));
            mask.children.append(image);
        }
        svgDefs(svg).children.append(mask);
        wrap("mask"_L1, id);
    } else {
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(baseItem);
        const QPainterPath outline = shapeOutline(shape).translated(offset);
        Element clip;
        clip.type = "ClipPath"_L1;
        clip.props.insert("id"_L1, id);
        Element path;
        path.type = "Path"_L1;
        path.props.insert("d"_L1, outputPathData(outline));
        // as outputShape() fills it: even-odd only with several subpaths
        if (outline.fillRule() == Qt::OddEvenFill) {
            int subpaths = 0;
            for (int i = 0; i < outline.elementCount(); ++i)
                subpaths += outline.elementAt(i).isMoveTo() ? 1 : 0;
            if (subpaths > 1)
                path.props.insert("clipRule"_L1, "evenodd"_L1);
        }
        clip.children.append(path);
        svgDefs(svg).children.append(clip);
        wrap("clipPath"_L1, id);
    }
}

// Report what React Native leaves out of the layer at index (a layer the
// export shows, hidden ones included: skipped and Merged-hint layers are not reported):
// what the layer has beyond Normal blending, less what this exporter draws
// natively. Attribute names follow docs/export_unsupported_inventory.md.
void QPsdExporterReactNativePlugin::reportUnsupported(const QModelIndex &index) const
{
    const auto *item = model()->layerItem(index);
    if (!item || model()->layerHint(index).type == QPsdExporterTreeItemModel::ExportHint::Merged || isSkipped(model(), index))
        return;

    // An adjustment layer changes the pixels below it; React Native has no
    // element for that, so nothing of it is emitted
    if (item->type() == QPsdAbstractLayerItem::Adjustment) {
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
    } else if (const auto blendMode = item->record().blendMode(); !isPlainBlendMode(blendMode)) {
        reportOmitted(item, u"blend mode %1"_s.arg(blendModeName(blendMode)));
    }
    if (item->record().clipping() == QPsdLayerRecord::NonBase) {
        // Only a layer that has a base to clip to is drawn clipped; an
        // image or shape layer clipped to an image or shape base is masked
        // by it natively (nativeClipBase())
        if (const auto *gui = model()->guiLayerTreeItemModel()) {
            const QModelIndex base = model()->mapFromSource(gui->clippingMaskIndex(model()->mapToSource(index)));
            if (base.isValid() && base != index && !nativeClipBase(index).isValid())
                reportOmitted(item, u"clipping mask"_s);
        }
    }
    // saveLayerImage() applies the layer mask of an image layer; a shape
    // layer's is an SVG mask (outputSvgMasks())
    if (!item->layerMask().isNull() && item->type() != QPsdAbstractLayerItem::Image
        && item->type() != QPsdAbstractLayerItem::Shape)
        reportOmitted(item, u"layer mask"_s);
    // The vector mask of a shape layer is its shape
    if (item->type() != QPsdAbstractLayerItem::Shape && item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None)
        reportOmitted(item, u"vector mask"_s);

    const LayerEffects effects = enabledLayerEffects(item);
    for (const auto &[effect, name] : layerEffectNames) {
        if (!effects.testFlag(effect))
            continue;
        // Normal colour overlays are native on shape layers (the solid fill
        // and stroke colours, withColorOverlay()) and, at full opacity, on
        // image layers (an <Image> tintColor)
        if (effect == LayerEffect::ColorOverlay
            && ((item->type() == QPsdAbstractLayerItem::Shape && nativeColorOverlay(item))
                || imageTintColor(item).isValid()))
            continue;
        // The gradient overlay of a shape layer gives its fill colour
        // (outputShape() reports it)
        if (effect == LayerEffect::GradientOverlay
            && item->type() == QPsdAbstractLayerItem::Shape && item->gradient())
            continue;
        // A one-colour stroke effect of an image layer is a View border
        if (effect == LayerEffect::Stroke && nativeImageBorder(item))
            continue;
        reportOmitted(item, QString::fromLatin1(name));
    }

    // Text a React Native <Text> draws differently from Photoshop
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(item);
    if (!text)
        return;
    for (const QString &attribute : reactNativeTextOmissions(text))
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

            // Copy position styles to touchable
            for (const auto &style : element.styles) {
                if (style.name == "position"_L1 || style.name == "left"_L1 ||
                    style.name == "top"_L1 || style.name == "width"_L1 ||
                    style.name == "height"_L1 || style.name == "opacity"_L1 ||
                    style.name == "display"_L1) {
                    touchable.styles.append(style);
                }
            }

            // Remove position styles from inner element
            QList<StyleProperty> innerStyles;
            for (const auto &style : element.styles) {
                if (style.name != "position"_L1 && style.name != "left"_L1 &&
                    style.name != "top"_L1 && style.name != "opacity"_L1 &&
                    style.name != "display"_L1) {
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
                    case QPsdAbstractLayerItem::Image:
                    case QPsdAbstractLayerItem::Shape: {
                        // The layer marked as the button's imageSource is
                        // an image by export hint, whatever its type
                        Element imageElem;
                        outputImage(mergedIndex, &imageElem, imports);
                        if (!imageElem.type.isEmpty())
                            element.children.append(imageElem);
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
        component.styles.removeIf([](const StyleProperty &style) {
            return style.name == "opacity"_L1 || style.name == "display"_L1;
        });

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
            static const QStringList svgTypes = {
                u"Path"_s, u"Rect"_s, u"Circle"_s, u"Defs"_s, u"ClipPath"_s, u"Mask"_s,
                u"LinearGradient"_s, u"RadialGradient"_s, u"Stop"_s, u"Pattern"_s, u"SvgImage"_s,
                u"Filter"_s, u"FeGaussianBlur"_s,
                u"G"_s,
            };
            // react-native-svg's Image would clash with React Native's
            const QString import = elem->type == "SvgImage"_L1 ? u"Image as SvgImage"_s : elem->type;
            if (svgTypes.contains(elem->type) && !svgNamedImports.contains(import))
                svgNamedImports.append(import);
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
                   || elem->type == "G"_L1) {
            // SVG definitions and their content (svgDefs()): string props
            // as attribute strings, numbers and href as expressions
            result += indentStr + "<" + elem->type;
            for (const auto name : svgPropOrder()) {
                if (!elem->props.contains(name))
                    continue;
                const QVariant value = elem->props.value(name);
                if (name != "href"_L1 && name != "style"_L1 && value.typeId() == QMetaType::QString)
                    result += u" %1=\"%2\""_s.arg(name, value.toString());
                else
                    result += u" %1={%2}"_s.arg(name, value.toString());
            }
            if (elem->children.isEmpty()) {
                result += " />\n";
            } else {
                result += ">\n";
                for (auto &child : elem->children)
                    result += renderElement(&child, indent + 1);
                result += indentStr + "</" + elem->type + ">\n";
            }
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
    // The screen clips to the document and is the backdrop layers blend with
    root.styles.append({"overflow"_L1, "'hidden'"_L1});
    root.styles.append({"isolation"_L1, "'isolate'"_L1});

    for (int i = model->rowCount(QModelIndex {}) - 1; i >= 0; i--) {
        QModelIndex childIndex = model->index(i, 0, QModelIndex {});
        if (!traverseTree(childIndex, &root, &imports, &exports, std::nullopt))
            return false;
    }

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
