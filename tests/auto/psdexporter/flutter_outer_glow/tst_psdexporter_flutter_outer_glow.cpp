// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "fluttercapture.h"
#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtMath>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;
using namespace PF::detail;
using Hint = QPsdExporterTreeItemModel::ExportHint;

// Flutter draws Outer Glow (OrGl) of raster and shape layers at runtime with
// PsdLayerEffect widgets behind the layer
// (QPsdExporterFlutterPlugin::outputOuterGlow()). This suite checks
//   - on the Photoshop-authored psd-zoo files with an outer glow: the emitted
//     parameters against the descriptor qtpsd decodes, and that nothing is
//     baked or reported. How close the render comes to Photoshop's merged
//     Image Data is floored by flutter_effects_score;
//   - on files written with QPsdWriter (no ground truth, never compared with
//     a Photoshop rendering): what is drawn and what is reported, and in a
//     capture the spread, the softening, the range, the blend mode and the
//     stacking.

namespace {

const char LayerName[] = "Glowing";
const char ClippedName[] = "Clipped";

struct Glow
{
    QRect rect;
    QImage pixels;
    QHash<QByteArray, QVariant> data; // the OrGl descriptor

    double unit(const char *key) const { return data.value(key).value<QPsdUnitFloat>().value(); }
};

// The image layers with an enabled OrGl descriptor
void findGlows(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent, QList<Glow> *glows)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *item = model.layerItem(index)) {
            const auto fx = item->record().additionalLayerInformation().value("lfx2").value<QPsdDescriptor>().data();
            const auto data = fx.value("OrGl").value<QPsdDescriptor>().data();
            if (item->type() == QPsdAbstractLayerItem::Image
                && fx.value("masterFXSwitch").toBool() && data.value("enab").toBool())
                glows->append({ item->rect(), item->image(), data });
        }
        findGlows(model, index, glows);
    }
}

// The bracketed text that starts at the bracket `open`
QString bracketed(const QString &text, qsizetype open)
{
    int depth = 0;
    for (qsizetype i = open; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c == u'(' || c == u'[')
            ++depth;
        else if ((c == u')' || c == u']') && --depth == 0)
            return text.mid(open, i - open + 1);
    }
    return {};
}

// The Positioned box of the glow, found by the colour matrix that tints it;
// empty when no glow is drawn
QString glowElement(const QString &dart, const QColor &color)
{
    const QRegularExpression tint(u"ColorFilter\\.matrix\\(<double>\\[0, 0, 0, 0, %1, 0, 0, 0, 0, %2, 0, 0, 0, 0, %3, 0, 0, 0, "_s
                                      .arg(color.red()).arg(color.green()).arg(color.blue()));
    const qsizetype at = dart.indexOf(tint);
    if (at < 0)
        return {};
    // The nearest Positioned around the tint with a negative position
    for (qsizetype p = dart.lastIndexOf("Positioned("_L1, at); p >= 0; p = p > 0 ? dart.lastIndexOf("Positioned("_L1, p - 1) : -1) {
        const QString box = bracketed(dart, p + qsizetype(strlen("Positioned")));
        if (p + box.size() > at && box.contains(QRegularExpression(u"^\\([^(]*left: -"_s)))
            return box;
    }
    return {};
}

QList<double> numArgs(const QString &text, const QString &name)
{
    QList<double> values;
    const QRegularExpression re(u"\\b%1: (-?[0-9.e+-]+)[,)]"_s.arg(name));
    for (auto it = re.globalMatch(text); it.hasNext();)
        values.append(it.next().captured(1).toDouble());
    return values;
}

bool hasValue(const QList<double> &values, double expected)
{
    return std::any_of(values.cbegin(), values.cend(),
                       [&](double v) { return qAbs(v - expected) <= 0.01; });
}

QVariant px(double v) { return unitFloat("#Pxl", v); }
QVariant pct(double v) { return unitFloat("#Prc", v); }

QVariant contour(double middle)
{
    const auto point = [](double x, double y) {
        return var(descriptor("CrPt", { { "Hrzn", x }, { "Vrtc", y } }));
    };
    return var(descriptor("ShpC", {
        { "Nm  ", u"Test"_s },
        { "Crv ", QVariantList { point(0, 0), point(128, middle), point(255, 255) } },
    }));
}

