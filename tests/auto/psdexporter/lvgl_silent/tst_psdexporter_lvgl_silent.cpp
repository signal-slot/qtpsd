// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Owner policy (2026-12-23): what LVGL cannot express natively stays
// unsupported. Each attribute the LVGL exporter used to leave out silently is
// now reported; the element stays in main_screen.c and no image is written.
// The PSDs are written with QPsdWriter (PolicyFixtures); they are no ground
// truth and nothing is compared against them.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QBuffer>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdCore/QPsdVectorStrokeData>
#include <QtGui/QFont>
#include <QtGui/QFontInfo>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

namespace {

constexpr char FeatureName[] = "Silent Feature";

// Character and paragraph attributes typeTool adds to its plain text
struct TextExtras {
    QCborMap style = {};          // of all characters
    QCborMap paragraph = {};      // of all paragraphs
    QCborMap secondStyle = {};    // of the characters from secondAt on, when that is > 0
    qsizetype secondAt = 0;
    QString font = u"ArialMT"_s;  // PostScript name
};

// A text layer like PolicyFixtures::writeTextStroke's, with tracking, leading
// and paragraph (box) text as options
QVariant typeTool(const QString &text, const QPointF &origin, const QRectF &bounds,
                  double tracking, double leading, bool paragraph, const TextExtras &extras = {})
{
    using namespace PF::detail;
    const QCborArray fill { 1.0, 0.1, 0.2, 0.8 };
    const QCborMap fillColor { { u"Type"_s, 1 }, { u"Values"_s, fill } };
    QCborMap styleData {
        { u"Font"_s, 0 },
        { u"FontSize"_s, 24.0 },
        { u"AutoKerning"_s, true },
        { u"FillColor"_s, fillColor },
    };
    if (tracking != 0.0)
        styleData.insert(u"Tracking"_s, tracking);
    if (leading > 0.0) {
        styleData.insert(u"AutoLeading"_s, false);
        styleData.insert(u"Leading"_s, leading);
    }
    const auto merged = [](QCborMap to, const QCborMap &from) {
        for (const auto &entry : from)
            to.insert(entry.first, entry.second);
        return to;
    };
    styleData = merged(styleData, extras.style);
    const qint64 length = text.size() + 1;
    const auto styleRun = [](const QCborMap &data) {
        return QCborMap { { u"StyleSheet"_s, QCborMap { { u"StyleSheetData"_s, data } } } };
    };
    QCborArray styleRuns { styleRun(styleData) };
    QCborArray styleLengths { length };
    if (extras.secondAt > 0) {
        styleRuns.append(styleRun(merged(styleData, extras.secondStyle)));
        styleLengths = { qint64(extras.secondAt), length - extras.secondAt };
    }
    // One paragraph run per paragraph, as Photoshop writes them
    QCborArray paragraphRuns;
    QCborArray paragraphLengths;
    for (const QString &line : text.split(u'\r')) {
        paragraphRuns.append(QCborMap { { u"ParagraphSheet"_s, QCborMap {
            { u"DefaultStyleSheet"_s, 0 },
            { u"Properties"_s, merged({ { u"Justification"_s, 0 } }, extras.paragraph) },
        } } });
        paragraphLengths.append(qint64(line.size() + 1));
    }
    QCborMap engineDict {
        { u"Editor"_s, QCborMap { { u"Text"_s, text + u'\r' } } },
        { u"ParagraphRun"_s, QCborMap {
              { u"RunArray"_s, paragraphRuns },
              { u"RunLengthArray"_s, paragraphLengths },
              { u"IsJoinable"_s, 1 },
          } },
        { u"StyleRun"_s, QCborMap {
              { u"RunArray"_s, styleRuns },
              { u"RunLengthArray"_s, styleLengths },
              { u"IsJoinable"_s, 2 },
          } },
        { u"AntiAlias"_s, 4 },
        { u"UseFractionalGlyphWidths"_s, true },
    };
    if (paragraph) {
        const QCborMap child {
            { u"ShapeType"_s, 1 },
            { u"Cookie"_s, QCborMap { { u"Photoshop"_s, QCborMap {
                  { u"BoxBounds"_s, QCborArray { bounds.left(), bounds.top(), bounds.right(), bounds.bottom() } },
              } } } },
        };
        engineDict.insert(u"Rendered"_s, QCborMap { { u"Shapes"_s, QCborMap {
            { u"Children"_s, QCborArray { child } },
        } } });
    }
    const QCborMap resources {
        { u"FontSet"_s, QCborArray { QCborMap {
              { u"Name"_s, extras.font },
              { u"Script"_s, 0 },
              { u"FontType"_s, 1 },
              { u"Synthetic"_s, 0 },
          } } },
        { u"StyleSheetSet"_s, QCborArray { QCborMap {
              { u"Name"_s, u"Normal RGB"_s },
              { u"StyleSheetData"_s, styleData },
          } } },
    };
    const QCborMap root {
        { u"EngineDict"_s, engineDict },
        { u"ResourceDict"_s, resources },
        { u"DocumentResources"_s, resources },
    };
    QByteArray engine = "\n\n";
    engineMap(engine, root, 0);

    const auto box = [&](const QByteArray &classID) {
        return var(descriptor(classID, {
            { "Left", unitFloat("#Pnt", bounds.left()) },
            { "Top ", unitFloat("#Pnt", bounds.top()) },
            { "Rght", unitFloat("#Pnt", bounds.right()) },
            { "Btom", unitFloat("#Pnt", bounds.bottom()) },
        }));
    };
    const QPsdDescriptor textData = descriptor("TxLr", {
        { "Txt ", text },
        { "textGridding", enumValue("textGridding", "None") },
        { "Ornt", enumValue("Ornt", "Hrzn") },
        { "AntA", enumValue("Annt", "antiAliasSharp") },
        { "bounds", box("bounds") },
        { "boundingBox", box("boundingBox") },
        { "TextIndex", 0 },
        { "EngineData", engine },
    });
    const QPsdDescriptor warpData = descriptor("warp", {
        { "warpStyle", enumValue("warpStyle", "warpNone") },
        { "warpValue", 0.0 },
        { "warpPerspective", 0.0 },
        { "warpPerspectiveOther", 0.0 },
        { "warpRotate", enumValue("Ornt", "Hrzn") },
    });
    QPsdTypeToolObjectSetting tysh;
    tysh.setTransform({ 1.0, 0.0, 0.0, 1.0, origin.x(), origin.y() });
    tysh.setTextData(textData);
    tysh.setWarpData(warpData);
    tysh.setRectF(bounds);
    return QVariant::fromValue(tysh);
}

QString writeText(const QString &dir, double tracking, double leading, bool paragraph,
                  const QString &text = u"Policy"_s, const TextExtras &extras = {})
{
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    const QRect rect = bounds.translated(origin).toAlignedRect();
    const auto layer = PF::detail::makeLayer(FeatureName, rect, QColor(), {
        { "lyid", PF::detail::layerId(PF::FeatureLayerId) },
        { "TySh", typeTool(text, origin, bounds, tracking, leading, paragraph, extras) },
    });
    return PF::detail::write(dir, u"silent_text.psd"_s, { PF::detail::pixelLayer(), layer },
                             PF::detail::mergedImage(), nullptr);
}

// A shape layer with a solid fill, optionally a color overlay, a fill opacity and
// a dashed vector stroke, or a solid one in the blend mode strokeBlend
QString writeShape(const QString &dir, bool colorOverlay, quint8 fillOpacity, bool dashed,
                   const QByteArray &strokeBlend = {})
{
    using namespace PF::detail;
    QHash<QByteArray, QVariant> ali {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "SoCo", var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } })) },
        { "vmsk", rectangleVectorMask(PF::FeatureRect) },
    };
    if (colorOverlay)
        // A color overlay is the effect that makes fill opacity a separate
        // value (computeEffectiveOpacity: hasEffects)
        ali.insert("lfx2", effects({ { "SoFi", var(descriptor("SoFi", {
            { "enab", true },
            { "present", true },
            { "showInDialog", true },
            { "Md  ", enumValue("BlnM", "Nrml") },
            { "Opct", unitFloat("#Prc", 100.0) },
            { "Clr ", rgb(Qt::green) },
        })) } }));
    if (fillOpacity != 255)
        ali.insert("iOpa", QVariant::fromValue(fillOpacity));
    if (dashed || !strokeBlend.isEmpty()) {
        const QPsdDescriptor d = descriptor("strokeStyle", {
            { "strokeStyleVersion", 2 },
            { "strokeEnabled", true },
            { "fillEnabled", true },
            { "strokeStyleLineWidth", unitFloat("#Pxl", 4.0) },
            { "strokeStyleLineDashOffset", unitFloat("#Pnt", 0.0) },
            { "strokeStyleMiterLimit", 100.0 },
            { "strokeStyleLineCapType", enumValue("strokeStyleLineCapType", "strokeStyleButtCap") },
            { "strokeStyleLineJoinType", enumValue("strokeStyleLineJoinType", "strokeStyleMiterJoin") },
            { "strokeStyleLineAlignment", enumValue("strokeStyleLineAlignment", "strokeStyleAlignInside") },
            { "strokeStyleScaleLock", false },
            { "strokeStyleStrokeAdjust", false },
            { "strokeStyleLineDashSet", dashed
                  ? QVariantList { unitFloat("#Nne", 4.0), unitFloat("#Nne", 2.0) } : QVariantList {} },
            { "strokeStyleBlendMode", enumValue("BlnM", dashed ? "Nrml"_ba : strokeBlend) },
            { "strokeStyleOpacity", unitFloat("#Prc", 100.0) },
            { "strokeStyleContent", var(descriptor("solidColorLayer", { { "Clr ", rgb(Qt::red) } })) },
            { "strokeStyleResolution", 72.0 },
        });
        QByteArray bytes = u32(16);
        QBuffer buf(&bytes);
        buf.open(QIODevice::Append);
        d.write(&buf);
        buf.close();
        QBuffer in(&bytes);
        in.open(QIODevice::ReadOnly);
        ali.insert("vstk", QVariant::fromValue(QPsdVectorStrokeData(&in, quint32(bytes.size()))));
    }
    const Layer shape = makeLayer(FeatureName, PF::FeatureRect, QColor(), ali, QPsdBlend::Normal, 255);
    return write(dir, u"silent_shape.psd"_s, { pixelLayer(), shape }, mergedImage(), nullptr);
}

