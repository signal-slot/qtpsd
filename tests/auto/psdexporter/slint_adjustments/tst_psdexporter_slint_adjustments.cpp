// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyfixtures.h"
#include "renderdiff.h"
#include "slintcapture.h"

#include <QtTest/QtTest>
#include <QtCore/QBuffer>
#include <QtPsdCore/QPsdLayerMaskAdjustmentLayerData>
#include <QtPsdCore/QPsdSectionDividerSetting>

#include <functional>
#include <map>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;
namespace PD = PolicyFixtures::detail;

// Adjustment layers of the Slint exporter (slintadjust.cpp). Slint has none:
//   - a hidden or neutral adjustment changes nothing and is not reported,
//   - over layers written in known colours the elements are written in the
//     adjusted colours, through a rectangular mask a Rectangle is added,
//   - otherwise nothing is drawn and the adjustment is reported.
//
// zoo(): the psd-zoo files, scored against the Photoshop-merged Image Data.
// synthetic(): documents written here with the conditions met and unmet. They
// are no Photoshop files: a met condition is compared with the adjustment's
// arithmetic done per pixel below, which shows that the elements equal it.

namespace {

struct ZooRow {
    const char *file;
    double floor;
    int maxDiff;         // of a channel in flat areas; 255: only the score
    const char *reports; // of the export, "; " between them
};

#define CLARITY "Clarity and dehaze 1: adjustment layer Clarity and Dehaze"
#define GRAIN "Grain 1: adjustment layer Grain"
// Measured: 100.00 where the floor is 99.50, unless noted
const ZooRow zooRows[] = {
    // Hidden or neutral
    { "adjustment/clarity_dehaze.psd", 99.50, 2, "" },
    { "adjustment/color_balance.psd", 99.50, 2, "" },
    { "adjustment/color_lookup.psd", 99.50, 2, "" },
    { "adjustment/curves.psd", 99.50, 2, "" },
    { "adjustment/disabled.psd", 99.50, 2, "" },
    { "adjustment/grain_hidden.psd", 99.50, 2, "" },
    { "adjustment/hue_saturation.psd", 99.50, 2, "" },
    { "adjustment/levels.psd", 99.50, 2, "" },
    { "adjustment/selective_color.psd", 99.50, 2, "" },
    { "adjustment/selective_perchannel.psd", 99.50, 2, "" },
    // Drawn as in Photoshop
    { "adjustment/brightness_legacy.psd", 99.50, 2, "" },
    { "adjustment/clipped.psd", 99.50, 2, "" },
    { "adjustment/curves_perchannel.psd", 99.50, 2, "" },
    { "adjustment/exposure.psd", 99.50, 2, "" },
    { "adjustment/gradient_map.psd", 99.50, 2, "" },
    { "adjustment/gradient_map_custom.psd", 99.50, 2, "" },
    { "adjustment/gradient_map_perceptual.psd", 99.50, 3, "" },
    { "adjustment/invert.psd", 99.50, 2, "" },
    { "adjustment/levels_perchannel.psd", 99.50, 2, "" },
    { "adjustment/posterize.psd", 99.50, 2, "" },
    { "adjustment/threshold.psd", 99.50, 2, "" },
    { "adjustment/with_mask.psd", 99.50, 2, "" },
    { "psb/gradient_and_adjustment.psb", 99.50, 2, "" },
    // Drawn with a formula fitted to one sample
    { "adjustment/black_white.psd", 99.50, 2, "Black & White 1: adjustment layer Black & White" },
    { "adjustment/brightness.psd", 99.50, 2, "Brightness/Contrast 1: adjustment layer Brightness/Contrast" },
    { "adjustment/photo_filter.psd", 99.50, 5, "Photo Filter 1: adjustment layer Photo Filter" },
    { "adjustment/vibrance.psd", 99.50, 2, "Color and vibrance 1: adjustment layer Vibrance" },
    // The gradients are dehazed; the red disc on them and Clarity are not
    { "adjustment/clarity_dehaze_both.psd", 99.49, 255, CLARITY }, // 99.99
    { "adjustment/clarity_dehaze_max.psd", 95.44, 255, CLARITY }, // 95.94
    { "adjustment/dehaze_negative.psd", 99.50, 255, CLARITY },
    { "adjustment/dehaze_positive.psd", 99.48, 255, CLARITY }, // 99.98
    // Not drawn
    { "adjustment/clarity_clipped.psd", 99.50, 255, CLARITY },
    { "adjustment/clarity_negative.psd", 99.50, 255, CLARITY },
    { "adjustment/clarity_positive.psd", 99.50, 255, CLARITY },
    { "adjustment/grain.psd", 99.50, 255, GRAIN },
    { "adjustment/grain_blend_overlay.psd", 99.50, 255, GRAIN },
    { "adjustment/grain_clipped.psd", 99.48, 255, GRAIN }, // 99.98
    { "adjustment/grain_coarse.psd", 99.43, 255, GRAIN }, // 99.93
    { "adjustment/grain_fine.psd", 99.49, 255, GRAIN }, // 99.99
    { "adjustment/grain_max.psd", 99.11, 255, GRAIN }, // 99.61
    { "adjustment/grain_smooth_large.psd", 99.17, 255, GRAIN }, // 99.67
    // The Invert on top is drawn, the Grain beneath it is not
    { "adjustment/clarity_grain_stacked.psd", 99.46, 255, CLARITY "; " GRAIN }, // 99.96
    { "psb/clarity_and_grain.psb", 99.49, 255, CLARITY "; " GRAIN }, // 99.99
};

constexpr int maxDiff = 2; // of a channel, for the synthetic documents

using Rgb = std::array<double, 3>;
using Canvas = QList<Rgb>;
using Info = QHash<QByteArray, QVariant>;

// One layer of a synthetic document: its PSD records and how it paints
struct SynthLayer {
    QList<PD::Layer> records;
    std::function<void(Canvas &canvas)> paint; // onto the opaque canvas
};

const QRect canvasRect(0, 0, PF::CanvasWidth, PF::CanvasHeight);
const QRect inner(40, 50, 100, 90);
const QColor flatBlue = PF::PixelLayerColor; // 90 160 230
const QColor orange(255, 160, 0);
constexpr int hintedId = 900;

int nextId = 1;
QVariant newId() { return PD::layerId(quint32(nextId++)); }

void setPlane(PD::Layer *layer, QPsdChannelInfo::ChannelID id, const QByteArray &pixels)
{
    layer->channels.setChannelData(id, pixels);
    layer->channels.setChannelCompression(id, QPsdChannelImageData::RawData);
}

SynthLayer pixels(const char *name, const QRect &rect, const std::function<QColor(int, int)> &color, int opacity = 255)
{
    PD::Layer layer = PD::makeLayer(name, rect, Qt::black, { { "lyid", newId() } }, QPsdBlend::Normal, quint8(opacity));
    QByteArray planes[4];
    for (int y = rect.top(); y <= rect.bottom(); ++y) {
        for (int x = rect.left(); x <= rect.right(); ++x) {
            const QColor c = color(x, y);
            planes[0].append(char(c.alpha()));
            planes[1].append(char(c.red()));
            planes[2].append(char(c.green()));
            planes[3].append(char(c.blue()));
        }
    }
    setPlane(&layer, QPsdChannelInfo::TransparencyMask, planes[0]);
    setPlane(&layer, QPsdChannelInfo::Red, planes[1]);
    setPlane(&layer, QPsdChannelInfo::Green, planes[2]);
    setPlane(&layer, QPsdChannelInfo::Blue, planes[3]);
    return { { layer }, [=](Canvas &canvas) {
        for (int y = rect.top(); y <= rect.bottom(); ++y) {
            for (int x = rect.left(); x <= rect.right(); ++x) {
                const QColor c = color(x, y);
                const double a = c.alphaF() * opacity / 255.0;
                const double s[3] = { c.redF(), c.greenF(), c.blueF() };
                Rgb &d = canvas[y * PF::CanvasWidth + x];
                for (int i = 0; i < 3; ++i)
                    d[i] += a * (s[i] - d[i]);
            }
        }
    } };
}

SynthLayer flat(const char *name, const QRect &rect, const QColor &color, int opacity = 255)
{
    return pixels(name, rect, [color](int, int) { return color; }, opacity);
}

SynthLayer background() { return flat("Background", canvasRect, flatBlue); }

// Opaque, a different colour nearly everywhere
QColor photoColor(int x, int y) { return QColor(x * 255 / 199, y * 255 / 199, (x + y) / 2 * 255 / 199); }
SynthLayer photo(const QRect &rect = canvasRect) { return pixels("Photo", rect, photoColor); }

SynthLayer shapeLayer(const char *name, const QByteArray &key, const QVariant &fill)
{
    return { { PD::makeLayer(name, inner, QColor(), {
        { "lyid", newId() }, { key, fill }, { "vmsk", PD::rectangleVectorMask(inner) } }) }, {} };
}

// An angle gradient from black to white
SynthLayer gradientLayer() { return shapeLayer("Ramp", "GdFl", PD::gradientFill(PF::GradientKind::Angle)); }

SynthLayer textLayer(int id) // 20 60 220
{
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    return { { PD::makeLayer("Words", bounds.translated(origin).toAlignedRect(), QColor(), {
        { "lyid", PD::layerId(quint32(id)) }, { "TySh", PD::typeTool(u"Policy"_s, origin, bounds) } }) }, {} };
}

using Transform = std::function<double(double)>; // of one channel

SynthLayer adjustment(const char *name, const QByteArray &key, const QVariant &data, const Transform &transform = {},
                      int opacity = 255, QPsdBlend::Mode mode = QPsdBlend::Normal)
{
    return { { PD::makeLayer(name, QRect(), QColor(), { { "lyid", newId() }, { key, data } }, mode, quint8(opacity)) },
             [=](Canvas &canvas) {
        for (Rgb &pixel : canvas) {
            for (double &c : pixel)
                c += (transform(c) - c) * opacity / 255.0;
        }
    } };
}

SynthLayer invert(int opacity = 255, QPsdBlend::Mode mode = QPsdBlend::Normal)
{
    return adjustment("Invert", "nvrt", QByteArray(), [](double c) { return 1 - c; }, opacity, mode);
}

QVariantMap level(int shadowIn, int highlightIn, int shadowOut = 0, int highlightOut = 255, int midtone = 100)
{
    return { { u"shadowInput"_s, shadowIn }, { u"highlightInput"_s, highlightIn }, { u"shadowOutput"_s, shadowOut },
             { u"highlightOutput"_s, highlightOut }, { u"midtoneInput"_s, midtone } };
}

QVariantMap levelsData(const QVariantMap &rgb)
{
    return { { u"rgb"_s, rgb }, { u"red"_s, level(0, 255) }, { u"green"_s, level(0, 255) }, { u"blue"_s, level(0, 255) } };
}

SynthLayer levels(int shadowIn, int highlightIn, int shadowOut = 0, int highlightOut = 255)
{
    return adjustment("Levels", "levl", levelsData(level(shadowIn, highlightIn, shadowOut, highlightOut)), [=](double c) {
        const double t = qBound(0.0, (c * 255 - shadowIn) / (highlightIn - shadowIn), 1.0);
        return (shadowOut + (highlightOut - shadowOut) * t) / 255;
    });
}

QVariantMap brightnessData(int brightness)
{
    return { { u"brightness"_s, brightness }, { u"contrast"_s, 0 }, { u"meanValue"_s, 127 }, { u"labColorOnly"_s, false } };
}

SynthLayer brightness(int value)
{
    return adjustment("Brightness", "brit", brightnessData(value),
                      [=](double c) { return qBound(0.0, c + value / 255.0, 1.0); });
}

SynthLayer clippedTo(SynthLayer layer) // to the layer beneath, which covers the canvas or is `inner`
{
    layer.records[0].record.setClipping(QPsdLayerRecord::NonBase);
    return layer;
}

SynthLayer hidden(SynthLayer layer)
{
    layer.records[0].record.setFlags(0x0a);
    layer.paint = [](Canvas &) {};
    return layer;
}

SynthLayer withPaint(SynthLayer layer, const std::function<void(Canvas &)> &paint)
{
    layer.paint = paint;
    return layer;
}

// Paints only inside rect
SynthLayer inside(const SynthLayer &layer, const QRect &rect)
{
    return withPaint(layer, [=](Canvas &canvas) {
        Canvas painted = canvas;
        layer.paint(painted);
        for (int y = rect.top(); y <= rect.bottom(); ++y) {
            for (int x = rect.left(); x <= rect.right(); ++x)
                canvas[y * PF::CanvasWidth + x] = painted.at(y * PF::CanvasWidth + x);
        }
    });
}

// A layer mask of the given grey in rect, black around it
SynthLayer masked(SynthLayer layer, const QRect &rect, int grey = 255)
{
    QByteArray data = PD::u32(rect.top()) + PD::u32(rect.left()) + PD::u32(rect.top() + rect.height())
        + PD::u32(rect.left() + rect.width());
    data.append(char(0));         // default colour
    data.append(QByteArray(3, char(0))); // flags, padding
    QByteArray section = PD::u32(data.size()) + data;
    QBuffer buffer(&section);
    buffer.open(QIODevice::ReadOnly);
    PD::Layer &record = layer.records[0];
    record.record.setLayerMaskAdjustmentLayerData(QPsdLayerMaskAdjustmentLayerData(&buffer));
    const QByteArray plane(rect.width() * rect.height(), char(grey));
    setPlane(&record, QPsdChannelInfo::UserSuppliedLayerMask, plane);
    QList<QPsdChannelInfo> infos = record.record.channelInfo();
    QPsdChannelInfo info;
    info.setId(QPsdChannelInfo::UserSuppliedLayerMask);
    info.setLength(quint32(2 + plane.size()));
    infos.append(info);
    record.record.setChannelInfo(infos);
    return inside(layer, rect);
}

SynthLayer group(const char *name, QPsdBlend::Mode mode, const QList<SynthLayer> &children, int opacity = 255,
                 bool visible = true)
{
    const auto divider = [](QPsdSectionDividerSetting::Type type, QPsdBlend::Mode key) {
        QPsdSectionDividerSetting s;
        s.setType(type);
        s.setKey(key);
        return QVariant::fromValue(s);
    };
    SynthLayer ret;
    ret.records << PD::makeLayer("</Layer group>", QRect(), QColor(), {
        { "lyid", newId() },
        { "lsct", divider(QPsdSectionDividerSetting::BoundingSectionDivider, QPsdBlend::PassThrough) } });
    for (const auto &child : children)
        ret.records << child.records;
    ret.records << PD::makeLayer(name, QRect(), QColor(), {
        { "lyid", newId() },
        { "lsct", divider(QPsdSectionDividerSetting::OpenFolder, mode) } }, mode, quint8(opacity));
    if (!visible)
        ret.records.last().record.setFlags(0x0a);
    ret.paint = [=](Canvas &canvas) { // pass-through only
        for (const auto &child : children)
            child.paint(canvas);
    };
    return ret;
}

struct Case {
    QByteArray name;
    QList<SynthLayer> layers; // bottom first
    QStringList reports;
    QStringList contains;     // in MainWindow.slint
    QStringList lacks;
    bool compare = false;     // with the arithmetic
    QHash<int, QPsdExporterTreeItemModel::ExportHint> hints; // by layer id
};

QList<Case> cases()
{
    using B = QPsdBlend::Mode;
    QList<Case> ret;
    // Drawn as computed, and not reported
    const auto met = [&](const char *name, const QList<SynthLayer> &layers, const QStringList &contains) {
        ret.append({ name, layers, {}, contains, {}, true, {} });
    };
    // Not compared: gradients, texts, groups that are pictures of their own
    const auto drawn = [&](const char *name, const QList<SynthLayer> &layers, const QStringList &contains,
                           const QStringList &lacks = {}) { ret.append({ name, layers, {}, contains, lacks, false, {} }); };
    // Reported, and every layer keeps its own colours
    const auto unmet = [&](const char *name, const QList<SynthLayer> &layers, const char *report) {
        ret.append({ name, layers, { QString::fromLatin1(report) }, {}, { u"colorize"_s, u"Rectangle"_s }, false, {} });
    };
    const char *const invertReport = "Invert: adjustment layer Invert";
    const char *const levelsReport = "Levels: adjustment layer Levels";
    const SynthLayer patch = flat("Patch", inner, orange);
    const SynthLayer glass = flat("Glass", inner, orange, 128);
    const SynthLayer soft = pixels("Soft", inner, [](int x, int) { return QColor(255, 160, 0, (x - 40) * 255 / 99); });

    // ---- Opaque layers of one colour
    met("invert", { background(), patch, invert() }, { u"colorize: #a55f19;"_s, u"colorize: #005fff;"_s });
    met("invert at half opacity", { background(), patch, invert(64) }, {});
    met("levels that clip", { background(), patch, levels(100, 200) }, {});
    met("stacked", { background(), patch, invert(), brightness(100) }, { u"colorize: #64c3ff;"_s });
    met("a layer above", { background(), invert(), patch }, { u"colorize: #a55f19;"_s });
    ret.last().lacks = { u"#005fff"_s, u"#ffa000"_s };
    drawn("shape", { background(), shapeLayer("Shape", "SoCo", PD::var(PD::descriptor("null", { { "Clr ", PD::rgb(orange) } }))),
                     invert() }, { u"background: #005fff;"_s }, { u"#ffa000"_s });
    drawn("text", { background(), textLayer(hintedId), invert() }, { u"color: #ebc323;"_s }, { u"#143cdc"_s });

    // ---- Gradients: more stops where the adjustment is no straight line
    drawn("gradient inverted", { background(), gradientLayer(), invert() }, { u"@conic-gradient("_s, u"#ffffff 0deg"_s });
    drawn("gradient posterized", { background(), gradientLayer(), adjustment("Posterize", "post", QVariant::fromValue<quint16>(4)) },
          { u"@conic-gradient("_s, u"#555555"_s, u"#aaaaaa"_s });
    drawn("gradient thresholded", { background(), gradientLayer(), adjustment("Threshold", "thrs", QVariant::fromValue<quint16>(128)) },
          { u"@conic-gradient("_s }, { u"#808080"_s, u"#7f7f7f"_s });

    // ---- Translucent layers: only where the adjustment is a straight line
    met("invert translucent layers", { background(), glass, invert() }, {});
    met("invert a soft edge", { background(), soft, invert() }, {});
    met("straight levels, translucent layer", { background(), glass, levels(0, 255, 50, 200) }, {});
    met("straight levels, soft edge", { background(), soft, levels(0, 255, 200, 50) }, {});
    unmet("levels that clip, translucent layer", { background(), glass, levels(100, 200) }, levelsReport);
    unmet("levels that clip, soft edge", { background(), soft, levels(100, 200) }, levelsReport);

    // ---- Pictures of several colours
    unmet("photo", { photo(), invert() }, invertReport);
    unmet("photo beneath a patch", { photo(), patch, invert() }, invertReport);
    unmet("photo on a flat layer", { background(), photo(inner), invert() }, invertReport);

    // ---- Clipped to a base
    met("clipped", { photo(), patch, inside(clippedTo(invert()), inner) }, { u"colorize: #005fff;"_s });
    unmet("clipped to a photo", { background(), photo(inner), clippedTo(invert()) }, invertReport);

    // ---- Masks
    const QRect box(60, 70, 60, 40); // in inner
    met("mask", { background(), masked(invert(), box) }, { u"background: #a55f19;"_s });
    met("mask over a patch", { photo(), patch, masked(invert(), box) }, { u"background: #005fff;"_s });
    met("mask, then the whole", { background(), masked(invert(), box), brightness(-50) }, { u"background: #732d00;"_s });
    met("mask everywhere", { background(), masked(invert(), canvasRect) }, { u"colorize: #a55f19;"_s });
    met("mask nowhere", { background(), masked(invert(), box, 0) }, {});
    ret.last().layers.last().paint = [](Canvas &) {};
    ret.last().lacks = { u"Rectangle"_s, u"colorize"_s };
    unmet("grey mask", { background(), masked(invert(), box, 128) }, invertReport);
    unmet("mask over two colours", { background(), patch, masked(invert(), QRect(20, 70, 60, 40)) }, invertReport);

    // ---- Groups
    met("pass-through group", { background(), group("Through", B::PassThrough, { patch, invert() }) },
        { u"colorize: #a55f19;"_s, u"colorize: #005fff;"_s });
    met("group beneath", { background(), group("Through", B::PassThrough, { patch }), invert() },
        { u"colorize: #a55f19;"_s, u"colorize: #005fff;"_s });
    drawn("group of its own", { photo(), group("Own", B::Normal, { patch, invert() }) }, { u"colorize: #005fff;"_s });
    unmet("fading pass-through group", { background(), group("Through", B::PassThrough, { patch, invert() }, 128) }, invertReport);
    ret.last().lacks = { u"colorize"_s };

    // ---- What keeps an adjustment from being drawn
    unmet("own blend mode", { background(), invert(255, B::Multiply) }, invertReport);
    unmet("no layer beneath", { invert(), background() }, invertReport);
    SynthLayer multiplied = patch;
    multiplied.records[0].record.setBlendMode(B::Multiply);
    ret.append({ "blended layer beneath", { background(), multiplied, invert() }, { QString::fromLatin1(invertReport) },
                 { u"colorize: #5a6400;"_s }, { u"#a55f19"_s }, false, {} });
    SynthLayer framed = patch;
    framed.records[0].record.setAdditionalLayerInformation({ { "lyid", newId() },
        { "lfx2", PD::effects({ { "FrFX", PD::stroke(Qt::red, 4.0) } }) } });
    unmet("effect beneath", { background(), framed, invert() }, invertReport);
    ret.last().lacks = { u"colorize"_s };
    QPsdExporterTreeItemModel::ExportHint exported;
    exported.id = u"changeable"_s;
    exported.properties = { u"color"_s };
    ret.append({ "exported colour", { background(), textLayer(hintedId), invert() }, { QString::fromLatin1(invertReport) },
                 { u"#143cdc"_s }, { u"colorize"_s }, false, { { hintedId, exported } } });
    exported.properties = { u"text"_s };
    drawn("exported text", { background(), textLayer(hintedId), invert() }, { u"#ebc323"_s });
    ret.last().hints.insert(hintedId, exported);

    // ---- Hidden
    met("hidden", { background(), hidden(invert()) }, {});
    ret.last().lacks = { u"colorize"_s };
    drawn("in a hidden group", { background(), group("Hidden", B::PassThrough, { invert() }, 255, false) }, {}, { u"colorize"_s });

    // ---- Neutral parameters, and the same with one of them changed
    const auto neutral = [&](const char *name, const QByteArray &key, const QVariant &data) {
        drawn(name, { photo(), adjustment("Adjust", key, data) }, {}, { u"colorize"_s });
    };
    const auto changed = [&](const char *name, const QByteArray &key, const QVariant &data, const char *kind, bool overPhoto = false) {
        unmet(name, { overPhoto ? photo() : background(), adjustment("Adjust", key, data) }, "");
        ret.last().reports = { u"Adjust: adjustment layer "_s + QLatin1StringView(kind) };
    };
    const auto descriptor = [](const PD::Items &items) { return PD::var(PD::descriptor("null", items)); };
    neutral("neutral levels", "levl", levelsData(level(0, 255)));
    changed("levels gamma", "levl", levelsData(level(0, 255, 0, 255, 120)), "Levels", true);
    neutral("neutral brightness", "brit", brightnessData(0));
    changed("brightness", "brit", brightnessData(1), "Brightness/Contrast", true);
    const auto exposure = [](double stops, double gamma) {
        return QVariantMap { { u"exposure"_s, stops }, { u"offset"_s, 0.0 }, { u"gamma"_s, gamma } };
    };
    neutral("neutral exposure", "expA", exposure(0, 1));
    changed("exposure gamma", "expA", exposure(0, 1.5), "Exposure", true);
    const auto balance = [](int red) {
        const QVariantMap none { { u"cyanRed"_s, 0 }, { u"magentaGreen"_s, 0 }, { u"yellowBlue"_s, 0 } };
        QVariantMap shadows = none;
        shadows[u"cyanRed"_s] = red;
        return QVariantMap { { u"shadows"_s, shadows }, { u"midtones"_s, none }, { u"highlights"_s, none },
                             { u"preserveLuminosity"_s, true } };
    };
    neutral("neutral color balance", "blnc", balance(0));
    changed("color balance", "blnc", balance(10), "Color Balance");
    const auto hue = [](int saturation, int colorize) {
        QVariantMap data;
        for (const char *range : { "master", "reds", "yellows", "greens", "cyans", "blues", "magentas" }) {
            data.insert(QLatin1StringView(range), QVariantMap { { u"a"_s, 0 }, { u"b"_s, 0 }, { u"c"_s, 0 }, { u"d"_s, 0 },
                { u"hue"_s, 0 }, { u"saturation"_s, 0 }, { u"lightness"_s, 0 } });
        }
        auto reds = data.value(u"reds"_s).toMap();
        reds[u"saturation"_s] = saturation;
        data[u"reds"_s] = reds;
        auto master = data.value(u"master"_s).toMap();
        master[u"a"_s] = colorize << 8;
        data[u"master"_s] = master;
        return data;
    };
    neutral("neutral hue/saturation", "hue2", hue(0, 0));
    changed("hue/saturation of the reds", "hue2", hue(10, 0), "Hue/Saturation");
    changed("hue/saturation colorize", "hue2", hue(0, 1), "Hue/Saturation");
    const auto mixer = [](double red, double greenInRed, int blueConstant = 0) {
        const auto row = [](double r, double g, double b, int constant = 0) {
            return QVariantMap { { u"red"_s, r }, { u"green"_s, g }, { u"blue"_s, b }, { u"constant"_s, constant } };
        };
        return QVariantMap { { u"version"_s, 1 }, { u"monochrome"_s, false }, { u"red"_s, row(red, greenInRed, 0) },
                             { u"green"_s, row(0, 100, 0) }, { u"blue"_s, row(0, 0, 100, blueConstant) } };
    };
    neutral("neutral channel mixer", "mixr", mixer(100, 0));
    changed("channel mixer constant", "mixr", mixer(100, 0, 10), "Channel Mixer", true);
    changed("channel mixer percentage", "mixr", mixer(99, 0), "Channel Mixer", true);
    // The single mixer of a monochrome one: all of the red channel, as grey
    changed("monochrome channel mixer", "mixr", QVariantMap { { u"version"_s, 1 }, { u"monochrome"_s, true },
        { u"gray"_s, QVariantMap { { u"red"_s, 100 }, { u"green"_s, 0 }, { u"blue"_s, 0 }, { u"constant"_s, 0 } } } },
        "Channel Mixer", true);
    changed("mixing channel mixer", "mixr", mixer(80, 20), "Channel Mixer");
    drawn("straight channel mixer", { background(), adjustment("Adjust", "mixr", mixer(50, 0)) }, { u"colorize: #2da0e6;"_s });
    neutral("neutral clarity and dehaze", "clrd", descriptor({ { "clarity", 0 } }));
    changed("clarity", "clrd", descriptor({ { "clarity", 30 } }), "Clarity and Dehaze");
    changed("dehaze over a flat colour", "clrd", descriptor({ { "dehaze", 60 } }), "Clarity and Dehaze");
    neutral("neutral grain", "grnA", descriptor({ { "grainAmount", 0 }, { "grainSize", 30 } }));
    changed("grain", "grnA", descriptor({ { "grainAmount", 30 } }), "Grain");
    return ret;
}

QImage expectedImage(const QList<SynthLayer> &layers)
{
    Canvas canvas(PF::CanvasWidth * PF::CanvasHeight, Rgb { 1, 1, 1 });
    for (const auto &layer : layers)
        layer.paint(canvas);
    QImage image(PF::CanvasWidth, PF::CanvasHeight, QImage::Format_RGB32);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const Rgb &c = canvas.at(y * PF::CanvasWidth + x);
            image.setPixel(x, y, qRgb(qRound(c[0] * 255), qRound(c[1] * 255), qRound(c[2] * 255)));
        }
    }
    return image;
}

} // namespace

