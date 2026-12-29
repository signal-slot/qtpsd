// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

class tst_PsdExporterPolicyFlutter : public QObject
{
    Q_OBJECT
private slots:
    void keptReportedNoExtraImage_data();
    void keptReportedNoExtraImage();
    void solidFillIsDrawn();
    void noLayersKeepsMergedImage();
};

static const QString pixelImage = u"assets/images/policy_pixel.png"_s;

// One row per fixture. What stays unsupported in Flutter is reported and omitted;
// the element stays. Allowed images: the image layers themselves (pixel layers).
void tst_PsdExporterPolicyFlutter::keptReportedNoExtraImage_data()
{
    QTest::addColumn<QString>("id");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("attribute");   // empty: nothing may be reported for the layer
    QTest::addColumn<QString>("element");     // regular expression that must match the Dart code
    QTest::addColumn<QString>("omitted");     // regular expression that must NOT match (omitted attribute)
    QTest::addColumn<QStringList>("images");  // exactly the image files allowed

    QTest::newRow("diamond gradient fill is a run-time shader")
        << QString::fromLatin1(PF::GradientDiamondId) << QString::fromLatin1(PF::GradientShapeLayerName)
        << QString()
        << u"left: 40,\\s*top: 40,\\s*width: 120,?\\s*child: Stack[^;]*PsdDiamondGradient\\("_s
        << u"gradient:"_s
        << QStringList{ u"assets/images/policy_gradient_shape_diamond_lut.png"_s, pixelImage };
    QTest::newRow("angle gradient fill is native")
        << QString::fromLatin1(PF::GradientAngleId) << QString::fromLatin1(PF::GradientShapeLayerName)
        << QString()
        << u"left: 40,\\s*top: 40,\\s*width: 120,?\\s*child: Container[^;]*SweepGradient"_s
        << QString() << QStringList{ pixelImage };
    QTest::newRow("multiply blend is native")
        << QString::fromLatin1(PF::MultiplyId) << QString::fromLatin1(PF::MultiplyLayerName)
        << QString() << u"PsdNativeBlend\\(\\s*blendMode: BlendMode.multiply"_s << QString()
        << QStringList{ u"assets/images/policy_multiply.png"_s, pixelImage };
    QTest::newRow("dissolve blend is a run-time shader")
        << QString::fromLatin1(PF::DissolveId) << QString::fromLatin1(PF::DissolveLayerName)
        << QString() << u"PsdBlend\\(\\s*mode: 25"_s << QString()
        << QStringList{ u"assets/images/policy_dissolve.png"_s, pixelImage };
    QTest::newRow("levels adjustment is a run-time shader")
        << QString::fromLatin1(PF::LevelsId) << QString::fromLatin1(PF::LevelsLayerName)
        << QString() << u"PsdAdjustment\\("_s << QString() << QStringList{ pixelImage };
    QTest::newRow("effects shape keeps its box")
        << QString::fromLatin1(PF::EffectsShapeId) << QString::fromLatin1(PF::EffectsShapeLayerName)
        << u"outer glow effect"_s << u"left: 50,\\s*top: 50,\\s*width: 100"_s << QString() << QStringList{ pixelImage };
    QTest::newRow("stroked text keeps its text")
        << QString::fromLatin1(PF::TextStrokeId) << QString::fromLatin1(PF::TextLayerName)
        << u"stroke effect"_s << u"Text\\(\\s*\"Policy\""_s << QString() << QStringList{ pixelImage };
}

void tst_PsdExporterPolicyFlutter::keptReportedNoExtraImage()
{
    QFETCH(QString, id);
    QFETCH(QString, layer);
    QFETCH(QString, attribute);
    QFETCH(QString, element);
    QFETCH(QString, omitted);
    QFETCH(QStringList, images);

    QTemporaryDir psdDir;
    QVERIFY(psdDir.isValid());
    QString error;
    const auto all = PF::writeAll(psdDir.path(), &error);
    QVERIFY2(all.contains(id), qPrintable(error));

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Flutter, all.value(id), &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    // (1) the element is still in the Dart code
    QVERIFY2(QRegularExpression(element).match(r.code).hasMatch(), qPrintable(r.code));
    if (!omitted.isEmpty())
        QVERIFY2(!r.code.contains(omitted), "omitted attribute is drawn anyway");

    // (2) the layer and attribute are reported
    if (attribute.isEmpty())
        QVERIFY2(!PA::isReported(r.unsupported, layer), "unexpected report line");
    else
        QVERIFY2(PA::isReported(r.unsupported, layer, attribute), "attribute not reported");

    // (3) no image beyond the allowed ones
    QCOMPARE(r.images, images);
}

// The solid fill (SoCo) of the effects shape is drawn natively: its colour is in the
// Dart code and no "fill" attribute is reported (the outer glow is, see the rows above).
void tst_PsdExporterPolicyFlutter::solidFillIsDrawn()
{
    QTemporaryDir psdDir;
    QVERIFY(psdDir.isValid());
    QString error;
    const auto all = PF::writeAll(psdDir.path(), &error);
    const QString id = QString::fromLatin1(PF::EffectsShapeId);
    QVERIFY2(all.contains(id), qPrintable(error));

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Flutter, all.value(id), &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    const QString layer = QString::fromLatin1(PF::EffectsShapeLayerName);
    const QColor c = PF::EffectsShapeFillColor;
    const QString argb = QStringLiteral("Color.fromARGB(255, %1, %2, %3)")
                                 .arg(c.red()).arg(c.green()).arg(c.blue());
    QVERIFY2(r.code.contains(argb), qPrintable(r.code));
    QVERIFY2(!PA::isReported(r.unsupported, layer, u"fill"_s), "drawn solid fill is reported");
    QVERIFY2(!PA::isReported(r.unsupported, layer, u"solid fill"_s), "drawn solid fill is reported");
    QCOMPARE(r.images, QStringList{ pixelImage });
}

void tst_PsdExporterPolicyFlutter::noLayersKeepsMergedImage()
{
    QTemporaryDir psdDir;
    QString error;
    const QString psd = PF::writeNoLayers(psdDir.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Flutter, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.images, QStringList{ u"assets/images/merged.png"_s });
    QVERIFY(r.code.contains(u"assets/images/merged.png"_s));
    QVERIFY(r.unsupported.isEmpty());
}

QTEST_MAIN(tst_PsdExporterPolicyFlutter)
#include "tst_psdexporter_policy_flutter.moc"