// The bottom pixel layer with layers over it
QString writeLayers(const QString &dir, const QList<PF::detail::Layer> &layers)
{
    return PF::detail::write(dir, u"silent_layers.psd"_s, QList<PF::detail::Layer> { PF::detail::pixelLayer() } + layers,
                             PF::detail::mergedImage(), nullptr);
}

// A pixel layer at FeatureRect with a stroke effect; halfTransparent: its left half
// shows nothing
PF::detail::Layer strokedPixels(double strokeSize, bool halfTransparent)
{
    using namespace PF::detail;
    Layer layer = makeLayer(FeatureName, PF::FeatureRect, PF::EffectsShapeFillColor, {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "lfx2", effects({ { "FrFX", stroke(Qt::red, strokeSize) } }) },
    });
    if (halfTransparent) {
        const int half = PF::FeatureRect.width() / 2;
        layer.channels.setChannelData(QPsdChannelInfo::TransparencyMask,
            (QByteArray(half, '\0') + QByteArray(PF::FeatureRect.width() - half, '\xff')).repeated(PF::FeatureRect.height()));
    }
    return layer;
}

// A linear gradient fill of count colors, black and white in turn, each one
// hard-edged stripe of the same width, or a smooth ramp through them
QVariant linearGradientFill(int count, bool stripes)
{
    using namespace PF::detail;
    QVariantList colors;
    const auto stop = [&](int i, int location) {
        colors.append(var(descriptor("Clrt", {
            { "Clr ", rgb(i % 2 ? Qt::white : Qt::black) },
            { "Type", enumValue("Clry", "UsrS") },
            { "Lctn", location },
            { "Mdpn", 50 },
        })));
    };
    for (int i = 0; i < count; ++i) {
        if (stripes) {
            stop(i, 4096 * i / count);
            stop(i, 4096 * (i + 1) / count);
        } else {
            stop(i, 4096 * i / (count - 1));
        }
    }
    const auto opacity = [](int location) {
        return var(descriptor("TrnS", {
            { "Opct", unitFloat("#Prc", 100.0) }, { "Lctn", location }, { "Mdpn", 50 } }));
    };
    return var(descriptor("null", {
        { "Grad", var(descriptor("Grdn", {
              { "Nm  ", u"Silent"_s },
              { "GrdF", enumValue("GrdF", "CstS") },
              { "Intr", 0.0 },
              { "Clrs", colors },
              { "Trns", QVariantList { opacity(0), opacity(4096) } },
          })) },
        { "Angl", unitFloat("#Ang", 0.0) },
        { "Type", enumValue("GrdT", "Lnr ") },
        { "Algn", true },
        { "Scl ", unitFloat("#Prc", 100.0) },
    }));
}

} // namespace

