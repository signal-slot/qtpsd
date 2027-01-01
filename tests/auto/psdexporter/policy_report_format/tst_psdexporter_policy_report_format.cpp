// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Cross-exporter test of the unsupported-attribute report format (owner policy
// of 2026-12-23): every exporter writes unsupported_attributes.txt through
// QPsdExporterPlugin::reportUnsupported(), one "layer<TAB>attribute" line per
// omission, never twice, and warns with the same layer and attribute.
// Fixtures are written with QPsdWriter (PolicyFixtures), not Photoshop files.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QBuffer>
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

// Shape layer with a vector stroke (vstk) whose content is a diamond gradient;
// the shape's fill is solid. The shared writers only write solid stroke content.
QString writeDiamondGradientStroke(const QString &dir, QString *error)
{
    using namespace PF::detail;
    const QPsdDescriptor d = descriptor("strokeStyle", {
        { "strokeStyleVersion", 2 },
        { "strokeEnabled", true },
        { "fillEnabled", true },
        { "strokeStyleLineWidth", unitFloat("#Pxl", 4.0) },
        { "strokeStyleLineDashOffset", unitFloat("#Pnt", 0.0) },
        { "strokeStyleMiterLimit", 100.0 },
        { "strokeStyleLineCapType", enumValue("strokeStyleLineCapType", "strokeStyleButtCap") },
        { "strokeStyleLineJoinType", enumValue("strokeStyleLineJoinType", "strokeStyleMiterJoin") },
        { "strokeStyleLineAlignment", enumValue("strokeStyleLineAlignment", "strokeStyleAlignInside") },
        { "strokeStyleScaleLock", false },
        { "strokeStyleStrokeAdjust", false },
        { "strokeStyleLineDashSet", QVariantList {} },
        { "strokeStyleBlendMode", enumValue("BlnM", "Nrml") },
        { "strokeStyleOpacity", unitFloat("#Prc", 100.0) },
        { "strokeStyleContent", gradientFill(PF::GradientKind::Diamond) },
        { "strokeStyleResolution", 72.0 },
    });
    QByteArray bytes = u32(16); // version
    QBuffer out(&bytes);
    out.open(QIODevice::Append);
    d.write(&out);
    out.close();
    QBuffer in(&bytes);
    in.open(QIODevice::ReadOnly);
    const QVariant vstk = QVariant::fromValue(QPsdVectorStrokeData(&in, quint32(bytes.size())));

    const QVariant soco = var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } }));
    const Layer shape = makeLayer(PF::StrokeShapeLayerName, PF::FeatureRect, QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "SoCo", soco },
        { "vmsk", rectangleVectorMask(PF::FeatureRect) },
        { "vstk", vstk },
    });
    return write(dir, u"diamond_gradient_stroke.psd"_s, { shape }, mergedImage(), error);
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
    void diamondGradientStroke_data();
    void diamondGradientStroke();
    void supportedOnly_data();
    void supportedOnly();

private:
    QTemporaryDir m_psdDir;
    QMap<QString, QString> m_psds;
    QString m_solid;
    QString m_strokePsd;
};

