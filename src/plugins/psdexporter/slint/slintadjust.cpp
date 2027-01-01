// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtCore/QRegularExpression>
#include <QtCore/QtMath>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdExporter/qpsdunsupportednames.h>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/qpsdadjustments.h>
#include <QtPsdGui/qpsdcolorlookup.h>

#include <algorithm>
#include <cmath>

QT_BEGIN_NAMESPACE

// ---- Adjustment layers --------------------------------------------------------
// Slint has no adjustment layers. Where every layer an adjustment covers is
// written in known colours (solid fills, gradients, texts, images of one
// colour), the covered elements are written in the adjusted colours instead,
// which gives the same picture. An adjustment through a rectangular mask over
// one colour is a Rectangle in the adjusted colour. Only colours are computed:
// no layer's pixels are adjusted or saved. Otherwise nothing is drawn for the
// adjustment and it is reported.
//
// With T the adjustment and an edge or a translucent layer that mixes two
// colours, T(mix) is mix(T) only where T is a straight line: other adjustments
// need opaque layers (their anti-aliased edges may be off by a shade).

namespace SlintExport {

// How the colours of an adjustment kind are known
enum class SlintAdjustModel {
    None,          // not drawn: Grain, and kinds without a verified formula
    Exact,         // compared with Photoshop: not reported
    Approximate,   // drawn, but fitted to a single sample: reported
    Neighbourhood, // Clarity and Dehaze, not a function of one colour: reported
};

// A visible layer that an adjustment covers
struct SlintAdjustLeaf {
    QModelIndex index;
    SlintSource source = SlintSource::Flat;
    bool translucent = false; // more than its edges lets through what lies beneath
    QList<QRgb> colors;       // flat colours or gradient stops
};

// The weight mask of an adjustment
struct SlintAdjustWeight {
    bool full = true;  // everywhere
    bool none = true;  // nowhere
    bool box = true;   // full in bounds, none around it
    QRect bounds;
};

static SlintAdjustWeight slintAdjustWeight(const QImage &mask)
{
    SlintAdjustWeight ret;
    if (mask.isNull()) {
        ret.none = false;
        return ret;
    }
    qsizetype filled = 0;
    int left = mask.width(), right = -1, top = -1, bottom = -1;
    for (int y = 0; y < mask.height(); ++y) {
        const uchar *line = mask.constScanLine(y);
        for (int x = 0; x < mask.width(); ++x) {
            ret.full = ret.full && line[x] == 255;
            if (line[x] == 0)
                continue;
            ret.none = false;
            ret.box = ret.box && line[x] == 255;
            ++filled;
            left = qMin(left, x);
            right = qMax(right, x);
            top = top < 0 ? y : top;
            bottom = y;
        }
    }
    if (!ret.none)
        ret.bounds = QRect(QPoint(left, top), QPoint(right, bottom));
    ret.box = ret.box && filled == qsizetype(ret.bounds.width()) * ret.bounds.height();
    return ret;
}

// Whether an image has translucent pixels other than an anti-aliased edge,
// which has opaque or transparent pixels next to it
static bool slintAdjustIsSoftImage(const QImage &source)
{
    const QImage image = source.convertToFormat(QImage::Format_ARGB32);
    const QRect area = image.rect();
    const auto alpha = [&](int x, int y) { return qAlpha(reinterpret_cast<const QRgb *>(image.constScanLine(y))[x]); };
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (const int a = alpha(x, y); a == 0 || a == 255)
                continue;
            bool edge = false;
            for (int ny = y - 1; !edge && ny <= y + 1; ++ny) {
                for (int nx = x - 1; !edge && nx <= x + 1; ++nx) {
                    const int a = area.contains(nx, ny) ? alpha(nx, ny) : 0;
                    edge = a == 0 || a == 255;
                }
            }
            if (!edge)
                return true;
        }
    }
    return false;
}

using SlintAdjustChannel = int (*)(QRgb);
static constexpr SlintAdjustChannel slintAdjustChannels[] = { &qRed, &qGreen, &qBlue };
using SlintAdjustNames = std::initializer_list<const char *>;