class tst_PsdExporterLvglSilent : public QObject
{
    Q_OBJECT
private slots:
    void shapeFillOpacityWithEffects();
    void shapeDashedStroke();
    void textTracking();
    void textLeading();
    void keptLayersReportNothing();
    void flatColorEffects_data();
    void flatColorEffects();
    void blendInFadedGroup_data();
    void blendInFadedGroup();
    void pixelStrokeOutline();
    void strokeWithoutWidth_data();
    void strokeWithoutWidth();
    void vectorStrokeBlendMode();
    void knockout_data();
    void knockout();
    void gradientStops_data();
    void gradientStops();
    void textAttributes_data();
    void textAttributes();
    void textLigatures();
    void hiddenAdjustment_data();
    void hiddenAdjustment();

private:
    // Exports a PSD and checks what every case shares: the layer is still in
    // main_screen.c and no image file was written
    PA::ExportResult exportAndCheck(const QString &psd, const QString &attribute, bool expectReported = true)
    {
        QTemporaryDir out;
        PA::ExportResult r = PA::exportWith(PA::LVGL, psd, &out);
        [&] {
            QVERIFY2(r.ok, qPrintable(r.error));
            QVERIFY2(r.code.contains(u"main_screen"_s), "no generated code");
            QVERIFY2(PA::codeMentionsLayer(r.code, QString::fromLatin1(FeatureName))
                         || r.code.contains(u"lv_obj_create"_s) || r.code.contains(u"lv_label_create"_s),
                     "element missing from main_screen.c");
            // the ordinary pixel layer is the only image; nothing else is written
            QCOMPARE(r.images, QStringList { u"images/policy_pixel.png"_s });
            QCOMPARE(PA::isReported(r.unsupported, QString::fromLatin1(FeatureName), attribute), expectReported);
        }();
        return r;
    }
    QTemporaryDir m_dir;
};

void tst_PsdExporterLvglSilent::shapeFillOpacityWithEffects()
{
    QTemporaryDir dir;
    const QString psd = writeShape(dir.path(), true, 128, false);
    QVERIFY(!psd.isEmpty());
    const auto r = exportAndCheck(psd, u"fill opacity"_s);
    QVERIFY(r.code.contains(u"lv_obj_create"_s));
    // the same shape at full fill opacity reports no fill opacity
    const QString plain = writeShape(dir.path(), true, 255, false);
    exportAndCheck(plain, u"fill opacity"_s, false);
}

void tst_PsdExporterLvglSilent::shapeDashedStroke()
{
    QTemporaryDir dir;
    const QString psd = writeShape(dir.path(), false, 255, true);
    QVERIFY(!psd.isEmpty());
    const auto r = exportAndCheck(psd, u"stroke dash"_s);
    QVERIFY(r.code.contains(u"border_width"_s));
}

