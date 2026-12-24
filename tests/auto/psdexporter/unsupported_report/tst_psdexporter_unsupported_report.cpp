// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtCore/QRegularExpression>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

#include "policyfixtures.h"

#include <functional>
#include <memory>

using namespace Qt::StringLiterals;

namespace {

using Report = std::function<void(const QPsdExporterPlugin *)>;

// Minimal exporter: initializeExport() like every real directory exporter,
// then runs the given reports and writes nothing else.
class ReportingExporter : public QPsdExporterPlugin
{
public:
    Report reports;

    int priority() const override { return 0; }
    QString name() const override { return u"Test"_s; }
    ExportType exportType() const override { return Directory; }
    bool exportTo(const QPsdExporterTreeItemModel *model, const QString &to,
                  const ExportConfig &config) const override
    {
        if (!initializeExport(model, to, config))
            return false;
        if (reports)
            reports(this);
        return true;
    }
};

struct Document {
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
};

std::unique_ptr<Document> load(const QString &file)
{
    auto doc = std::make_unique<Document>();
    doc->model.setSourceModel(&doc->gui);
    doc->model.load(QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file));
    return doc;
}

const QPsdAbstractLayerItem *firstLayer(const QPsdExporterTreeItemModel &model)
{
    for (int r = 0; r < model.rowCount(); ++r) {
        if (const auto *item = model.layerItem(model.index(r, 0)))
            return item;
    }
    return nullptr;
}

QString warning(const QString &layer, const QString &attribute)
{
    return u"Test exporter: layer '%1': %2 is not supported and was omitted"_s.arg(layer, attribute);
}

// Expects exactly this warning. Matched as an anchored, escaped regular
// expression so that no 8-bit codec is involved: a const char * message
// built with qPrintable() goes through the local 8-bit codec, which is not
// UTF-8 on Windows and mangles non-ASCII layer names.
void expectWarning(const QString &message)
{
    QTest::ignoreMessage(QtWarningMsg,
                         QRegularExpression(QRegularExpression::anchoredPattern(
                                 QRegularExpression::escape(message))));
}

QByteArray readReport(const QDir &dir)
{
    QFile file(dir.filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

} // namespace

using Entry = QPsdExporterPlugin::UnsupportedAttribute;

class tst_PsdExporterUnsupportedReport : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void warningAndRecord();
    void duplicatesRecordedOnce();
    void reportFileContent();
    void noFileWhenNothingReported();
    void resetBetweenExports();
    void unnamedItemLabel();
    void hiddenLayerIsReported();

private:
    std::unique_ptr<Document> doc;
    const QPsdAbstractLayerItem *layer = nullptr;
};

void tst_PsdExporterUnsupportedReport::initTestCase()
{
    doc = load(u"shape/circle.psd"_s);
    QVERIFY(doc->model.rowCount() > 0);
    layer = firstLayer(doc->model);
    QVERIFY(layer);
    QVERIFY(!layer->name().isEmpty());
}

void tst_PsdExporterUnsupportedReport::warningAndRecord()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    ReportingExporter exporter;
    const QString layerName = layer->name();
    exporter.reports = [&](const QPsdExporterPlugin *p) {
        p->reportUnsupported(layer, u"gradient fill"_s);
        p->reportUnsupported(QString(), u"blend mode Dissolve"_s);
    };
    expectWarning(warning(layerName, u"gradient fill"_s));
    expectWarning(warning(QString(), u"blend mode Dissolve"_s));
    QVERIFY(exporter.exportTo(&doc->model, tmp.path(), {}));

    const QList<Entry> expected {
        { layerName, u"gradient fill"_s },
        { QString(), u"blend mode Dissolve"_s },
    };
    QCOMPARE(exporter.unsupportedAttributes(), expected);
}

void tst_PsdExporterUnsupportedReport::duplicatesRecordedOnce()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    ReportingExporter exporter;
    exporter.reports = [](const QPsdExporterPlugin *p) {
        p->reportUnsupported(u"A"_s, u"stroke"_s);
        p->reportUnsupported(u"A"_s, u"stroke"_s);
        p->reportUnsupported(u"B"_s, u"stroke"_s);
        p->reportUnsupported(u"A"_s, u"outer glow"_s);
        p->reportUnsupported(u"A"_s, u"stroke"_s);
    };
    // Every call warns, even a duplicate.
    for (int i = 0; i < 3; ++i)
        expectWarning(warning(u"A"_s, u"stroke"_s));
    expectWarning(warning(u"B"_s, u"stroke"_s));
    expectWarning(warning(u"A"_s, u"outer glow"_s));
    QVERIFY(exporter.exportTo(&doc->model, tmp.path(), {}));

    const QList<Entry> expected {
        { u"A"_s, u"stroke"_s },
        { u"B"_s, u"stroke"_s },
        { u"A"_s, u"outer glow"_s },
    };
    QCOMPARE(exporter.unsupportedAttributes(), expected);
    QCOMPARE(readReport(QDir(tmp.path())), "A\tstroke\nB\tstroke\nA\touter glow\n"_ba);
}