// The parameters of an adjustment: a map, or a descriptor
static QVariantMap slintAdjustData(const QVariant &value)
{
    if (!value.canConvert<QPsdDescriptor>())
        return value.toMap();
    QVariantMap ret;
    const auto hash = value.value<QPsdDescriptor>().data();
    for (auto it = hash.cbegin(); it != hash.cend(); ++it)
        ret.insert(QString::fromLatin1(it.key()), it.value());
    return ret;
}

// Whether every key is stored with the given value
static bool slintAdjustAllEqual(const QVariantMap &map, SlintAdjustNames keys, double value)
{
    return std::all_of(keys.begin(), keys.end(), [&](const char *key) {
        const QVariant v = map.value(QLatin1StringView(key));
        return v.isValid() && v.toDouble() == value;
    });
}

// The same in each of the maps with the given names
static bool slintAdjustAllEqual(const QVariantMap &data, SlintAdjustNames maps, SlintAdjustNames keys, double value)
{
    return std::all_of(maps.begin(), maps.end(), [&](const char *name) {
        return slintAdjustAllEqual(data.value(QLatin1StringView(name)).toMap(), keys, value);
    });
}

// The parameters of a Brightness/Contrast that is not in legacy mode, else empty
static QVariantMap slintAdjustModernBrightness(const QHash<QByteArray, QVariant> &info)
{
    const QVariantMap data = slintAdjustData(info.value("CgEd"));
    return data.contains("Brgh"_L1) && !data.value("useLegacy"_L1).toBool() ? data : QVariantMap();
}

static bool slintAdjustCurveIsIdentity(const QVariantList &points)
{
    const QList<quint8> lut = QtPsdGui::curveLut(points);
    for (int i = 0; i < lut.size(); ++i) {
        if (lut.at(i) != i)
            return false;
    }
    return true;
}

// Whether the parameters leave every colour as it is. Missing values are not
// taken for neutral ones, but for Clarity and Dehaze, stored only when set.
static bool slintAdjustmentIsNeutral(const QPsdAdjustmentLayerItem *item, bool threeChannels)
{
    const QByteArray key = item->adjustmentKey();
    const auto info = item->record().additionalLayerInformation();
    if (key == "clrL") {
        return QtPsdGui::ColorLookup::fromLayerInformation(info.value(key)).status()
            == QtPsdGui::ColorLookup::Status::NoTable;
    }
    const QVariantMap data = slintAdjustData(info.value(key));
    if (key == "clrd")
        return data.value("clarity"_L1).toDouble() == 0 && data.value("dehaze"_L1).toDouble() == 0;
    if (key == "brit") {
        const QVariantMap modern = slintAdjustModernBrightness(info);
        return modern.isEmpty() ? slintAdjustAllEqual(data, { "brightness", "contrast" }, 0)
                                : slintAdjustAllEqual(modern, { "Brgh", "Cntr" }, 0);
    }
    if (key == "levl") {
        // The levels of a fourth channel are not read
        const SlintAdjustNames channels = { "rgb", "red", "green", "blue" };
        return threeChannels && slintAdjustAllEqual(data, channels, { "shadowInput", "shadowOutput" }, 0)
            && slintAdjustAllEqual(data, channels, { "highlightInput", "highlightOutput" }, 255)
            && slintAdjustAllEqual(data, channels, { "midtoneInput" }, 100);
    }
    if (key == "curv") {
        if (data.isEmpty())
            return false;
        QVariantList curves = data.value("curves"_L1).toList();
        for (const char *name : { "rgb", "red", "green", "blue" })
            curves.append(data.value(QLatin1StringView(name)));
        for (const QVariant &extra : data.value("extraCurves"_L1).toList())
            curves.append(extra.toMap().value("points"_L1));
        return std::all_of(curves.cbegin(), curves.cend(), [](const QVariant &points) {
            return slintAdjustCurveIsIdentity(points.toList());
        });
    }
    if (key == "expA")
        return slintAdjustAllEqual(data, { "exposure", "offset" }, 0) && slintAdjustAllEqual(data, { "gamma" }, 1);
    if (key == "vibA")
        return slintAdjustAllEqual(data, { "vibrance", "Strt" }, 0);
    if (key == "phfl")
        return slintAdjustAllEqual(data, { "density" }, 0);
    if (key == "hue2") {
        // The high byte of the first value is the Colorize switch
        const QVariant first = data.value("master"_L1).toMap().value("a"_L1);
        return first.isValid() && (first.toInt() & 0xff00) == 0
            && slintAdjustAllEqual(data, { "master", "reds", "yellows", "greens", "cyans", "blues", "magentas" },
                             { "hue", "saturation", "lightness" }, 0);
    }
    if (key == "blnc")
        return slintAdjustAllEqual(data, { "shadows", "midtones", "highlights" }, { "cyanRed", "magentaGreen", "yellowBlue" }, 0);
    if (key == "selc") {
        return slintAdjustAllEqual(data, { "reds", "yellows", "greens", "cyans", "blues", "magentas", "whites", "neutrals", "blacks" },
                             { "c", "m", "y", "k" }, 0);
    }
    if (key == "mixr") {
        // Every channel is all of itself. What a fourth channel adds is not read
        return threeChannels && data.contains("monochrome"_L1) && !data.value("monochrome"_L1).toBool()
            && slintAdjustAllEqual(data, { "red" }, { "red" }, 100)
            && slintAdjustAllEqual(data, { "green" }, { "green" }, 100)
            && slintAdjustAllEqual(data, { "blue" }, { "blue" }, 100)
            && slintAdjustAllEqual(data, { "red" }, { "green", "blue", "constant" }, 0)
            && slintAdjustAllEqual(data, { "green" }, { "red", "blue", "constant" }, 0)
            && slintAdjustAllEqual(data, { "blue" }, { "red", "green", "constant" }, 0);
    }
    if (key == "grnA") // no grain, whatever its size
        return slintAdjustAllEqual(data, { "grainAmount" }, 0);
    return false; // the other kinds have no neutral setting
}