void tst_PsdExporterLvglSilent::textTracking()
{
    QTemporaryDir dir;
    // 20/1000 em at 24 pt: 0.48 px, which LVGL's whole-pixel letter space rounds away
    const QString psd = writeText(dir.path(), 20.0, 0.0, false);
    QVERIFY(!psd.isEmpty());
    const auto r = exportAndCheck(psd, u"tracking"_s);
    QVERIFY(r.code.contains(u"lv_label_create"_s));
}

void tst_PsdExporterLvglSilent::textLeading()
{
    QTemporaryDir dir;
    const QString psd = writeText(dir.path(), 0.0, 60.0, true);
    QVERIFY(!psd.isEmpty());
    // The leading of wrapped paragraph text is the label's line space now
    // (60 px - Montserrat 24's 27 px line height), so it is not reported
    const auto r = exportAndCheck(psd, u"leading"_s, false);
    QVERIFY(r.code.contains(u"lv_label_create"_s));
    QVERIFY(r.code.contains(u"lv_obj_set_style_text_line_space(obj_1, 33, 0)"_s));
}

void tst_PsdExporterLvglSilent::keptLayersReportNothing()
{
    QTemporaryDir dir;
    const QString psd = writeText(dir.path(), 0.0, 0.0, false);
    QVERIFY(!psd.isEmpty());
    exportAndCheck(psd, u"tracking"_s, false);
}

// A color overlay and a center inner glow over a
// layer of one flat color are drawn in the color Photoshop's blend gives;
// over any other layer, or where something else is painted between them, they
// stay reported.
void tst_PsdExporterLvglSilent::flatColorEffects_data()
{
    QTest::addColumn<QString>("kind");      // shape, image or uneven (an image of two colors)
    QTest::addColumn<QByteArray>("overlay"); // blend mode of a (255,0,128) 80% color overlay, empty for none
    QTest::addColumn<QByteArray>("glow");   // blend mode of a (255,255,200) 80% center glow, empty for none
    QTest::addColumn<QString>("variation"); // what else differs
    QTest::addColumn<QString>("color");     // the shape's bg_color, the image's recolor; empty for none
    QTest::addColumn<QString>("glowColor"); // empty: not drawn
    QTest::addColumn<QStringList>("reported");
    const QByteArray none;
    const QString plain;
    const QStringList overlayOmitted { u"color overlay effect"_s };
    const QStringList glowOmitted { u"inner glow effect"_s };
    const QStringList bothOmitted = overlayOmitted + glowOmitted;
    const QString fill = u"2850c8"_s; // EffectsShapeFillColor (40,80,200)

    // A shape's bg_color has the overlay's opacity mixed in
    QTest::newRow("shape normal") << u"shape"_s << "Nrml"_ba << none << plain << u"d4108e"_s << QString() << QStringList();
    QTest::newRow("shape multiply") << u"shape"_s << "Mltp"_ba << none << plain << u"281078"_s << QString() << QStringList();
    QTest::newRow("shape overlay") << u"shape"_s << "Ovrl"_ba << none << plain << u"4810c8"_s << QString() << QStringList();
    // An image is recolored to the same color
    QTest::newRow("image multiply") << u"image"_s << "Mltp"_ba << none << plain << u"281078"_s << QString() << QStringList();
    QTest::newRow("image overlay") << u"image"_s << "Ovrl"_ba << none << plain << u"4810c8"_s << QString() << QStringList();
    // The glow over the flat color, and over the flat color with its overlay
    QTest::newRow("shape glow screen") << u"shape"_s << none << "Scrn"_ba << plain << fill << u"fffff3"_s << QStringList();
    QTest::newRow("image glow multiply") << u"image"_s << none << "Mltp"_ba << plain << QString() << u"28509d"_s << QStringList();
    QTest::newRow("image overlay and glow") << u"image"_s << "Mltp"_ba << "Mltp"_ba << plain
                                            << u"281078"_s << u"28105e"_s << QStringList();
    QTest::newRow("glow layer opacity") << u"image"_s << none << "Scrn"_ba << u"layer opacity"_s
                                        << QString() << u"fffff3"_s << QStringList();

    QTest::newRow("uneven image") << u"uneven"_s << "Ovrl"_ba << "Scrn"_ba << plain << QString() << QString() << bothOmitted;
    QTest::newRow("hue overlay") << u"shape"_s << "H   "_ba << none << plain << fill << QString() << overlayOmitted;
    // Modes without a formula known to be Photoshop's, or faded in their own way
    QTest::newRow("soft light overlay") << u"shape"_s << "SftL"_ba << none << plain << fill << QString() << overlayOmitted;
    QTest::newRow("difference overlay") << u"image"_s << "Dfrn"_ba << none << plain << QString() << QString() << overlayOmitted;
    QTest::newRow("linear dodge glow") << u"image"_s << none << "linearDodge"_ba << plain << QString() << QString() << glowOmitted;
    // (|40 - 255|, 80, |200 - 128|)
    QTest::newRow("full difference overlay") << u"image"_s << "Dfrn"_ba << none << u"full overlay"_s
                                             << u"d75048"_s << QString() << QStringList();
    QTest::newRow("glow over omitted overlay") << u"image"_s << "H   "_ba << "Scrn"_ba << plain
                                               << QString() << QString() << bothOmitted;
    QTest::newRow("fill opacity") << u"image"_s << "Ovrl"_ba << "Scrn"_ba << u"fill opacity"_s
                                  << QString() << QString() << bothOmitted;
    QTest::newRow("multiply layer") << u"image"_s << "Ovrl"_ba << "Scrn"_ba << u"layer blend"_s
                                    << QString() << QString() << bothOmitted;
    QTest::newRow("precise glow") << u"image"_s << none << "Scrn"_ba << u"precise"_s << QString() << QString() << glowOmitted;
    QTest::newRow("choked glow") << u"image"_s << none << "Scrn"_ba << u"choke"_s << QString() << QString() << glowOmitted;
    // The range is calibrated at 100% only: drawn, the difference reported
    QTest::newRow("glow range 50") << u"image"_s << none << "Scrn"_ba << u"range"_s << QString() << u"fffff3"_s
                                   << QStringList { u"inner glow effect contour"_s };
    QTest::newRow("edge glow") << u"image"_s << none << "Scrn"_ba << u"edge"_s << QString() << QString() << glowOmitted;
    QTest::newRow("glow over satin") << u"image"_s << none << "Scrn"_ba << u"satin"_s
                                     << QString() << QString() << glowOmitted + QStringList { u"satin effect"_s };
}

