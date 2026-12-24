// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The Figma exporter under the owner's no-rasterization policy
// (2026-12-23): what a Figma node of this exporter cannot carry is left out
// of the node and reported through QPsdExporterPlugin::reportUnsupported()
// as layer name + attribute; it is never baked into an image. Only image
// layers are embedded as base64 PNG (G1 of
// docs/export_unsupported_inventory.md), and a layer a person marks with the
// Merged export hint stays exported in place.
//
// The PSDs are the shared policy fixtures (../shared/policyfixtures.h),
// written with QPsdWriter. They are no ground truth: the test checks only
// what the exporter keeps, reports and embeds, never pixels.
//
// Figma is a file exporter: its report is kept in memory
// (unsupportedAttributes()) and printed as warnings, not written as
// unsupported_attributes.txt next to the .figma.json (beginUnsupportedReport
// with an empty directory). The test checks both.

#include "policyfixtures.h"

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::StringLiterals;

namespace {

using Report = QList<QPair<QString, QString>>; // layer name, attribute

struct Export {
    QJsonObject root;
    QHash<QString, QJsonObject> nodes; // by name
    Report report;
    QStringList warnings;
    bool reportFileWritten = false;
};

void collectNodes(const QJsonArray &children, QHash<QString, QJsonObject> *nodes)
{
    for (const auto &child : children) {
        const QJsonObject node = child.toObject();
        nodes->insert(node.value("name"_L1).toString(), node);
        collectNodes(node.value("children"_L1).toArray(), nodes);
    }
}

bool hasImageFill(const QJsonObject &node)
{
    for (const auto &fill : node.value("fills"_L1).toArray()) {
        if (fill.toObject().value("type"_L1).toString() == "IMAGE"_L1)
            return true;
    }
    return false;
}

QStringList *s_warnings = nullptr;
QtMessageHandler s_previousHandler = nullptr;

void captureWarnings(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (s_warnings && type == QtWarningMsg)
        s_warnings->append(message);
    s_previousHandler(type, context, message);
}

} // namespace

class tst_PsdExporterFigmaExportReport : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void omissions_data();
    void omissions();
    void mergedHintStaysImage();
    void skippedLayerIsNotReported();

private:
    using HintSetter = std::function<void(QPsdExporterTreeItemModel &)>;
    Export exportFigma(const QString &psd, const HintSetter &setHints = {});
    QTemporaryDir m_dir;
    QMap<QString, QString> m_fixtures;
};

void tst_PsdExporterFigmaExportReport::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::keys().contains("figma"));
    QVERIFY(m_dir.isValid());
    QString error;
    m_fixtures = PolicyFixtures::writeAll(m_dir.filePath(u"psd"_s), &error);
    QVERIFY2(!m_fixtures.isEmpty(), qPrintable(error));
}

Export tst_PsdExporterFigmaExportReport::exportFigma(const QString &psd, const HintSetter &setHints)
{
    Export ret;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    if (setHints)
        setHints(model);

    const QString outDir = m_dir.filePath(u"out_"_s + QFileInfo(psd).completeBaseName());
    QDir().mkpath(outDir);
    const QString to = QDir(outDir).filePath(u"export.figma.json"_s);

    auto *plugin = QPsdExporterPlugin::plugin("figma");
    if (!plugin)
        return ret;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();

    s_warnings = &ret.warnings;
    s_previousHandler = qInstallMessageHandler(captureWarnings);
    const bool ok = plugin->exportTo(&model, to, config);
    qInstallMessageHandler(s_previousHandler);
    s_warnings = nullptr;
    if (!ok)
        return ret;

    for (const auto &entry : plugin->unsupportedAttributes())
        ret.report.append({ entry.layerName, entry.attribute });
    ret.reportFileWritten = QFileInfo::exists(
            QDir(outDir).filePath(QPsdExporterPlugin::unsupportedReportFileName()));

    QFile file(to);
    if (!file.open(QIODevice::ReadOnly))
        return ret;
    ret.root = QJsonDocument::fromJson(file.readAll()).object();
    collectNodes(ret.root.value("document"_L1).toObject().value("children"_L1).toArray(), &ret.nodes);
    return ret;
}

