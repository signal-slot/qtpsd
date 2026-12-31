// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// No-rasterization policy (owner, 2026-12-23) for the two image writes of the
// QML exporters that no other item removed (raster-orphans, inventory Q3 and
// Q7):
// - warped text and text with color emoji used to be baked from the layer
//   raster into an Image; now the Text stays, "text warp" is reported and
//   Qt for MCUs, whose fonts cannot draw emoji, reports "emoji glyphs"
// - a clipped layer used to be baked, cut by its base layer's alpha, into an
//   Image; now its own native element stays, masked natively in Qt Quick
//   and with "clipping mask" reported where the target has no mask
// In every case no image of the layer is written: the images are the same
// as those of the same document without the feature.
//
// The fixtures are written with QPsdWriter (policyfixtures.h) and are no
// ground truth; nothing here compares pixels.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

namespace {
constexpr char WarpedTextLayerName[] = "Policy Warped Text";
constexpr char EmojiTextLayerName[] = "Policy Emoji Text";
constexpr char ClippedShapeLayerName[] = "Policy Clipped Shape";
constexpr char ClippedTextLayerName[] = "Policy Clipped Text";
const QColor ClippedShapeColor(200, 40, 120);
const QPointF TextOrigin(40, 100);
const QRectF TextBounds(QPointF(0, -24), QPointF(120, 6));
}

class tst_PsdExporterPolicyQtQuickOrphans : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void warpedText_data();
    void warpedText();
    void emojiText_data();
    void emojiText();
    void clippedShape_data();
    void clippedShape();
    void clippedText_data();
    void clippedText();

private:
    QString m_warpedText, m_emojiText, m_plainText;
    QString m_clippedShape, m_plainShape;
    QString m_clippedText, m_plainClipText;
    QTemporaryDir m_dir;
};

static void addVariants()
{
    QTest::addColumn<int>("exporter");
    QTest::newRow(PA::label(PA::QtQuick)) << int(PA::QtQuick);
    QTest::newRow(PA::label(PA::QtQuickNoGPU)) << int(PA::QtQuickNoGPU);
    QTest::newRow(PA::label(PA::QtForMCU)) << int(PA::QtForMCU);
}

static PA::ExportResult exportOf(int exporter, const QString &psd)
{
    QTemporaryDir out;
    return PA::exportWith(PA::Exporter(exporter), psd, &out);
}

// TySh of a text layer with `text`; with `warpStyle` other than warpNone the
// text is warped (Photoshop's Warp Text)
static QVariant textTool(const QString &text, const QByteArray &warpStyle = "warpNone")
{
    using namespace PF::detail;
    QPsdTypeToolObjectSetting tysh = typeTool(text, TextOrigin, TextBounds).value<QPsdTypeToolObjectSetting>();
    tysh.setWarpData(descriptor("warp", {
        { "warpStyle", enumValue("warpStyle", warpStyle) },
        { "warpValue", warpStyle == "warpNone" ? 0.0 : 50.0 },
        { "warpPerspective", 0.0 },
        { "warpPerspectiveOther", 0.0 },
        { "warpRotate", enumValue("Ornt", "Hrzn") },
    }));
    return QVariant::fromValue(tysh);
}

static PF::detail::Layer textLayer(const QByteArray &name, const QVariant &tysh)
{
    using namespace PF::detail;
    return makeLayer(name, TextBounds.translated(TextOrigin).toAlignedRect(), QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "TySh", tysh },
    });
}

static PF::detail::Layer shapeLayer(const QByteArray &name, quint32 id)
{
    using namespace PF::detail;
    const QVariant soco = var(descriptor("null", { { "Clr ", rgb(ClippedShapeColor) } }));
    return makeLayer(name, PF::FeatureRect, QColor(), {
        { "lyid", layerId(id) },
        { "SoCo", soco },
        { "vmsk", rectangleVectorMask(PF::FeatureRect) },
    });
}