void tst_PsdExporterLvglSilent::flatColorEffects()
{
    using namespace PF::detail;
    QFETCH(QString, kind);
    QFETCH(QByteArray, overlay);
    QFETCH(QByteArray, glow);
    QFETCH(QString, variation);
    QFETCH(QString, color);
    QFETCH(QString, glowColor);
    QFETCH(QStringList, reported);

    PF::detail::Items fx;
    if (!overlay.isEmpty())
        fx.append({ "SoFi", var(descriptor("SoFi", {
            { "enab", true },
            { "Md  ", enumValue("BlnM", overlay) },
            { "Opct", unitFloat("#Prc", variation == "full overlay"_L1 ? 100.0 : 80.0) },
            { "Clr ", rgb(QColor(255, 0, 128)) },
        })) });
    if (!glow.isEmpty())
        fx.append({ "IrGl", var(descriptor("IrGl", {
            { "enab", true },
            { "Md  ", enumValue("BlnM", glow) },
            { "Clr ", rgb(QColor(255, 255, 200)) },
            { "Opct", unitFloat("#Prc", 80.0) },
            { "GlwT", enumValue("BETE", variation == "precise"_L1 ? "PrBL" : "SfBL") },
            { "Ckmt", unitFloat("#Pxl", variation == "choke"_L1 ? 40.0 : 0.0) },
            { "blur", unitFloat("#Pxl", 10.0) },
            { "Inpr", unitFloat("#Prc", variation == "range"_L1 ? 50.0 : 100.0) },
            { "glwS", enumValue("IGSr", variation == "edge"_L1 ? "SrcE" : "SrcC") },
        })) });
    if (variation == "satin"_L1)
        fx.append({ "ChFX", var(descriptor("ChFX", {
            { "enab", true },
            { "Md  ", enumValue("BlnM", "Mltp") },
            { "Clr ", rgb(Qt::black) },
            { "Opct", unitFloat("#Prc", 50.0) },
            { "Invr", false },
            { "lagl", unitFloat("#Ang", 19.0) },
            { "Dstn", unitFloat("#Pxl", 11.0) },
            { "blur", unitFloat("#Pxl", 14.0) },
        })) });
    QHash<QByteArray, QVariant> ali {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "lfx2", effects(fx) },
    };
    if (kind == "shape"_L1) {
        ali.insert("SoCo", var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } })));
        ali.insert("vmsk", rectangleVectorMask(PF::FeatureRect));
    }
    if (variation == "fill opacity"_L1)
        ali.insert("iOpa", QVariant::fromValue(quint8(128)));
    Layer layer = makeLayer(FeatureName, PF::FeatureRect, kind == "shape"_L1 ? QColor() : PF::EffectsShapeFillColor, ali,
                            variation == "layer blend"_L1 ? QPsdBlend::Multiply : QPsdBlend::Normal,
                            variation == "layer opacity"_L1 ? 128 : 255);
    if (kind == "uneven"_L1) {
        QByteArray red(qsizetype(PF::FeatureRect.width()) * PF::FeatureRect.height(), char(PF::EffectsShapeFillColor.red()));
        red[0] = char(PF::EffectsShapeFillColor.red() + 1);
        layer.channels.setChannelData(QPsdChannelInfo::Red, red);
    }
    QTemporaryDir dir, out;
    const QString psd = write(dir.path(), u"flat.psd"_s, { pixelLayer(), layer }, mergedImage(), nullptr);
    QVERIFY(!psd.isEmpty());
    const auto r = PA::exportWith(PA::LVGL, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    // The pixel layers are the only images
    QCOMPARE(r.images.size(), kind == "shape"_L1 ? 1 : 2);
    for (const QString &attribute : { u"color overlay effect"_s, u"inner glow effect"_s,
                                       u"inner glow effect contour"_s, u"satin effect"_s })
        QCOMPARE(PA::isReported(r.unsupported, QString::fromLatin1(FeatureName), attribute), reported.contains(attribute));

    if (kind == "shape"_L1) {
        QVERIFY2(r.code.contains(u"style_bg_color(obj_1, lv_color_hex(0x%1)"_s.arg(color)), qPrintable(r.code));
    } else {
        QCOMPARE(r.code.contains(u"style_image_recolor("_s), !color.isEmpty());
        if (!color.isEmpty()) {
            QVERIFY2(r.code.contains(u"style_image_recolor(obj_1, lv_color_hex(0x%1)"_s.arg(color)), qPrintable(r.code));
            QVERIFY2(r.code.contains(u"style_image_recolor_opa(obj_1, 255,"_s), qPrintable(r.code));
        }
    }
    QCOMPARE(r.code.contains(u"style_shadow_width("_s), !glowColor.isEmpty());
    if (!glowColor.isEmpty()) {
        // The shadow, inset by the size in the layer's box, and the
        // background in its cut-out
        QVERIFY2(r.code.contains(u"lv_obj_set_pos(obj_2, 10, 10)"_s), qPrintable(r.code));
        QVERIFY2(r.code.contains(u"lv_obj_set_size(obj_2, 80, 80)"_s), qPrintable(r.code));
        QVERIFY2(r.code.contains(u"style_bg_opa(obj_2, 0,"_s), qPrintable(r.code));
        QVERIFY2(r.code.contains(u"style_shadow_color(obj_2, lv_color_hex(0x%1)"_s.arg(glowColor)), qPrintable(r.code));
        QVERIFY2(r.code.contains(u"style_shadow_opa(obj_2, 204,"_s), qPrintable(r.code));
        QVERIFY2(r.code.contains(u"lv_obj_set_pos(obj_3, 11, 11)"_s), qPrintable(r.code));
        QVERIFY2(r.code.contains(u"lv_obj_set_size(obj_3, 78, 78)"_s), qPrintable(r.code));
        QVERIFY2(r.code.contains(u"style_bg_color(obj_3, lv_color_hex(0x%1)"_s.arg(glowColor)), qPrintable(r.code));
        QVERIFY2(r.code.contains(u"style_bg_opa(obj_3, 204,"_s), qPrintable(r.code));
        // The layer opacity fades the layer and its glow as a whole
        QCOMPARE(r.code.contains(u"style_opa_layered(obj_1, 128,"_s), variation == "layer opacity"_L1);
        QVERIFY(!r.code.contains(u"style_opa("_s));
    }
}

