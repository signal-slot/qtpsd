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
#include <QtCore/QTemporaryDir>
#include <QtPsdCore/QPsdVectorStrokeData>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

namespace {

constexpr char FeatureName[] = "Silent Feature";

// A text layer like PolicyFixtures::writeTextStroke's, with tracking, leading
// and paragraph (box) text as options
QVariant typeTool(const QString &text, const QPointF &origin, const QRectF &bounds,
                  double tracking, double leading, bool paragraph)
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
    const qint64 length = text.size() + 1;
    QCborMap engineDict {
        { u"Editor"_s, QCborMap { { u"Text"_s, text + u'\r' } } },
        { u"ParagraphRun"_s, QCborMap {
              { u"RunArray"_s, QCborArray { QCborMap {
                    { u"ParagraphSheet"_s, QCborMap {
                          { u"DefaultStyleSheet"_s, 0 },
                          { u"Properties"_s, QCborMap { { u"Justification"_s, 0 } } },
                      } },
                } } },
              { u"RunLengthArray"_s, QCborArray { length } },
              { u"IsJoinable"_s, 1 },
          } },
        { u"StyleRun"_s, QCborMap {
              { u"RunArray"_s, QCborArray { QCborMap {
                    { u"StyleSheet"_s, QCborMap { { u"StyleSheetData"_s, styleData } } },
                } } },
              { u"RunLengthArray"_s, QCborArray { length } },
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
              { u"Name"_s, u"ArialMT"_s },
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

QString writeText(const QString &dir, double tracking, double leading, bool paragraph)
{
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    const QRect rect = bounds.translated(origin).toAlignedRect();
    const auto layer = PF::detail::makeLayer(FeatureName, rect, QColor(), {
        { "lyid", PF::detail::layerId(PF::FeatureLayerId) },
        { "TySh", typeTool(u"Policy"_s, origin, bounds, tracking, leading, paragraph) },
    });
    return PF::detail::write(dir, u"silent_text.psd"_s, { PF::detail::pixelLayer(), layer },
                             PF::detail::mergedImage(), nullptr);
}

// A shape layer with a solid fill, optionally a color overlay, a fill opacity and
// a dashed vector stroke
QString writeShape(const QString &dir, bool colorOverlay, quint8 fillOpacity, bool dashed)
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
    if (dashed) {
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
            { "strokeStyleLineDashSet", QVariantList { unitFloat("#Nne", 4.0), unitFloat("#Nne", 2.0) } },
            { "strokeStyleBlendMode", enumValue("BlnM", "Nrml") },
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

QTEST_MAIN(tst_PsdExporterLvglSilent)
#include "tst_psdexporter_lvgl_silent.moc"