static PF::detail::Layer clipped(PF::detail::Layer layer)
{
    layer.record.setClipping(QPsdLayerRecord::NonBase);
    return layer;
}

void tst_PsdExporterPolicyQtQuickOrphans::initTestCase()
{
    QVERIFY(m_dir.isValid());
    using namespace PF::detail;
    const QString text = QString::fromLatin1(PF::TextContent);
    const QString emoji = text + u" "_s + QString::fromUcs4(U"\U0001F600");
    QString error;
    auto writeFile = [&](const QString &fileName, const QList<Layer> &layers) {
        const QString path = write(m_dir.path(), fileName, layers, mergedImage(), &error);
        if (path.isEmpty())
            qWarning("%s: %s", qPrintable(fileName), qPrintable(error));
        return path;
    };

    m_warpedText = writeFile(u"warped_text.psd"_s,
                             { pixelLayer(), textLayer(WarpedTextLayerName, textTool(text, "warpArc")) });
    m_plainText = writeFile(u"plain_text.psd"_s,
                            { pixelLayer(), textLayer(WarpedTextLayerName, textTool(text)) });
    m_emojiText = writeFile(u"emoji_text.psd"_s,
                            { pixelLayer(), textLayer(EmojiTextLayerName, textTool(emoji)) });

    // A shape and a text clipped to the pixel layer under them, and the same
    // documents without the clip
    m_clippedShape = writeFile(u"clipped_shape.psd"_s,
                               { pixelLayer(), clipped(shapeLayer(ClippedShapeLayerName, PF::FeatureLayerId)) });
    m_plainShape = writeFile(u"plain_shape.psd"_s,
                             { pixelLayer(), shapeLayer(ClippedShapeLayerName, PF::FeatureLayerId) });
    m_clippedText = writeFile(u"clipped_text.psd"_s,
                              { pixelLayer(), clipped(textLayer(ClippedTextLayerName, textTool(text))) });
    m_plainClipText = writeFile(u"plain_clip_text.psd"_s,
                                { pixelLayer(), textLayer(ClippedTextLayerName, textTool(text)) });
    for (const QString &path : { m_warpedText, m_plainText, m_emojiText, m_clippedShape,
                                 m_plainShape, m_clippedText, m_plainClipText })
        QVERIFY(!path.isEmpty());
}

void tst_PsdExporterPolicyQtQuickOrphans::warpedText_data() { addVariants(); }

// Warped text: no image. Where no shader runs (NoGPU, Qt for MCUs) the same
// Text as without the warp, the warp reported. Qt Quick keeps the Text and
// bends it at runtime with a ShaderEffect (textwarp.vert.qsb), unreported.
void tst_PsdExporterPolicyQtQuickOrphans::warpedText()
{
    QFETCH(int, exporter);
    const PA::ExportResult r = exportOf(exporter, m_warpedText);
    const PA::ExportResult base = exportOf(exporter, m_plainText);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(base.ok, qPrintable(base.error));

    const QString layer = QString::fromLatin1(WarpedTextLayerName);
    QVERIFY(r.code.contains(u"text: \"%1\""_s.arg(QLatin1StringView(PF::TextContent))));
    if (exporter == int(PA::QtQuick)) {
        QVERIFY2(r.code.contains(u"vertexShader: \"textwarp.vert.qsb\""_s), qPrintable(r.code));
        QVERIFY(!PA::isReported(r.unsupported, layer, u"text warp"_s));
    } else {
        QCOMPARE(r.code, base.code);
        QVERIFY(PA::isReported(r.unsupported, layer, u"text warp"_s));
    }
    QVERIFY(!base.code.contains(u"textwarp"_s));
    QVERIFY(!PA::isReported(base.unsupported, layer, u"text warp"_s));
    QCOMPARE(r.images, base.images);
}

void tst_PsdExporterPolicyQtQuickOrphans::emojiText_data() { addVariants(); }