// A Pass Through group below 100% is an LVGL layer of its own: a blend mode in
// it would blend with that empty layer, not with what lies beneath the group
void tst_PsdExporterLvglSilent::blendInFadedGroup_data()
{
    QTest::addColumn<int>("groupOpacity");
    QTest::addColumn<QByteArray>("groupBlend");
    QTest::addColumn<QString>("beneath"); // another layer of the group beneath the child
    QTest::addColumn<QPsdBlend::Mode>("mode");
    QTest::addColumn<bool>("reported");
    QTest::newRow("faded") << 128 << "pass"_ba << QString() << QPsdBlend::Multiply << true;
    QTest::newRow("faded, over a part") << 128 << "pass"_ba << u"part"_s << QPsdBlend::Multiply << true;
    QTest::newRow("faded, several passes") << 128 << "pass"_ba << QString() << QPsdBlend::Screen << true;
    QTest::newRow("faded, fitted") << 128 << "pass"_ba << QString() << QPsdBlend::Hue << true;
    // The group has the whole backdrop itself
    QTest::newRow("faded, over a whole layer") << 128 << "pass"_ba << u"whole"_s << QPsdBlend::Multiply << false;
    QTest::newRow("opaque") << 255 << "pass"_ba << QString() << QPsdBlend::Multiply << false;
    // Isolated in Photoshop too: nothing to blend with
    QTest::newRow("isolated") << 128 << "norm"_ba << QString() << QPsdBlend::Multiply << false;
}