void tst_PsdExporterUnsupportedReport::reportFileContent()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    ReportingExporter exporter;
    // A Japanese layer name ("Layer 1"), spelled with escapes so the test
    // does not depend on the compiler's source charset.
    const QString nonAscii = u"\u30EC\u30A4\u30E4\u30FC 1"_s;
    exporter.reports = [&](const QPsdExporterPlugin *p) {
        p->reportUnsupported(nonAscii, u"inner shadow"_s);
        p->reportUnsupported(QString(), u"document blend"_s);
    };
    expectWarning(warning(nonAscii, u"inner shadow"_s));
    expectWarning(warning(QString(), u"document blend"_s));
    QVERIFY(exporter.exportTo(&doc->model, tmp.path(), {}));

    const QByteArray expected = nonAscii.toUtf8() + "\tinner shadow\n\tdocument blend\n";
    QCOMPARE(readReport(QDir(tmp.path())), expected);
}

void tst_PsdExporterUnsupportedReport::noFileWhenNothingReported()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    ReportingExporter exporter;
    QTest::failOnWarning();
    QVERIFY(exporter.exportTo(&doc->model, tmp.path(), {}));
    QVERIFY(exporter.unsupportedAttributes().isEmpty());
    QVERIFY(!QFileInfo::exists(QDir(tmp.path()).filePath(QPsdExporterPlugin::unsupportedReportFileName())));
}

void tst_PsdExporterUnsupportedReport::resetBetweenExports()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());
    const QString reportPath = dir.filePath(QPsdExporterPlugin::unsupportedReportFileName());
    ReportingExporter exporter;

    // First export reports two entries.
    exporter.reports = [](const QPsdExporterPlugin *p) {
        p->reportUnsupported(u"A"_s, u"stroke"_s);
        p->reportUnsupported(u"B"_s, u"color overlay"_s);
    };
    expectWarning(warning(u"A"_s, u"stroke"_s));
    expectWarning(warning(u"B"_s, u"color overlay"_s));
    QVERIFY(exporter.exportTo(&doc->model, tmp.path(), {}));
    QCOMPARE(exporter.unsupportedAttributes().size(), 2);
    QVERIFY(QFileInfo::exists(reportPath));

    // Second export into the same dir reports one entry: list and file hold
    // only that one, the earlier entries are not appended to.
    exporter.reports = [](const QPsdExporterPlugin *p) {
        p->reportUnsupported(u"A"_s, u"stroke"_s);
    };
    expectWarning(warning(u"A"_s, u"stroke"_s));
    QVERIFY(exporter.exportTo(&doc->model, tmp.path(), {}));
    const QList<Entry> expected { { u"A"_s, u"stroke"_s } };
    QCOMPARE(exporter.unsupportedAttributes(), expected);
    QCOMPARE(readReport(dir), "A\tstroke\n"_ba);

    // Third export reports nothing: the stale file is removed.
    exporter.reports = {};
    QVERIFY(exporter.exportTo(&doc->model, tmp.path(), {}));
    QVERIFY(exporter.unsupportedAttributes().isEmpty());
    QVERIFY(!QFileInfo::exists(reportPath));

    // A second plugin instance starts empty and does not see another's list.
    ReportingExporter other;
    QVERIFY(other.unsupportedAttributes().isEmpty());
}

// An item without a name is labelled "<unnamed layer #ID>" in the warning,
// the list and the report file
void tst_PsdExporterUnsupportedReport::unnamedItemLabel()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    auto unnamed = load(u"shape/circle.psd"_s);
    auto *item = const_cast<QPsdAbstractLayerItem *>(firstLayer(unnamed->model));
    QVERIFY(item);
    item->setName(QString());
    item->setId(42);
    ReportingExporter exporter;
    exporter.reports = [&](const QPsdExporterPlugin *p) {
        p->reportUnsupported(item, u"gradient fill"_s);
    };
    const QString label = u"<unnamed layer #42>"_s;
    expectWarning(warning(label, u"gradient fill"_s));
    QVERIFY(exporter.exportTo(&unnamed->model, tmp.path(), {}));
    const QList<Entry> expected { { label, u"gradient fill"_s } };
    QCOMPARE(exporter.unsupportedAttributes(), expected);
    QCOMPARE(readReport(QDir(tmp.path())), "<unnamed layer #42>\tgradient fill\n"_ba);
}

// A layer hidden by its export hint is reported like a visible one (Figma)
void tst_PsdExporterUnsupportedReport::hiddenLayerIsReported()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString error;
    const QString psd = PolicyFixtures::writeEffectsShape(tmp.filePath(u"psd"_s), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    auto *plugin = QPsdExporterPlugin::plugin("figma");
    QVERIFY(plugin);
    QList<Entry> reports[2];
    for (int hidden = 0; hidden < 2; ++hidden) {
        QPsdGuiLayerTreeItemModel gui;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&gui);
        model.load(psd);
        if (hidden) {
            for (int row = 0; row < model.rowCount(); ++row) {
                const QModelIndex index = model.index(row, 0);
                auto hint = model.layerHint(index);
                hint.visible = false;
                model.setLayerHint(index, hint);
            }
        }
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = model.size();
        QVERIFY(QDir().mkpath(tmp.filePath(u"out%1"_s.arg(hidden))));
        QVERIFY(plugin->exportTo(&model, tmp.filePath(u"out%1/export.figma.json"_s.arg(hidden)), config));
        reports[hidden] = plugin->unsupportedAttributes();
    }
    QVERIFY(!reports[0].isEmpty());
    QCOMPARE(reports[1], reports[0]);
}

QTEST_MAIN(tst_PsdExporterUnsupportedReport)
#include "tst_psdexporter_unsupported_report.moc"
