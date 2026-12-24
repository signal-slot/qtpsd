// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The Figma and JSON exporters under the owner's no-rasterization policy
// (2026-12-23): what the output cannot carry is left out of the element and
// reported as layer name + attribute through reportUnsupported(); the layer
// element is kept and no image is generated for it. Both are file exporters,
// so their report lives in memory (no unsupported_attributes.txt).
//
// The PSDs are the shared policy fixtures (../shared/policyfixtures.h); the
// test checks what is kept and reported, never pixels.

#include "policyfixtures.h"

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

namespace {

struct Export {
    QJsonObject root;
    QHash<QString, QJsonObject> nodes; // by name
    QList<QPair<QString, QString>> report;
    QStringList warnings;
    QStringList files; // everything written next to the export file
};

void collectNodes(const QJsonArray &children, QHash<QString, QJsonObject> *nodes)
{
    for (const auto &child : children) {
        const QJsonObject node = child.toObject();
        nodes->insert(node.value("name"_L1).toString(), node);
        collectNodes(node.value("children"_L1).toArray(), nodes);
    }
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

class tst_PsdExporterFigmaJsonReport : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void omissions_data();
    void omissions();
    void skippedLayerIsNotReported();

private:
    Export exportWith(const QString &exporter, const QString &psd, bool skipLayers = false,
                      const QString &layerToSkip = {});
    QTemporaryDir m_dir;
    QMap<QString, QString> m_fixtures;
    int m_run = 0;
};

void tst_PsdExporterFigmaJsonReport::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::keys().contains("figma"));
    QVERIFY(QPsdExporterPlugin::keys().contains("json"));
    QVERIFY(m_dir.isValid());
    QString error;
    m_fixtures = PolicyFixtures::writeAll(m_dir.filePath(u"psd"_s), &error);
    QVERIFY2(!m_fixtures.isEmpty(), qPrintable(error));
}

Export tst_PsdExporterFigmaJsonReport::exportWith(const QString &exporter, const QString &psd,
                                                  bool skipLayers, const QString &layerToSkip)
{
    Export ret;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    if (skipLayers) {
        for (int row = 0; row < model.rowCount(); ++row) {
            const QModelIndex index = model.index(row, 0);
            if (model.layerItem(index)->name() != layerToSkip)
                continue;
            auto hint = model.layerHint(index);
            hint.type = QPsdExporterTreeItemModel::ExportHint::Skip;
            model.setLayerHint(index, hint);
        }
    }

    const QString outDir = m_dir.filePath(u"out_%1"_s.arg(m_run++));
    QDir().mkpath(outDir);
    const QString to = QDir(outDir).filePath(u"export.json"_s);

    auto *plugin = QPsdExporterPlugin::plugin(exporter.toLatin1());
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
    ret.files = QDir(outDir).entryList(QDir::Files | QDir::NoDotAndDotDot);

    QFile file(to);
    if (!file.open(QIODevice::ReadOnly))
        return ret;
    ret.root = QJsonDocument::fromJson(file.readAll()).object();
    const QJsonArray top = exporter == "json"_L1
            ? ret.root.value("layers"_L1).toArray()
            : ret.root.value("document"_L1).toObject().value("children"_L1).toArray();
    collectNodes(top, &ret.nodes);
    return ret;
}