// The channel mixer mixes nothing: every channel is a line of itself
static bool slintAdjustMixerIsDiagonal(const QVariantMap &data)
{
    const char *const names[] = { "red", "green", "blue" };
    if (data.value("monochrome"_L1).toBool())
        return false;
    for (const char *output : names) {
        const QVariantMap mix = data.value(QLatin1StringView(output)).toMap();
        for (const char *input : names) {
            if (!mix.contains(QLatin1StringView(input)))
                return false;
            if (output != input && mix.value(QLatin1StringView(input)).toDouble() != 0)
                return false;
        }
    }
    return true;
}

static SlintAdjustModel slintAdjustModel(const QPsdAdjustmentLayerItem *item)
{
    using Model = SlintAdjustModel;
    const QByteArray key = item->adjustmentKey();
    const auto info = item->record().additionalLayerInformation();
    const QVariantMap data = slintAdjustData(info.value(key));
    if (key == "nvrt" || key == "post" || key == "thrs")
        return Model::Exact;
    if (key == "levl" || key == "expA")
        return data.isEmpty() ? Model::None : Model::Exact;
    if (key == "curv") // a block with a list of curves is not read by channel
        return data.isEmpty() || !data.value("curves"_L1).toList().isEmpty() ? Model::None : Model::Exact;
    if (key == "grdm") {
        // Noise gradients and translucent maps have no table of colours
        const auto opacities = data.value("transparencyStops"_L1).toList();
        const bool translucent = std::any_of(opacities.cbegin(), opacities.cend(), [](const QVariant &stop) {
            return stop.toMap().value("opacity"_L1).toInt() != 255;
        });
        return data.value("colorStops"_L1).toList().size() < 2 || data.value("gradientMode"_L1).toInt() != 0 || translucent
            ? Model::None : Model::Exact;
    }
    if (key == "brit")
        return slintAdjustModernBrightness(info).isEmpty() ? Model::Exact : Model::Approximate;
    if (key == "mixr")
        return slintAdjustMixerIsDiagonal(data) ? Model::Exact : Model::None;
    if (key == "vibA")
        return Model::Approximate;
    if (key == "blwh")
        return data.value("useTint"_L1).toBool() ? Model::None : Model::Approximate;
    if (key == "phfl")
        return data.value("color"_L1).value<QColor>().isValid() ? Model::Approximate : Model::None;
    if (key == "clrd")
        return Model::Neighbourhood;
    return Model::None;
}

