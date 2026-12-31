// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"
#include "policyfixtures.h"
#include "renderdiff.h"
#include "slintcapture.h"

#include <QtTest/QtTest>
#include <QtPsdCore/QPsdSectionDividerSetting>

#include <functional>
#include <map>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;
namespace PD = PolicyFixtures::detail;

// Blend modes of the Slint exporter (slintblend.cpp). Slint composites with
// alpha only, so a blend mode is drawn natively when
//   C. one opaque colour lies beneath the layer: the layer is drawn in the
//      blended colour, or
//   B. the layer is one neutral grey over opaque layers of any colour.
// Otherwise the layer is drawn as Normal and the blend mode is reported.
//
// zoo(): the psd-zoo files, scored against the Photoshop-merged Image Data.
// synthetic(): documents written here with the conditions met and unmet. They
// are no Photoshop files: a met condition is compared with the blend formula
// evaluated per pixel below, which shows that the form equals the formula.
// figmaGroup(): groups that draw more than their own layers, which only Figma
// documents have: the background of a frame and the content of an instance.

namespace {

struct ZooRow { const char *file; double floor; };
// Measured: 100.00 each, and 1 at most for the largest channel difference
const ZooRow zooRows[] = {
    { "blend_mode/color.psd", 99.50 },
    { "blend_mode/colorburn.psd", 99.50 },
    { "blend_mode/colordodge.psd", 99.50 },
    { "blend_mode/darken.psd", 99.50 },
    { "blend_mode/darkercolor.psd", 99.50 },
    { "blend_mode/difference.psd", 99.50 },
    { "blend_mode/divide.psd", 99.50 },
    { "blend_mode/exclusion.psd", 99.50 },
    { "blend_mode/hardlight.psd", 99.50 },
    { "blend_mode/hardmix.psd", 99.50 },
    { "blend_mode/hue.psd", 99.50 },
    { "blend_mode/lighten.psd", 99.50 },
    { "blend_mode/lightercolor.psd", 99.50 },
    { "blend_mode/linearburn.psd", 99.50 },
    { "blend_mode/lineardodge.psd", 99.50 },
    { "blend_mode/linearlight.psd", 99.50 },
    { "blend_mode/luminosity.psd", 99.50 },
    { "blend_mode/multiply.psd", 99.50 },
    { "blend_mode/opacity_fill_blend_combined.psd", 99.50 },
    { "blend_mode/overlay.psd", 99.50 },
    { "blend_mode/pinlight.psd", 99.50 },
    { "blend_mode/saturation.psd", 99.50 },
    { "blend_mode/screen.psd", 99.50 },
    { "blend_mode/softlight.psd", 99.50 },
    { "blend_mode/subtract.psd", 99.50 },
    { "blend_mode/vividlight.psd", 99.50 },
    { "group/blend_mode.psd", 99.50 },
    { "group/blend_multiply.psd", 99.50 },
    { "group/nested_groups_blend.psd", 99.50 },
    { "group/passthrough.psd", 99.50 },
};

constexpr int maxDiff = 2; // of a channel, for flat areas

using Rgb = std::array<double, 3>;
using Paint = std::function<QColor(int x, int y)>;

// One layer of a synthetic document: its PSD records and how it paints
struct SynthLayer {
    QList<PD::Layer> records;
    std::function<void(QList<Rgb> &canvas)> paint; // onto the opaque canvas
};

const QRect canvasRect(0, 0, PF::CanvasWidth, PF::CanvasHeight);
const QRect inner(40, 50, 100, 90);
const QColor flatBlue = PF::PixelLayerColor; // 90 160 230

double blendChannel(QPsdBlend::Mode mode, double d, double s)
{
    switch (mode) {
    case QPsdBlend::Multiply: return s * d;
    case QPsdBlend::Screen: return s + d - s * d;
    case QPsdBlend::Overlay: return d <= 0.5 ? 2 * s * d : 1 - 2 * (1 - s) * (1 - d);
    case QPsdBlend::HardLight: return s <= 0.5 ? 2 * s * d : 1 - 2 * (1 - s) * (1 - d);
    case QPsdBlend::Exclusion: return s + d - 2 * s * d;
    case QPsdBlend::Difference: return qAbs(s - d);
    case QPsdBlend::Darken: return qMin(s, d);
    case QPsdBlend::Lighten: return qMax(s, d);
    case QPsdBlend::LinearDodge: return qMin(1.0, s + d);
    case QPsdBlend::Subtract: return qMax(0.0, d - s);
    default: break;
    }
    return s;
}

QVariant layerId(int id) { return PD::layerId(quint32(id)); }

int nextId = 1;

// A pixel layer with any pixels, stored as such
SynthLayer pixels(const char *name, const QRect &rect, const Paint &color,
                  QPsdBlend::Mode mode = QPsdBlend::Normal, int opacity = 255,
                  QHash<QByteArray, QVariant> info = {})
{
    if (!info.contains("lyid"))
        info.insert("lyid", layerId(nextId++));
    PD::Layer layer = PD::makeLayer(name, rect, Qt::black, info, mode, quint8(opacity));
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
    layer.channels.setChannelData(QPsdChannelInfo::TransparencyMask, planes[0]);
    layer.channels.setChannelData(QPsdChannelInfo::Red, planes[1]);
    layer.channels.setChannelData(QPsdChannelInfo::Green, planes[2]);
    layer.channels.setChannelData(QPsdChannelInfo::Blue, planes[3]);
    const double fill = info.contains("iOpa") ? info.value("iOpa").value<quint8>() / 255.0 : 1.0;
    SynthLayer ret;
    ret.records = { layer };
    ret.paint = [=](QList<Rgb> &canvas) {
        for (int y = rect.top(); y <= rect.bottom(); ++y) {
            for (int x = rect.left(); x <= rect.right(); ++x) {
                const QColor c = color(x, y);
                const double a = c.alphaF() * opacity / 255.0 * fill;
                const double s[3] = { c.redF(), c.greenF(), c.blueF() };
                Rgb &d = canvas[y * PF::CanvasWidth + x];
                for (int i = 0; i < 3; ++i)
                    d[i] = (1 - a) * d[i] + a * blendChannel(mode, d[i], s[i]);
            }
        }
    };
    return ret;
}

SynthLayer flat(const char *name, const QRect &rect, const QColor &color,
                QPsdBlend::Mode mode = QPsdBlend::Normal, int opacity = 255,
                const QHash<QByteArray, QVariant> &info = {})
{
    return pixels(name, rect, [color](int, int) { return color; }, mode, opacity, info);
}

SynthLayer background(const QColor &color = flatBlue) { return flat("Background", canvasRect, color); }

// Opaque, a different colour nearly everywhere
SynthLayer varied()
{
    return pixels("Varied", canvasRect, [](int x, int y) {
        return QColor(x * 255 / 199, y * 255 / 199, (x + y) / 2 * 255 / 199);
    });
}

SynthLayer shapeLayer(const char *name, const QColor &color, QPsdBlend::Mode mode)
{
    SynthLayer ret = flat(name, inner, color, mode);
    PD::Layer shape = PD::makeLayer(name, inner, QColor(), {
        { "lyid", layerId(nextId++) },
        { "SoCo", PD::var(PD::descriptor("null", { { "Clr ", PD::rgb(color) } })) },
        { "vmsk", PD::rectangleVectorMask(inner) },
    }, mode);
    ret.records = { shape };
    return ret;
}

// An angle gradient from black to white
SynthLayer gradientLayer(const char *name, QPsdBlend::Mode mode)
{
    SynthLayer ret;
    ret.records = { PD::makeLayer(name, inner, QColor(), {
        { "lyid", layerId(nextId++) },
        { "GdFl", PD::gradientFill(PF::GradientKind::Angle) },
        { "vmsk", PD::rectangleVectorMask(inner) },
    }, mode) };
    return ret;
}

SynthLayer textLayer(const char *name, QPsdBlend::Mode mode) // 20 60 220
{
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    SynthLayer ret;
    ret.records = { PD::makeLayer(name, bounds.translated(origin).toAlignedRect(), QColor(), {
        { "lyid", layerId(nextId++) },
        { "TySh", PD::typeTool(u"Policy"_s, origin, bounds) },
    }, mode) };
    return ret;
}

SynthLayer group(const char *name, QPsdBlend::Mode mode, const QList<SynthLayer> &children, int opacity = 255)
{
    const auto divider = [](QPsdSectionDividerSetting::Type type, QPsdBlend::Mode key) {
        QPsdSectionDividerSetting s;
        s.setType(type);
        s.setKey(key);
        return QVariant::fromValue(s);
    };
    SynthLayer ret;
    ret.records << PD::makeLayer("</Layer group>", QRect(), QColor(), {
        { "lyid", layerId(nextId++) },
        { "lsct", divider(QPsdSectionDividerSetting::BoundingSectionDivider, QPsdBlend::PassThrough) } });
    for (const auto &child : children)
        ret.records << child.records;
    ret.records << PD::makeLayer(name, QRect(), QColor(), {
        { "lyid", layerId(nextId++) },
        { "lsct", divider(QPsdSectionDividerSetting::OpenFolder, mode) } }, mode, quint8(opacity));
    return ret;
}

SynthLayer invert(bool visible)
{
    SynthLayer ret;
    PD::Layer layer = PD::makeLayer("Invert", QRect(), QColor(), {
        { "lyid", layerId(nextId++) }, { "nvrt", QByteArray() } });
    if (!visible)
        layer.record.setFlags(0x0a);
    ret.records = { layer };
    return ret;
}

SynthLayer clippedTo(SynthLayer layer)
{
    layer.records[0].record.setClipping(QPsdLayerRecord::NonBase);
    return layer;
}

struct Case {
    QByteArray name;
    QList<SynthLayer> layers; // bottom first
    QStringList reports;
    QStringList contains;     // in MainWindow.slint
    QStringList lacks;
    bool compare = false;     // with the formula
    QHash<int, QPsdExporterTreeItemModel::ExportHint> hints; // by layer id
};

const quint32 hintedId = 900;

QList<Case> cases()
{
    using B = QPsdBlend::Mode;
    const auto grey = [](int g) { return QColor(g, g, g); };
    const QColor orange(255, 160, 0);
    const QHash<QByteArray, QVariant> hinted = { { "lyid", layerId(hintedId) } };
    QList<Case> ret;
    const auto met = [&](const char *name, const QList<SynthLayer> &layers, const QStringList &contains) {
        ret.append({ name, layers, {}, contains, {}, true, {} });
    };
    // Reported and drawn as Normal
    const auto unmet = [&](const char *name, const QList<SynthLayer> &layers, const char *report) {
        ret.append({ name, layers, { QString::fromLatin1(report) }, {}, { u"colorize"_s }, false, {} });
    };

    // ---- Form B: one neutral grey over any opaque backdrop
    met("B multiply", { varied(), flat("Grey", inner, grey(77), B::Multiply, 204) }, { u"colorize: #000000;"_s });
    met("B screen", { varied(), flat("Grey", inner, grey(77), B::Screen, 204) }, { u"colorize: #ffffff;"_s });
    met("B hard light dark", { varied(), flat("Grey", inner, grey(60), B::HardLight) }, { u"colorize: #000000;"_s });
    met("B hard light bright", { varied(), flat("Grey", inner, grey(200), B::HardLight, 128) }, { u"colorize: #ffffff;"_s });
    met("B exclusion", { varied(), flat("Grey", inner, grey(180), B::Exclusion, 128) }, { u"colorize: #808080;"_s });
    met("B shape", { varied(), shapeLayer("Grey", grey(77), B::Multiply) }, { u"background: #000000;"_s });
    met("B soft edge", { varied(), pixels("Grey", inner, [](int x, int) { return QColor(77, 77, 77, (x - 40) * 255 / 99); },
                                          B::Multiply) }, { u"colorize: #000000;"_s });
    met("B two opaque halves", { background(), flat("Half", QRect(0, 0, 100, 200), orange),
                                 flat("Grey", inner, grey(77), B::Multiply) }, { u"colorize: #000000;"_s });
    unmet("B exclusion too bright", { varied(), flat("Grey", inner, grey(180), B::Exclusion) }, "Grey: blend mode Exclusion");
    unmet("B coloured multiply", { varied(), flat("Orange", inner, orange, B::Multiply) }, "Orange: blend mode Multiply");
    unmet("B coloured screen", { varied(), flat("Orange", inner, orange, B::Screen) }, "Orange: blend mode Screen");
    unmet("B other mode", { varied(), flat("Grey", inner, grey(77), B::Overlay) }, "Grey: blend mode Overlay");
    unmet("B transparent beneath", { flat("Half", QRect(0, 0, 100, 200), orange),
                                     flat("Grey", inner, grey(77), B::Multiply) }, "Grey: blend mode Multiply");
    unmet("B translucent beneath", { flat("Glass", canvasRect, orange, B::Normal, 128),
                                     flat("Grey", inner, grey(77), B::Multiply) }, "Grey: blend mode Multiply");

    // ---- Form C: one opaque colour beneath
    met("C multiply", { background(), flat("Orange", inner, orange, B::Multiply) }, { u"colorize: #5a6400;"_s });
    met("C opacity", { background(), flat("Orange", inner, orange, B::Difference, 128) }, { u"colorize: #a500e6;"_s });
    met("C soft edge", { background(), pixels("Orange", inner, [orange](int x, int) {
              QColor c = orange; c.setAlpha((x - 40) * 255 / 99); return c; }, B::Screen) }, { u"colorize: #ffdc"_s });
    met("C shape", { background(), shapeLayer("Orange", orange, B::Subtract) }, { u"background: #0000e6;"_s });
    met("C over a flat patch", { varied(), flat("Patch", QRect(30, 40, 140, 120), flatBlue),
                                 flat("Orange", inner, orange, B::Multiply) }, { u"colorize: #5a6400;"_s });
    met("C over a translucent patch", { background(Qt::black), flat("Patch", canvasRect, Qt::white, B::Normal, 51),
                                        flat("Orange", inner, orange, B::LinearDodge) }, { u"colorize: #ffd333;"_s });
    met("C stacked", { background(), flat("Orange", inner, orange, B::Multiply),
                       flat("Grey", QRect(60, 70, 40, 40), grey(128), B::Screen) }, { u"colorize: #5a6400;"_s, u"colorize: #adb280;"_s });
    met("C over a shape", { varied(), shapeLayer("Patch", flatBlue, B::Normal), flat("Orange", inner, orange, B::Multiply) },
        { u"colorize: #5a6400;"_s });
    met("C many colours to white", { background(Qt::white), pixels("Ramp", inner, [](int x, int y) {
              return QColor(x, y, 255 - x); }, B::Screen) }, { u"colorize: #ffffff;"_s });
    met("C many colours over white", { background(Qt::white), pixels("Ramp", inner, [](int x, int y) {
              return QColor(x, y, 255 - x); }, B::Multiply) }, {});
    ret.append({ "C text", { background(), textLayer("Words", B::Multiply) }, {}, { u"color: #0726c6;"_s }, {}, false, {} });
    ret.append({ "C gradient", { background(), gradientLayer("Ramp", B::Screen) }, {},
                 { u"@conic-gradient("_s, u"#5aa0e6"_s, u"#ffffff"_s }, { u"#000000"_s }, false, {} });
    ret.append({ "C gradient difference", { background(), gradientLayer("Ramp", B::Difference) },
                 { u"Ramp: blend mode Difference"_s }, { u"#000000"_s, u"#ffffff"_s }, {}, false, {} });
    unmet("C many colours", { background(), pixels("Ramp", inner, [](int x, int y) {
              return QColor(x, y, 255 - x); }, B::Multiply) }, "Ramp: blend mode Multiply");
    unmet("C partly covered", { background(), flat("Half", QRect(0, 0, 100, 200), Qt::white),
                                flat("Orange", inner, orange, B::Multiply) }, "Orange: blend mode Multiply");
    // Drawn in the blended colour, but not known to be Photoshop's
    ret.append({ "C soft light", { background(), flat("Orange", inner, orange, B::SoftLight) },
                 { u"Orange: blend mode Soft Light"_s }, { u"colorize: "_s }, {}, false, {} });
    ret.append({ "C fill opacity", { background(), flat("Orange", inner, orange, B::Difference, 255,
                                                        { { "iOpa", QVariant::fromValue<quint8>(128) } }) },
                 { u"Orange: blend mode Difference"_s }, { u"colorize: #a500e6;"_s }, {}, false, {} });
    met("C fill opacity multiply", { background(), flat("Orange", inner, orange, B::Multiply, 255,
                                                        { { "iOpa", QVariant::fromValue<quint8>(128) } }) },
        { u"colorize: #5a6400;"_s });

    // ---- What lies between
    // The backdrop is the inverted colour, 165 95 25
    ret.append({ "adjustment beneath", { background(), invert(true), flat("Orange", inner, orange, B::Multiply) },
                 {}, { u"colorize: #a55f19;"_s, u"colorize: #a53c00;"_s }, {}, false, {} });
    // The Invert is not drawn over the colours, so what it gives is unknown
    ret.append({ "adjustment beneath, not drawn", { varied(), invert(true), flat("Orange", inner, orange, B::Multiply) },
                 { u"Invert: adjustment layer Invert"_s, u"Orange: blend mode Multiply"_s }, {}, { u"colorize"_s }, false, {} });
    ret.append({ "hidden adjustment beneath", { background(), invert(false), flat("Orange", inner, orange, B::Multiply) },
                 {}, { u"colorize: #5a6400;"_s }, {}, false, {} });
    ret.append({ "effect beneath", { background(), flat("Framed", QRect(0, 0, 20, 20), orange, B::Normal, 255,
                     { { "lfx2", PD::effects({ { "FrFX", PD::stroke(Qt::red, 4.0) } }) } }),
                                     flat("Orange", inner, orange, B::Multiply) },
                 { u"Orange: blend mode Multiply"_s }, {}, { u"colorize"_s }, false, {} });
    unmet("own knockout", { background(), flat("Orange", inner, orange, B::Multiply, 255,
              { { "knko", QVariant::fromValue<quint8>(1) } }) }, "Orange: blend mode Multiply");
    met("clipped to a covering base", { background(Qt::white), flat("Base", QRect(20, 20, 160, 160), flatBlue),
              clippedTo(flat("Orange", inner, orange, B::Multiply)) }, { u"colorize: #5a6400;"_s });
    ret.last().reports = { u"Orange: clipping mask"_s };
    ret.append({ "clipped to a smaller base", { background(), flat("Base", QRect(60, 60, 20, 20), flatBlue),
              clippedTo(flat("Orange", inner, orange, B::Multiply)) },
              { u"Orange: blend mode Multiply"_s, u"Orange: clipping mask"_s }, {}, { u"colorize"_s }, false, {} });

    // ---- Nothing beneath
    met("nothing beneath", { flat("Orange", canvasRect, orange, B::Multiply) }, {});
    ret.last().lacks = { u"colorize"_s };
    ret.last().compare = false;
    ret.append({ "nothing beneath in a group", { background(), group("Isolated", B::Normal, { flat("Orange", inner, orange, B::Multiply) }) },
                 {}, {}, { u"colorize"_s }, false, {} });
    ret.append({ "dissolve without soft pixels", { varied(), flat("Orange", inner, orange, B::Dissolve) }, {}, {}, { u"colorize"_s }, false, {} });
    unmet("dissolve with opacity", { background(), flat("Orange", inner, orange, B::Dissolve, 128) }, "Orange: blend mode Dissolve");

    // ---- Groups
    ret.append({ "pass-through group", { background(), group("Through", B::PassThrough, { flat("Orange", inner, orange, B::Multiply) }) },
                 {}, { u"colorize: #5a6400;"_s }, {}, false, {} });
    ret.append({ "group", { background(), group("Blended", B::Multiply, { flat("Orange", inner, orange),
                                                                         flat("White", QRect(60, 60, 20, 20), Qt::white) }, 128) },
                 {}, { u"colorize: #5a6400;"_s, u"colorize: #5aa0e6;"_s, u"opacity: 0.50"_s }, {}, false, {} });
    ret.append({ "group in a group", { background(), group("Outer", B::Difference, { flat("Orange", inner, orange),
                     group("Inner", B::Multiply, { flat("Grey", QRect(60, 60, 20, 20), grey(128)) }) }) },
                 // 255 160 0 multiplied by 128, then the difference to 90 160 230
                 {}, { u"colorize: #a500e6;"_s, u"colorize: #2650e6;"_s }, {}, false, {} });
    ret.append({ "group with translucent layers", { background(), group("Blended", B::Difference, { flat("Orange", inner, orange),
                     flat("Glass", QRect(60, 60, 20, 20), Qt::white, B::Normal, 128) }) },
                 { u"Blended: group blend mode Difference"_s }, {}, { u"colorize"_s }, false, {} });
    ret.append({ "group with an adjustment", { background(), group("Blended", B::Multiply, { flat("Orange", inner, orange), invert(true) }) },
                 { u"Blended: group blend mode Multiply"_s }, { u"colorize: #005fff;"_s }, {}, false, {} });
    ret.append({ "group over several colours", { varied(), group("Blended", B::Multiply, { flat("Orange", inner, orange) }) },
                 { u"Blended: group blend mode Multiply"_s }, {}, { u"colorize"_s }, false, {} });

    // ---- Layers the exported component can change
    QPsdExporterTreeItemModel::ExportHint exported;
    exported.id = u"changeable"_s;
    exported.properties = { u"visible"_s };
    unmet("exported backdrop", { background(Qt::white), flat("Patch", canvasRect, flatBlue, B::Normal, 255, hinted),
                                 flat("Orange", inner, orange, B::Multiply) }, "Orange: blend mode Multiply");
    ret.last().hints.insert(hintedId, exported);
    exported.properties = { u"position"_s };
    unmet("exported source", { background(), flat("Orange", inner, orange, B::Multiply, 255, hinted) }, "Orange: blend mode Multiply");
    ret.last().hints.insert(hintedId, exported);
    exported.properties = {};
    met("id without properties", { background(), flat("Orange", inner, orange, B::Multiply, 255, hinted) }, { u"colorize: #5a6400;"_s });
    ret.last().hints.insert(hintedId, exported);
    // A layer that is not exported does not lie beneath
    QPsdExporterTreeItemModel::ExportHint skipped;
    skipped.type = QPsdExporterTreeItemModel::ExportHint::Skip;
    ret.append({ "skipped layer beneath", { background(), flat("Patch", canvasRect, Qt::white, B::Normal, 255, hinted),
                                            flat("Orange", inner, orange, B::Multiply) },
                 {}, { u"colorize: #5a6400;"_s }, {}, false, { { int(hintedId), skipped } } });
    return ret;
}

QImage expectedImage(const QList<SynthLayer> &layers)
{
    QList<Rgb> canvas(PF::CanvasWidth * PF::CanvasHeight, Rgb { 1, 1, 1 });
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

class tst_SlintBlendAdjust : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void zoo_data();
    void zoo();
    void synthetic_data();
    void synthetic();
    void figmaGroup_data();
    void figmaGroup();

private:
    struct Result {
        SlintCapture::Score score;
        QImage truth;
        QString dir;
        QString slint;
    };
    void exportHinted(const QString &psd, const Case &c, Result *result);

    QString m_zoo;
    QString m_root;
    QString m_skip;
    QTemporaryDir m_tmp;
    QList<Case> m_cases;
    std::map<QByteArray, Result> m_results;
};

void tst_SlintBlendAdjust::exportHinted(const QString &psd, const Case &c, Result *result)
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
void tst_SlintBlendAdjust::initTestCase()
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
    if (QFileInfo::exists(m_zoo + "/blend_mode/multiply.psd")) {
        for (const ZooRow &row : zooRows) {
            Result &result = m_results[row.file];
            const QString psd = m_zoo + u'/' + QLatin1StringView(row.file);
            result.dir = m_tmp.filePath(QString::number(n++));
            result.score = SlintCapture::exportScore(psd, result.dir);
            result.truth = SlintCapture::decodeImageData(psd);
            readSlint(&result);
            render(&result);
        }
    }
    for (const Case &c : std::as_const(m_cases)) {
        Result &result = m_results[c.name];
        result.dir = m_tmp.filePath(QString::number(n++));
        QList<PD::Layer> records;
        for (const auto &layer : c.layers)
            records << layer.records;
        QString error;
        const QString psd = PD::write(result.dir, u"synthetic.psd"_s, records, PD::mergedImage(), &error);
        QVERIFY2(!psd.isEmpty(), qPrintable(error));
        exportHinted(psd, c, &result);
        readSlint(&result);
        if (c.compare)
            result.truth = expectedImage(c.layers);
        render(&result);
    }
    pool.waitForDone();
}

