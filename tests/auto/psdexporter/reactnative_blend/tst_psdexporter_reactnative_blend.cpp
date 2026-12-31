// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyassert.h"
#include "policyfixtures.h"
#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's per-layer blend modes.
//
// A layer takes mixBlendMode (React Native 0.82+, New Architecture) on its
// outer View or Svg where React Native has the mode: multiply, screen,
// overlay, darken, lighten, color-dodge, color-burn, hard-light, soft-light,
// difference, exclusion, hue, saturation, color and luminosity. Normal and
// pass-through emit nothing. Linear dodge, linear/pin light, hard mix, lighter
// color and subtract are react-native-svg filters, and so are divide and vivid
// light on the web only (reported "on iOS and Android"). Linear burn, darker
// color and dissolve are not drawn: the layer is kept, drawn Normal, and
// reported as "layer '<name>': blend mode <mode>". Nothing is baked.
//
// Each file is exported, rendered with scripts/reactnative2png.sh and scored
// against the file's Photoshop Image Data (the only ground truth) with the
// metric of tst_psdexporter_similarity. structure() needs no toolchain;
// render() QSKIPs without the capture toolchain (found via
// $CONNECTED_DEPS_DIR/reactnative_capture). The floors are the measured
// scores minus about two points.
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting.
class tst_ReactNativeBlend : public QObject
{
    Q_OBJECT
private slots:
    void structure_data() { addRows(); }
    void structure();
    void render_data() { addRows(); }
    void render();
    void textLayer_data();
    void textLayer();

private:
    static void addRows();
};

void tst_ReactNativeBlend::addRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("mix");
    QTest::addColumn<QString>("omission");
    QTest::addColumn<double>("floorScore");
    // mix: the mixBlendMode value the export must hold (empty: none may be);
    // omission: the blend mode warning that must be reported (empty: none)
    const auto row = [](const char *file, const char *mix, const char *omission, double floorScore) {
        QTest::newRow(file) << QString::fromLatin1(file) << QString::fromLatin1(mix) << QString::fromLatin1(omission) << floorScore;
    };
    // Modes React Native has: native mixBlendMode, nothing reported
    row("blend_mode/color.psd", "color", "", 98.0); // 100.00
    row("blend_mode/colorburn.psd", "color-burn", "", 98.0); // 100.00
    row("blend_mode/colordodge.psd", "color-dodge", "", 98.0); // 100.00
    row("blend_mode/darken.psd", "darken", "", 98.0); // 100.00
    row("blend_mode/difference.psd", "difference", "", 98.0); // 100.00
    row("blend_mode/exclusion.psd", "exclusion", "", 98.0); // 100.00
    row("blend_mode/hardlight.psd", "hard-light", "", 98.0); // 100.00
    row("blend_mode/hue.psd", "hue", "", 98.0); // 100.00
    row("blend_mode/lighten.psd", "lighten", "", 98.0); // 100.00
    row("blend_mode/luminosity.psd", "luminosity", "", 98.0); // 100.00
    row("blend_mode/multiply.psd", "multiply", "", 98.0); // 100.00
    row("blend_mode/overlay.psd", "overlay", "", 98.0); // 100.00
    row("blend_mode/saturation.psd", "saturation", "", 98.0); // 100.00
    row("blend_mode/screen.psd", "screen", "", 98.0); // 100.00
    row("blend_mode/softlight.psd", "soft-light", "", 98.0); // 100.00
    // A pass-through group does not isolate: its blended child is emitted next
    // to the group's siblings, so it blends with what lies below the group
    // (51.00 before)
    row("group/passthrough.psd", "multiply", "", 98.5); // 100.00
    // Modes mixBlendMode lacks: a react-native-svg filter, or drawn Normal and
    // reported
    row("blend_mode/darkercolor.psd", "", "blend mode DarkerColor", 98.0); // 100.00
    row("blend_mode/dissolve.psd", "", "blend mode Dissolve", 67.0); // 68.86
    row("blend_mode/divide.psd", "", "blend mode Divide", 98.0); // 100.00
    row("blend_mode/hardmix.psd", "", "", 98.0); // 100.00 (a filter since reactnative_blend_arith)
    row("blend_mode/lightercolor.psd", "", "", 98.0); // 100.00 (a filter since reactnative_blend_select)
    row("blend_mode/linearburn.psd", "", "blend mode LinearBurn", 98.0); // 100.00
    row("blend_mode/lineardodge.psd", "", "", 98.0); // 100.00 (a filter since reactnative_blend_arith)
    row("blend_mode/linearlight.psd", "", "", 98.0); // 100.00 (a filter since reactnative_blend_arith)
    row("blend_mode/pinlight.psd", "", "", 98.0); // 100.00 (a filter since reactnative_blend_select)
    row("blend_mode/subtract.psd", "", "", 98.0); // 100.00 (a filter since reactnative_blend_arith)
    row("blend_mode/vividlight.psd", "", "blend mode VividLight", 98.0); // 100.00 (web filter since reactnative_blend_select; omitted on iOS and Android)
}