void tst_PsdExporterFigmaExportReport::omissions_data()
{
    QTest::addColumn<QString>("fixture");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<bool>("hasNode");   // the target has a node for the layer
    QTest::addColumn<QString>("type");   // Figma node type
    QTest::addColumn<QString>("blendMode");
    QTest::addColumn<QStringList>("attributes"); // reported for the layer, in order

    using namespace PolicyFixtures;
    QTest::newRow("effects shape") << QString::fromLatin1(EffectsShapeId)
                                   << QString::fromLatin1(EffectsShapeLayerName) << true
                                   << u"RECTANGLE"_s << u"NORMAL"_s
                                   << QStringList { u"outer glow effect"_s, u"stroke effect"_s };
    // Figma has a Multiply blend mode: native, nothing to report
    QTest::newRow("multiply") << QString::fromLatin1(MultiplyId)
                              << QString::fromLatin1(MultiplyLayerName) << true
                              << u"RECTANGLE"_s << u"MULTIPLY"_s << QStringList {};
    QTest::newRow("dissolve") << QString::fromLatin1(DissolveId)
                              << QString::fromLatin1(DissolveLayerName) << true
                              << u"RECTANGLE"_s << u"NORMAL"_s
                              << QStringList { u"blend mode Dissolve"_s };
    QTest::newRow("text stroke") << QString::fromLatin1(TextStrokeId)
                                 << QString::fromLatin1(TextLayerName) << true
                                 << u"TEXT"_s << u"NORMAL"_s
                                 << QStringList { u"stroke effect"_s };
    // An adjustment layer has no Figma node: nothing is emitted for it
    QTest::newRow("levels") << QString::fromLatin1(LevelsId)
                            << QString::fromLatin1(LevelsLayerName) << false
                            << QString() << QString()
                            << QStringList { u"adjustment layer Levels"_s };
    QTest::newRow("gradient diamond") << QString::fromLatin1(GradientDiamondId)
                                      << QString::fromLatin1(GradientShapeLayerName) << true
                                      << u"RECTANGLE"_s << u"NORMAL"_s
                                      << QStringList { u"diamond gradient fill"_s };
    // An angle gradient is a native GRADIENT_ANGULAR fill
    QTest::newRow("gradient angle") << QString::fromLatin1(GradientAngleId)
                                    << QString::fromLatin1(GradientShapeLayerName) << true
                                    << u"RECTANGLE"_s << u"NORMAL"_s << QStringList {};
}

void tst_PsdExporterFigmaExportReport::omissions()
{
    QFETCH(QString, fixture);
    QFETCH(QString, layer);
    QFETCH(bool, hasNode);
    QFETCH(QString, type);
    QFETCH(QString, blendMode);
    QFETCH(QStringList, attributes);

    QVERIFY(m_fixtures.contains(fixture));
    const Export result = exportFigma(m_fixtures.value(fixture));
    QVERIFY(!result.root.isEmpty());

    // (a) the feature layer is kept as a node
    if (hasNode) {
        QVERIFY2(result.nodes.contains(layer), qPrintable(result.nodes.keys().join(u", ")));
        const QJsonObject node = result.nodes.value(layer);
        QCOMPARE(node.value("type"_L1).toString(), type);
        QCOMPARE(node.value("blendMode"_L1).toString(), blendMode);
    } else {
        QVERIFY(!result.nodes.contains(layer));
    }

    // (b) no image is generated for an unsupported attribute: image fills
    // and embedded images belong to image (pixel) layers only (G1)
    const QString pixel = QString::fromLatin1(PolicyFixtures::PixelLayerName);
    const bool featureIsImage = type == "RECTANGLE"_L1 && result.nodes.contains(layer)
            && hasImageFill(result.nodes.value(layer));
    const bool featureIsPixelLayer = QTest::currentDataTag() == "multiply"_L1
            || QTest::currentDataTag() == "dissolve"_L1;
    QCOMPARE(featureIsImage, featureIsPixelLayer);
    for (auto it = result.nodes.cbegin(); it != result.nodes.cend(); ++it) {
        const bool imageLayer = it.key() == pixel || (featureIsPixelLayer && it.key() == layer);
        QVERIFY2(imageLayer || !hasImageFill(it.value()), qPrintable(it.key()));
    }
    const QJsonObject images = result.root.value("images"_L1).toObject();
    QCOMPARE(images.size(), featureIsPixelLayer ? 2 : 1);

    // (d) the pixel layer stays an image node with its embedded image
    QVERIFY(result.nodes.contains(pixel));
    const QJsonObject pixelNode = result.nodes.value(pixel);
    QVERIFY(hasImageFill(pixelNode));
    const QString imageRef = pixelNode.value("fills"_L1).toArray().first().toObject().value("imageRef"_L1).toString();
    QVERIFY(images.contains(imageRef));
    QVERIFY(!images.value(imageRef).toString().isEmpty());

    // (c) the report names the layer and each omitted attribute, and
    // nothing for the plain pixel layer
    QStringList reported;
    for (const auto &[name, attribute] : result.report) {
        QVERIFY2(name == layer, qPrintable(name + u": "_s + attribute));
        reported.append(attribute);
    }
    QCOMPARE(reported, attributes);
    for (const QString &attribute : attributes) {
        // "<plugin name> exporter: layer '...': ... is not supported and was omitted"
        const QString line = u" exporter: layer '%1': %2 is not supported and was omitted"_s
                                     .arg(layer, attribute);
        const bool warned = std::any_of(result.warnings.cbegin(), result.warnings.cend(),
                                        [&](const QString &w) { return w.endsWith(line); });
        QVERIFY2(warned, qPrintable(result.warnings.join(u'\n')));
    }
    // a file exporter keeps its report in memory
    QVERIFY(!result.reportFileWritten);
}

