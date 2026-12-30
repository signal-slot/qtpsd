// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The React Native exporter draws the gradient overlay, satin and inner glow
// of an image layer with react-native-svg. A drawn one is not reported; one it
// does not draw is reported exactly once as layer name + attribute (one
// warning, one entry, one line of unsupported_attributes.txt).

#include "policyfixtures.h"
#include "reactnativereport.h"

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDirIterator>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;
namespace PFD = PolicyFixtures::detail;

namespace {

constexpr char LayerName[] = "Target";

QStringList warnings;
QtMessageHandler previousHandler = nullptr;

void collectWarnings(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (type == QtWarningMsg && message.contains(u"is not supported and was omitted"_s))
        warnings.append(message);
    previousHandler(type, context, message);
}

QVariant gradientOverlay(const QByteArray &style, const QByteArray &mode = "Nrml")
{
    QPsdDescriptor d = PFD::gradientFill(PF::GradientKind::Diamond).value<QPsdDescriptor>();
    auto data = d.data();
    data.insert("enab", true);
    data.insert("Md  ", PFD::enumValue("BlnM", mode));
    data.insert("Opct", PFD::unitFloat("#Prc", 100.0));
    data.insert("Type", PFD::enumValue("GrdT", style));
    d.setData(data);
    d.setKeyOrder(d.keyOrder() + QList<QByteArray>{ "enab", "Md  ", "Opct" });
    return PFD::var(d);
}

QVariant satin(const QByteArray &mode = "Mltp")
{
    return PFD::var(PFD::descriptor("ChFX", {
        { "enab", true },
        { "Md  ", PFD::enumValue("BlnM", mode) },
        { "Clr ", PFD::rgb(Qt::black) },
        { "AntA", false },
        { "Invr", true },
        { "Opct", PFD::unitFloat("#Prc", 50.0) },
        { "lagl", PFD::unitFloat("#Ang", 19.0) },
        { "Dstn", PFD::unitFloat("#Pxl", 11.0) },
        { "blur", PFD::unitFloat("#Pxl", 14.0) },
    }));
}

QVariant innerGlow(const QByteArray &mode = "Scrn")
{
    return PFD::var(PFD::descriptor("IrGl", {
        { "enab", true },
        { "Md  ", PFD::enumValue("BlnM", mode) },
        { "Clr ", PFD::rgb(Qt::yellow) },
        { "Opct", PFD::unitFloat("#Prc", 75.0) },
        { "GlwT", PFD::enumValue("BETE", "SfBL") },
        { "Ckmt", PFD::unitFloat("#Pxl", 0.0) },
        { "blur", PFD::unitFloat("#Pxl", 10.0) },
        { "glwS", PFD::enumValue("IGSr", "SrcE") },
    }));
}

QVariant colorOverlay()
{
    return PFD::var(PFD::descriptor("SoFi", {
        { "enab", true },
        { "Md  ", PFD::enumValue("BlnM", "Nrml") },
        { "Opct", PFD::unitFloat("#Prc", 100.0) },
        { "Clr ", PFD::rgb(Qt::red) },
    }));
}

} // namespace

class tst_ReactNativeReportOverlay : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase() { previousHandler = qInstallMessageHandler(collectWarnings); }
    void cleanupTestCase() { qInstallMessageHandler(previousHandler); }
    void report_data();
    void report();
};

