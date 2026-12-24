// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;
using namespace PF::detail;

// No-rasterization policy (owner, 2026-12-23) for the Qt for MCUs exporter:
// Qt for MCUs has no MultiEffect, so layer effects and Dissolve are left out
// and reported as layer name + attribute. The layer keeps its element and no
// image (and no merged.png) is written to imitate the effect. Every row is
// compared with the same PSD without the attribute. The fixtures are written
// with QPsdWriter; they are not Photoshop renderings and are never compared
// against.
//
// Left out on purpose (comments below): gradient overlay (qml-fills),
// image-layer effects (the shared layer image still bakes satin, inner
// glow ...: shared-layerimage), blend modes other than Dissolve
// (policy-merged-fallback).
class tst_PsdExporterPolicyQtForMcu : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void shapeEffects_data();
    void shapeEffects();
    void textEffects_data();
    void textEffects();
    void dissolve();

private:
    // All files of an export, relative to its directory, sorted; the report is not a generated file
    static QStringList allFiles(const QString &dir)
    {
        QStringList files;
        QDirIterator it(dir, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext())
            files.append(QDir(dir).relativeFilePath(it.next()));
        files.removeAll(QPsdExporterPlugin::unsupportedReportFileName());
        files.sort();
        return files;
    }
    static QString shapePsd(const QString &dir, const QString &name, const QVariant &lfx2);
    static QString textPsd(const QString &dir, const QString &name, const QVariant &lfx2);
    void checkAgainstBaseline(const QString &psd, const QString &baselinePsd, const QString &layer,
                              const QStringList &reportedAttributes, const QStringList &keptMarkers,
                              bool checkReport = true);

    QTemporaryDir m_fixtures;
};

static QVariant rect(double v) { return unitFloat("#Pxl", v); }
static QVariant pct(double v) { return unitFloat("#Prc", v); }
static QVariant ang(double v) { return unitFloat("#Ang", v); }

static QVariant curve()
{
    return var(descriptor("ShpC", {
        { "Nm  ", QStringLiteral("Linear") },
        { "Crv ", QVariantList {
              var(descriptor("CrPt", { { "Hrzn", 0.0 }, { "Vrtc", 0.0 } })),
              var(descriptor("CrPt", { { "Hrzn", 255.0 }, { "Vrtc", 255.0 } })),
          } },
    }));
}

static QVariant dropShadow()
{
    return var(descriptor("DrSh", {
        { "enab", true }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Mltp") }, { "Clr ", rgb(Qt::black) },
        { "Opct", pct(75) }, { "uglg", false }, { "lagl", ang(120) },
        { "Dstn", rect(6) }, { "Ckmt", rect(0) }, { "blur", rect(8) },
        { "Nose", pct(0) }, { "AntA", false }, { "layerConceals", true },
        { "Trns", curve() },
    }));
}

static QVariant innerShadow()
{
    return var(descriptor("IrSh", {
        { "enab", true }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Mltp") }, { "Clr ", rgb(Qt::black) },
        { "Opct", pct(75) }, { "uglg", false }, { "lagl", ang(120) },
        { "Dstn", rect(6) }, { "Ckmt", rect(0) }, { "blur", rect(8) },
        { "Nose", pct(0) }, { "AntA", false }, { "Trns", curve() },
    }));
}

static QVariant innerGlow()
{
    return var(descriptor("IrGl", {
        { "enab", true }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Scrn") }, { "Clr ", rgb(QColor(255, 255, 0)) },
        { "Opct", pct(75) }, { "Ckmt", rect(0) }, { "blur", rect(8) },
        { "glwS", enumValue("IGSr", "SrcE") }, { "Nose", pct(0) }, { "AntA", false },
        { "Trns", curve() },
    }));
}

static QVariant colorOverlay()
{
    return var(descriptor("SoFi", {
        { "enab", true }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Nrml") }, { "Clr ", rgb(QColor(255, 0, 0)) },
        { "Opct", pct(100) },
    }));
}

static QVariant satin()
{
    return var(descriptor("ChFX", {
        { "enab", true }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Mltp") }, { "Clr ", rgb(Qt::black) },
        { "Opct", pct(50) }, { "AntA", true }, { "Invr", true },
        { "lagl", ang(19) }, { "Dstn", rect(11) }, { "blur", rect(14) },
        { "MpgS", curve() },
    }));
}

static QVariant bevel()
{
    return var(descriptor("ebbl", {
        { "enab", true }, { "present", true }, { "showInDialog", true },
        { "hglM", enumValue("BlnM", "Scrn") }, { "hglC", rgb(Qt::white) }, { "hglO", pct(75) },
        { "sdwM", enumValue("BlnM", "Mltp") }, { "sdwC", rgb(Qt::black) }, { "sdwO", pct(75) },
        { "bvlT", enumValue("BESl", "SfBL") }, { "bvlS", enumValue("BESs", "InrB") },
        { "uglg", true }, { "lagl", ang(120) }, { "Lald", ang(30) },
        { "srgR", pct(100) }, { "blur", rect(5) }, { "bvlD", enumValue("BESs", "In  ") },
    }));
}

