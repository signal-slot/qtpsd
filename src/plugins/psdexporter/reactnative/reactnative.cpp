// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdexporterplugin.h>
#include <QtPsdExporter/qpsdimagestore.h>
#include <QtPsdExporter/qpsdlayerbake.h>

#include <QtCore/QCborMap>
#include <QtCore/QDir>
#include <QtCore/QQueue>

#include <algorithm>
#include <cmath>
#include <optional>

#include <QtGui/QBrush>
#include <QtGui/QFontMetricsF>
#include <QtGui/QPen>
#include <QtGui/QRawFont>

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
    QList<StyleProperty> textRunStyles(const QPsdTextLayerItem::Run &run) const;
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

namespace {

bool isEmojiCodePoint(char32_t c)
{
    return (c >= 0x1F000 && c <= 0x1FAFF) || (c >= 0x2600 && c <= 0x27BF);
}

// Why a text layer cannot be drawn by a React Native <Text> close to
// Photoshop (it then falls back to its region of the merged composite), or
// an empty string when it can. React Native has no warp, no vertical writing
// mode, no glyph scaling, no faux styles, no list markers and no colour emoji
// font fallback in a style; rotated and skewed text is left to the fallback
// as well.
QString reactNativeCannotExpressText(const QPsdTextLayerItem *text)
{
    if (text->isWarped())
        return u"warped text"_s;
    if (text->orientation() == Qt::Vertical)
        return u"vertical text"_s;
    const QTransform t = text->transform();
    if (qAbs(t.m12()) > 0.001 || qAbs(t.m21()) > 0.001
        || qAbs(t.m11() - 1.0) > 0.001 || qAbs(t.m22() - 1.0) > 0.001)
        return u"transformed text"_s;
    const auto runs = text->runs();
    if (runs.isEmpty())
        return {};
    const qreal shift = runs.first().baselineShift;
    for (const auto &run : runs) {
        if (run.fauxBold)
            return u"faux bold"_s;
        // Photoshop slants the regular face; React Native picks the
        // family's italic face, whose glyphs differ
        if (run.fauxItalic)
            return u"faux italic"_s;
        if (qAbs(run.horizontalScale - 1.0) > 0.001 || qAbs(run.verticalScale - 1.0) > 0.001)
            return u"scaled glyphs"_s;
        if (qAbs(run.baselineShift - shift) > 0.001)
            return u"mixed baseline shift"_s;
        if (run.listLevel >= 0)
            return u"list item"_s;
        for (const char32_t c : run.text.toUcs4()) {
            if (isEmojiCodePoint(c))
                return u"emoji"_s;
        }
    }
    return {};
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
    // Baseline shift (positive = up); mixed shifts go to the raster fallback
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

// The layer's colour overlay when it has exactly one that is enabled
// (QPsdLayerBake::layerEffects() decides that, masterFXSwitch included). The
// item keeps it as the last QPsdSofiEffect of effects(): the lfx2 one
// replaces the legacy lrFX copy. Several overlays (lmfx) are not read here.
std::optional<QPsdSofiEffect> singleColorOverlay(const QPsdAbstractLayerItem *item)
{
    if (!item || item->record().additionalLayerInformation().contains("lmfx")
        || !QPsdLayerBake::layerEffects(item).testFlag(QPsdLayerBake::Capabilities::ColorOverlay))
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

// The average of a brush's colours: its gradient stops or its texture
QColor averageColor(const QBrush &brush)
{
    if (const QGradient *g = brush.gradient()) {
        const auto stops = g->stops();
        if (stops.isEmpty())
            return {};
        // Each stop weighted by the span of the ramp it is nearest to
        qreal r = 0, gr = 0, b = 0, a = 0, total = 0;
        for (qsizetype i = 0; i < stops.size(); ++i) {
            const qreal from = i == 0 ? 0 : (stops.at(i - 1).first + stops.at(i).first) / 2;
            const qreal to = i == stops.size() - 1 ? 1 : (stops.at(i).first + stops.at(i + 1).first) / 2;
            const qreal w = std::max(to - from, 0.0) + 1e-6;
            const QColor &c = stops.at(i).second;
            r += c.redF() * w; gr += c.greenF() * w; b += c.blueF() * w; a += c.alphaF() * w;
            total += w;
        }
        return QColor::fromRgbF(r / total, gr / total, b / total, a / total);
    }
    if (brush.style() == Qt::TexturePattern) {
        const QImage image = brush.textureImage().convertToFormat(QImage::Format_ARGB32);
        if (image.isNull())
            return {};
        double r = 0, g = 0, b = 0, a = 0;
        for (int y = 0; y < image.height(); ++y) {
            const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                const qreal pa = qAlpha(line[x]) / 255.0;
                r += qRed(line[x]) * pa; g += qGreen(line[x]) * pa; b += qBlue(line[x]) * pa; a += pa;
            }
        }
        if (a <= 0)
            return {};
        return QColor::fromRgbF(r / a / 255.0, g / a / 255.0, b / a / 255.0,
                                a / (qreal(image.width()) * image.height()));
    }
    return brush.color();
}

void reportOmission(const QPsdAbstractLayerItem *item, const QString &what)
{
    qWarning().noquote() << u"reactnative exporter: layer '%1': %2"_s.arg(item->name(), what);
}

} // namespace

bool QPsdExporterReactNativePlugin::outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports) const
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    const auto path = shape->pathInfo();

    // The stroke React Native draws: one colour (a View border, an SVG
    // stroke). A gradient or texture stroke is drawn in its average colour
    // and a pattern stroke is left out; both are reported. The fill and the
    // shape stay native either way.
    const QPen pen = shape->pen();
    bool hasStroke = pen.style() != Qt::NoPen;
    QColor strokeColor = pen.color();
    if (hasStroke && !shape->strokePatternId().isEmpty()) {
        reportOmission(shape, u"pattern stroke unsupported, stroke omitted"_s);
        hasStroke = false;
    } else if (hasStroke && (pen.brush().gradient() || pen.brush().style() == Qt::TexturePattern)) {
        strokeColor = averageColor(pen.brush());
        reportOmission(shape, u"gradient stroke unsupported, drawn in its average colour"_s);
        if (!strokeColor.isValid())
            hasStroke = false;
    }
    strokeColor = withColorOverlay(shape, strokeColor);
    const auto fillColor = [&](const QColor &c) { return withColorOverlay(shape, c); };

    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::None: {
        element->type = "View"_L1;
        if (!outputBase(shapeIndex, element))
            return false;

        // Background color
        const QGradient *g = effectiveGradient(shape);
        if (g) {
            if (!g->stops().isEmpty()) {
                element->styles.append({"backgroundColor"_L1, colorValue(fillColor(g->stops().first().second))});
            }
        } else {
            if (shape->brush() != Qt::NoBrush) {
                element->styles.append({"backgroundColor"_L1, colorValue(fillColor(shape->brush().color()))});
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
                element->styles.append({"backgroundColor"_L1, colorValue(fillColor(g->stops().first().second))});
            }
        } else {
            if (shape->brush() != Qt::NoBrush) {
                element->styles.append({"backgroundColor"_L1, colorValue(fillColor(shape->brush().color()))});
            }
        }

        // Border
        if (hasStroke) {
            element->styles.append({"borderWidth"_L1, qRound(strokeWidth * unitScale * 100) / 100.0});
            element->styles.append({"borderColor"_L1, colorValue(strokeColor)});
            if (pen.style() == Qt::CustomDashLine && !pen.dashPattern().isEmpty()) {
                // A View border has only React Native's own dash pattern
                reportOmission(shape, u"dash pattern unsupported on a rectangle border, drawn solid"_s);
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

        // Get bounding rect for SVG viewBox
        const QRectF bounds = path.path.boundingRect();
        element->props.insert("width"_L1, qRound(bounds.width() * horizontalScale));
        element->props.insert("height"_L1, qRound(bounds.height() * verticalScale));

        Element pathElement;
        pathElement.type = "Path"_L1;
        pathElement.props.insert("d"_L1, outputPathData(path.path));

        // Fill color
        bool opaqueFill = false;
        const QGradient *g = effectiveGradient(shape);
        if (g) {
            if (!g->stops().isEmpty()) {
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

        if (!hasStroke) {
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
            // Ids are document-wide in the rendered DOM: use the layer id
            Element defs;
            defs.type = "Defs"_L1;
            Element clip;
            Element shapeRef;
            shapeRef.type = "Path"_L1;
            shapeRef.props.insert("d"_L1, pathElement.props.value("d"_L1));
            if (alignment == QPsdShapeLayerItem::StrokeInside) {
                clip.type = "ClipPath"_L1;
                clip.props.insert("id"_L1, u"strokeClip%1"_s.arg(shape->id()));
                clip.children.append(shapeRef);
                strokeElement.props.insert("clipPath"_L1, u"url(#strokeClip%1)"_s.arg(shape->id()));
            } else {
                clip.type = "Mask"_L1;
                clip.props.insert("id"_L1, u"strokeMask%1"_s.arg(shape->id()));
                // The default mask region (the path bounds plus 10%) would
                // cut a wide stroke: cover the whole Svg
                clip.props.insert("maskUnits"_L1, "userSpaceOnUse"_L1);
                clip.props.insert("width"_L1, element->props.value("width"_L1));
                clip.props.insert("height"_L1, element->props.value("height"_L1));
                Element all;
                all.type = "Rect"_L1;
                all.props.insert("width"_L1, element->props.value("width"_L1));
                all.props.insert("height"_L1, element->props.value("height"_L1));
                all.props.insert("fill"_L1, "white"_L1);
                shapeRef.props.insert("fill"_L1, "black"_L1);
                clip.children.append(all);
                clip.children.append(shapeRef);
                strokeElement.props.insert("mask"_L1, u"url(#strokeMask%1)"_s.arg(shape->id()));
            }
            defs.children.append(clip);
            element->children.append(defs);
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

    // A colour overlay needsRasterFallback() left native
    const QColor tint = imageTintColor(image);
    if (tint.isValid())
        element->styles.append({"tintColor"_L1, colorValue(tint)});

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
    auto ret = QPsdLayerBake::decide(model(), index, reactNativeBakeCapabilities());
    if (ret.bake) {
        // Normal colour overlays are native on shape layers (they only
        // change the solid fill and stroke colours, withColorOverlay()) and,
        // at full opacity, on image layers (an <Image> tintColor paints
        // every pixel in the colour and keeps its alpha)
        const auto *item = model()->layerItem(index);
        if (item && (item->type() == QPsdAbstractLayerItem::Shape || imageTintColor(item).isValid())
            && ret.effects.testFlag(QPsdLayerBake::Capabilities::ColorOverlay)
            && nativeColorOverlay(item)) {
            auto caps = reactNativeBakeCapabilities();
            caps.effects |= QPsdLayerBake::Capabilities::ColorOverlay;
            return QPsdLayerBake::decide(model(), index, caps);
        }
        return ret;
    }
    // Text a React Native <Text> cannot draw like Photoshop (see
    // reactNativeCannotExpressText), when the layer is shown at all
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(index));
    if (!text || model()->layerHint(index).type == QPsdExporterTreeItemModel::ExportHint::Merged)
        return ret;
    for (QModelIndex i = index; i.isValid(); i = i.parent()) {
        const auto hint = model()->layerHint(i);
        const auto *item = model()->layerItem(i);
        if (hint.type == QPsdExporterTreeItemModel::ExportHint::Skip || !hint.visible || !item || !item->isVisible())
            return ret;
    }
    const QString why = reactNativeCannotExpressText(text);
    if (!why.isEmpty()) {
        ret.bake = true;
        ret.why = why;
    }
    return ret;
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
            static const QStringList svgTypes = { u"Path"_s, u"Rect"_s, u"Circle"_s, u"Defs"_s, u"ClipPath"_s, u"Mask"_s };
            if (svgTypes.contains(elem->type) && !svgNamedImports.contains(elem->type))
                svgNamedImports.append(elem->type);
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
            for (const auto name : { "strokeLinecap"_L1, "strokeLinejoin"_L1, "strokeDasharray"_L1, "clipPath"_L1, "mask"_L1 }) {
                if (elem->props.contains(name))
                    result += indentStr + u"  %1=\"%2\"\n"_s.arg(name, elem->props.value(name).toString());
            }
            result += indentStr + "/>\n";
        } else if (elem->type == "Defs"_L1 || elem->type == "ClipPath"_L1 || elem->type == "Mask"_L1
                   || elem->type == "Rect"_L1) {
            // SVG definitions (the clip and the mask of an aligned stroke)
            result += indentStr + "<" + elem->type;
            for (const auto name : { "id"_L1, "maskUnits"_L1, "fill"_L1 }) {
                if (elem->props.contains(name))
                    result += u" %1=\"%2\""_s.arg(name, elem->props.value(name).toString());
            }
            for (const auto name : { "width"_L1, "height"_L1 }) {
                if (elem->props.contains(name))
                    result += u" %1={%2}"_s.arg(name, elem->props.value(name).toString());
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