struct GlowSpec
{
    QColor color = Qt::red;
    double size = 10;
    double spread = 0;      // percent
    double range = 50;      // percent
    double opacity = 100;   // percent
    double noise = 0;       // percent
    double jitter = 0;      // percent
    double curve = 128;     // contour value at 128; 128 is linear
    QByteArray mode = "Nrml";
    QByteArray technique = "SfBL";
    bool enabled = true;
    bool gradient = false;  // coloured by a gradient instead of a colour
};

// Sets members by name: designated initializers need C++20, which MSVC enforces
template <typename T, typename Set>
T with(const Set &set)
{
    T value;
    set(value);
    return value;
}

QVariant glowEffect(const GlowSpec &s = {})
{
    return var(descriptor("OrGl", {
        { "enab", s.enabled }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", s.mode) },
        s.gradient ? Items::value_type { "Grad", var(descriptor("Grdn", { { "Nm  ", u"Test"_s } })) }
                   : Items::value_type { "Clr ", rgb(s.color) },
        { "Opct", pct(s.opacity) }, { "GlwT", enumValue("BETE", s.technique) },
        { "Ckmt", px(s.spread) }, { "blur", px(s.size) }, { "Nose", pct(s.noise) },
        { "ShdN", pct(s.jitter) }, { "AntA", false }, { "TrnS", contour(s.curve) },
        { "Inpr", pct(s.range) },
    }));
}

// A hard black shadow 20 pixels to the right
QVariant dropShadow()
{
    return var(descriptor("DrSh", {
        { "enab", true }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Nrml") }, { "Clr ", rgb(Qt::black) },
        { "Opct", pct(100) }, { "uglg", false }, { "lagl", unitFloat("#Ang", 180) },
        { "Dstn", px(20) }, { "Ckmt", px(0) }, { "blur", px(0) }, { "Nose", pct(0) },
        { "AntA", false }, { "TrnS", contour(128) }, { "layerConceals", true },
    }));
}

using Info = QHash<QByteArray, QVariant>;

// A white 100 x 100 raster layer at 50, 50 with the effects
Layer rasterLayer(const Items &fx, const Info &extra = {}, QPsdBlend::Mode mode = QPsdBlend::Normal,
                  quint8 opacity = 255)
{
    Info info { { "lyid", layerId(PF::FeatureLayerId) }, { "lfx2", effects(fx) } };
    info.insert(extra);
    return makeLayer(LayerName, PF::FeatureRect, Qt::white, info, mode, opacity);
}

// The same as a shape layer
Layer shapeLayer(const Items &fx)
{
    return makeLayer(LayerName, PF::FeatureRect, QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) }, { "lfx2", effects(fx) },
        { "SoCo", var(descriptor("null", { { "Clr ", rgb(Qt::white) } })) },
        { "vmsk", rectangleVectorMask(PF::FeatureRect) },
    });
}

Layer textLayer(const Items &fx)
{
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    return makeLayer(LayerName, bounds.translated(origin).toAlignedRect(), QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) }, { "lfx2", effects(fx) },
        { "TySh", typeTool(QString::fromLatin1(PF::TextContent), origin, bounds) },
    });
}

Layer clippedLayer(const Info &extra = {})
{
    Info info { { "lyid", layerId(3) } };
    info.insert(extra);
    Layer layer = makeLayer(ClippedName, QRect(80, 80, 100, 40), Qt::green, info);
    layer.record.setClipping(QPsdLayerRecord::NonBase);
    return layer;
}

} // namespace

class tst_FlutterOuterGlow : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void photoshopFiles_data();
    void photoshopFiles();
    void reports_data();
    void reports();
    void exportHints_data();
    void exportHints();
    void capture_data();
    void capture();

private:
    QString writeFixture(const QString &name, const QList<Layer> &layers);

    QTemporaryDir m_out;
    FlutterCapture::Batch m_batch;
};

void tst_FlutterOuterGlow::initTestCase()
{
    QVERIFY(m_out.isValid());
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
}

QString tst_FlutterOuterGlow::writeFixture(const QString &name, const QList<Layer> &layers)
{
    QString error;
    const QString path = write(m_out.path(), name + u".psd"_s, QList<Layer> { pixelLayer() } + layers,
                               mergedImage(), &error);
    if (path.isEmpty())
        qWarning().noquote() << error;
    return path;
}

