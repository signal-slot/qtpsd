// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// No-rasterization policy for the Slint exporter (owner, 2026-12-23): what
// Slint cannot express natively keeps its element, is reported in
// unsupported_attributes.txt and produces no extra generated image.
//
// Each row exports a PolicyFixtures-style PSD with the attribute and the
// same PSD without it (the baseline) and compares the two.
//
// Left out on purpose (raster places that remain until the shared layer image
// item lands): satin, inner glow and gradient overlay (saveLayerImage).
// The fixtures are not Photoshop files and are no ground truth.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

class tst_PsdExporterPolicySlint : public QObject
{
    Q_OBJECT
private slots:
    void keptAndReported_data();
    void keptAndReported();
    void noLayersKeepsMergedImage();
};

namespace {
using namespace PF::detail;

// A feature layer over the ordinary pixel layer
QString writeCase(const QString &dir, const QString &name, const Layer &feature)
{
    QString error;
    const QString path = write(dir, name, { pixelLayer(), feature }, mergedImage(), &error);
    if (path.isEmpty())
        qWarning("%s", qPrintable(error));
    return path;
}

QVariant solidFill()
{
    return var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } }));
}

Layer shape(const char *name, const QHash<QByteArray, QVariant> &extra, const QVariant &fill)
{
    QHash<QByteArray, QVariant> ali = extra;
    ali.insert("lyid", layerId(PF::FeatureLayerId));
    ali.insert(fill.isValid() ? "SoCo" : "", fill);
    ali.insert("vmsk", rectangleVectorMask(PF::FeatureRect));
    ali.remove("");
    return makeLayer(name, PF::FeatureRect, QColor(), ali);
}

Layer textLayer(const char *name, const QHash<QByteArray, QVariant> &extra)
{
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    QHash<QByteArray, QVariant> ali = extra;
    ali.insert("lyid", layerId(PF::FeatureLayerId));
    ali.insert("TySh", typeTool(QString::fromLatin1(PF::TextContent), origin, bounds));
    return makeLayer(name, bounds.translated(origin).toAlignedRect(), QColor(), ali);
}
} // namespace

static int elementCount(const QString &code)
{
    static const QRegularExpression re(u"\\b(Rectangle|Text|Image|Path|Rect)\\s*\\{"_s);
    return code.count(re);
}

void tst_PsdExporterPolicySlint::keptAndReported_data()
{
    QTest::addColumn<QString>("dir");
    QTest::addColumn<QString>("withPath");
    QTest::addColumn<QString>("basePath");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("attribute");
    QTest::addColumn<bool>("elementInCode");

    static QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString d = dir.path();
    const auto row = [&](const char *tag, const QString &with, const QString &base,
                         const char *layer, const char *attribute, bool element = true) {
        QTest::newRow(tag) << d << with << base << QString::fromLatin1(layer)
                           << QString::fromLatin1(attribute) << element;
    };

    const QByteArray fx = "lfx2";
    // A blend mode Slint cannot draw: the layer stays, drawn as Normal. (The
    // Multiply fixture lies on one colour and is drawn natively, see
    // tst_psdexporter_slint_blend_adjust.)
    row("blend dissolve", writeCase(d, u"dis.psd"_s,
            makeLayer(PF::DissolveLayerName, PF::FeatureRect, PF::DissolveColor,
                      { { "lyid", layerId(PF::FeatureLayerId) } }, QPsdBlend::Dissolve, 128)),
        writeCase(d, u"dis_base.psd"_s,
            makeLayer(PF::DissolveLayerName, PF::FeatureRect, PF::DissolveColor,
                      { { "lyid", layerId(PF::FeatureLayerId) } }, QPsdBlend::Normal, 128)),
        PF::DissolveLayerName, "blend mode Dissolve");

    // (A diamond gradient fill of a rectangle is drawn natively, see
    // tst_psdexporter_slint_diamond.)
    QString e;

    // Outer glow on a shape, in a blend mode with no Normal form. (The Screen
    // glow of the fixtures is drawn, see tst_psdexporter_slint_shape_effects.)
    auto glow = outerGlow().value<QPsdDescriptor>();
    auto glowData = glow.data();
    glowData.insert("Md  ", enumValue("BlnM", "Ovrl"));
    glow.setData(glowData);
    row("outer glow", writeCase(d, u"glow.psd"_s,
            shape(PF::EffectsShapeLayerName, { { fx, effects({ { "OrGl", var(glow) } }) } },
                  solidFill())),
        writeCase(d, u"glow_base.psd"_s, shape(PF::EffectsShapeLayerName, {}, solidFill())),
        PF::EffectsShapeLayerName, "outer glow effect");

    // Stroke effect on text: Slint Text has no outline
    row("text stroke", PF::writeTextStroke(d, &e),
        writeCase(d, u"text_base.psd"_s, textLayer(PF::TextLayerName, {})),
        PF::TextLayerName, "stroke effect");

    // An adjustment that is no change of colours: no element, no image, only
    // the report (others: tst_psdexporter_slint_adjustments)
    const char *const grain = "Policy Grain";
    row("adjustment", writeCase(d, u"grain.psd"_s, makeLayer(grain, QRect(), QColor(),
            { { "lyid", layerId(PF::FeatureLayerId) },
              { "grnA", var(descriptor("null", { { "grainAmount", 40 } })) } })),
        writeCase(d, u"adj_base.psd"_s, shape(grain, {}, solidFill())),
        grain, "adjustment layer Grain", false);
}

void tst_PsdExporterPolicySlint::keptAndReported()
{
    QFETCH(QString, withPath);
    QFETCH(QString, basePath);
    QFETCH(QString, layer);
    QFETCH(QString, attribute);
    QFETCH(bool, elementInCode);
    QVERIFY(!withPath.isEmpty());
    QVERIFY(!basePath.isEmpty());

    QTemporaryDir outWith, outBase;
    const PA::ExportResult with = PA::exportWith(PA::Slint, withPath, &outWith);
    QVERIFY2(with.ok, qPrintable(with.error));
    const PA::ExportResult base = PA::exportWith(PA::Slint, basePath, &outBase);
    QVERIFY2(base.ok, qPrintable(base.error));

    // 1. the element is kept: Slint code does not carry layer names, so the
    //    elements are counted against the fixture without the attribute
    if (elementInCode) {
        QVERIFY2(elementCount(base.code) > 1, qPrintable(base.code)); // feature + pixel layer
        QVERIFY2(elementCount(with.code) >= elementCount(base.code), qPrintable(with.code));
    }
    // 2. the layer and the attribute are reported
    QVERIFY2(PA::isReported(with.unsupported, layer, attribute),
             qPrintable(QStringLiteral("not reported: %1 / %2").arg(layer, attribute)));
    // 3. no extra image against the fixture without the attribute
    QVERIFY2(with.images.size() <= base.images.size(),
             qPrintable(with.images.join(u' ') + u" vs "_s + base.images.join(u' ')));
}

void tst_PsdExporterPolicySlint::noLayersKeepsMergedImage()
{
    QTemporaryDir psdDir;
    QString error;
    const QString psd = PF::writeNoLayers(psdDir.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Slint, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(!r.images.isEmpty(), "merged image of a PSD without layers not exported");
}

QTEST_MAIN(tst_PsdExporterPolicySlint)
#include "tst_psdexporter_policy_slint.moc"