QString tst_PsdExporterPolicyQtForMcu::shapePsd(const QString &dir, const QString &name, const QVariant &lfx2)
{
    QHash<QByteArray, QVariant> ali = {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "SoCo", var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } })) },
        { "vmsk", rectangleVectorMask(PF::FeatureRect) },
    };
    if (lfx2.isValid())
        ali.insert("lfx2", lfx2);
    const Layer shape = makeLayer(PF::EffectsShapeLayerName, PF::FeatureRect, QColor(), ali);
    QString error;
    const QString path = write(dir, name, { pixelLayer(), shape }, mergedImage(), &error);
    return path;
}

QString tst_PsdExporterPolicyQtForMcu::textPsd(const QString &dir, const QString &name, const QVariant &lfx2)
{
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    QHash<QByteArray, QVariant> ali = {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "TySh", typeTool(QString::fromLatin1(PF::TextContent), origin, bounds) },
    };
    if (lfx2.isValid())
        ali.insert("lfx2", lfx2);
    const Layer text = makeLayer(PF::TextLayerName, bounds.translated(origin).toAlignedRect(), QColor(), ali);
    QString error;
    return write(dir, name, { pixelLayer(), text }, mergedImage(), &error);
}

void tst_PsdExporterPolicyQtForMcu::initTestCase()
{
    QVERIFY(m_fixtures.isValid());
    QVERIFY(QPsdExporterPlugin::keys().contains("QtForMCU"));
}

// Exports `psd` and its attribute-free `baselinePsd`: the layer's element is
// kept, exactly `reportedAttributes` are reported for it (nothing for the
// pixel layer), and the files written are those of the baseline (no new
// image, no merged.png).
void tst_PsdExporterPolicyQtForMcu::checkAgainstBaseline(const QString &psd, const QString &baselinePsd,
                                                         const QString &layer,
                                                         const QStringList &reportedAttributes,
                                                         const QStringList &keptMarkers,
                                                         bool checkReport)
{
    QTemporaryDir baseDir, outDir;
    const PA::ExportResult base = PA::exportWith(PA::QtForMCU, baselinePsd, &baseDir);
    QVERIFY2(base.ok, qPrintable(base.error));
    const PA::ExportResult r = PA::exportWith(PA::QtForMCU, psd, &outDir);
    QVERIFY2(r.ok, qPrintable(r.error));

    // The element of the layer is still in the QML: the same elements as
    // without the attribute (the exporter writes no layer name for shapes
    // and text, so the markers identify the element)
    static const QRegularExpression elements(u"\\b(Image|Rectangle|Text|Shape|Item)\\s*\\{"_s);
    QCOMPARE(r.code.count(elements), base.code.count(elements));
    for (const QString &marker : keptMarkers)
        QVERIFY2(r.code.contains(marker, Qt::CaseInsensitive), qPrintable(marker + u"\n"_s + r.code));

    // Reported: layer name + attribute, nothing else. Rows whose attribute
    // the QML exporter drops without a report yet (qml-silent-reports) only
    // check that nothing else is reported.
    QStringList reported;
    for (const auto &e : r.unsupported) {
        QCOMPARE(e.first, layer);
        reported.append(e.second);
    }
    reported.sort();
    QStringList expected = reportedAttributes;
    expected.sort();
    if (checkReport)
        QCOMPARE(reported, expected);
    QVERIFY(base.unsupported.isEmpty());

    // No generated image, no merged.png: the same files as without the attribute
    QVERIFY2(!r.images.contains(u"merged.png"_s), qPrintable(r.images.join(u',')));
    QCOMPARE(r.images, base.images);
    QCOMPARE(allFiles(r.dir), allFiles(base.dir));
    QVERIFY(!QFileInfo::exists(QDir(r.dir).filePath(u"merged.png"_s)));
}

