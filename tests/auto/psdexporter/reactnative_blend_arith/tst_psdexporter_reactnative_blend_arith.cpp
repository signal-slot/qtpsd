// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyassert.h"
#include "policyfixtures.h"
#include "reactnativecapture.h"

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's arithmetic blend modes: Linear Dodge,
// Subtract, Divide, Linear Light and Hard Mix, which mixBlendMode lacks. An
// image layer in one of them over a backdrop of plain image layers is drawn
// with its backdrop in one react-native-svg Svg: the backdrop layers as
// SvgImages of their own PNGs, the layer as an SvgImage with a Filter that
// computes the mode from SourceGraphic and the backdrop (FeImage of the
// backdrop PNGs on the web, BackgroundImage on iOS and Android). Nothing is
// rendered into an image. Divide needs FeBlend color-dodge, which only the web
// has: on iOS and Android the layer has no filter and "blend mode Divide on
// iOS and Android" is reported. Other cases (a backdrop with opacity, effects
// or another blend; a fill opacity under 100 % with the modes Photoshop treats
// it apart) keep the layer Normal and report "blend mode <mode>".
//
// psdZoo() exports the psd-zoo blend_mode files and checks the emitted filter
// chain; render() scores them against the file's Photoshop Image Data (the
// only ground truth) and QSKIPs without the capture toolchain. The floors are
// the measured scores minus about two points. lineardodge, hardmix and divide
// have a white composite, the same as the backdrop, so their scores do not
// tell a right formula from a wrong one; the chains are pinned by psdZoo().
// The fixtures (PolicyFixtures, generated PSDs) check structure only.
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting.
class tst_ReactNativeBlendArith : public QObject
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

// The primitives of each mode's chain, after the common head (backdrop and
// source made opaque) and before the common tail (mixed by backdrop and
// source alpha)
QStringList modeChain(const QString &mode)
{
    if (mode == "LinearDodge"_L1)
        return { u"<FeComposite in=\"source\" in2=\"base\" k2={1} k3={1} operator=\"arithmetic\" result=\"blended\" />"_s };
    if (mode == "Subtract"_L1)
        return { u"<FeColorMatrix in=\"base\" result=\"inverted\" type=\"matrix\" values=\"-1 0 0 0 1 0 -1 0 0 1 0 0 -1 0 1 0 0 0 0 1\" />"_s,
                 u"<FeComposite in=\"source\" in2=\"inverted\" k2={1} k3={1} operator=\"arithmetic\" result=\"sum\" />"_s,
                 u"<FeColorMatrix in=\"sum\" result=\"blended\" type=\"matrix\" values=\"-1 0 0 0 1 0 -1 0 0 1 0 0 -1 0 1 0 0 0 0 1\" />"_s };
    if (mode == "LinearLight"_L1)
        return { u"<FeColorMatrix in=\"source\" result=\"lighten\" type=\"matrix\" values=\"2 0 0 0 -1 0 2 0 0 -1 0 0 2 0 -1 0 0 0 0 1\" />"_s,
                 u"<FeColorMatrix in=\"source\" result=\"darken\" type=\"matrix\" values=\"-2 0 0 0 1 0 -2 0 0 1 0 0 -2 0 1 0 0 0 0 1\" />"_s,
                 u"<FeComposite in=\"base\" in2=\"lighten\" k2={1} k3={1} operator=\"arithmetic\" result=\"lightened\" />"_s,
                 u"<FeColorMatrix in=\"lightened\" result=\"inverted\" type=\"matrix\" values=\"-1 0 0 0 1 0 -1 0 0 1 0 0 -1 0 1 0 0 0 0 1\" />"_s,
                 u"<FeComposite in=\"inverted\" in2=\"darken\" k2={1} k3={1} operator=\"arithmetic\" result=\"sum\" />"_s,
                 u"<FeColorMatrix in=\"sum\" result=\"blended\" type=\"matrix\" values=\"-1 0 0 0 1 0 -1 0 0 1 0 0 -1 0 1 0 0 0 0 1\" />"_s };
    if (mode == "HardMix"_L1)
        // k4 is in 0..255 units on Android
        return { u"<FeComposite in=\"source\" in2=\"base\" k2={255} k3={255} k4={Platform.OS === 'android' ? -64770 : -254} operator=\"arithmetic\" result=\"blended\" />"_s };
    if (mode == "Divide"_L1)
        return { u"<FeColorMatrix in=\"source\" result=\"inverted\" type=\"matrix\" values=\"-1 0 0 0 1 0 -1 0 0 1 0 0 -1 0 1 0 0 0 0 1\" />"_s,
                 u"<FeBlend in=\"inverted\" in2=\"base\" mode=\"color-dodge\" result=\"blended\" />"_s };
    return {};
}