void tst_PsdExporterLvglSilent::blendInFadedGroup()
{
    using namespace PF::detail;
    QFETCH(int, groupOpacity);
    QFETCH(QByteArray, groupBlend);
    QFETCH(QString, beneath);
    QFETCH(QPsdBlend::Mode, mode);
    QFETCH(bool, reported);
    const auto divider = [](QPsdSectionDividerSetting::Type type, QPsdBlend::Mode key) {
        QPsdSectionDividerSetting s;
        s.setType(type);
        s.setKey(key);
        return QVariant::fromValue(s);
    };
    const QPsdBlend::Mode groupMode = groupBlend == "pass" ? QPsdBlend::PassThrough : QPsdBlend::Normal;
    QList<Layer> layers { makeLayer("</Layer group>", QRect(), QColor(), {
        { "lyid", layerId(20) },
        { "lsct", divider(QPsdSectionDividerSetting::BoundingSectionDivider, QPsdBlend::Normal) } }) };
    if (!beneath.isEmpty()) {
        const QRect &r = PF::FeatureRect;
        layers.append(makeLayer("Beneath", beneath == "whole"_L1 ? r : r.adjusted(0, 0, -20, 0), Qt::yellow,
                                { { "lyid", layerId(21) } }));
    }
    layers.append(makeLayer(FeatureName, PF::FeatureRect, PF::EffectsShapeFillColor,
                            { { "lyid", layerId(PF::FeatureLayerId) } }, mode));
    layers.append(makeLayer("Group", QRect(), QColor(), {
        { "lyid", layerId(22) },
        { "lsct", divider(QPsdSectionDividerSetting::OpenFolder, groupMode) } }, groupMode, quint8(groupOpacity)));

    QTemporaryDir dir, out;
    const QString psd = writeLayers(dir.path(), layers);
    QVERIFY(!psd.isEmpty());
    const auto r = PA::exportWith(PA::LVGL, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    const QString attribute = mode == QPsdBlend::Multiply ? u"blend mode Multiply"_s
            : mode == QPsdBlend::Screen ? u"blend mode Screen"_s : u"blend mode Hue"_s;
    QCOMPARE(PA::isReported(r.unsupported, QString::fromLatin1(FeatureName), attribute), reported);
    QCOMPARE(r.code.contains(u"style_opa_layered("_s), groupOpacity < 255);
    // No other blend stands in for a reported one; the layer itself stays
    QCOMPARE(r.code.contains(u"LV_BLEND_MODE_"_s), !reported && groupMode == QPsdBlend::PassThrough);
    QVERIFY(r.code.contains(u"silent_feature"_s));
}

// An LVGL border is a rectangle around the layer's box: no stroke of any other
// outline
void tst_PsdExporterLvglSilent::pixelStrokeOutline()
{
    static const QRegularExpression border(u"style_border_width\\(\\w+, [1-9]"_s);
    for (const bool transparent : { true, false }) {
        QTemporaryDir dir, out;
        const QString psd = writeLayers(dir.path(), { strokedPixels(4, transparent) });
        QVERIFY(!psd.isEmpty());
        const auto r = PA::exportWith(PA::LVGL, psd, &out);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(PA::isReported(r.unsupported, QString::fromLatin1(FeatureName), u"stroke effect"_s), transparent);
        QCOMPARE(r.code.contains(border), !transparent);
        QCOMPARE(r.images.size(), 2); // the two pixel layers
    }
}

// A stroke effect whose width rounds to 0 px is lost; one of no width is not
void tst_PsdExporterLvglSilent::strokeWithoutWidth_data()
{
    QTest::addColumn<bool>("shape");
    QTest::addColumn<double>("size");
    QTest::addColumn<bool>("reported");
    QTest::newRow("shape 0.4 px") << true << 0.4 << true;
    QTest::newRow("shape 0 px") << true << 0.0 << false;
    QTest::newRow("pixels 0.4 px") << false << 0.4 << true;
    QTest::newRow("pixels 0 px") << false << 0.0 << false;
    QTest::newRow("shape 2 px") << true << 2.0 << false;
}

void tst_PsdExporterLvglSilent::strokeWithoutWidth()
{
    using namespace PF::detail;
    QFETCH(bool, shape);
    QFETCH(double, size);
    QFETCH(bool, reported);
    const Layer layer = shape
            ? makeLayer(FeatureName, PF::FeatureRect, QColor(), {
                  { "lyid", layerId(PF::FeatureLayerId) },
                  { "SoCo", var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } })) },
                  { "vmsk", rectangleVectorMask(PF::FeatureRect) },
                  { "lfx2", effects({ { "FrFX", stroke(Qt::red, size) } }) },
              })
            : strokedPixels(size, false);
    QTemporaryDir dir, out;
    const QString psd = writeLayers(dir.path(), { layer });
    QVERIFY(!psd.isEmpty());
    const auto r = PA::exportWith(PA::LVGL, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(PA::isReported(r.unsupported, QString::fromLatin1(FeatureName), u"stroke effect"_s), reported);
}

void tst_PsdExporterLvglSilent::vectorStrokeBlendMode()
{
    for (const QByteArray &mode : { "Mltp"_ba, "Nrml"_ba }) {
        QTemporaryDir dir;
        const QString psd = writeShape(dir.path(), false, 255, false, mode);
        QVERIFY(!psd.isEmpty());
        const auto r = exportAndCheck(psd, u"stroke blend mode Multiply"_s, mode == "Mltp");
        // The stroke itself is drawn
        QVERIFY(r.code.contains(u"border_width"_s));
    }
}

void tst_PsdExporterLvglSilent::knockout_data()
{
    QTest::addColumn<int>("value");
    QTest::newRow("none") << 0;
    QTest::newRow("shallow") << 1;
    QTest::newRow("deep") << 2;
}

void tst_PsdExporterLvglSilent::knockout()
{
    using namespace PF::detail;
    QFETCH(int, value);
    QTemporaryDir dir, out;
    const QString psd = writeLayers(dir.path(), { makeLayer(FeatureName, PF::FeatureRect, PF::EffectsShapeFillColor, {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "iOpa", QVariant::fromValue(quint8(128)) },
        { "knko", QVariant::fromValue(quint8(value)) },
    }) });
    QVERIFY(!psd.isEmpty());
    const auto r = PA::exportWith(PA::LVGL, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(PA::isReported(r.unsupported, QString::fromLatin1(FeatureName), u"knockout"_s), value != 0);
}

// LVGL's gradients have 8 stops
void tst_PsdExporterLvglSilent::gradientStops_data()
{
    QTest::addColumn<int>("colors");
    QTest::addColumn<bool>("stripes");
    QTest::addColumn<bool>("reported");
    QTest::newRow("2 colors") << 2 << false << false;
    QTest::newRow("8 colors") << 8 << false << false;
    QTest::newRow("12 colors") << 12 << false << true;
    QTest::newRow("4 stripes") << 4 << true << false;
    QTest::newRow("12 stripes") << 12 << true << true;
}

void tst_PsdExporterLvglSilent::gradientStops()
{
    using namespace PF::detail;
    QFETCH(int, colors);
    QFETCH(bool, stripes);
    QFETCH(bool, reported);
    QTemporaryDir dir, out;
    const QString psd = writeLayers(dir.path(), { makeLayer(FeatureName, PF::FeatureRect, QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "GdFl", linearGradientFill(colors, stripes) },
        { "vmsk", rectangleVectorMask(PF::FeatureRect) },
    }) });
    QVERIFY(!psd.isEmpty());
    const auto r = PA::exportWith(PA::LVGL, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(r.code.contains(u"lv_grad_linear_init("_s));
    QCOMPARE(PA::isReported(r.unsupported, QString::fromLatin1(FeatureName), u"gradient fill stops"_s), reported);
}