void tst_ReactNativeReportOverlay::report_data()
{
    QTest::addColumn<PFD::Items>("fx");
    QTest::addColumn<int>("layerBlend");
    // Attributes reported for the layer, sorted
    QTest::addColumn<QStringList>("expected");
    // SVG ids the export must (not) define: what is drawn
    QTest::addColumn<QStringList>("drawn");

    const auto row = [](const char *name, const PFD::Items &fx, const QStringList &expected,
                        const QStringList &drawn, QPsdBlend::Mode layerBlend = QPsdBlend::Normal) {
        QTest::newRow(name) << fx << int(layerBlend) << expected << drawn;
    };
    const QString overlay = u"gradientOverlay"_s;
    const QString glow = u"innerGlow"_s;
    const QString sat = u"satin"_s;

    row("all drawn", { { "GrFl", gradientOverlay("Lnr ") }, { "ChFX", satin() }, { "IrGl", innerGlow() } },
        {}, { overlay, glow, sat });
    row("angle overlay", { { "GrFl", gradientOverlay("Angl") } },
        { u"gradient overlay effect"_s }, {});
    row("angle overlay, glow and satin drawn",
        { { "GrFl", gradientOverlay("Angl") }, { "ChFX", satin() }, { "IrGl", innerGlow() } },
        { u"gradient overlay effect"_s }, { glow, sat });
    row("blended layer", { { "GrFl", gradientOverlay("Lnr ") } },
        { u"gradient overlay effect"_s }, {}, QPsdBlend::Multiply);
    row("overlay blend mode", { { "GrFl", gradientOverlay("Lnr ", "Dslv") } },
        { u"gradient overlay effect blend mode Dissolve"_s }, { overlay });
    row("satin and glow blend mode",
        { { "GrFl", gradientOverlay("Lnr ") }, { "ChFX", satin("Dslv") }, { "IrGl", innerGlow("Dslv") } },
        { u"inner glow effect blend mode Dissolve"_s, u"satin effect blend mode Dissolve"_s }, { overlay });
    // A one-colour stroke makes the Image a bordered box: no satin, no glow
    row("bordered image", { { "GrFl", gradientOverlay("Lnr ") }, { "ChFX", satin() },
                            { "IrGl", innerGlow() }, { "FrFX", PFD::stroke(Qt::red, 4.0) } },
        { u"inner glow effect"_s, u"satin effect"_s }, { overlay });
    row("none drawn", { { "GrFl", gradientOverlay("Angl") }, { "ChFX", satin() },
                        { "IrGl", innerGlow() }, { "FrFX", PFD::stroke(Qt::red, 4.0) } },
        { u"gradient overlay effect"_s, u"inner glow effect"_s, u"satin effect"_s }, {});
    // An opaque Normal colour overlay (tintColor) hides the gradient below it
    row("covered by colour overlay", { { "GrFl", gradientOverlay("Lnr ") }, { "SoFi", colorOverlay() } },
        {}, {});
}

void tst_ReactNativeReportOverlay::report()
{
    QFETCH(PFD::Items, fx);
    QFETCH(int, layerBlend);
    QFETCH(QStringList, expected);
    QFETCH(QStringList, drawn);

    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    if (!plugin)
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir dir;
    const PFD::Layer target = PFD::makeLayer(LayerName, PF::FeatureRect, PF::MultiplyColor, {
        { "lyid", PFD::layerId(PF::FeatureLayerId) },
        { "lfx2", PFD::effects(fx) },
    }, QPsdBlend::Mode(layerBlend));
    QString error;
    const QString psd = PFD::write(dir.path(), u"overlay.psd"_s, { PFD::pixelLayer(), target },
                                  PFD::mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    warnings.clear();
    QVERIFY(plugin->exportTo(&model, out.path(), config));

    QStringList lines;
    QStringList logged;
    for (const QString &attribute : expected) {
        lines.append(u"layer '%1': %2"_s.arg(QLatin1StringView(LayerName), attribute));
        logged.append(u"%1 exporter: layer '%2': %3 is not supported and was omitted"_s
                          .arg(plugin->name(), QLatin1StringView(LayerName), attribute));
    }
    QStringList reported = ReactNativeReport::reported(plugin).split(u'\n', Qt::SkipEmptyParts);
    QStringList file = ReactNativeReport::reportFile(out.path()).split(u'\n', Qt::SkipEmptyParts);
    reported.sort();
    file.sort();
    warnings.sort();
    QCOMPARE(reported, lines);
    QCOMPARE(file, lines);
    QCOMPARE(warnings, logged);

    QString tsx;
    QDirIterator it(out.filePath(u"components"_s), { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        QVERIFY(f.open(QIODevice::ReadOnly));
        tsx += QString::fromUtf8(f.readAll());
    }
    QVERIFY(!tsx.isEmpty());
    for (const QString &kind : { u"gradientOverlay"_s, u"innerGlow"_s, u"satin"_s }) {
        const bool found = tsx.contains(u"id=\"%1"_s.arg(kind));
        QVERIFY2(found == drawn.contains(kind), qPrintable(kind + u'\n' + tsx));
    }
}

QTEST_MAIN(tst_ReactNativeReportOverlay)
#include "tst_psdexporter_reactnative_report_overlay.moc"