const QString backdropInput = u"in={Platform.OS === 'web' ? 'backdrop' : 'BackgroundImage'}"_s;

// Checks the Svg of a blended layer in code: one Filter with the common head,
// the mode's chain and the common tail in order, the backdrop read per
// platform, the layer an SvgImage with the filter
void verifyChain(const QString &code, const QString &mode, int backdropImages)
{
    QVERIFY2(code.contains(u"import { View, StyleSheet, Platform"_s) || code.contains(u", Platform }"_s)
                 || code.contains(u", Platform,"_s),
             "Platform is not imported");
    QVERIFY2(!code.contains(u"mixBlendMode"_s), "an arithmetic mode must not use mixBlendMode");
    QCOMPARE(code.count(u"<Filter "_s), 1);
    QVERIFY2(code.contains(u"filterUnits=\"userSpaceOnUse\""_s), qPrintable(code));
    QVERIFY2(code.contains(u"colorInterpolationFilters=\"sRGB\""_s), qPrintable(code));
    // web: the backdrop PNGs through FeImage, merged
    QVERIFY2(code.contains(u"{Platform.OS === 'web' && (<>"_s), qPrintable(code));
    QCOMPARE(code.count(u"<FeImage "_s), backdropImages);
    QCOMPARE(code.count(u"<FeMergeNode "_s), backdropImages);

    QStringList expected = {
        u"<FeColorMatrix in=\"SourceGraphic\" result=\"source\" type=\"matrix\" values=\"1 0 0 0 0 0 1 0 0 0 0 0 1 0 0 0 0 0 0 1\" />"_s,
        u"<FeColorMatrix "_s + backdropInput + u" result=\"base\" type=\"matrix\" values=\"1 0 0 0 0 0 1 0 0 0 0 0 1 0 0 0 0 0 0 1\" />"_s,
    };
    expected += modeChain(mode);
    expected += {
        u"<FeComposite in=\"blended\" in2={Platform.OS === 'web' ? 'backdrop' : 'BackgroundImage'} operator=\"in\" result=\"covered\" />"_s,
        u"<FeComposite in=\"covered\" in2=\"source\" operator=\"over\" result=\"mixed\" />"_s,
        u"<FeComposite in=\"mixed\" in2=\"SourceGraphic\" operator=\"in\" />"_s,
    };
    qsizetype at = 0;
    for (const QString &line : std::as_const(expected)) {
        const qsizetype found = code.indexOf(line, at);
        QVERIFY2(found >= 0, qPrintable(u"missing or out of order: "_s + line + u"\n"_s + code));
        at = found + line.size();
    }
    // The filter goes on the layer; Divide's on the web only
    static const QRegularExpression filterUse(u"<SvgImage filter=(\"url\\(#blend\\d+\\)\"|\\{Platform.OS === 'web' \\? 'url\\(#blend\\d+\\)' : undefined\\})"_s);
    const auto use = filterUse.match(code);
    QVERIFY2(use.hasMatch(), qPrintable(code));
    QCOMPARE(use.captured(1).startsWith(u'{'), mode == "Divide"_L1);
    // The backdrop layers are drawn in the same Svg, before the layer
    QCOMPARE(code.count(u"<SvgImage "_s), backdropImages + 1);
    QVERIFY(code.lastIndexOf(u"<SvgImage "_s) == use.capturedStart());
    QVERIFY2(!code.contains(u"<Image\n"_s), "a backdrop or blended layer stayed a React Native Image");
}