// Text with a color emoji: still a Text carrying the emoji character, no
// image. Qt Quick draws the emoji through its font fallback; only Qt for
// MCUs reports the glyphs
void tst_PsdExporterPolicyQtQuickOrphans::emojiText()
{
    QFETCH(int, exporter);
    const PA::ExportResult r = exportOf(exporter, m_emojiText);
    const PA::ExportResult base = exportOf(exporter, m_plainText);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(base.ok, qPrintable(base.error));

    const QString layer = QString::fromLatin1(EmojiTextLayerName);
    QVERIFY(r.code.contains(QString::fromUcs4(U"\U0001F600")));
    QVERIFY(r.code.contains(u"Text {"_s));
    // The only Image is the pixel layer's, as without the emoji
    QCOMPARE(r.code.count(u"Image {"_s), base.code.count(u"Image {"_s));
    QCOMPARE(PA::isReported(r.unsupported, layer, u"emoji glyphs"_s), exporter == int(PA::QtForMCU));
    QCOMPARE(r.images, base.images);
}

// The clip of a clipped layer: Qt Quick masks the layer's own element
// natively by its base layer (ShaderEffectSource + MultiEffect mask) and
// reports nothing; NoGPU and Qt for MCUs have no mask, so they emit the same
// element as without the clip and report "clipping mask". Neither writes an
// image of the layer.
static void verifyClip(int exporter, const PA::ExportResult &r, const PA::ExportResult &base,
                       const QString &layer)
{
    if (exporter == int(PA::QtQuick)) {
        QVERIFY(r.code.contains(u"ShaderEffectSource {"_s));
        QVERIFY(r.code.contains(u"MultiEffect {"_s));
        QVERIFY(r.code.contains(u"maskEnabled: true"_s));
        QVERIFY(!PA::isReported(r.unsupported, layer, u"clipping mask"_s));
    } else {
        QCOMPARE(r.code, base.code);
        QVERIFY(PA::isReported(r.unsupported, layer, u"clipping mask"_s));
    }
    QCOMPARE(r.images, base.images);
}

void tst_PsdExporterPolicyQtQuickOrphans::clippedShape_data() { addVariants(); }

// Clipped shape layer: the same native Rectangle as without the clip, the
// clip reported, no image of the layer
void tst_PsdExporterPolicyQtQuickOrphans::clippedShape()
{
    QFETCH(int, exporter);
    const PA::ExportResult r = exportOf(exporter, m_clippedShape);
    const PA::ExportResult base = exportOf(exporter, m_plainShape);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(base.ok, qPrintable(base.error));

    const QString layer = QString::fromLatin1(ClippedShapeLayerName);
    QVERIFY(r.code.contains(u"Rectangle {"_s));
    QVERIFY(r.code.contains(ClippedShapeColor.name(QColor::HexArgb), Qt::CaseInsensitive));
    verifyClip(exporter, r, base, layer);
    QVERIFY(!PA::isReported(base.unsupported, layer, u"clipping mask"_s));
}

void tst_PsdExporterPolicyQtQuickOrphans::clippedText_data() { addVariants(); }

// Clipped text layer: the Text stays, the clip is reported, no image
void tst_PsdExporterPolicyQtQuickOrphans::clippedText()
{
    QFETCH(int, exporter);
    const PA::ExportResult r = exportOf(exporter, m_clippedText);
    const PA::ExportResult base = exportOf(exporter, m_plainClipText);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(base.ok, qPrintable(base.error));

    const QString layer = QString::fromLatin1(ClippedTextLayerName);
    QVERIFY(r.code.contains(u"text: \"%1\""_s.arg(QLatin1StringView(PF::TextContent))));
    verifyClip(exporter, r, base, layer);
}

QTEST_MAIN(tst_PsdExporterPolicyQtQuickOrphans)
#include "tst_psdexporter_policy_qtquick_orphans.moc"