// The kinds that treat the three channels one by one
static bool slintAdjustsByChannel(const QByteArray &key)
{
    static const QByteArrayList keys = { "nvrt", "levl", "curv", "expA", "post", "brit", "mixr" };
    return keys.contains(key);
}

// The colours after the adjustment at its opacity, as opaque colours
QList<QRgb> slintAdjustColors(const QPsdAdjustmentLayerItem *adjustment, const QList<QRgb> &colors)
{
    if (colors.isEmpty())
        return colors;
    QImage row(int(colors.size()), 1, QImage::Format_ARGB32);
    for (int i = 0; i < row.width(); ++i)
        row.setPixel(i, 0, colors.at(i) | 0xff000000);
    if (adjustment->adjustmentKey() == "clrd") {
        // Clarity depends on the mean of the whole picture, which the colours
        // of a gradient do not tell: Dehaze only
        QPsdLayerRecord record = adjustment->record();
        auto info = record.additionalLayerInformation();
        auto descriptor = info.value("clrd").value<QPsdDescriptor>();
        auto data = descriptor.data();
        data.remove("clarity");
        descriptor.setData(data);
        info.insert("clrd", QVariant::fromValue(descriptor));
        record.setAdditionalLayerInformation(info);
        const QPsdAdjustmentLayerItem dehaze(record, "clrd");
        if (!QtPsdGui::applyAdjustmentToImage(row, &dehaze))
            return colors;
    } else if (!QtPsdGui::applyAdjustmentToImage(row, adjustment)) {
        return colors;
    }
    QList<QRgb> ret;
    ret.reserve(colors.size());
    for (int i = 0; i < row.width(); ++i)
        ret.append(row.pixel(i, 0) | 0xff000000);
    return ret;
}

// Whether every channel follows one straight line between the smallest and the
// largest of the colours, within the rounding to 8 bits
static bool slintAdjustIsLinear(const QPsdAdjustmentLayerItem *adjustment, const QList<QRgb> &colors)
{
    if (!slintAdjustsByChannel(adjustment->adjustmentKey()))
        return false;
    QList<QRgb> greys;
    for (int i = 0; i < 256; ++i)
        greys.append(qRgb(i, i, i));
    const QList<QRgb> table = slintAdjustColors(adjustment, greys);
    for (const auto channel : slintAdjustChannels) {
        int low = 255, high = 0;
        for (const QRgb color : colors) {
            low = qMin(low, channel(color));
            high = qMax(high, channel(color));
        }
        const int first = low <= high ? channel(table.at(low)) : 0;
        const int last = low <= high ? channel(table.at(high)) : 0;
        for (int i = low; i <= high; ++i) {
            const double line = high > low ? first + double(last - first) * (i - low) / (high - low) : first;
            if (std::abs(channel(table.at(i)) - line) > 1.0)
                return false;
        }
    }
    return true;
}

// ---- Gradients ----------------------------------------------------------------

struct SlintAdjustStop {
    double position = 0;
    QRgb color = 0;
};

static QRgb slintAdjustMix(QRgb a, QRgb b, double t)
{
    const auto mix = [t](int x, int y) { return qRound(x + (y - x) * t); };
    return qRgb(mix(qRed(a), qRed(b)), mix(qGreen(a), qGreen(b)), mix(qBlue(a), qBlue(b)));
}

// Keeps the samples between first and last that a straight line misses by more
// than one level (Ramer-Douglas-Peucker)
static void slintAdjustKeepStops(const QList<SlintAdjustStop> &samples, qsizetype first, qsizetype last, QList<SlintAdjustStop> *kept)
{
    constexpr double tolerance = 1.0;
    const SlintAdjustStop a = samples.at(first), b = samples.at(last);
    double largest = tolerance;
    qsizetype split = -1;
    for (qsizetype i = first + 1; i < last; ++i) {
        const SlintAdjustStop s = samples.at(i);
        const double t = (s.position - a.position) / (b.position - a.position);
        for (const auto channel : slintAdjustChannels) {
            const double line = channel(a.color) + (channel(b.color) - channel(a.color)) * t;
            const double off = std::abs(channel(s.color) - line);
            if (off > largest) {
                largest = off;
                split = i;
            }
        }
    }
    if (split < 0)
        return;
    slintAdjustKeepStops(samples, first, split, kept);
    kept->append(samples.at(split));
    slintAdjustKeepStops(samples, split, last, kept);
}

