// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// No-rasterization policy (owner, 2026-12-23) for LVGL layers and text: a
// layer with an unsupported effect, blend mode or clipping mask, and a text
// layer with an effect, keep their element in main_screen.c, are reported in
// unsupported_attributes.txt and get no generated image. Paths, gradient
// strokes and soft masks are covered elsewhere.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

class tst_PsdExporterPolicyLvglText : public QObject
{
    Q_OBJECT
private slots:
    void unsupportedKeepsElement_data();
    void unsupportedKeepsElement();
};

namespace {

using Layer = PF::detail::Layer;

QString writeDoc(const QString &dir, const QString &name, const QList<Layer> &layers)
{
    QString error;
    const QString path = PF::detail::write(dir, name, layers, PF::detail::mergedImage(), &error);
    if (path.isEmpty())
        qWarning() << error;
    return path;
}

// fixture: the layer with the unsupported attribute; baseline: the same
// layer without it
struct Pair { QString fixture, baseline; };

Pair textStroke(const QString &dir)
{
    using namespace PF::detail;
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    const QRect rect = bounds.translated(origin).toAlignedRect();
    const auto make = [&](bool stroke_) {
        QHash<QByteArray, QVariant> ali = {
            { "lyid", layerId(PF::FeatureLayerId) },
            { "TySh", typeTool(QString::fromLatin1(PF::TextContent), origin, bounds) },
        };
        if (stroke_)
            ali.insert("lfx2", effects({ { "FrFX", stroke(Qt::red, 2.0) } }));
        return makeLayer(PF::TextLayerName, rect, QColor(), ali);
    };
    return { writeDoc(dir, u"text_stroke.psd"_s, { pixelLayer(), make(true) }),
             writeDoc(dir, u"text_plain.psd"_s, { pixelLayer(), make(false) }) };
}

Pair effectsShape(const QString &dir)
{
    using namespace PF::detail;
    // A pale yellow Screen glow: over the blue pixel layer LVGL's additive
    // blending is not Screen, so the glow is left out
    QPsdDescriptor glow = outerGlow().value<QPsdDescriptor>();
    auto values = glow.data();
    values.insert("Clr ", rgb(QColor(255, 255, 190)));
    glow.setData(values);
    const auto make = [&](bool fx) {
        QHash<QByteArray, QVariant> ali = {
            { "lyid", layerId(PF::FeatureLayerId) },
            { "SoCo", var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } })) },
            { "vmsk", rectangleVectorMask(PF::FeatureRect) },
        };
        if (fx)
            ali.insert("lfx2", effects({ { "OrGl", var(glow) }, { "FrFX", stroke(Qt::red, 4.0) } }));
        return makeLayer(PF::EffectsShapeLayerName, PF::FeatureRect, QColor(), ali);
    };
    return { writeDoc(dir, u"effects.psd"_s, { pixelLayer(), make(true) }),
             writeDoc(dir, u"effects_plain.psd"_s, { pixelLayer(), make(false) }) };
}

Pair blend(const QString &dir, const char *name, const QColor &color, QPsdBlend::Mode mode,
           quint8 opacity)
{
    using namespace PF::detail;
    const auto make = [&](QPsdBlend::Mode m, quint8 o) {
        return makeLayer(name, PF::FeatureRect, color, { { "lyid", layerId(PF::FeatureLayerId) } }, m, o);
    };
    const QString base = QString::fromLatin1(name);
    return { writeDoc(dir, base + u".psd"_s, { pixelLayer(), make(mode, opacity) }),
             writeDoc(dir, base + u"_plain.psd"_s, { pixelLayer(), make(QPsdBlend::Normal, opacity) }) };
}

// A pixel layer clipped to the layer below it (no PolicyFixtures file has one)
Pair clipping(const QString &dir)
{
    using namespace PF::detail;
    const auto make = [&](bool clipped) {
        Layer l = makeLayer("Policy Clipped", PF::FeatureRect, PF::MultiplyColor,
                            { { "lyid", layerId(PF::FeatureLayerId) } });
        if (clipped)
            l.record.setClipping(QPsdLayerRecord::NonBase);
        return l;
    };
    // The base's alpha is not its box (transparent pixels): LVGL, which
    // clips to boxes only, cannot clip to it. A box-shaped base is clipped
    // natively (tst_psdexporter_lvgl_bake::clipRectBase).
    const Layer base = makeLayer("Policy Clip Base", PF::FeatureRect, QColor(), {});
    return { writeDoc(dir, u"clipped.psd"_s, { pixelLayer(), base, make(true) }),
             writeDoc(dir, u"clipped_plain.psd"_s, { pixelLayer(), base, make(false) }) };
}

} // namespace

void tst_PsdExporterPolicyLvglText::unsupportedKeepsElement_data()
{
    QTest::addColumn<QString>("fixture");
    QTest::addColumn<QString>("baseline");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QStringList>("attributes"); // any entry must be reported
    QTest::addColumn<QString>("element");        // must be in main_screen.c

    static QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString d = dir.path();

    auto row = [&](const char *tag, const Pair &p, const char *layer, const QStringList &attrs,
                   const QString &element) {
        QTest::newRow(tag) << p.fixture << p.baseline << QString::fromLatin1(layer) << attrs << element;
    };
    row("text stroke", textStroke(d), PF::TextLayerName, { u"stroke"_s }, u"lv_label_create"_s);
    row("shape outer glow + stroke", effectsShape(d), PF::EffectsShapeLayerName,
        { u"outer glow"_s, u"stroke"_s }, u"lv_obj_create"_s);
    // Multiply is a native LVGL blend mode: not an unsupported attribute, no row
    row("dissolve blend", blend(d, PF::DissolveLayerName, PF::DissolveColor, QPsdBlend::Dissolve, 128),
        PF::DissolveLayerName, { u"blend mode"_s }, u"lv_image_create"_s);
    row("clipping mask", clipping(d), "Policy Clipped", { u"clipping mask"_s }, u"lv_image_create"_s);
}

void tst_PsdExporterPolicyLvglText::unsupportedKeepsElement()
{
    QFETCH(QString, fixture);
    QFETCH(QString, baseline);
    QFETCH(QString, layer);
    QFETCH(QStringList, attributes);
    QFETCH(QString, element);
    QVERIFY(!fixture.isEmpty() && !baseline.isEmpty());

    QTemporaryDir out, outBase;
    const PA::ExportResult r = PA::exportWith(PA::LVGL, fixture, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    const PA::ExportResult base = PA::exportWith(PA::LVGL, baseline, &outBase);
    QVERIFY2(base.ok, qPrintable(base.error));

    // 1. the element is kept
    // (LVGL code does not name layers: count the elements against the plain fixture)
    QVERIFY2(r.code.contains(element), qPrintable(r.code));
    QCOMPARE(r.code.count(element), base.code.count(element));
    // 2. the layer and its attribute are reported
    QVERIFY2(PA::isReported(r.unsupported, layer), "layer not reported");
    bool found = false;
    for (const auto &e : r.unsupported) {
        if (e.first != layer)
            continue;
        for (const QString &a : attributes)
            found = found || e.second.contains(a, Qt::CaseInsensitive);
    }
    QVERIFY2(found, qPrintable(u"no report of %1 for %2"_s.arg(attributes.join(u'/'), layer)));
    // 3. no image stands in for it: same files as without the attribute
    QCOMPARE(r.images, base.images);
}

QTEST_MAIN(tst_PsdExporterPolicyLvglText)
#include "tst_psdexporter_policy_lvgl_text.moc"
