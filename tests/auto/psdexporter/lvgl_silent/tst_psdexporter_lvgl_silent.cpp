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

QTEST_MAIN(tst_PsdExporterLvglSilent)
#include "tst_psdexporter_lvgl_silent.moc"