// The opaque stops with the adjusted colours, and more stops where the
// adjustment bends the line between two of them. A jump (Threshold, Posterize)
// becomes two stops next to each other.
static QList<SlintAdjustStop> slintAdjustStops(const QPsdAdjustmentLayerItem *adjustment, const QList<SlintAdjustStop> &stops)
{
    // Dehaze looks at the colours around, as far as a number of pixels fitted to
    // 200x200 documents: even steps over the whole gradient, one per pixel from
    // the centre to the corner of such a document
    const bool even = adjustment->adjustmentKey() == "clrd";
    const double length = stops.last().position - stops.first().position;
    constexpr int evenSteps = 142;
    QList<SlintAdjustStop> samples;
    QList<qsizetype> originals;
    for (qsizetype i = 0; i < stops.size(); ++i) {
        originals.append(samples.size());
        samples.append(stops.at(i));
        if (i + 1 == stops.size() || stops.at(i + 1).position <= stops.at(i).position)
            continue;
        const int steps = even ? qCeil(evenSteps * (stops.at(i + 1).position - stops.at(i).position) / length) : 1024;
        for (int step = 1; step < steps; ++step) {
            const double t = double(step) / steps;
            samples.append({ stops.at(i).position + (stops.at(i + 1).position - stops.at(i).position) * t,
                             slintAdjustMix(stops.at(i).color, stops.at(i + 1).color, t) });
        }
    }
    QList<QRgb> colors;
    for (const SlintAdjustStop &sample : std::as_const(samples))
        colors.append(sample.color);
    colors = slintAdjustColors(adjustment, colors);
    for (qsizetype i = 0; i < samples.size(); ++i)
        samples[i].color = colors.at(i);
    QList<SlintAdjustStop> ret;
    for (qsizetype i = 0; i < originals.size(); ++i) {
        ret.append(samples.at(originals.at(i)));
        if (i + 1 < originals.size() && originals.at(i + 1) - originals.at(i) > 1)
            slintAdjustKeepStops(samples, originals.at(i), originals.at(i + 1), &ret);
    }
    return ret;
}

// A brush or colour as written, with the adjusted colours; alphas stay
static QString slintAdjustBrush(const QPsdAdjustmentLayerItem *adjustment, const QString &value)
{
    // "#rrggbb 12.5%" or "#rrggbbaa 45deg"
    static const QRegularExpression stopRe(u"#([0-9a-f]{6})([0-9a-f]{2})? (-?[0-9.]+(?:e[-+]?[0-9]+)?)(%|deg)(?=[,)])"_s);
    QList<SlintAdjustStop> stops;
    bool opaque = true;
    qsizetype begin = -1, end = -1;
    QString unit;
    for (auto it = stopRe.globalMatch(value); it.hasNext();) {
        const auto match = it.next();
        if (begin < 0)
            begin = match.capturedStart();
        end = match.capturedEnd();
        opaque = opaque && match.capturedView(2).isEmpty();
        unit = match.captured(4);
        stops.append({ match.capturedView(3).toDouble(), match.capturedView(1).toUInt(nullptr, 16) });
    }
    if (opaque && stops.size() > 1 && stops.size() == value.count(u'#')) {
        QStringList written;
        for (const SlintAdjustStop &stop : slintAdjustStops(adjustment, stops))
            written.append(QColor(stop.color).name() + u' ' + slintPathNumber(stop.position) + unit);
        return value.first(begin) + written.join(", "_L1) + value.sliced(end);
    }
    QString ret = value;
    for (qsizetype at = ret.indexOf(u'#'); at >= 0; at = ret.indexOf(u'#', at + 7)) {
        const QRgb color = slintAdjustColors(adjustment, { ret.sliced(at + 1, 6).toUInt(nullptr, 16) }).first();
        ret.replace(at, 7, QColor(color).name());
    }
    return ret;
}

} // namespace SlintExport