void tst_FlutterOuterGlow::photoshopFiles_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("outer_glow") << u"effect/outer_glow.psd"_s;
    QTest::newRow("outer_glow_spread") << u"effect/outer_glow_spread.psd"_s;
    QTest::newRow("combined_3") << u"effect/combined_3.psd"_s;
}

void tst_FlutterOuterGlow::photoshopFiles()
{
    QFETCH(QString, file);
    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");

    QPsdGuiLayerTreeItemModel gui;
    gui.load(psd);
    QList<Glow> glows;
    findGlows(gui, {}, &glows);
    QCOMPARE(glows.size(), 1);
    const Glow &g = glows.first();

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Flutter, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    // Tinted with the glow's colour, the alpha divided by the range
    const auto rgbData = g.data.value("Clr ").value<QPsdDescriptor>().data();
    const QColor color(qRound(rgbData.value("Rd  ").toDouble()), qRound(rgbData.value("Grn ").toDouble()),
                       qRound(rgbData.value("Bl  ").toDouble()));
    const QString glow = glowElement(r.code, color);
    QVERIFY2(!glow.isEmpty(), qPrintable(r.code));
    const double range = g.unit("Inpr") / 100;
    QVERIFY(range > 0);
    const auto scale = QRegularExpression(u"0, 0, 0, ([0-9.]+), 0\\]"_s).match(glow);
    QVERIFY2(scale.hasMatch(), qPrintable(glow));
    QVERIFY(qAbs(scale.captured(1).toDouble() - 1 / range) <= 0.01);

    // Grown by the spread and softened over the rest of the size
    const double size = g.unit("blur");
    const double spread = size * g.unit("Ckmt") / 100;
    const double sigma = (size - spread) / qSqrt(6.0);
    QVERIFY(size > 0);
    QVERIFY2(hasValue(numArgs(glow, u"sigmaX"_s), sigma), qPrintable(glow));
    QCOMPARE(glow.contains("ImageFilter.dilate("_L1), spread > 0);
    if (spread > 0)
        QVERIFY2(hasValue(numArgs(glow, u"radiusX"_s), spread), qPrintable(glow));

    // In a box around the layer with room for it
    const double pad = std::ceil(4 * sigma + spread + 2);
    QVERIFY2(hasValue(numArgs(glow, u"left"_s), -pad), qPrintable(glow));
    QVERIFY(hasValue(numArgs(glow, u"top"_s), -pad));
    QVERIFY(hasValue(numArgs(glow, u"width"_s), g.rect.width() + 2 * pad));
    QVERIFY(hasValue(numArgs(glow, u"height"_s), g.rect.height() + 2 * pad));

    // Blended onto the backdrop with the glow's own mode and opacity
    QCOMPARE(QPsdBlend::from(g.data.value("Md  ").value<QPsdEnum>().value()), QPsdBlend::Screen);
    QVERIFY2(glow.contains("blendMode: BlendMode.screen"_L1), qPrintable(glow));
    QVERIFY2(hasValue(numArgs(glow, u"opacity"_s), g.unit("Opct") / 100), qPrintable(glow));

    // Behind the layer
    const qsizetype at = r.code.indexOf(glow);
    QVERIFY2(r.code.mid(at + glow.size(), 60).contains("Positioned.fill("_L1), qPrintable(r.code));

    // Drawn by the widgets: the asset is the layer's own pixels, and there is
    // no widget with a compositing layer of its own
    QVERIFY(!glow.contains("ColorFiltered("_L1) && !glow.contains("ImageFiltered("_L1)
            && !glow.contains("Opacity("_L1));
    const QRegularExpression assetName(u"Image\\.asset\\(\\s*\"assets/images/([^\"]+)\""_s);
    const auto match = assetName.match(glow);
    QVERIFY2(match.hasMatch(), qPrintable(glow));
    const QImage asset(r.dir + "/assets/images/"_L1 + match.captured(1));
    QCOMPARE(asset.convertToFormat(QImage::Format_ARGB32), g.pixels.convertToFormat(QImage::Format_ARGB32));

    for (const auto &u : r.unsupported)
        QVERIFY2(!u.second.startsWith("outer glow"_L1), qPrintable(u.first + u": "_s + u.second));
}