class tst_SlintAdjustments : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void zoo_data();
    void zoo();
    void synthetic_data();
    void synthetic();
    void photoPixelsStay();

private:
    struct Result {
        SlintCapture::Score score;
        QImage truth;
        QString dir;
        QString slint;
    };
    void exportCase(const QString &psd, const Case &c, Result *result);

    QString m_zoo;
    QString m_root;
    QString m_skip;
    QTemporaryDir m_tmp;
    QList<Case> m_cases;
    std::map<QByteArray, Result> m_results;
};

void tst_SlintAdjustments::exportCase(const QString &psd, const Case &c, Result *result)
{
    if (c.hints.isEmpty()) {
        result->score = SlintCapture::exportScore(psd, result->dir);
        return;
    }
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    for (int row = 0; row < model.rowCount(); ++row) {
        const QModelIndex index = model.index(row, 0);
        const auto it = c.hints.constFind(int(model.layerItem(index)->id()));
        if (it != c.hints.constEnd())
            model.setLayerHint(index, *it);
    }
    auto *exporter = QPsdExporterPlugin::plugin("Slint");
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString out = result->dir + u"/export"_s;
    QDir().mkpath(out);
    result->score.exported = exporter->exportTo(&model, out, config);
    for (const auto &u : exporter->unsupportedAttributes())
        result->score.report.append(u.layerName + u": "_s + u.attribute);
}