static QString readComponents(const QString &exportDir)
{
    QString all;
    QDirIterator it(exportDir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
            all += QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    }
    return all;
}

void tst_ReactNativeBlend::structure()
{
    QFETCH(QString, file);
    QFETCH(QString, mix);
    QFETCH(QString, omission);
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u'/' + file))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));
    // The same omissions in unsupportedAttributes() and the report file
    const QString reported = ReactNativeReport::reported(plugin);
    const QString reportFile = ReactNativeReport::reportFile(out.path());
    QCOMPARE(reportFile.isNull(), reported.isEmpty());
    if (!reported.isEmpty())
        QCOMPARE(reportFile, reported);

    const QString tsx = readComponents(out.path());
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    QVERIFY2(!tsx.contains(u"< />"_s), "invalid empty element in the export");

    // Nothing is rasterized from the composite
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s) && name != u"merged.png"_s,
                 qPrintable(u"composite raster written: "_s + name));
    }

    if (mix.isEmpty())
        QVERIFY2(!tsx.contains(u"mixBlendMode"_s), "mixBlendMode must not be in the export");
    else
        QVERIFY2(tsx.contains(u"mixBlendMode: '%1'"_s.arg(mix)), qPrintable(u"missing mixBlendMode: "_s + mix));
    if (omission.isEmpty())
        QVERIFY2(!reported.contains(u"blend mode"_s), qPrintable(reported));
    else
        QVERIFY2(reported.contains(omission), qPrintable(u"not reported: "_s + omission + u"\nreported:\n"_s + reported));
}

void tst_ReactNativeBlend::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));

    const QImage imageData = ReactNativeCapture::decodeImageData(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString error;
    const QImage captured = ReactNativeCapture::exportAndCapture(file, out.path(), &error);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), imageData.size());

    const double score = ReactNativeCapture::compareImages(imageData, captured);
    if (ReactNativeCapture::reportOnly()) {
        qInfo("%s: %.2f", qPrintable(file), score);
        return;
    }
    QVERIFY2(score >= floorScore, qPrintable(u"%1: %2% < floor %3%"_s.arg(file).arg(score, 0, 'f', 2).arg(floorScore)));
}

// A text layer does not go through outputBase(): its native blend mode must
// still reach the <Text>, and a mode React Native lacks must be reported. No
// psd-zoo file has a blended text layer, so the layer is generated
// (PolicyFixtures); this checks structure only, nothing is scored.
void tst_ReactNativeBlend::textLayer_data()
{
    QTest::addColumn<int>("mode");
    QTest::addColumn<QString>("mix");
    QTest::addColumn<QString>("omission");
    QTest::newRow("multiply") << int(QPsdBlend::Multiply) << u"multiply"_s << QString();
    QTest::newRow("screen") << int(QPsdBlend::Screen) << u"screen"_s << QString();
    QTest::newRow("linearburn") << int(QPsdBlend::LinearBurn) << QString() << u"blend mode LinearBurn"_s;
    QTest::newRow("normal") << int(QPsdBlend::Normal) << QString() << QString();
}

void tst_ReactNativeBlend::textLayer()
{
    QFETCH(int, mode);
    QFETCH(QString, mix);
    QFETCH(QString, omission);
    using namespace PolicyFixtures;
    using namespace PolicyFixtures::detail;
    constexpr char name[] = "Blended Text";

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    const Layer text = makeLayer(name, bounds.translated(origin).toAlignedRect(), QColor(), {
        { "lyid", layerId(FeatureLayerId) },
        { "TySh", typeTool(QString::fromLatin1(TextContent), origin, bounds) },
    }, QPsdBlend::Mode(mode));
    QString error;
    const QString psd = write(dir.path(), u"blended_text.psd"_s, { pixelLayer(), text }, mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const PolicyAssert::ExportResult r = PolicyAssert::exportWith(PolicyAssert::ReactNative, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(r.code.contains(u"<Text"_s), qPrintable(r.code));
    if (mix.isEmpty())
        QVERIFY2(!r.code.contains(u"mixBlendMode"_s), qPrintable(r.code));
    else
        QVERIFY2(r.code.contains(u"mixBlendMode: '%1'"_s.arg(mix)), qPrintable(r.code));
    const bool reported = std::any_of(r.unsupported.cbegin(), r.unsupported.cend(), [&](const auto &e) {
        return e.first == QString::fromLatin1(name) && e.second.startsWith(u"blend mode"_s);
    });
    if (omission.isEmpty())
        QVERIFY2(!reported, "a native or Normal blend mode was reported");
    else
        QVERIFY2(PolicyAssert::isReported(r.unsupported, QString::fromLatin1(name), omission), qPrintable(omission));
    // Nothing is rasterized: the only image is the pixel layer's own
    QCOMPARE(r.images.size(), 1);
}

QTEST_MAIN(tst_ReactNativeBlend)
#include "tst_psdexporter_reactnative_blend.moc"