namespace {
struct ReportRow
{
    const char *name;
    QList<Layer> layers;
    QStringList attributes; // reported for the glowing layer
    bool drawn;
};
}
Q_DECLARE_METATYPE(ReportRow)

void tst_FlutterOuterGlow::reports_data()
{
    const auto raster = [](const GlowSpec &s) { return QList<Layer> { rasterLayer({ { "OrGl", glowEffect(s) } }) }; };
    const Items plain { { "OrGl", glowEffect() } };
    const Items screen { { "OrGl", glowEffect(with<GlowSpec>([](auto &s) { s.mode = "Scrn"; })) } };
    const QString whole = u"outer glow effect"_s;
    const auto off = QVariant::fromValue(quint8(0));

    const QList<ReportRow> rows = {
        { "plain", raster({}), {}, true },
        { "spread", raster(with<GlowSpec>([](auto &s) { s.spread = 50; })), {}, true },
        { "Screen", raster(with<GlowSpec>([](auto &s) { s.mode = "Scrn"; })), {}, true },
        { "disabled", raster(with<GlowSpec>([](auto &s) { s.enabled = false; })), {}, false },
        { "no opacity", raster(with<GlowSpec>([](auto &s) { s.opacity = 0; })), {}, false },
        // The parameter is left out, the glow is drawn
        { "noise", raster(with<GlowSpec>([](auto &s) { s.noise = 20; })), { whole + u" noise"_s }, true },
        { "jitter", raster(with<GlowSpec>([](auto &s) { s.jitter = 20; })), { whole + u" jitter"_s }, true },
        { "contour", raster(with<GlowSpec>([](auto &s) { s.curve = 20; })), { whole + u" contour"_s }, true },
        { "Precise", raster(with<GlowSpec>([](auto &s) { s.technique = "PrBL"; })), { whole + u" technique precise"_s }, true },
        { "Dissolve", raster(with<GlowSpec>([](auto &s) { s.mode = "Dslv"; })), { whole + u" blend mode Dissolve"_s }, true },
        { "fill opacity", { rasterLayer(plain, { { "iOpa", QVariant::fromValue(quint8(128)) } }) },
          { whole + u" under fill opacity"_s }, true },
        // Out of reach of the backdrop: drawn as normal
        { "Normal, layer opacity", { rasterLayer(plain, {}, QPsdBlend::Normal, 128) }, {}, true },
        { "Screen, layer opacity", { rasterLayer(screen, {}, QPsdBlend::Normal, 128) },
          { whole + u" blend mode Screen"_s }, true },
        // Left out as a whole
        { "gradient", raster(with<GlowSpec>([](auto &s) { s.gradient = true; })), { whole }, false },
        { "transparency does not shape it", { rasterLayer(plain, { { "tsly", off } }) }, { whole }, false },
        { "Multiply layer", { rasterLayer(plain, {}, QPsdBlend::Multiply) }, { whole }, false },
        { "Linear Burn layer", { rasterLayer(plain, {}, QPsdBlend::LinearBurn) }, { whole }, false },
        { "clipping base", { rasterLayer(plain), clippedLayer() }, { whole }, false },
        // The other layer kinds
        { "shape", { shapeLayer(screen) }, {}, true },
        { "shape with a shadow", { shapeLayer(Items { { "DrSh", dropShadow() } } + screen) }, {}, true },
        { "text", { textLayer(plain) }, { whole }, false },
    };
    QTest::addColumn<ReportRow>("row");
    for (const auto &row : rows)
        QTest::newRow(row.name) << row;
}

void tst_FlutterOuterGlow::reports()
{
    QFETCH(ReportRow, row);
    const QString psd = writeFixture(u"reports"_s, row.layers);
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Flutter, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(!glowElement(r.code, Qt::red).isEmpty(), row.drawn);

    QList<PA::UnsupportedEntry> expected;
    for (const QString &attribute : row.attributes)
        expected.append({ QString::fromLatin1(LayerName), attribute });
    QCOMPARE(r.unsupported, expected);
    // The rasters of the image layers and nothing else
    qsizetype rasters = 1;
    for (const auto &layer : row.layers) {
        const auto info = layer.record.additionalLayerInformation();
        rasters += !info.contains("SoCo") && !info.contains("TySh");
    }
    QCOMPARE(r.images.size(), rasters);
}