// Shape layer (solid fill + vector mask) with one effect
void tst_PsdExporterPolicyQtForMcu::shapeEffects_data()
{
    QTest::addColumn<QVariant>("fx");
    QTest::addColumn<QStringList>("reported");
    QTest::addColumn<bool>("checkReport");

    // Qt for MCUs (NoGPU) draws none of the effects: each is reported
    QTest::newRow("drop shadow") << effects({ { "DrSh", dropShadow() } })
                                 << QStringList{ u"drop shadow effect"_s } << true;
    QTest::newRow("outer glow") << effects({ { "OrGl", outerGlow() } })
                                << QStringList{ u"outer glow effect"_s } << true;
    QTest::newRow("inner shadow") << effects({ { "IrSh", innerShadow() } })
                                  << QStringList{ u"inner shadow effect"_s } << true;
    // Inner glow and satin of a shape layer are reported; those of an image
    // layer still go through the shared layer image (shared-layerimage): no row.
    QTest::newRow("inner glow") << effects({ { "IrGl", innerGlow() } })
                                << QStringList{ u"inner glow effect"_s } << true;
    QTest::newRow("satin") << effects({ { "ChFX", satin() } })
                           << QStringList{ u"satin effect"_s } << true;
    QTest::newRow("stroke") << effects({ { "FrFX", stroke(Qt::red, 4.0) } })
                            << QStringList{ u"stroke effect"_s } << true;
    QTest::newRow("color overlay") << effects({ { "SoFi", colorOverlay() } })
                                   << QStringList{ u"color overlay effect"_s } << true;
    // The exporter reads "ebbl" without reporting or drawing it: element and
    // images are checked, no report is expected (qml-silent-reports).
    QTest::newRow("bevel and emboss (not reported yet)") << effects({ { "ebbl", bevel() } })
                                                         << QStringList{} << false;
    // Gradient overlay (GrFl) is a fill: left to qml-fills / policy-tests.
    QTest::newRow("several effects") << effects({ { "DrSh", dropShadow() }, { "OrGl", outerGlow() },
                                                  { "FrFX", stroke(Qt::red, 4.0) },
                                                  { "SoFi", colorOverlay() } })
                                     << QStringList{ u"drop shadow effect"_s, u"outer glow effect"_s,
                                                     u"stroke effect"_s, u"color overlay effect"_s } << true;
}

void tst_PsdExporterPolicyQtForMcu::shapeEffects()
{
    QFETCH(QVariant, fx);
    QFETCH(QStringList, reported);
    QFETCH(bool, checkReport);

    const QString dir = m_fixtures.path();
    const QString psd = shapePsd(dir, u"fx.psd"_s, fx);
    const QString baseline = shapePsd(dir, u"base.psd"_s, QVariant());
    QVERIFY(!psd.isEmpty() && !baseline.isEmpty());
    // The shape keeps its own fill colour
    checkAgainstBaseline(psd, baseline, QString::fromLatin1(PF::EffectsShapeLayerName), reported,
                         { PF::EffectsShapeFillColor.name(QColor::HexArgb) }, checkReport);
}

// Text layer with one effect: the text stays a Text element
void tst_PsdExporterPolicyQtForMcu::textEffects_data()
{
    QTest::addColumn<QVariant>("fx");
    QTest::addColumn<QStringList>("reported");
    QTest::addColumn<bool>("checkReport");

    // The QML exporter reports no effect of a text layer yet
    // (outputText() never calls reportUnsupportedEffects(): qml-silent-reports),
    // so only the element and the written files are checked here.
    QTest::newRow("stroke") << effects({ { "FrFX", stroke(Qt::red, 2.0) } })
                            << QStringList{ u"stroke effect"_s } << false;
    QTest::newRow("outer glow") << effects({ { "OrGl", outerGlow() } })
                                << QStringList{ u"outer glow effect"_s } << false;
    QTest::newRow("drop shadow") << effects({ { "DrSh", dropShadow() } })
                                 << QStringList{ u"drop shadow effect"_s } << false;
    QTest::newRow("inner shadow") << effects({ { "IrSh", innerShadow() } })
                                  << QStringList{ u"inner shadow effect"_s } << false;
}

void tst_PsdExporterPolicyQtForMcu::textEffects()
{
    QFETCH(QVariant, fx);
    QFETCH(QStringList, reported);
    QFETCH(bool, checkReport);

    const QString dir = m_fixtures.path();
    const QString psd = textPsd(dir, u"text_fx.psd"_s, fx);
    const QString baseline = textPsd(dir, u"text_base.psd"_s, QVariant());
    QVERIFY(!psd.isEmpty() && !baseline.isEmpty());
    checkAgainstBaseline(psd, baseline, QString::fromLatin1(PF::TextLayerName), reported,
                         { u"Text {"_s }, checkReport);
}

// Dissolve: the layer composites like a Normal one with its own opacity
void tst_PsdExporterPolicyQtForMcu::dissolve()
{
    const QString dir = m_fixtures.path();
    QString error;
    const QString psd = PF::writeDissolve(dir, &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    const Layer top = makeLayer(PF::DissolveLayerName, PF::FeatureRect, PF::DissolveColor,
                                { { "lyid", layerId(PF::FeatureLayerId) } }, QPsdBlend::Normal, 128);
    const QString baseline = write(dir, u"dissolve_base.psd"_s, { pixelLayer(), top }, mergedImage(), &error);
    QVERIFY2(!baseline.isEmpty(), qPrintable(error));

    checkAgainstBaseline(psd, baseline, QString::fromLatin1(PF::DissolveLayerName),
                         { u"blend mode Dissolve"_s }, { u"images/policy_dissolve.png"_s });
}

QTEST_MAIN(tst_PsdExporterPolicyQtForMcu)
#include "tst_psdexporter_policy_qtformcu.moc"