// Exports everything on this thread and renders on a few others: a capture
// mostly waits for its X server and window
void tst_SlintAdjustments::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
    QVERIFY(m_tmp.isValid());
    m_skip = SlintCapture::skipReason(m_root);
    m_cases = cases();

    QThreadPool pool;
    pool.setMaxThreadCount(qBound(1, QThread::idealThreadCount() / 2, 4));
    int n = 0;
    const auto render = [&](Result *result) {
        if (m_skip.isEmpty() && !result->truth.isNull()) {
            pool.start([this, result] {
                SlintCapture::renderScore(&result->score, result->truth, result->dir, m_root);
            });
        }
    };
    const auto readSlint = [](Result *result) {
        QFile file(result->dir + u"/export/MainWindow.slint"_s);
        if (file.open(QIODevice::ReadOnly | QIODevice::Text))
            result->slint = QString::fromUtf8(file.readAll());
    };
    if (QFileInfo::exists(m_zoo + "/adjustment/invert.psd")) {
        for (const ZooRow &row : zooRows) {
            Result &result = m_results[row.file];
            const QString psd = m_zoo + u'/' + QLatin1StringView(row.file);
            result.dir = m_tmp.filePath(QString::number(n++));
            result.score = SlintCapture::exportScore(psd, result.dir);
            result.truth = SlintCapture::decodeImageData(psd);
            render(&result);
        }
    }
    for (const Case &c : std::as_const(m_cases)) {
        QVERIFY2(!m_results.count(c.name), c.name.constData());
        Result &result = m_results[c.name];
        result.dir = m_tmp.filePath(QString::number(n++));
        QList<PD::Layer> records;
        for (const auto &layer : c.layers)
            records << layer.records;
        QString error;
        const QString psd = PD::write(result.dir, u"synthetic.psd"_s, records, PD::mergedImage(), &error);
        QVERIFY2(!psd.isEmpty(), qPrintable(c.name + ": "_L1 + error));
        exportCase(psd, c, &result);
        readSlint(&result);
        if (c.compare)
            result.truth = expectedImage(c.layers);
        render(&result);
    }
    pool.waitForDone();
}