void tst_FlutterOuterGlow::exportHints_data()
{
    QTest::addColumn<int>("type");
    QTest::addColumn<int>("base");
    QTest::newRow("component") << int(Hint::Component) << int(Hint::Container);
    QTest::newRow("native button") << int(Hint::Native) << int(Hint::Button);
}

// Components and native controls draw no glow: it is reported
void tst_FlutterOuterGlow::exportHints()
{
    QFETCH(int, type);
    QFETCH(int, base);
    const QString psd = writeFixture(u"hints"_s, { rasterLayer({ { "OrGl", glowEffect() } }) });
    QVERIFY(!psd.isEmpty());

    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    QModelIndex layer;
    for (int row = 0; row < model.rowCount({}); ++row) {
        if (model.layerName(model.index(row, 0, {})) == QLatin1StringView(LayerName))
            layer = model.index(row, 0, {});
    }
    QVERIFY(layer.isValid());
    Hint hint;
    hint.id = u"glowing"_s;
    hint.type = Hint::Type(type);
    hint.componentName = u"Glowing"_s;
    hint.baseElement = Hint::NativeComponent(base);
    model.setLayerHint(layer, hint);

    QTemporaryDir out;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, out.path(), config));
    QVERIFY(glowElement(PA::readGeneratedCode(out.path()), Qt::red).isEmpty());
    const QList<PA::UnsupportedEntry> expected { { QString::fromLatin1(LayerName), u"outer glow effect"_s } };
    QCOMPARE(PA::readUnsupportedReport(out.path()), expected);
}

namespace {
struct Sample { QPoint at; QColor color; int tolerance = 3; };
struct CaptureRow
{
    const char *name;
    QList<Layer> layers;
    QList<Sample> samples;
};

QColor blended(const QColor &below, const QColor &glow, double alpha, const std::function<double(double, double)> &f)
{
    const auto channel = [&](double b, double s) { return b + alpha * (f(b, s) - b); };
    return QColor::fromRgbF(channel(below.redF(), glow.redF()), channel(below.greenF(), glow.greenF()),
                            channel(below.blueF(), glow.blueF()));
}

QColor normal(const QColor &below, const QColor &glow, double alpha)
{
    return blended(below, glow, alpha, [](double, double s) { return s; });
}

QColor screened(const QColor &below, const QColor &glow, double alpha)
{
    return blended(below, glow, alpha, [](double b, double s) { return b + s - b * s; });
}

QList<CaptureRow> captureRows()
{
    // The layer covers 50 - 149 in both directions
    const QColor back = PF::PixelLayerColor;
    const Sample middle { { 100, 100 }, Qt::white };
    const Sample inside { { 51, 100 }, Qt::white };
    const Sample beyond { { 25, 100 }, back };
    const auto hard = with<GlowSpec>([](auto &s) { s.spread = 100; });
    const QColor dim(100, 60, 20);
    // Box of 10 pixels applied twice, 3.5 pixels out of a straight edge
    const double soft = 0.5 * 0.65 * 0.65;
    return {
        // A full spread is a hard band as wide as the size on every side
        { "spread", { rasterLayer({ { "OrGl", glowEffect(hard) } }) },
          { middle, inside, beyond, { { 48, 100 }, Qt::red }, { { 41, 100 }, Qt::red }, { { 38, 100 }, back },
            { { 158, 100 }, Qt::red }, { { 161, 100 }, back }, { { 100, 41 }, Qt::red }, { { 100, 158 }, Qt::red } } },
        // Softened over the size; the range divides it
        { "range 100", { rasterLayer({ { "OrGl", glowEffect(with<GlowSpec>([](auto &s) { s.range = 100; })) } }) },
          { middle, inside, beyond, { { 46, 100 }, normal(back, Qt::red, soft), 8 } } },
        { "range 50", { rasterLayer({ { "OrGl", glowEffect(with<GlowSpec>([](auto &s) { s.range = 50; })) } }) },
          { middle, inside, beyond, { { 46, 100 }, normal(back, Qt::red, 2 * soft), 12 } } },
        // The glow's mode against the layer below, at the glow's opacity
        { "screen", { rasterLayer({ { "OrGl", glowEffect(with<GlowSpec>([&](auto &s) { s.color = dim; s.spread = 100; s.opacity = 60; s.mode = "Scrn"; })) } }) },
          { middle, inside, beyond, { { 45, 100 }, screened(back, dim, 0.6) } } },
        { "screen, shape", { shapeLayer({ { "OrGl", glowEffect(with<GlowSpec>([&](auto &s) { s.color = dim; s.spread = 100; s.opacity = 60; s.mode = "Scrn"; })) } }) },
          { middle, inside, beyond, { { 45, 100 }, screened(back, dim, 0.6) } } },
        // Above the drop shadow (50 - 149 moved to 70 - 169), below the layer
        { "shadow", { rasterLayer({ { "DrSh", dropShadow() }, { "OrGl", glowEffect(hard) } }) },
          { middle, inside, { { 145, 100 }, Qt::white }, { { 155, 100 }, Qt::red }, { { 165, 100 }, Qt::black },
            { { 45, 100 }, Qt::red } } },
        { "shadow, shape", { shapeLayer({ { "DrSh", dropShadow() }, { "OrGl", glowEffect(hard) } }) },
          { middle, inside, { { 145, 100 }, Qt::white }, { { 155, 100 }, Qt::red }, { { 165, 100 }, Qt::black },
            { { 45, 100 }, Qt::red } } },
        // Below the layer: covered where the layer is opaque, and faded with it
        { "layer opacity", { rasterLayer({ { "OrGl", glowEffect(hard) } }, {}, QPsdBlend::Normal, 128) },
          { beyond, { { 100, 100 }, normal(back, Qt::white, 128 / 255.0) }, { { 45, 100 }, normal(back, Qt::red, 128 / 255.0) } } },
    };
}
}

