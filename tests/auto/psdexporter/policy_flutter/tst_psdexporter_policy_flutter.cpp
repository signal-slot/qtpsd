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
    void layersWithoutElementsWriteNoMergedImage_data();
    void layersWithoutElementsWriteNoMergedImage();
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

// Layers that produce no element leave the screen empty: the merged image
// stands for the screen only when the PSD has no layers. A visible layer is
// reported; hidden and Skip-hinted ones are not.
void tst_PsdExporterPolicyFlutter::layersWithoutElementsWriteNoMergedImage_data()
{
    QTest::addColumn<QString>("kind");
    QTest::addColumn<QString>("attribute");   // empty: nothing may be reported

    QTest::newRow("empty pixel layer") << u"empty"_s << u"layer image"_s;
    QTest::newRow("adjustment with nothing below") << u"adjustment"_s << u"adjustment layer Levels"_s;
    QTest::newRow("hidden layers") << u"hidden"_s << QString();
    QTest::newRow("Skip-hinted layer") << u"skip"_s << QString();
}

void tst_PsdExporterPolicyFlutter::layersWithoutElementsWriteNoMergedImage()
{
    QFETCH(QString, kind);
    QFETCH(QString, attribute);
    using namespace PF::detail;

    const QByteArray name = "Policy Nothing";
    const QHash<QByteArray, QVariant> ali { { "lyid", layerId(PF::FeatureLayerId) } };
    const auto adjustment = [&] {
        const auto levels = [](int shadow, int highlight) {
            return QVariant(QVariantMap {
                { u"shadowInput"_s, shadow }, { u"highlightInput"_s, highlight },
                { u"shadowOutput"_s, 0 }, { u"highlightOutput"_s, 255 },
                { u"midtoneInput"_s, 100 },
            });
        };
        auto data = ali;
        data.insert("levl", QVariantMap {
            { u"rgb"_s, levels(20, 235) }, { u"red"_s, levels(0, 255) },
            { u"green"_s, levels(0, 255) }, { u"blue"_s, levels(0, 255) },
        });
        Layer layer = makeLayer(name, QRect(), QColor(), data);
        layer.record.setFlags(0x18);
        return layer;
    };

    QList<Layer> layers;
    if (kind == u"empty"_s) {
        layers = { makeLayer(name, QRect(), QColor(), ali) };
    } else if (kind == u"adjustment"_s) {
        layers = { adjustment() };
    } else if (kind == u"hidden"_s) {
        Layer empty = makeLayer(name, QRect(), QColor(), ali);
        empty.record.setFlags(0x0a);
        Layer hiddenAdjustment = adjustment();
        hiddenAdjustment.record.setFlags(0x1a);
        layers = { hiddenAdjustment, empty };
    } else {
        layers = { PF::detail::pixelLayer() };
    }
    QTemporaryDir psdDir;
    QString error;
    const QString psd = write(psdDir.path(), u"nothing.psd"_s, layers,
                              mergedImage(PF::FeatureRect, PF::NoLayersSquareColor), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QCOMPARE(model.rowCount(), layers.size());
    if (kind == u"skip"_s) {
        const QModelIndex index = model.index(0, 0);
        auto hint = model.layerHint(index);
        hint.type = QPsdExporterTreeItemModel::ExportHint::Skip;
        model.setLayerHint(index, hint);
    }
    auto *exporter = QPsdExporterPlugin::plugin("Flutter");
    QVERIFY(exporter);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(exporter->exportTo(&model, out.path(), config));

    // An export without any asset is still a whole screen: an empty Stack
    QCOMPARE(PA::listImageFiles(out.path()), QStringList());
    const QString code = PA::readGeneratedCode(out.path());
    QVERIFY2(code.contains(u"class MainWindow"_s) && code.contains(u"Stack("_s), qPrintable(code));
    QVERIFY2(!code.contains(u"Image.asset"_s), qPrintable(code));

    const auto unsupported = PA::readUnsupportedReport(out.path());
    if (attribute.isEmpty())
        QVERIFY2(unsupported.isEmpty(), "unexpected report line");
    else
        QVERIFY2(PA::isReported(unsupported, QString::fromLatin1(name), attribute), "attribute not reported");
}

QTEST_MAIN(tst_PsdExporterPolicyFlutter)
#include "tst_psdexporter_policy_flutter.moc"
