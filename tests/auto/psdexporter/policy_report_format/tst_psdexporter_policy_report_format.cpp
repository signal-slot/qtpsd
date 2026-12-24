// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Cross-exporter test of the unsupported-attribute report format (owner policy
// of 2026-12-23): every exporter writes unsupported_attributes.txt through
// QPsdExporterPlugin::reportUnsupported(), one "layer<TAB>attribute" line per
// omission, never twice, and warns with the same layer and attribute.
// Fixtures are written with QPsdWriter (PolicyFixtures), not Photoshop files.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

namespace {
QStringList g_warnings;
QtMessageHandler g_previous = nullptr;

void collectWarnings(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    if (type == QtWarningMsg)
        g_warnings.append(msg);
    if (g_previous)
        g_previous(type, context, msg);
}

// Fixture PSDs not in PolicyFixtures: one plain solid shape, nothing unsupported
QString writeSolidShape(const QString &dir, QString *error)
{
    using namespace PF::detail;
    const QVariant soco = var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } }));
    const Layer shape = makeLayer("Plain Solid Shape", PF::FeatureRect, QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "SoCo", soco },
        { "vmsk", rectangleVectorMask(PF::FeatureRect) },
    });
    return write(dir, u"plain_solid_shape.psd"_s, { shape }, mergedImage(), error);
}
}

class tst_PsdExporterPolicyReportFormat : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase() { qInstallMessageHandler(g_previous); }
    void report_data();
    void report();
    void supportedOnly_data();
    void supportedOnly();

private:
    QTemporaryDir m_psdDir;
    QMap<QString, QString> m_psds;
    QString m_solid;
};

void tst_PsdExporterPolicyReportFormat::initTestCase()
{
    QVERIFY(m_psdDir.isValid());
    QString error;
    m_psds = PF::writeAll(m_psdDir.path(), &error);
    QVERIFY2(!m_psds.isEmpty(), qPrintable(error));
    m_solid = writeSolidShape(m_psdDir.path(), &error);
    QVERIFY2(!m_solid.isEmpty(), qPrintable(error));
    g_previous = qInstallMessageHandler(collectWarnings);
}

void tst_PsdExporterPolicyReportFormat::report_data()
{
    QTest::addColumn<int>("exporter");
    QTest::addColumn<QString>("fixture");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QStringList>("attributes");

    // Attributes no exporter expresses natively (docs/export_unsupported_inventory.md,
    // "Attribute names"): the outer glow effect of a shape layer and a diamond
    // gradient fill. Each exporter must report at least the first one of its list.
    for (const PA::Exporter e : PA::allExporters()) {
        // Flutter paints the outer glow natively and reports nothing: no row.
        if (e != PA::Flutter) {
            QTest::addRow("%s effects shape", PA::label(e)) << int(e)
                << QString::fromLatin1(PF::EffectsShapeId) << QString::fromLatin1(PF::EffectsShapeLayerName)
                << QStringList{ u"outer glow effect"_s };
        }
        // The QML exporters do not report the diamond gradient fill yet (plan
        // item qml-fills, in review): no row until it lands.
        if (e == PA::QtQuick || e == PA::QtQuickNoGPU || e == PA::QtForMCU)
            continue;
        QTest::addRow("%s diamond gradient", PA::label(e)) << int(e)
            << QString::fromLatin1(PF::GradientDiamondId) << QString::fromLatin1(PF::GradientShapeLayerName)
            << QStringList{ u"diamond gradient fill"_s };
    }
}

void tst_PsdExporterPolicyReportFormat::report()
{
    QFETCH(int, exporter);
    QFETCH(QString, fixture);
    QFETCH(QString, layer);
    QFETCH(QStringList, attributes);

    QTemporaryDir out;
    g_warnings.clear();
    const PA::ExportResult r = PA::exportWith(PA::Exporter(exporter), m_psds.value(fixture), &out);
    const QStringList warnings = g_warnings;
    QVERIFY2(r.ok, qPrintable(r.error));

    // 1. the report file exists in the export directory
    const QString reportPath = QDir(r.dir).filePath(QPsdExporterPlugin::unsupportedReportFileName());
    QVERIFY2(QFile::exists(reportPath), qPrintable(reportPath));

    // 2. every line is "layer<TAB>attribute", both parts non-empty, no CR
    QFile file(reportPath);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray text = file.readAll();
    QVERIFY2(text.endsWith('\n'), "report does not end with a newline");
    const QStringList lines = QString::fromUtf8(text).split(u'\n');
    QCOMPARE(lines.last(), QString());
    qsizetype count = 0;
    for (const QString &line : lines.first(lines.size() - 1)) {
        const QStringList parts = line.split(u'\t');
        QVERIFY2(parts.size() == 2 && !parts[0].isEmpty() && !parts[1].isEmpty() && !line.contains(u'\r'),
                 qPrintable(u"bad report line: '"_s + line + u'\''));
        ++count;
    }
    QVERIFY2(count > 0, "empty report");
    QCOMPARE(r.unsupported.size(), count);

    // 3. the fixture's layer and attribute are named
    for (const QString &attribute : attributes)
        QVERIFY2(PA::isReported(r.unsupported, layer, attribute),
                 qPrintable(u"not reported: '"_s + layer + u"' / "_s + attribute));

    // 4. the same layer/attribute pair is not listed twice
    QSet<PA::UnsupportedEntry> seen;
    for (const PA::UnsupportedEntry &e : r.unsupported) {
        QVERIFY2(!seen.contains(e), qPrintable(u"listed twice: '"_s + e.first + u"' / "_s + e.second));
        seen.insert(e);
    }

    // 5. the warning names the same layer and attribute for every entry
    for (const PA::UnsupportedEntry &e : r.unsupported) {
        bool found = false;
        for (const QString &w : warnings)
            found = found || (w.contains(u'\'' + e.first + u'\'') && w.contains(e.second));
        QVERIFY2(found, qPrintable(u"no warning for '"_s + e.first + u"' / "_s + e.second));
    }
}

void tst_PsdExporterPolicyReportFormat::supportedOnly_data()
{
    QTest::addColumn<int>("exporter");
    for (const PA::Exporter e : PA::allExporters())
        QTest::newRow(PA::label(e)) << int(e);
}

void tst_PsdExporterPolicyReportFormat::supportedOnly()
{
    QFETCH(int, exporter);
    QTemporaryDir out;
    g_warnings.clear();
    const PA::ExportResult r = PA::exportWith(PA::Exporter(exporter), m_solid, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    // The shared API writes the file at the first report only: none expected
    QVERIFY2(r.unsupported.isEmpty(), "plain solid shape reported as unsupported");
    const QString reportPath = QDir(r.dir).filePath(QPsdExporterPlugin::unsupportedReportFileName());
    if (QFile::exists(reportPath))
        QCOMPARE(QFileInfo(reportPath).size(), qint64(0));
    for (const QString &w : std::as_const(g_warnings))
        QVERIFY2(!w.contains(u"is not supported and was omitted"_s), qPrintable(w));
}

QTEST_MAIN(tst_PsdExporterPolicyReportFormat)
#include "tst_psdexporter_policy_report_format.moc"