using namespace SlintExport;

// Appends the visible layers drawn by the layer or group at index, bottom
// first. False when one of them cannot be written in adjusted colours.
bool QPsdExporterSlintPlugin::adjustLeaves(const QModelIndex &index, bool translucent, QList<SlintAdjustLeaf> *leaves) const
{
    using Hint = QPsdExporterTreeItemModel::ExportHint;
    const auto *item = model()->layerItem(index);
    if (!item)
        return false;
    const auto hint = model()->layerHint(index);
    if (hint.type == Hint::Skip || hint.type == Hint::Merged || isMergedSource(index))
        return true;
    // An exported property may show a hidden layer
    const bool changeable = slintIsChangeable(hint);
    if (!changeable && (!item->isVisible() || !hint.visible))
        return true;
    if (item->type() == QPsdAbstractLayerItem::Adjustment) {
        // Drawn as a Rectangle, else nothing of its own
        const SlintAdjustPlan plan = adjustPlans.value(index);
        if (plan.form == SlintAdjustPlan::Patch)
            leaves->append({ index, SlintSource::Flat, false, { plan.color } });
        return true;
    }
    if (hint.type != Hint::Embed || hint.properties.contains("color"_L1)
        || !slintIsPlainBlend(QPsdUnsupportedNames::effectiveBlendMode(item))
        || slintHasEffects(item) || slintHasSpecialBlending(item))
        return false;
    translucent = translucent || computeEffectiveOpacity(item).opacity < 1 || slintHasMask(item)
        || item->vectorMaskFeather() > 0 || item->vectorMaskDensity() < 255;

    if (item->type() == QPsdAbstractLayerItem::Folder) {
        if (slintDrawsMoreThanLayers(item))
            return false;
        for (int i = model()->rowCount(index) - 1; i >= 0; --i) {
            if (!adjustLeaves(model()->index(i, 0, index), translucent, leaves))
                return false;
        }
        return true;
    }
    if (!changeable && blendExtents(index).isEmpty())
        return true;

    SlintAdjustLeaf leaf;
    leaf.index = index;
    const QGradient *gradient = blendGradient(item);
    leaf.source = slintBlendSource(item, gradient, &leaf.colors);
    if (leaf.source != SlintSource::Flat && leaf.source != SlintSource::Gradient)
        return false;
    if (leaf.source == SlintSource::Gradient) {
        for (const auto &stop : gradient->stops())
            leaf.colors.append(stop.second.rgba());
    }
    leaf.translucent = translucent
        || std::any_of(leaf.colors.cbegin(), leaf.colors.cend(), [](QRgb color) { return qAlpha(color) < 255; })
        || (item->type() == QPsdAbstractLayerItem::Image && slintAdjustIsSoftImage(item->image()));
    // The colours the adjustments beneath leave
    for (const QModelIndex &lower : adjustedBy.value(index)) {
        const auto *adjustment = static_cast<const QPsdAdjustmentLayerItem *>(model()->layerItem(lower));
        if (leaf.source == SlintSource::Gradient) // bent lines: any colour
            leaf.colors = { qRgb(0, 0, 0), qRgb(255, 255, 255) };
        else
            leaf.colors = slintAdjustColors(adjustment, leaf.colors);
    }
    leaves->append(leaf);
    return true;
}