void tst_PsdExporterLvglSilent::textAttributes_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<QCborMap>("style");
    QTest::addColumn<QCborMap>("paragraph");
    QTest::addColumn<QCborMap>("secondStyle");
    QTest::addColumn<int>("secondAt");
    QTest::addColumn<QString>("attribute");
    QTest::addColumn<bool>("reported");
    const QString two = u"One\rTwo"_s;
    const QString indent = u"paragraph indent"_s;
    const QString spacing = u"paragraph spacing"_s;
    const QString leading = u"mixed leading"_s;
    const QCborMap none;

    for (const auto &key : { u"FirstLineIndent"_s, u"StartIndent"_s, u"EndIndent"_s })
        QTest::newRow(qPrintable(key)) << two << none << QCborMap { { key, 12.0 } } << none << 0 << indent << true;
    QTest::newRow("no indent") << two << none << none << none << 0 << indent << false;

    QTest::newRow("SpaceBefore") << two << none << QCborMap { { u"SpaceBefore"_s, 10.0 } } << none << 0 << spacing << true;
    QTest::newRow("SpaceAfter") << two << none << QCborMap { { u"SpaceAfter"_s, 10.0 } } << none << 0 << spacing << true;
    // Nothing to keep apart: one paragraph, or a line break inside one
    QTest::newRow("one paragraph") << u"One"_s << none << QCborMap { { u"SpaceAfter"_s, 10.0 } } << none << 0
                                   << spacing << false;
    QTest::newRow("line break") << u"One\x03Two"_s << none << QCborMap { { u"SpaceAfter"_s, 10.0 } } << none << 0
                                << spacing << false;

    const QCborMap large { { u"FontSize"_s, 48.0 } };
    QTest::newRow("auto leading, second line larger") << two << none << none << large << 4 << leading << true;
    QTest::newRow("auto leading, one line") << u"One Two"_s << none << none << large << 4 << leading << false;
    QTest::newRow("auto leading, one size") << two << none << none << none << 0 << leading << false;
}

void tst_PsdExporterLvglSilent::textAttributes()
{
    QFETCH(QString, text);
    QFETCH(QCborMap, style);
    QFETCH(QCborMap, paragraph);
    QFETCH(QCborMap, secondStyle);
    QFETCH(int, secondAt);
    QFETCH(QString, attribute);
    QFETCH(bool, reported);
    QTemporaryDir dir;
    const QString psd = writeText(dir.path(), 0.0, 0.0, false, text, { style, paragraph, secondStyle, secondAt });
    QVERIFY(!psd.isEmpty());
    exportAndCheck(psd, attribute, reported);
}

// LVGL draws one glyph per character, so a ligature is lost. The text's font
// is not on every host: its ligatures are not known then, and only Discretionary
// Ligatures, off by default, count
void tst_PsdExporterLvglSilent::textLigatures()
{
    const auto check = [&](const QString &text, const QString &font, const QCborMap &style, bool reported) {
        TextExtras extras;
        extras.style = style;
        extras.font = font;
        QTemporaryDir dir;
        const QString psd = writeText(dir.path(), 0.0, 0.0, false, text, extras);
        QVERIFY(!psd.isEmpty());
        exportAndCheck(psd, u"ligatures"_s, reported);
    };
    const QString missing = u"NoSuchFont-Regular"_s;
    check(u"Policy"_s, missing, {}, false);
    check(u"Policy"_s, missing, { { u"DiscretionaryLigatures"_s, true } }, true);

    // Roboto has the ligature fi
    if (QFontInfo(QFont(u"Roboto"_s)).family() != "Roboto"_L1)
        QSKIP("Roboto is not installed");
    const QString installed = u"Roboto-Regular"_s;
    check(u"fit"_s, installed, {}, true);
    check(u"fit"_s, installed, { { u"Ligatures"_s, false } }, false); // drawn without, as asked for
    check(u"cat"_s, installed, {}, false);
}

// A hidden adjustment layer changes nothing, so nothing is lost
void tst_PsdExporterLvglSilent::hiddenAdjustment_data()
{
    QTest::addColumn<bool>("hidden");
    QTest::newRow("visible") << false;
    QTest::newRow("hidden") << true;
}

void tst_PsdExporterLvglSilent::hiddenAdjustment()
{
    using namespace PF::detail;
    QFETCH(bool, hidden);
    Layer grain = makeLayer(FeatureName, QRect(), QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "grnA", QByteArray(4, '\0') },
    });
    grain.record.setFlags(hidden ? 0x1a : 0x18);
    QTemporaryDir dir, out;
    const QString psd = writeLayers(dir.path(), { grain });
    QVERIFY(!psd.isEmpty());
    const auto r = PA::exportWith(PA::LVGL, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(PA::isReported(r.unsupported, QString::fromLatin1(FeatureName), u"adjustment layer Grain"_s), !hidden);
    QCOMPARE(r.unsupported.size(), hidden ? 0 : 1);
}

QTEST_MAIN(tst_PsdExporterLvglSilent)
#include "tst_psdexporter_lvgl_silent.moc"