// The table covers every file of adjustment/
void tst_SlintAdjustments::coverage()
{
    const QStringList onDisk = QDir(m_zoo + "/adjustment"_L1).entryList({ "*.psd", "*.psb" }, QDir::Files, QDir::Name);
    if (onDisk.isEmpty())
        QSKIP("psd-zoo submodule is not checked out");
    for (const QString &name : onDisk) {
        const QString file = "adjustment/"_L1 + name;
        QVERIFY2(std::any_of(std::begin(zooRows), std::end(zooRows),
                             [&](const ZooRow &row) { return QLatin1StringView(row.file) == file; }), qPrintable(file));
    }
}

void tst_SlintAdjustments::zoo_data()
{
    QTest::addColumn<double>("floor");
    QTest::addColumn<int>("largest");
    QTest::addColumn<QString>("reports");
    for (const ZooRow &row : zooRows)
        QTest::newRow(row.file) << row.floor << row.maxDiff << QString::fromLatin1(row.reports);
}

void tst_SlintAdjustments::zoo()
{
    QFETCH(double, floor);
    QFETCH(int, largest);
    QFETCH(QString, reports);
    const auto it = m_results.find(QTest::currentDataTag());
    if (it == m_results.end())
        QSKIP("psd-zoo submodule is not checked out");
    const Result &result = it->second;
    const auto &s = result.score;
    QVERIFY2(s.exported, qPrintable(s.log));
    QStringList reported = s.report;
    reported.sort();
    QCOMPARE(reported.join(u"; "_s), reports);
    const QString psd = m_zoo + u'/' + QLatin1StringView(QTest::currentDataTag());
    const QStringList unallowed = SlintCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(), qPrintable(unallowed.join(u", "_s)));

    if (!m_skip.isEmpty())
        QSKIP(qPrintable(u"score: "_s + m_skip));
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    QVERIFY2(!s.software, "rendered with the software renderer");
    const int diff = RenderDiff::maxChannelDiff(result.truth, QImage(result.dir + u"/render.png"_s), true);
    if (qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT"))
        fprintf(stderr, "SCORE\t%s\t%.2f\t%d\n", QTest::currentDataTag(), s.score, diff);
    QVERIFY2(s.score >= floor, qPrintable(u"%1 < floor %2"_s.arg(s.score).arg(floor)));
    QVERIFY2(diff <= largest, qPrintable(u"largest channel difference %1"_s.arg(diff)));
}