void tst_SlintBlendAdjust::zoo_data()
{
    QTest::addColumn<double>("floor");
    for (const ZooRow &row : zooRows)
        QTest::newRow(row.file) << row.floor;
}

void tst_SlintBlendAdjust::zoo()
{
    QFETCH(double, floor);
    const auto it = m_results.find(QTest::currentDataTag());
    if (it == m_results.end())
        QSKIP("psd-zoo submodule is not checked out");
    const Result &result = it->second;
    const auto &s = result.score;
    QVERIFY2(s.exported, qPrintable(s.log));
    // Every condition holds: nothing is left out
    QVERIFY2(s.report.isEmpty(), qPrintable(s.report.join(u"; "_s)));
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
    QVERIFY2(diff <= maxDiff, qPrintable(u"largest channel difference %1"_s.arg(diff)));
}

void tst_SlintBlendAdjust::synthetic_data()
{
    QTest::addColumn<int>("number");
    for (qsizetype i = 0; i < m_cases.size(); ++i)
        QTest::newRow(m_cases.at(i).name.constData()) << int(i);
}

void tst_SlintBlendAdjust::synthetic()
{
    QFETCH(int, number);
    const Case &c = m_cases.at(number);
    const Result &result = m_results.at(c.name);
    QVERIFY(result.score.exported);
    QStringList reports = result.score.report;
    QStringList expected = c.reports;
    reports.sort();
    expected.sort();
    QCOMPARE(reports, expected);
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

namespace {

QJsonObject figmaNode(const char *type, const char *id, const char *name, const QRect &rect,
                      const QColor &fill = {}, const char *blendMode = "NORMAL", const QJsonArray &children = {})
{
    QJsonArray fills;
    if (fill.isValid()) {
        fills.append(QJsonObject { { u"type"_s, u"SOLID"_s }, { u"blendMode"_s, u"NORMAL"_s },
            { u"color"_s, QJsonObject { { u"r"_s, fill.redF() }, { u"g"_s, fill.greenF() },
                                         { u"b"_s, fill.blueF() }, { u"a"_s, fill.alphaF() } } } });
    }
    return {
        { u"id"_s, QString::fromLatin1(id) }, { u"name"_s, QString::fromLatin1(name) },
        { u"type"_s, QString::fromLatin1(type) }, { u"blendMode"_s, QString::fromLatin1(blendMode) },
        { u"absoluteBoundingBox"_s, QJsonObject { { u"x"_s, rect.x() }, { u"y"_s, rect.y() },
                                                   { u"width"_s, rect.width() }, { u"height"_s, rect.height() } } },
        { u"fills"_s, fills }, { u"strokes"_s, QJsonArray() }, { u"effects"_s, QJsonArray() },
        { u"children"_s, children },
    };
}

// The picture <id>.png of the images directory
QJsonObject figmaPicture(const char *id, const QRect &rect)
{
    QJsonObject node = figmaNode("RECTANGLE", id, "Picture", rect);
    node[u"fills"_s] = QJsonArray { QJsonObject { { u"type"_s, u"IMAGE"_s }, { u"blendMode"_s, u"NORMAL"_s },
        { u"scaleMode"_s, u"FILL"_s }, { u"imageRef"_s, u"picture"_s } } };
    return node;
}

QJsonObject figmaInstance(const char *id, const char *name, const QRect &rect, const char *blendMode,
                          const QJsonArray &children)
{
    QJsonObject node = figmaNode("INSTANCE", id, name, rect, {}, blendMode, children);
    node[u"componentId"_s] = u"2:1"_s;
    return node;
}

} // namespace

void tst_SlintBlendAdjust::figmaGroup_data()
{
    QTest::addColumn<QColor>("page");
    QTest::addColumn<QJsonArray>("nodes"); // of the page, bottom first
    QTest::addColumn<QStringList>("reports");
    QTest::addColumn<QStringList>("contains");
    QTest::addColumn<QStringList>("lacks");

    const QColor orange(255, 160, 0);
    const QRect frame(0, 0, 400, 200);
    const auto rectangle = [](const char *id, const QRect &rect, const QColor &color, const char *mode = "NORMAL") {
        return figmaNode("RECTANGLE", id, "Rect", rect, color, mode);
    };
    const QString groupMultiply = u"%1: group blend mode Multiply"_s;

    // The background of a frame is not one of its layers
    QTest::newRow("frame background") << orange
        << QJsonArray { figmaNode("FRAME", "1:1", "Frame", frame, flatBlue, "MULTIPLY") }
        << QStringList { groupMultiply.arg("Frame"_L1) } << QStringList { u"background: #5aa0e6;"_s }
        << QStringList { u"#5a6400"_s };
    QTest::newRow("frame background and a layer") << orange
        << QJsonArray { figmaNode("FRAME", "1:1", "Frame", frame, flatBlue, "MULTIPLY",
                                  { rectangle("1:2", QRect(20, 20, 50, 50), QColor(0, 255, 255)) }) }
        << QStringList { groupMultiply.arg("Frame"_L1) }
        << QStringList { u"background: #5aa0e6;"_s, u"background: #00ffff;"_s } << QStringList { u"#5a6400"_s, u"#00a000"_s };
    // Normal over white, whatever is drawn
    QTest::newRow("frame background over white") << QColor(Qt::white)
        << QJsonArray { figmaNode("FRAME", "1:1", "Frame", frame, flatBlue, "MULTIPLY") }
        << QStringList {} << QStringList { u"background: #5aa0e6;"_s } << QStringList {};
    // A group of layers only is folded
    QTest::newRow("group in a frame") << QColor(Qt::white)
        << QJsonArray { figmaNode("FRAME", "1:1", "Frame", frame, orange, "PASS_THROUGH",
               { figmaNode("GROUP", "1:2", "Group", QRect(20, 20, 50, 50), {}, "MULTIPLY",
                           { rectangle("1:3", QRect(20, 20, 50, 50), flatBlue) }) }) }
        << QStringList {} << QStringList { u"background: #5a6400;"_s } << QStringList { u"#5aa0e6"_s };

    // An instance draws the layers of its master, here a picture of three
    // colours, which no fold can recolour
    const auto inFrame = [&](const QJsonArray &children) {
        return QJsonArray { figmaNode("FRAME", "1:1", "Frame", frame, orange, "PASS_THROUGH", children) };
    };
    QTest::newRow("instance") << QColor(Qt::white) << inFrame({
        figmaNode("COMPONENT", "2:1", "Comp", QRect(20, 20, 60, 60), {}, "MULTIPLY",
                  { figmaPicture("2:2", QRect(20, 20, 60, 60)) }),
        figmaInstance("3:1", "Copy", QRect(120, 20, 60, 60), "MULTIPLY",
                      { figmaPicture("I3:1;2:2", QRect(120, 20, 60, 60)) }) })
        << QStringList { groupMultiply.arg("Comp"_L1), groupMultiply.arg("Copy"_L1) }
        << QStringList { u"@image-url("_s } << QStringList { u"colorize"_s };
    QTest::newRow("instance in a group") << QColor(Qt::white)
        << inFrame({ figmaNode("COMPONENT", "2:1", "Comp", QRect(20, 20, 60, 60), {}, "PASS_THROUGH",
                               { figmaPicture("2:2", QRect(20, 20, 60, 60)) }),
               figmaNode("GROUP", "4:1", "Group", QRect(120, 20, 60, 60), {}, "MULTIPLY",
                         { figmaInstance("3:1", "Copy", QRect(120, 20, 60, 60), "PASS_THROUGH",
                                         { figmaPicture("I3:1;2:2", QRect(120, 20, 60, 60)) }) }) })
        << QStringList { groupMultiply.arg("Group"_L1) } << QStringList { u"@image-url("_s } << QStringList { u"colorize"_s };
    // The master's layer reaches out of the instance, beneath half of Rect
    QTest::newRow("instance reaching beneath a layer") << QColor(Qt::white)
        << inFrame({ figmaNode("COMPONENT", "2:1", "Comp", QRect(20, 20, 40, 40), {}, "PASS_THROUGH",
                         { rectangle("2:2", QRect(20, 20, 100, 40), Qt::red) }),
               figmaInstance("3:1", "Copy", QRect(200, 20, 40, 40), "PASS_THROUGH",
                             { rectangle("I3:1;2:2", QRect(200, 20, 100, 40), Qt::red) }),
               rectangle("1:2", QRect(250, 20, 100, 40), flatBlue, "MULTIPLY") })
        << QStringList { u"Rect: blend mode Multiply"_s } << QStringList { u"background: #5aa0e6;"_s }
        << QStringList { u"#5a6400"_s };
}

void tst_SlintBlendAdjust::figmaGroup()
{
    QFETCH(QColor, page);
    QFETCH(QJsonArray, nodes);
    QFETCH(QStringList, reports);
    QFETCH(QStringList, contains);
    QFETCH(QStringList, lacks);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QImage picture(60, 60, QImage::Format_ARGB32);
    picture.fill(Qt::white);
    for (int y = 0; y < 60; ++y) {
        for (int x = 0; x < 20; ++x) {
            picture.setPixel(x, y, qRgb(255, 0, 0));
            picture.setPixel(x + 40, y, qRgb(0, 0, 255));
        }
    }
    for (const auto &name : { u"2_2.png"_s, u"picture.png"_s })
        QVERIFY(picture.save(dir.filePath(name)));

    const QJsonObject canvas {
        { u"id"_s, u"0:1"_s }, { u"name"_s, u"Page"_s }, { u"type"_s, u"CANVAS"_s }, { u"children"_s, nodes },
        { u"backgroundColor"_s, QJsonObject { { u"r"_s, page.redF() }, { u"g"_s, page.greenF() },
                                               { u"b"_s, page.blueF() }, { u"a"_s, 1.0 } } },
    };
    const QJsonObject root { { u"name"_s, u"Synthetic"_s }, { u"document"_s, QJsonObject {
        { u"id"_s, u"0:0"_s }, { u"type"_s, u"DOCUMENT"_s }, { u"children"_s, QJsonArray { canvas } } } } };
    QFile json(dir.filePath(u"document.json"_s));
    QVERIFY(json.open(QIODevice::WriteOnly));
    json.write(QJsonDocument(root).toJson());
    json.close();

    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, json.fileName(), dir.path()));
    const QString out = dir.filePath(u"export"_s);
    QVERIFY(QDir().mkpath(out));
    auto *exporter = QPsdExporterPlugin::plugin("Slint");
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, out, config));

    QStringList reported;
    for (const auto &u : exporter->unsupportedAttributes())
        reported.append(u.layerName + u": "_s + u.attribute);
    reported.sort();
    QFile file(out + u"/MainWindow.slint"_s);
    QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString slint = QString::fromUtf8(file.readAll());
    QVERIFY2(reported == reports, qPrintable(reported.join(u"; "_s) + u'\n' + slint));
    for (const QString &text : contains)
        QVERIFY2(slint.contains(text), qPrintable(text + u" not in\n"_s + slint));
    for (const QString &text : lacks)
        QVERIFY2(!slint.contains(text), qPrintable(text + u" in\n"_s + slint));
}

QTEST_MAIN(tst_SlintBlendAdjust)
#include "tst_psdexporter_slint_blend_adjust.moc"
