// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyassert.h"
#include "policyfixtures.h"
#include "reactnativecapture.h"

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's Pin Light, Vivid Light and Lighter
// Color, drawn like the arithmetic modes (reactnative_blend_arith): the layer
// and its backdrop of plain image layers in one react-native-svg Svg, with a
// Filter on the layer. Nothing is rendered into an image. Vivid Light needs
// FeBlend color-burn and color-dodge, which only the web has: on iOS and
// Android the layer has no filter and "blend mode VividLight on iOS and
// Android" is reported. With a fill opacity under 100 %, which no Photoshop
// composite covers, the layer stays Normal and "blend mode <mode>" is reported.
//
// psdZoo() pins the emitted chain; render() scores the psd-zoo files against
// their Photoshop Image Data (the only ground truth) and QSKIPs without the
// capture toolchain. The floors are the measured scores minus two points.
// vividlight's composite is plain white like its backdrop, and lightercolor's
// is its backdrop everywhere, so these scores cannot tell every wrong formula
// from the right one: the chains are pinned for that.
// The fixtures (generated PSDs) check structure only.
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting.
class tst_ReactNativeBlendSelect : public QObject
{
    Q_OBJECT
private slots:
    void psdZoo_data() { addRows(); }
    void psdZoo();
    void render_data() { addRows(); }
    void render();
    void fixtures_data();
    void fixtures();

private:
    static void addRows();
};

namespace {

QString matrix(const char *in, const char *result, const char *values)
{
    return u"<FeColorMatrix in=\"%1\" result=\"%2\" type=\"matrix\" values=\"%3\" />"_s
        .arg(QLatin1StringView(in), QLatin1StringView(result), QLatin1StringView(values));
}

QStringList modeChain(const QString &mode)
{
    if (mode == "LighterColor"_L1)
        return { matrix("base", "inverted", "-1 0 0 0 1 0 -1 0 0 1 0 0 -1 0 1 0 0 0 0 1"),
                 u"<FeComposite in=\"source\" in2=\"inverted\" k2={0.5} k3={0.5} operator=\"arithmetic\" result=\"difference\" />"_s,
                 matrix("difference", "lighter", "0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 7650 15045 2805 0 -12750"),
                 u"<FeComposite in=\"source\" in2=\"lighter\" operator=\"in\" result=\"picked\" />"_s,
                 u"<FeComposite in=\"picked\" in2=\"base\" operator=\"over\" result=\"blended\" />"_s };
    const bool pin = mode == "PinLight"_L1;
    return { matrix("source", "darken", "2 0 0 0 0 0 2 0 0 0 0 0 2 0 0 0 0 0 0 1"),
             matrix("source", "lighten", "2 0 0 0 -1 0 2 0 0 -1 0 0 2 0 -1 0 0 0 0 1"),
             u"<FeBlend in=\"darken\" in2=\"base\" mode=\"%1\" result=\"darkened\" />"_s.arg(pin ? "darken"_L1 : "color-burn"_L1),
             u"<FeBlend in=\"lighten\" in2=\"darkened\" mode=\"%1\" result=\"blended\" />"_s.arg(pin ? "lighten"_L1 : "color-dodge"_L1) };
}

// One Svg with the backdrop images and, last, the layer with the filter whose
// primitives are the backdrop, the mode's chain and the alpha mixing
void verifyChain(const QString &code, const QString &mode, int backdropImages)
{
    QVERIFY2(!code.contains(u"mixBlendMode"_s), qPrintable(code));
    QCOMPARE(code.count(u"<Filter "_s), 1);
    QCOMPARE(code.count(u"<FeImage "_s), backdropImages);
    QCOMPARE(code.count(u"<SvgImage "_s), backdropImages + 1);

    const QString opaque = u"values=\"1 0 0 0 0 0 1 0 0 0 0 0 1 0 0 0 0 0 0 1\" />"_s;
    QStringList expected = {
        u"<FeColorMatrix in=\"SourceGraphic\" result=\"source\" type=\"matrix\" "_s + opaque,
        u"<FeColorMatrix in={Platform.OS === 'web' ? 'backdrop' : 'BackgroundImage'} result=\"base\" type=\"matrix\" "_s + opaque,
    };
    expected += modeChain(mode);
    expected += {
        u"<FeComposite in=\"blended\" in2={Platform.OS === 'web' ? 'backdrop' : 'BackgroundImage'} operator=\"in\" result=\"covered\" />"_s,
        u"<FeComposite in=\"covered\" in2=\"source\" operator=\"over\" result=\"mixed\" />"_s,
        u"<FeComposite in=\"mixed\" in2=\"SourceGraphic\" operator=\"in\" />"_s,
        u"</Filter>"_s,
        mode == "VividLight"_L1 ? u"<SvgImage filter={Platform.OS === 'web' ? 'url(#blend"_s : u"<SvgImage filter=\"url(#blend"_s,
    };
    qsizetype at = 0;
    for (const QString &line : std::as_const(expected)) {
        const qsizetype found = code.indexOf(line, at);
        QVERIFY2(found >= 0, qPrintable(u"missing or out of order: "_s + line + u"\n"_s + code));
        at = found + line.size();
    }
    QVERIFY2(code.indexOf(u"<SvgImage "_s, at) < 0, "the blended layer is not the last image");
}

// The blend modes reported for the layer: Vivid Light's on iOS and Android only
void verifyReport(const QList<PolicyAssert::UnsupportedEntry> &entries, const QString &layer, const QString &mode)
{
    if (mode == "VividLight"_L1) {
        QCOMPARE(entries.size(), 1);
        QVERIFY(PolicyAssert::isReported(entries, layer, u"blend mode VividLight on iOS and Android"_s));
    } else {
        QVERIFY2(entries.isEmpty(), "a blend mode drawn by the filter was reported");
    }
}

// The code's line ends are CRLF on Windows (written in text mode)
PolicyAssert::ExportResult exportReactNative(const QString &psd, QTemporaryDir *out)
{
    PolicyAssert::ExportResult r = PolicyAssert::exportWith(PolicyAssert::ReactNative, psd, out);
    r.code.replace(u"\r\n"_s, u"\n"_s);
    return r;
}

} // namespace