// The layers the adjustment at index changes, see adjustLeaves()
bool QPsdExporterSlintPlugin::adjustCovered(const QModelIndex &index, QList<SlintAdjustLeaf> *leaves) const
{
    if (slintIsClipped(model(), index)) {
        // Its clipping base and the layers clipped to the base beneath it
        QModelIndex layer = index;
        do {
            layer = layer.siblingAtRow(layer.row() + 1);
            if (!adjustLeaves(layer, false, leaves))
                return false;
        } while (slintIsClipped(model(), layer));
        return model()->layerItem(layer)->type() != QPsdAbstractLayerItem::Adjustment;
    }

    for (QModelIndex layer = index; ; layer = layer.parent()) {
        const QModelIndex parent = layer.parent();
        for (int row = layer.row() + 1; row < model()->rowCount(parent); ++row) {
            if (!adjustLeaves(model()->index(row, 0, parent), false, leaves))
                return false;
        }
        if (!parent.isValid()) // the page colour of a Figma document is no layer
            return !model()->canvasColor().isValid();
        const auto *folder = model()->layerItem(parent);
        if (slintDrawsMoreThanLayers(folder))
            return false;
        const auto mode = QPsdUnsupportedNames::effectiveBlendMode(folder);
        if (mode != QPsdBlend::PassThrough)
            return mode != QPsdBlend::Invalid; // the group is a picture of its own
        // Out of a pass-through group, which must not fade or cut the adjustment
        const auto hint = model()->layerHint(parent);
        if (hint.type != QPsdExporterTreeItemModel::ExportHint::Embed || slintIsChangeable(hint)
            || computeEffectiveOpacity(folder).opacity < 1 || slintHasMask(folder) || slintHasEffects(folder)
            || slintHasSpecialBlending(folder) || slintIsClipped(model(), parent))
            return false;
    }
}

// How the adjustment at index is drawn. The plans of the adjustments beneath it
// have to be known.
SlintAdjustPlan QPsdExporterSlintPlugin::planAdjustment(const QModelIndex &index, QList<SlintAdjustLeaf> *leaves) const
{
    using Hint = QPsdExporterTreeItemModel::ExportHint;
    const auto *item = static_cast<const QPsdAdjustmentLayerItem *>(model()->layerItem(index));
    const auto hint = model()->layerHint(index);
    const SlintAdjustPlan omitted;
    const SlintAdjustPlan nothing { SlintAdjustPlan::Nothing, true, 0, {} };
    if (slintIsChangeable(hint) || (hint.type != Hint::Embed && hint.type != Hint::Component))
        return omitted;
    if (item->opacity() <= 0)
        return nothing;
    for (QModelIndex i = index; i.isValid(); i = i.parent()) {
        const auto layerHint = model()->layerHint(i);
        if (slintIsChangeable(layerHint)) // may be shown
            break;
        if (!model()->layerItem(i)->isVisible() || !layerHint.visible)
            return nothing;
    }
    if (item->record().blendMode() != QPsdBlend::Normal || slintHasEffects(item) || slintHasSpecialBlending(item))
        return omitted;
    const auto colorMode = model()->guiLayerTreeItemModel()->colorMode();
    if (slintAdjustmentIsNeutral(item, colorMode == QPsdFileHeader::RGB || colorMode == QPsdFileHeader::Grayscale))
        return nothing;

    const SlintAdjustModel kind = slintAdjustModel(item);
    if (kind == SlintAdjustModel::None || colorMode != QPsdFileHeader::RGB || hint.type != Hint::Embed
        || item->fillOpacity() < 1 || item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None)
        return omitted;

    const SlintAdjustWeight weight = slintAdjustWeight(QtPsdGui::adjustmentWeightMask(item, nullptr, model()->size()));
    if (weight.none) // masked everywhere
        return nothing;
    if (!weight.full) {
        // A hard mask in the shape of a rectangle, over one colour
        if (!weight.box || slintIsClipped(model(), index) || kind == SlintAdjustModel::Neighbourhood)
            return omitted;
        // Compact exports place the layers of a group elsewhere
        if (makeCompact && index.parent().isValid())
            return omitted;
        const SlintBackdrop backdrop = blendBackdrop(index, weight.bounds);
        if (!backdrop.isColor())
            return omitted;
        return { SlintAdjustPlan::Patch, kind == SlintAdjustModel::Exact,
                 slintAdjustColors(item, { backdrop.color }).first(), weight.bounds };
    }

    if (!adjustCovered(index, leaves) || leaves->isEmpty())
        return omitted;
    if (kind == SlintAdjustModel::Neighbourhood) {
        // Dehaze brings the stops of a gradient closer to Photoshop's at every
        // amount there is a sample of (-30 to 100). What it does to a flat
        // colour depends on what lies around it, so flat colours stay, and so
        // does everything under Clarity alone.
        const QVariantMap data = slintAdjustData(item->record().additionalLayerInformation().value(item->adjustmentKey()));
        const bool allNative = std::all_of(leaves->cbegin(), leaves->cend(), [this](const SlintAdjustLeaf &leaf) {
            const auto *layer = model()->layerItem(leaf.index);
            // A picture hidden by the fills on top of it does not matter
            return !leaf.translucent && (layer->type() == QPsdAbstractLayerItem::Shape
                || (layer->type() == QPsdAbstractLayerItem::Image && leaf.source == SlintSource::Flat));
        });
        if (data.value("dehaze"_L1).toDouble() == 0 || !allNative)
            return omitted;
        leaves->removeIf([](const SlintAdjustLeaf &leaf) { return leaf.source != SlintSource::Gradient; });
        return leaves->isEmpty() ? omitted : SlintAdjustPlan { SlintAdjustPlan::Recolor, false, 0, {} };
    }
    if (std::any_of(leaves->cbegin(), leaves->cend(), [](const SlintAdjustLeaf &leaf) { return leaf.translucent; })) {
        QList<QRgb> colors;
        for (const SlintAdjustLeaf &leaf : std::as_const(*leaves))
            colors.append(leaf.colors);
        if (!slintAdjustIsLinear(item, colors))
            return omitted;
    }
    return { SlintAdjustPlan::Recolor, kind == SlintAdjustModel::Exact, 0, {} };
}