void tst_PsdExporterFigmaJsonReport::omissions_data()
{
    QTest::addColumn<QString>("exporter");
    QTest::addColumn<QString>("fixture");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QStringList>("attributes"); // reported for the layer, in order

    using namespace PolicyFixtures;
    const QString effects = QString::fromLatin1(EffectsShapeLayerName);
    const QString dissolve = QString::fromLatin1(DissolveLayerName);
    const QString multiply = QString::fromLatin1(MultiplyLayerName);
    const QString levels = QString::fromLatin1(LevelsLayerName);
    const QString text = QString::fromLatin1(TextLayerName);
    const QString gradient = QString::fromLatin1(GradientShapeLayerName);

    // Figma
    QTest::newRow("figma effects") << u"figma"_s << QString::fromLatin1(EffectsShapeId) << effects
                                   << QStringList { u"outer glow effect"_s, u"stroke effect"_s };
    QTest::newRow("figma dissolve") << u"figma"_s << QString::fromLatin1(DissolveId) << dissolve
                                    << QStringList { u"blend mode Dissolve"_s };
    QTest::newRow("figma levels") << u"figma"_s << QString::fromLatin1(LevelsId) << levels
                                  << QStringList { u"adjustment layer Levels"_s };
    // JSON writes no blend mode at all
    QTest::newRow("json effects") << u"json"_s << QString::fromLatin1(EffectsShapeId) << effects
                                  << QStringList { u"outer glow effect"_s }; // the stroke is data ("border")
    QTest::newRow("json multiply") << u"json"_s << QString::fromLatin1(MultiplyId) << multiply
                                   << QStringList { u"blend mode Multiply"_s };
    QTest::newRow("json dissolve") << u"json"_s << QString::fromLatin1(DissolveId) << dissolve
                                   << QStringList { u"blend mode Dissolve"_s };
    QTest::newRow("json levels") << u"json"_s << QString::fromLatin1(LevelsId) << levels
                                 << QStringList { u"adjustment layer Levels"_s };
    QTest::newRow("json text stroke") << u"json"_s << QString::fromLatin1(TextStrokeId) << text
                                      << QStringList {};  // the stroke is written as "border"
    QTest::newRow("json gradient diamond") << u"json"_s << QString::fromLatin1(GradientDiamondId)
                                           << gradient << QStringList { u"diamond gradient fill"_s };
    QTest::newRow("json gradient angle") << u"json"_s << QString::fromLatin1(GradientAngleId)
                                         << gradient << QStringList { u"angle gradient fill"_s };
}

void tst_PsdExporterFigmaJsonReport::omissions()
{
    QFETCH(QString, exporter);
    QFETCH(QString, fixture);
    QFETCH(QString, layer);
    QFETCH(QStringList, attributes);

    const Export result = exportWith(exporter, m_fixtures.value(fixture));
    QVERIFY(!result.root.isEmpty());

    // the element is kept, even for an adjustment layer in JSON
    // (Figma has no node for an adjustment layer)
    const bool adjustmentInFigma = exporter == "figma"_L1 && layer == QLatin1String(PolicyFixtures::LevelsLayerName);
    QCOMPARE(result.nodes.contains(layer), !adjustmentInFigma);

    // nothing but the export file is written: no generated image
    QCOMPARE(result.files, QStringList { u"export.json"_s });
    if (exporter == "json"_L1) {
        const QByteArray json = QJsonDocument(result.root).toJson();
        QVERIFY(!json.contains("data:image"));
        QVERIFY(!json.contains("base64"));
    }

    // an effect written as data is not an omission
    if (exporter == "json"_L1 && QTest::currentDataTag() == "json effects"_L1)
        QVERIFY(result.nodes.value(layer).contains("border"_L1));

    QStringList reported;
    for (const auto &[name, attribute] : result.report) {
        QCOMPARE(name, layer);
        reported.append(attribute);
    }
    QCOMPARE(reported, attributes);
    for (const QString &attribute : attributes) {
        const QString line = u" exporter: layer '%1': %2 is not supported and was omitted"_s
                                     .arg(layer, attribute);
        const bool warned = std::any_of(result.warnings.cbegin(), result.warnings.cend(),
                                        [&](const QString &w) { return w.endsWith(line); });
        QVERIFY2(warned, qPrintable(result.warnings.join(u'\n')));
    }
}

// A Skip-hinted layer is not exported, so nothing of it is reported
void tst_PsdExporterFigmaJsonReport::skippedLayerIsNotReported()
{
    const QString layer = QString::fromLatin1(PolicyFixtures::EffectsShapeLayerName);
    for (const QString exporter : { u"figma"_s, u"json"_s }) {
        const Export result = exportWith(exporter,
                                         m_fixtures.value(QString::fromLatin1(PolicyFixtures::EffectsShapeId)),
                                         true, layer);
        QVERIFY(!result.root.isEmpty());
        QVERIFY(!result.nodes.contains(layer));
        QVERIFY(result.report.isEmpty());
    }
}

QTEST_MAIN(tst_PsdExporterFigmaJsonReport)
#include "tst_psdexporter_figma_json_report.moc"