// Exports like PolicyAssert::exportWith, with the code's line ends made '\n':
// the exporter writes its sources in text mode, so they have CRLF on Windows
PolicyAssert::ExportResult exportReactNative(const QString &psd, QTemporaryDir *out)
{
    PolicyAssert::ExportResult r = PolicyAssert::exportWith(PolicyAssert::ReactNative, psd, out);
    r.code.replace(u"\r\n"_s, u"\n"_s);
    return r;
}

bool reportsBlend(const QList<PolicyAssert::UnsupportedEntry> &entries)
{
    return std::any_of(entries.cbegin(), entries.cend(), [](const auto &e) { return e.second.startsWith(u"blend mode"_s); });
}

} // namespace

void tst_ReactNativeBlendArith::addRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("mode");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<double>("floorScore");
    const auto row = [](const char *file, const char *mode, const char *layer, double floorScore) {
        QTest::newRow(file) << QString::fromLatin1(file) << QString::fromLatin1(mode) << QString::fromLatin1(layer) << floorScore;
    };
    // measured with this change (before: the layer drawn Normal)
    row("blend_mode/lineardodge.psd", "LinearDodge", "Linear Dodge Layer", 98.0); // 100.00 (0.00)
    row("blend_mode/subtract.psd", "Subtract", "Subtract Layer", 98.0);           // 100.00 (0.00)
    row("blend_mode/linearlight.psd", "LinearLight", "Linear Light Layer", 98.0); // 100.00 (38.32)
    row("blend_mode/hardmix.psd", "HardMix", "Hard Mix Layer", 98.0);             // 100.00 (0.00)
    row("blend_mode/divide.psd", "Divide", "Divide Layer", 98.0);                 // 100.00 (38.32)
}

void tst_ReactNativeBlendArith::psdZoo()
{
    QFETCH(QString, file);
    QFETCH(QString, mode);
    QFETCH(QString, layer);
    const QString path = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(path))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    const PolicyAssert::ExportResult r = exportReactNative(path, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    // Nothing is rasterized: the images are the two layers' own PNGs
    QCOMPARE(r.images.size(), 2);
    for (const QString &image : r.images)
        QVERIFY2(!image.contains(u"_baked."_s) && !image.endsWith(u"merged.png"_s), qPrintable(image));

    verifyChain(r.code, mode, 1);
    if (mode == "Divide"_L1) {
        QVERIFY2(PolicyAssert::isReported(r.unsupported, layer, u"blend mode Divide on iOS and Android"_s),
                 "Divide's native omission is not reported");
        QCOMPARE(r.unsupported.size(), 1);
    } else {
        QVERIFY2(!reportsBlend(r.unsupported), "a blend mode drawn by the filter was reported");
    }
}

void tst_ReactNativeBlendArith::render()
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

// Generated PSDs (structure only; nothing here is scored or a reference):
// which backdrops the filter takes and which stay Normal and reported
void tst_ReactNativeBlendArith::fixtures_data()
{
    QTest::addColumn<QString>("kind");
    QTest::addColumn<int>("mode");
    // drawn: a Filter is emitted (with backdrops FeImages); else Normal + "blend mode <mode>"
    QTest::addColumn<bool>("drawn");
    QTest::addColumn<int>("backdrops");
    QTest::newRow("two backdrops, layer opacity 50 %") << u"twoBackdrops"_s << int(QPsdBlend::Subtract) << true << 2;
    QTest::newRow("hidden layer in the backdrop") << u"hiddenBackdrop"_s << int(QPsdBlend::LinearDodge) << true << 1;
    QTest::newRow("subtract fill opacity 50 %") << u"fillOpacity"_s << int(QPsdBlend::Subtract) << true << 1;
    QTest::newRow("no backdrop") << u"noBackdrop"_s << int(QPsdBlend::LinearLight) << false << 0;
    QTest::newRow("backdrop with opacity") << u"translucentBackdrop"_s << int(QPsdBlend::Subtract) << false << 1;
    QTest::newRow("backdrop with a blend mode") << u"blendedBackdrop"_s << int(QPsdBlend::LinearDodge) << false << 1;
    QTest::newRow("hard mix fill opacity 50 %") << u"fillOpacity"_s << int(QPsdBlend::HardMix) << false << 1;
    QTest::newRow("linear dodge fill opacity 50 %") << u"fillOpacity"_s << int(QPsdBlend::LinearDodge) << false << 1;
}