void tst_ReactNativeBlendSelect::addRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("mode");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<int>("backdrops");
    QTest::addColumn<double>("floorScore");
    // measured with this change (before: the layer drawn Normal)
    QTest::newRow("pinlight") << u"blend_mode/pinlight.psd"_s << u"PinLight"_s << u"Pin Light Layer"_s << 1 << 98.0; // 100.00 (38.32)
    QTest::newRow("vividlight") << u"blend_mode/vividlight.psd"_s << u"VividLight"_s << u"Vivid Light Layer"_s << 1 << 98.0; // 100.00 (28.97)
    QTest::newRow("lightercolor") << u"blend_mode/lightercolor.psd"_s << u"LighterColor"_s << u"Lighter Color"_s << 2 << 98.0; // 100.00 (15.15)
}

void tst_ReactNativeBlendSelect::psdZoo()
{
    QFETCH(QString, file);
    QFETCH(QString, mode);
    QFETCH(QString, layer);
    QFETCH(int, backdrops);
    const QString path = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(path))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    const PolicyAssert::ExportResult r = exportReactNative(path, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    // Nothing is rasterized: the images are the layers' own PNGs
    QCOMPARE(r.images.size(), backdrops + 1);
    for (const QString &image : r.images)
        QVERIFY2(!image.contains(u"_baked."_s) && !image.endsWith(u"merged.png"_s), qPrintable(image));
    verifyChain(r.code, mode, backdrops);
    if (QTest::currentTestFailed())
        return;
    verifyReport(r.unsupported, layer, mode);
}

void tst_ReactNativeBlendSelect::render()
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

// Generated PSDs (structure only; nothing here is scored or a reference)
void tst_ReactNativeBlendSelect::fixtures_data()
{
    QTest::addColumn<int>("mode");
    QTest::addColumn<QString>("modeName");
    QTest::addColumn<int>("opacity");
    QTest::addColumn<int>("fillOpacity");
    const std::pair<QPsdBlend::Mode, QString> modes[] = {
        { QPsdBlend::PinLight, u"PinLight"_s },
        { QPsdBlend::VividLight, u"VividLight"_s },
        { QPsdBlend::LighterColor, u"LighterColor"_s },
    };
    for (const auto &[mode, name] : modes) {
        QTest::addRow("%s, layer opacity 50 %%", qPrintable(name)) << int(mode) << name << 128 << 255;
        QTest::addRow("%s, fill opacity 50 %%", qPrintable(name)) << int(mode) << name << 255 << 128;
    }
}

void tst_ReactNativeBlendSelect::fixtures()
{
    QFETCH(int, mode);
    QFETCH(QString, modeName);
    QFETCH(int, opacity);
    QFETCH(int, fillOpacity);
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");
    using namespace PolicyFixtures;
    using namespace PolicyFixtures::detail;
    const QString name = u"Select Layer"_s;

    QHash<QByteArray, QVariant> ali = { { "lyid", layerId(FeatureLayerId) } };
    if (fillOpacity < 255)
        ali.insert("iOpa", QVariant::fromValue<quint8>(fillOpacity));
    const QList<Layer> layers = {
        pixelLayer(),
        makeLayer("Select Layer", FeatureRect, QColor(40, 120, 200), ali, QPsdBlend::Mode(mode), opacity),
    };
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QString error;
    const QString psd = write(dir.path(), u"select.psd"_s, layers, mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    QTemporaryDir out;
    const PolicyAssert::ExportResult r = exportReactNative(psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    // Only the layers' own PNGs
    QCOMPARE(r.images.size(), layers.size());

    if (fillOpacity == 255) {
        verifyChain(r.code, modeName, 1);
        if (QTest::currentTestFailed())
            return;
        QVERIFY2(r.code.contains(u"opacity={0.502}"_s), qPrintable(r.code));
        verifyReport(r.unsupported, name, modeName);
    } else {
        QVERIFY2(!r.code.contains(u"<Filter "_s), qPrintable(r.code));
        QVERIFY2(PolicyAssert::isReported(r.unsupported, name, u"blend mode "_s + modeName),
                 qPrintable(u"not reported: blend mode "_s + modeName));
    }
}

QTEST_MAIN(tst_ReactNativeBlendSelect)
#include "tst_psdexporter_reactnative_blend_select.moc"