// Plans the adjustments among the children of parent, bottom first
void QPsdExporterSlintPlugin::planAdjustments(const QModelIndex &parent) const
{
    for (int i = model()->rowCount(parent) - 1; i >= 0; --i) {
        const QModelIndex index = model()->index(i, 0, parent);
        const auto *item = model()->layerItem(index);
        if (!item)
            continue;
        if (item->type() == QPsdAbstractLayerItem::Adjustment) {
            QList<SlintAdjustLeaf> leaves;
            const SlintAdjustPlan plan = planAdjustment(index, &leaves);
            if (plan.form == SlintAdjustPlan::Recolor) {
                for (const SlintAdjustLeaf &leaf : std::as_const(leaves))
                    adjustedBy[leaf.index].append(index);
            }
            adjustPlans.insert(index, plan);
        }
        planAdjustments(index);
    }
}

// Writes the adjusted colours into the element of the layer at index. The
// alpha of every colour stays.
void QPsdExporterSlintPlugin::applyAdjustments(const QModelIndex &index, Element *element) const
{
    for (const QModelIndex &above : adjustedBy.value(index)) {
        const auto *adjustment = static_cast<const QPsdAdjustmentLayerItem *>(model()->layerItem(above));
        const auto *item = model()->layerItem(index);
        if (item->type() == QPsdAbstractLayerItem::Image) {
            if (element->type != "Image"_L1)
                continue;
            QString color = element->properties.value("colorize"_L1).toString();
            const QRgb own = slintScanPixels(item->image(), item->image().rect()).color | 0xff000000;
            if (color.isEmpty())
                color = colorToSlint(QColor(own));
            element->properties.insert("colorize"_L1, slintAdjustBrush(adjustment, color));
            continue;
        }
        const auto recolor = [adjustment](const auto &self, Element *e) -> void {
            for (const auto &key : { "background"_L1, "fill"_L1, "border-color"_L1, "stroke"_L1, "color"_L1 }) {
                const auto it = e->properties.find(key);
                if (it != e->properties.end() && it->typeId() == QMetaType::QString)
                    *it = slintAdjustBrush(adjustment, it->toString());
            }
            for (Element &child : e->children)
                self(self, &child);
        };
        recolor(recolor, element);
    }
}

// The element of an adjustment through a rectangular mask, if it has one
void QPsdExporterSlintPlugin::outputAdjustment(const QModelIndex &index, Element *parent) const
{
    const SlintAdjustPlan plan = adjustPlans.value(index);
    if (plan.form != SlintAdjustPlan::Patch)
        return;
    QRect rect = plan.rect;
    if (index.parent().isValid())
        rect.translate(-model()->layerItem(index.parent())->rect().topLeft());
    Element patch;
    patch.type = "Rectangle"_L1;
    outputRect(rect, &patch);
    patch.properties.insert("background"_L1, colorToSlint(QColor(plan.color)));
    applyAdjustments(index, &patch);
    parent->children.append(patch);
}

QT_END_NAMESPACE