void tst_SlintAdjustments::synthetic_data()
{
    QTest::addColumn<int>("number");
    for (qsizetype i = 0; i < m_cases.size(); ++i)
        QTest::newRow(m_cases.at(i).name.constData()) << int(i);
}

void tst_SlintAdjustments::synthetic()
{
    QFETCH(int, number);
    const Case &c = m_cases.at(number);
    const Result &result = m_results.at(c.name);
    QVERIFY(result.score.exported);
    QStringList reports = result.score.report;
    reports.sort();
    QCOMPARE(reports, c.reports);
    for (const QString &text : c.contains)
        QVERIFY2(result.slint.contains(text), qPrintable(text + u" not in\n"_s + result.slint));
    for (const QString &text : c.lacks)
        QVERIFY2(!result.slint.contains(text), qPrintable(text + u" in\n"_s + result.slint));

    if (!c.compare)
        return;
    if (!m_skip.isEmpty())
        QSKIP(qPrintable(u"render: "_s + m_skip));
    QVERIFY2(result.score.rendered, qPrintable(result.score.log.right(2000)));
    const int diff = RenderDiff::maxChannelDiff(result.truth, QImage(result.dir + u"/render.png"_s), false);
    if (qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT"))
        fprintf(stderr, "DIFF\t%s\t%d\n", c.name.constData(), diff);
    QVERIFY2(diff <= maxDiff, qPrintable(u"largest channel difference %1"_s.arg(diff)));
}

// The adjustment is not computed into the image of the layer beneath it
void tst_SlintAdjustments::photoPixelsStay()
{
    const Result &result = m_results.at("photo");
    QCOMPARE(result.score.imageCount, 1);
    const QImage image = QImage(result.dir + u"/export/"_s + result.score.exportInfo.images.first()).convertToFormat(QImage::Format_RGB32);
    QCOMPARE(image.size(), canvasRect.size());
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x)
            QCOMPARE(image.pixelColor(x, y), photoColor(x, y));
    }
}

QTEST_MAIN(tst_SlintAdjustments)
#include "tst_psdexporter_slint_adjustments.moc"
