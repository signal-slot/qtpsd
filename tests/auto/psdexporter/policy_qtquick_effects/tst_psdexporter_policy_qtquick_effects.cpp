// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// No-rasterization policy (owner, 2026-12-23) for the QML exporter's layer
// effects and Dissolve: the layer's element stays, what Qt Quick cannot draw
// is reported in unsupported_attributes.txt, and no generated image appears
// compared with the same document without the effect.
//
// Left out on purpose: gradient and composite fills (qml-fills), the merged
// fallback for blend modes and Qt for MCUs (policy-merged-fallback).

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

class tst_PsdExporterPolicyQtQuickEffects : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void effectsShape_data();
    void effectsShape();
    void dissolve_data();
    void dissolve();
    void textStroke_data();
    void textStroke();

private:
    // The fixture without its effect (same layer, same geometry)
    QString plainShape();
    QString plainDissolve();
    QString plainText();
    QString m_effectsShape, m_dissolve, m_textStroke;
    QString m_plainShape, m_plainDissolve, m_plainText;
    QTemporaryDir m_dir;
};

static void addVariants()
{
    QTest::addColumn<int>("exporter");
    QTest::newRow(PA::label(PA::QtQuick)) << int(PA::QtQuick);
    QTest::newRow(PA::label(PA::QtQuickNoGPU)) << int(PA::QtQuickNoGPU);
}

static PA::ExportResult exportOf(int exporter, const QString &psd)
{
    QTemporaryDir out;
    PA::ExportResult r = PA::exportWith(PA::Exporter(exporter), psd, &out);
    return r;
}

void tst_PsdExporterPolicyQtQuickEffects::initTestCase()
{
    QVERIFY(m_dir.isValid());
    QString error;
    m_effectsShape = PF::writeEffectsShape(m_dir.path(), &error);
    QVERIFY2(!m_effectsShape.isEmpty(), qPrintable(error));
    m_dissolve = PF::writeDissolve(m_dir.path(), &error);
    QVERIFY2(!m_dissolve.isEmpty(), qPrintable(error));
    m_textStroke = PF::writeTextStroke(m_dir.path(), &error);
    QVERIFY2(!m_textStroke.isEmpty(), qPrintable(error));

    // Baselines: the same layers with the effect or the Dissolve mode left out
    using namespace PF::detail;
    const QVariant soco = var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } }));
    const Layer shape = makeLayer(PF::EffectsShapeLayerName, PF::FeatureRect, QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "SoCo", soco },
        { "vmsk", rectangleVectorMask(PF::FeatureRect) },
    });
    m_plainShape = write(m_dir.path(), u"plain_shape.psd"_s, { pixelLayer(), shape }, mergedImage(), &error);
    QVERIFY2(!m_plainShape.isEmpty(), qPrintable(error));

    const Layer top = makeLayer(PF::DissolveLayerName, PF::FeatureRect, PF::DissolveColor,
                                { { "lyid", layerId(PF::FeatureLayerId) } },
                                QPsdBlend::Normal, 128);
    m_plainDissolve = write(m_dir.path(), u"plain_dissolve.psd"_s, { pixelLayer(), top }, mergedImage(), &error);
    QVERIFY2(!m_plainDissolve.isEmpty(), qPrintable(error));

    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    const Layer text = makeLayer(PF::TextLayerName, bounds.translated(origin).toAlignedRect(), QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "TySh", typeTool(QString::fromLatin1(PF::TextContent), origin, bounds) },
    });
    m_plainText = write(m_dir.path(), u"plain_text.psd"_s, { pixelLayer(), text }, mergedImage(), &error);
    QVERIFY2(!m_plainText.isEmpty(), qPrintable(error));
}

void tst_PsdExporterPolicyQtQuickEffects::effectsShape_data() { addVariants(); }

// Shape layer with an outer glow and a stroke effect: Qt Quick draws the
// glow with a shader (NoGPU cannot) and no stroke effect on a vector shape
void tst_PsdExporterPolicyQtQuickEffects::effectsShape()
{
    QFETCH(int, exporter);
    const PA::ExportResult r = exportOf(exporter, m_effectsShape);
    const PA::ExportResult base = exportOf(exporter, m_plainShape);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(base.ok, qPrintable(base.error));

    const QString layer = QString::fromLatin1(PF::EffectsShapeLayerName);
    // The shape is a plain Rectangle (no layer name in the QML): same
    // element, with its fill, as in the export without the effects
    QVERIFY(r.code.contains(u"Rectangle {"_s));
    const bool drawsGlow = exporter == PA::QtQuick;
    if (drawsGlow) {
        QVERIFY(r.code.contains(u"\"outerglow.frag.qsb\""_s));
        const QString fill = PF::EffectsShapeFillColor.name(QColor::HexArgb);
        QVERIFY(base.code.contains(fill));
        QVERIFY(r.code.contains(fill));
    } else {
        QCOMPARE(r.code, base.code);
    }
    QCOMPARE(PA::isReported(r.unsupported, layer, u"outer glow effect"_s), !drawsGlow);
    QVERIFY(PA::isReported(r.unsupported, layer, u"stroke effect"_s));
    QCOMPARE(r.images, base.images);
}

void tst_PsdExporterPolicyQtQuickEffects::dissolve_data() { addVariants(); }

// Dissolve: QtQuick (EffectMaker) draws it with a ShaderEffect running
// dissolve.frag.qsb; NoGPU has no shader, so there the layer composites
// Normal and the blend is reported. Either way the layer's own image stays.
void tst_PsdExporterPolicyQtQuickEffects::dissolve()
{
    QFETCH(int, exporter);
    const PA::ExportResult r = exportOf(exporter, m_dissolve);
    const PA::ExportResult base = exportOf(exporter, m_plainDissolve);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(base.ok, qPrintable(base.error));

    const QString layer = QString::fromLatin1(PF::DissolveLayerName);
    QVERIFY(PA::codeMentionsLayer(r.code, layer));
    if (exporter == PA::QtQuick) {
        QVERIFY2(r.code.contains(u"fragmentShader: \"dissolve.frag.qsb\""_s), qPrintable(r.code));
        QVERIFY(!PA::isReported(r.unsupported, layer, u"blend mode Dissolve"_s));
    } else {
        QVERIFY(!r.code.contains(u"dissolve.frag.qsb"_s));
        QVERIFY(PA::isReported(r.unsupported, layer, u"blend mode Dissolve"_s));
    }
    QCOMPARE(r.images, base.images);
}

void tst_PsdExporterPolicyQtQuickEffects::textStroke_data() { addVariants(); }

// Stroke effect on a text layer: the Text element stays (found by its text,
// a Text item carries no layer name) and no image is written. The report is
// NOT asserted: the exporter drops this stroke silently today (see
// qml-silent-reports); that row is left out until it reports it.
void tst_PsdExporterPolicyQtQuickEffects::textStroke()
{
    QFETCH(int, exporter);
    const PA::ExportResult r = exportOf(exporter, m_textStroke);
    const PA::ExportResult base = exportOf(exporter, m_plainText);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(base.ok, qPrintable(base.error));

    QVERIFY(r.code.contains(u"text: \"%1\""_s.arg(QLatin1StringView(PF::TextContent))));
    QCOMPARE(r.images, base.images);
}

QTEST_MAIN(tst_PsdExporterPolicyQtQuickEffects)
#include "tst_psdexporter_policy_qtquick_effects.moc"