void tst_ReactNativeBlendArith::fixtures()
{
    QFETCH(QString, kind);
    QFETCH(int, mode);
    QFETCH(bool, drawn);
    QFETCH(int, backdrops);
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");
    using namespace PolicyFixtures;
    using namespace PolicyFixtures::detail;
    constexpr char name[] = "Arith Layer";
    const auto blendName = [](QPsdBlend::Mode m) {
        switch (m) {
        case QPsdBlend::Subtract: return u"Subtract"_s;
        case QPsdBlend::LinearDodge: return u"LinearDodge"_s;
        case QPsdBlend::LinearLight: return u"LinearLight"_s;
        case QPsdBlend::HardMix: return u"HardMix"_s;
        default: return QString();
        }
    };

    QList<Layer> layers;
    QHash<QByteArray, QVariant> ali = { { "lyid", layerId(FeatureLayerId) } };
    quint8 opacity = 255;
    if (kind != "noBackdrop"_L1) {
        Layer bottom = pixelLayer();
        if (kind == "translucentBackdrop"_L1)
            bottom.record.setOpacity(128);
        if (kind == "blendedBackdrop"_L1)
            bottom.record.setBlendMode(QPsdBlend::Multiply);
        layers.append(bottom);
    }
    if (kind == "twoBackdrops"_L1) {
        layers.append(makeLayer("Second", QRect(20, 20, 60, 60), QColor(200, 40, 40), { { "lyid", layerId(3) } }));
        opacity = 128;
    }
    if (kind == "hiddenBackdrop"_L1) {
        Layer hidden = makeLayer("Hidden", QRect(20, 20, 60, 60), QColor(200, 40, 40), { { "lyid", layerId(3) } });
        hidden.record.setFlags(0x0A);
        layers.append(hidden);
    }
    if (kind == "fillOpacity"_L1)
        ali.insert("iOpa", QVariant::fromValue<quint8>(128));
    layers.append(makeLayer(name, FeatureRect, QColor(40, 120, 200), ali, QPsdBlend::Mode(mode), opacity));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QString error;
    const QString psd = write(dir.path(), u"arith.psd"_s, layers, mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    QTemporaryDir out;
    const PolicyAssert::ExportResult r = exportReactNative(psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    // Only the layers' own PNGs
    QCOMPARE(r.images.size(), layers.size());

    const QString modeName = blendName(QPsdBlend::Mode(mode));
    if (drawn) {
        verifyChain(r.code.left(r.code.indexOf(u"const styles"_s)).replace(u"<Image\n"_s, u""_s), modeName, backdrops);
        QVERIFY2(!reportsBlend(r.unsupported), "a blend mode drawn by the filter was reported");
        if (kind == "twoBackdrops"_L1)
            QVERIFY2(r.code.contains(u"opacity={0.502}"_s), qPrintable(r.code));
        if (kind == "hiddenBackdrop"_L1) {
            // the hidden layer keeps its own element, outside the Svg
            QVERIFY2(r.code.contains(u"display: 'none'"_s), qPrintable(r.code));
            QCOMPARE(r.code.count(u"<Image\n"_s), 1);
        }
        if (kind == "fillOpacity"_L1)
            QVERIFY2(r.code.contains(u"opacity={0.502}"_s), qPrintable(r.code));
    } else {
        QVERIFY2(!r.code.contains(u"<Filter "_s), qPrintable(r.code));
        if (kind == "noBackdrop"_L1) {
            // over nothing the layer is itself: drawn as it is, nothing omitted
            QVERIFY2(!reportsBlend(r.unsupported), "a layer without backdrop was reported");
        } else {
            QVERIFY2(PolicyAssert::isReported(r.unsupported, QString::fromLatin1(name), u"blend mode "_s + modeName),
                     qPrintable(u"not reported: blend mode "_s + modeName));
        }
    }
}

QTEST_MAIN(tst_ReactNativeBlendArith)
#include "tst_psdexporter_reactnative_blend_arith.moc"