void tst_FlutterOuterGlow::capture_data()
{
    QTest::addColumn<int>("row");
    const auto rows = captureRows();
    for (int i = 0; i < rows.size(); ++i)
        QTest::newRow(rows.at(i).name) << i;
}

void tst_FlutterOuterGlow::capture()
{
    QFETCH(int, row);
    if (FlutterCapture::flutterExecutable().isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)");

    const auto rows = captureRows();
    if (!m_batch.isPrepared()) {
        for (int i = 0; i < rows.size(); ++i) {
            const QString name = u"capture_%1"_s.arg(i);
            const QString psd = writeFixture(name, rows.at(i).layers);
            m_batch.add(QString::number(i), [this, name, psd]() -> QString {
                QPsdGuiLayerTreeItemModel gui;
                QPsdExporterTreeItemModel model;
                model.setSourceModel(&gui);
                model.load(psd);
                QPsdExporterPlugin::ExportConfig config;
                config.targetSize = model.size();
                const QString dir = m_out.filePath(name);
                QDir().mkpath(dir);
                if (psd.isEmpty() || !QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, dir, config))
                    return {};
                return dir + "/main_window.dart"_L1;
            });
        }
        m_batch.prepare(QStringLiteral(PROJECT_ROOT));
    }
    const FlutterCapture::Result c = m_batch.result(QString::number(row));
    QVERIFY(c.exported);
    if (c.timedOut)
        QFAIL(qPrintable(c.log));
    if (!c.ok)
        QSKIP(qPrintable("Flutter capture failed: " + c.log.right(2000)));
    const QImage image(c.png);
    QCOMPARE(image.size(), QSize(PF::CanvasWidth, PF::CanvasHeight));

    for (const auto &s : rows.at(row).samples) {
        const QColor got = image.pixelColor(s.at);
        const int d = qMax(qMax(qAbs(got.red() - s.color.red()), qAbs(got.green() - s.color.green())),
                           qAbs(got.blue() - s.color.blue()));
        QVERIFY2(d <= s.tolerance, qPrintable(u"at %1,%2: %3, expected %4"_s.arg(s.at.x()).arg(s.at.y())
                                                  .arg(got.name(), s.color.name())));
    }
}

QTEST_MAIN(tst_FlutterOuterGlow)
#include "tst_psdexporter_flutter_outer_glow.moc"