void tst_PsdExporterPolicyReportFormat::initTestCase()
{
    QVERIFY(m_psdDir.isValid());
    QString error;
    m_psds = PF::writeAll(m_psdDir.path(), &error);
    QVERIFY2(!m_psds.isEmpty(), qPrintable(error));
    m_solid = writeSolidShape(m_psdDir.path(), &error);
    QVERIFY2(!m_solid.isEmpty(), qPrintable(error));
    m_strokePsd = writeDiamondGradientStroke(m_psdDir.path(), &error);
    QVERIFY2(!m_strokePsd.isEmpty(), qPrintable(error));
    m_psds.insert(u"diamond_gradient_stroke"_s, m_strokePsd);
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
        // QtQuick (GPU) draws it too (qtquick_outer_glow), and so does Slint,
        // but neither draws the stroke effect of the same shape. LVGL draws
        // both: no row.
        if (e != PA::Flutter && e != PA::LVGL) {
            const bool drawsGlow = e == PA::QtQuick || e == PA::Slint;
            QTest::addRow("%s effects shape", PA::label(e)) << int(e)
                << QString::fromLatin1(PF::EffectsShapeId) << QString::fromLatin1(PF::EffectsShapeLayerName)
                << QStringList{ drawsGlow ? u"stroke effect"_s : u"outer glow effect"_s };
        }
        // LVGL draws the fixture's right-angle diamond natively: no row
        // React Native draws it as SVG geometry (reactnative_gradients): no row
        // QtQuick (GPU) draws it with a ShaderEffect (qtquick_gradient_diamond): no row
        // Flutter draws it with a FragmentProgram (flutter_diamond_native): no row
        // Slint draws it as quadrants with linear gradients (slint_diamond): no row
        if (e != PA::LVGL && e != PA::ReactNative && e != PA::QtQuick && e != PA::Flutter && e != PA::Slint) {
            QTest::addRow("%s diamond gradient", PA::label(e)) << int(e)
                << QString::fromLatin1(PF::GradientDiamondId) << QString::fromLatin1(PF::GradientShapeLayerName)
                << QStringList{ u"diamond gradient fill"_s };
        }
    }

    // The QML and Flutter exporters report a diamond gradient stroke of a shape layer
    // (a vstk whose content is a diamond gradient).
    for (const PA::Exporter e : PA::allExporters()) {
        if (e != PA::QtQuick && e != PA::QtQuickNoGPU && e != PA::QtForMCU && e != PA::Flutter)
            continue;
        QTest::addRow("%s diamond gradient stroke", PA::label(e)) << int(e)
            << u"diamond_gradient_stroke"_s << QString::fromLatin1(PF::StrokeShapeLayerName)
            << QStringList{ u"diamond gradient stroke"_s };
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

void tst_PsdExporterPolicyReportFormat::diamondGradientStroke_data()
{
    QTest::addColumn<int>("exporter");
    for (const PA::Exporter e : { PA::QtQuick, PA::QtQuickNoGPU, PA::QtForMCU })
        QTest::newRow(PA::label(e)) << int(e);
}

// A shape whose vector stroke is a diamond gradient: the shape stays, the
// stroke is reported by layer name and attribute, and no image is written.
void tst_PsdExporterPolicyReportFormat::diamondGradientStroke()
{
    QFETCH(int, exporter);
    const QString layer = QString::fromLatin1(PF::StrokeShapeLayerName);
    const QString attribute = u"diamond gradient stroke"_s;

    QTemporaryDir out;
    g_warnings.clear();
    const PA::ExportResult r = PA::exportWith(PA::Exporter(exporter), m_strokePsd, &out);
    const QStringList warnings = g_warnings;
    QVERIFY2(r.ok, qPrintable(r.error));

    // the shape element is kept in the generated QML (a Rectangle with its
    // solid fill); only the unsupported stroke is left out
    QVERIFY2(r.code.contains(u"Rectangle {"_s), qPrintable(r.code));
    QVERIFY2(r.code.contains(u"color: \"#ff2850c8\""_s), qPrintable(r.code));

    // the report file and the warning name the layer and the attribute
    const QList<PA::UnsupportedEntry> report = PA::readUnsupportedReport(r.dir);
    QVERIFY2(PA::isReported(report, layer, attribute), "not in unsupported_attributes.txt");
    bool warned = false;
    for (const QString &w : warnings)
        warned = warned || (w.contains(u'\'' + layer + u'\'') && w.contains(attribute));
    QVERIFY2(warned, "no warning naming the layer and the attribute");

    // no generated image
    QVERIFY2(r.images.isEmpty(), qPrintable(r.images.join(u", "_s)));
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