// (e) a layer a person marks with the Merged export hint stays an image
// node, and its omissions are still reported (the node carries none of them)
void tst_PsdExporterFigmaExportReport::mergedHintStaysImage()
{
    using namespace PolicyFixtures;
    const QString layer = QString::fromLatin1(DissolveLayerName);
    const Export result = exportFigma(m_fixtures.value(QString::fromLatin1(DissolveId)),
                                      [&](QPsdExporterTreeItemModel &model) {
        for (int row = 0; row < model.rowCount(); ++row) {
            const QModelIndex index = model.index(row, 0);
            if (model.layerItem(index)->name() != layer)
                continue;
            auto hint = model.layerHint(index);
            hint.type = QPsdExporterTreeItemModel::ExportHint::Merged;
            model.setLayerHint(index, hint);
        }
    });
    QVERIFY(!result.root.isEmpty());
    QVERIFY(result.nodes.contains(layer));
    const QJsonObject node = result.nodes.value(layer);
    QCOMPARE(node.value("type"_L1).toString(), u"RECTANGLE"_s);
    QVERIFY(hasImageFill(node));
    const QString imageRef = node.value("fills"_L1).toArray().first().toObject().value("imageRef"_L1).toString();
    const QJsonObject images = result.root.value("images"_L1).toObject();
    QVERIFY(images.contains(imageRef));
    QCOMPARE(images.size(), 2); // the pixel layer and the hinted layer
    QCOMPARE(result.report, (Report { { layer, u"blend mode Dissolve"_s } }));
}

// A Skip-hinted layer is not exported, so nothing of it is reported
void tst_PsdExporterFigmaExportReport::skippedLayerIsNotReported()
{
    using namespace PolicyFixtures;
    const QString layer = QString::fromLatin1(EffectsShapeLayerName);
    const Export result = exportFigma(m_fixtures.value(QString::fromLatin1(EffectsShapeId)),
                                      [&](QPsdExporterTreeItemModel &model) {
        for (int row = 0; row < model.rowCount(); ++row) {
            const QModelIndex index = model.index(row, 0);
            if (model.layerItem(index)->name() != layer)
                continue;
            auto hint = model.layerHint(index);
            hint.type = QPsdExporterTreeItemModel::ExportHint::Skip;
            model.setLayerHint(index, hint);
        }
    });
    QVERIFY(!result.root.isEmpty());
    QVERIFY(!result.nodes.contains(layer));
    QVERIFY(result.report.isEmpty());
}

QTEST_MAIN(tst_PsdExporterFigmaExportReport)
#include "tst_psdexporter_figma_export_report.moc"
