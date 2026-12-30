// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyassert.h"
#include "policyfixtures.h"
#include "reactnativecapture.h"

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's adjustment layers drawn with
// react-native-svg filters: Threshold, Gradient Map and Black & White. The
// layers below the adjustment (image layers and plain shape fills) are elements
// of one Svg, in a G with a Filter of FeColorMatrix, FeMerge, FeComposite and
// FeBlend (darken and lighten). Nothing is
// rendered into an image. react-native-svg computes filters in linear light on
// iOS, so the filter is not set there and "adjustment layer <Kind> on iOS" is
// reported. A backdrop that cannot go into the Svg, a blend mode and a reversed
// Gradient Map stay reported as "adjustment layer <Kind>"; the tint of a
// Black & White layer is reported as "adjustment layer Black & White tint".
//
// psdZoo() checks the export of the psd-zoo files; render() scores them
// against the file's Photoshop Image Data (the only ground truth) and QSKIPs
// without the capture toolchain. The floors are the measured scores minus two
// points; threshold, gradient_map, gradient_map_custom and black_white are one
// colour each,
// gradient_map_perceptual is a ramp over the whole range. The fixtures
// (generated PSDs) check structure only.
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting.
class tst_ReactNativeAdjustLum : public QObject
{
    Q_OBJECT
private slots:
    void psdZoo_data();
    void psdZoo();
    void render_data();
    void render();
    void fixtures_data();
    void fixtures();
};

namespace {

const QString sourceMatrix = u"<FeColorMatrix in=\"SourceGraphic\" result=\"source\" type=\"matrix\" values=\"1 0 0 0 0 0 1 0 0 0 0 0 1 0 0 0 0 0 0 1\" />"_s;
// White where 0.299 R + 0.587 G + 0.114 B >= 127.5 / 255
const QString thresholdMatrix = u"<FeColorMatrix in=\"source\" result=\"adjusted\" type=\"matrix\" values=\"762.45 1496.85 290.7 0 -1274.5 762.45 1496.85 290.7 0 -1274.5 762.45 1496.85 290.7 0 -1274.5 0 0 0 0 1\" />"_s;

// Black & White: min + the weighted primary and secondary parts, whose last
// matrix adds them (red: min, green: primary part, blue: secondary part)
QStringList blackWhitePrimitives(const QString &primaryRow, const QString &secondaryRow, const QString &sumRow)
{
    return {
        u"<FeColorMatrix in=\"source\" result=\"next\" type=\"matrix\" values=\"0 1 0 0 0 0 0 1 0 0 1 0 0 0 0 0 0 0 0 1\" />"_s,
        u"<FeColorMatrix in=\"source\" result=\"previous\" type=\"matrix\" values=\"0 0 1 0 0 1 0 0 0 0 0 1 0 0 0 0 0 0 0 1\" />"_s,
        u"<FeBlend in=\"next\" in2=\"previous\" mode=\"lighten\" result=\"larger\" />"_s,
        u"<FeBlend in=\"next\" in2=\"previous\" mode=\"darken\" result=\"smaller\" />"_s,
        u"<FeComposite in=\"inverted\" in2=\"larger\" k2={1} k3={1} operator=\"arithmetic\" result=\"primary\" />"_s,
        u"<FeComposite in=\"source\" in2=\"smallerInverted\" k2={1} k3={1} operator=\"arithmetic\" result=\"secondary\" />"_s,
        u"<FeBlend in=\"source\" in2=\"smaller\" mode=\"darken\" result=\"least\" />"_s,
        u"<FeColorMatrix in=\"primary\" result=\"primaryTerm\" type=\"matrix\" values=\"0 0 0 0 0 %1 0 0 0 0 0 0 0 0 0 1\" />"_s.arg(primaryRow),
        u"<FeColorMatrix in=\"secondary\" result=\"secondaryTerm\" type=\"matrix\" values=\"0 0 0 0 0 0 0 0 0 0 %1 0 0 0 0 1\" />"_s.arg(secondaryRow),
        u"<FeColorMatrix in=\"terms\" result=\"adjusted\" type=\"matrix\" values=\"%1 %1 %1 0 0 0 0 1\" />"_s.arg(sumRow),
    };
}

// The exporter writes its sources in text mode: CRLF on Windows
PolicyAssert::ExportResult exportReactNative(const QString &psd, QTemporaryDir *out)
{
    PolicyAssert::ExportResult r = PolicyAssert::exportWith(PolicyAssert::ReactNative, psd, out);
    r.code.replace(u"\r\n"_s, u"\n"_s);
    return r;
}

// One Filter: the opaque source, the given primitives, the layers' own alpha,
// in this order, set on a G everywhere but on iOS
void verifyFilter(const QString &code, const QStringList &primitives, const QString &result = u"adjusted"_s)
{
    QCOMPARE(code.count(u"<Filter "_s), 1);
    QVERIFY2(code.contains(u"<Filter colorInterpolationFilters=\"sRGB\" filterUnits=\"userSpaceOnUse\""_s), qPrintable(code));
    qsizetype at = 0;
    for (const QString &line : QStringList { sourceMatrix } + primitives
             + QStringList { u"<FeComposite in=\"%1\" in2=\"SourceGraphic\" operator=\"in\" />"_s.arg(result),
                             u"<G filter={Platform.OS === 'ios' ? undefined : 'url(#adjustment"_s }) {
        const qsizetype found = code.indexOf(line, at);
        QVERIFY2(found >= 0, qPrintable(u"missing or out of order: "_s + line + u"\n"_s + code));
        at = found + line.size();
    }
    QVERIFY2(code.contains(u", Platform }"_s), "Platform is not imported");
    QVERIFY2(!code.contains(u"FeComponentTransfer"_s), "a primitive react-native-svg does not implement");
}

} // namespace

void tst_ReactNativeAdjustLum::psdZoo_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("kind");
    QTest::addColumn<int>("images");
    QTest::newRow("threshold") << u"adjustment/threshold.psd"_s << u"Threshold 1"_s << u"Threshold"_s << 2;
    QTest::newRow("gradient_map") << u"adjustment/gradient_map.psd"_s << u"Gradient Map 1"_s << u"Gradient Map"_s << 2;
    QTest::newRow("gradient_map_custom") << u"adjustment/gradient_map_custom.psd"_s << u"Gradient Map 1"_s << u"Gradient Map"_s << 2;
    // its backdrop is an image layer and a gradient fill
    QTest::newRow("gradient_map_perceptual") << u"adjustment/gradient_map_perceptual.psd"_s << u"Gradient Map 1"_s << u"Gradient Map"_s << 1;
    QTest::newRow("black_white") << u"adjustment/black_white.psd"_s << u"Black & White 1"_s << u"Black & White"_s << 2;
}

void tst_ReactNativeAdjustLum::psdZoo()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(QString, kind);
    QFETCH(int, images);
    const QString path = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(path))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    const PolicyAssert::ExportResult r = exportReactNative(path, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    // Nothing is rasterized: the images are the image layers' own PNGs
    QCOMPARE(r.images.size(), images);
    for (const QString &image : r.images)
        QVERIFY2(!image.contains(u"_baked."_s) && !image.endsWith(u"merged.png"_s), qPrintable(image));
    QCOMPARE(r.unsupported.size(), 1);

    const QString attribute = u"adjustment layer "_s + kind;
    QVERIFY(PolicyAssert::isReported(r.unsupported, layer, attribute + u" on iOS"_s));
    if (kind == "Threshold"_L1) {
        verifyFilter(r.code, { thresholdMatrix });
    } else if (kind == "Black & White"_L1) {
        // red 40, green 40, blue 20; cyan 60, magenta 80, yellow 60
        verifyFilter(r.code, blackWhitePrimitives(u"-1 -1 -0.5 0 2.5"_s, u"-0.75 -1 -0.75 0 2.5"_s, u"1 0.4 0.8 0 0"_s));
    } else {
        // the first colour, a ramp per segment of the table, merged in order
        verifyFilter(r.code, { u"result=\"stop0\""_s, u"result=\"stop1\""_s, u"<FeMerge result=\"adjusted\">"_s,
                               u"<FeMergeNode in=\"stop0\" />"_s, u"<FeMergeNode in=\"stop1\" />"_s });
        QCOMPARE(r.code.count(u"<FeMergeNode "_s), r.code.count(u"result=\"stop"_s));
    }
    QCOMPARE(r.code.count(u"<SvgImage "_s), images);
    QVERIFY2(!r.code.contains(u"<Image\n"_s), "a backdrop layer stayed outside the Svg");
}

void tst_ReactNativeAdjustLum::render_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floorScore");
    const auto row = [](const char *file, double floorScore) {
        QTest::newRow(file) << QString::fromLatin1(file) << floorScore;
    };
    // measured with the filter (before: the adjustment left out)
    row("adjustment/black_white.psd", 98.0);             // 100.00 (9.80)
    row("adjustment/threshold.psd", 98.0);               // 100.00 (0.00)
    row("adjustment/gradient_map.psd", 98.0);            // 100.00 (86.45)
    row("adjustment/gradient_map_custom.psd", 98.0);     // 100.00 (40.21)
    row("adjustment/gradient_map_perceptual.psd", 98.0); // 100.00 (0.12)
}

void tst_ReactNativeAdjustLum::render()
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
void tst_ReactNativeAdjustLum::fixtures_data()
{
    QTest::addColumn<QString>("kind");
    QTest::addColumn<bool>("gradientMap"); // else Threshold, or Black & White for the bw kinds
    QTest::addColumn<bool>("drawn");
    QTest::newRow("threshold at 50 % opacity") << u"opacity"_s << false << true;
    QTest::newRow("hidden layer below") << u"hiddenBelow"_s << false << true;
    QTest::newRow("translucent layer below") << u"translucentBelow"_s << false << true;
    QTest::newRow("shape fill below") << u"shapeBelow"_s << false << true;
    QTest::newRow("straight gradient map") << u"plain"_s << true << true;
    QTest::newRow("dithered gradient map") << u"dither"_s << true << true;
    QTest::newRow("reversed gradient map") << u"reverse"_s << true << false;
    QTest::newRow("blended layer below") << u"blendedBelow"_s << false << false;
    QTest::newRow("shape with a stroke effect below") << u"strokedBelow"_s << false << false;
    QTest::newRow("adjustment with a blend mode") << u"blended"_s << false << false;
    QTest::newRow("black & white, weights below 0 and above 100 %") << u"bwRange"_s << false << true;
    QTest::newRow("black & white, all weights 0") << u"bwZero"_s << false << true;
    QTest::newRow("black & white with a tint") << u"bwTint"_s << false << true;
    QTest::newRow("black & white without weights") << u"bwEmpty"_s << false << false;
    QTest::newRow("hidden adjustment") << u"hidden"_s << false << false;
}

void tst_ReactNativeAdjustLum::fixtures()
{
    QFETCH(QString, kind);
    QFETCH(bool, gradientMap);
    QFETCH(bool, drawn);
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");
    using namespace PolicyFixtures;
    using namespace PolicyFixtures::detail;

    QList<Layer> layers = { pixelLayer() };
    if (kind == "hiddenBelow"_L1 || kind == "translucentBelow"_L1 || kind == "blendedBelow"_L1) {
        Layer second = makeLayer("Second", QRect(20, 20, 60, 60), QColor(200, 40, 40), { { "lyid", layerId(3) } });
        if (kind == "hiddenBelow"_L1)
            second.record.setFlags(0x0A);
        else if (kind == "translucentBelow"_L1)
            second.record.setOpacity(128);
        else
            second.record.setBlendMode(QPsdBlend::Multiply);
        layers.append(second);
    }
    if (kind == "shapeBelow"_L1 || kind == "strokedBelow"_L1) {
        QHash<QByteArray, QVariant> shape = {
            { "lyid", layerId(3) },
            { "SoCo", var(descriptor("null", { { "Clr ", rgb(QColor(200, 40, 40)) } })) },
            { "vmsk", rectangleVectorMask(FeatureRect) },
        };
        if (kind == "strokedBelow"_L1)
            shape.insert("lfx2", effects({ { "FrFX", stroke(Qt::blue, 4.0) } }));
        layers.append(makeLayer("Shape", FeatureRect, QColor(), shape));
    }

    const bool blackWhite = kind.startsWith("bw"_L1);
    QHash<QByteArray, QVariant> ali = { { "lyid", layerId(FeatureLayerId) } };
    if (gradientMap) {
        const auto stop = [](int location, const QByteArray &rgb16) {
            return QVariantMap { { u"location"_s, location }, { u"midpoint"_s, 50 },
                                 { u"colorBytes"_s, QByteArray(u16(0) + rgb16 + u16(0)) } };
        };
        // classic at 0 % smoothness: straight from red to blue
        ali.insert("grdm", QVariantMap {
            { u"method"_s, u"Gcls"_s }, { u"interpolation"_s, 0 },
            { u"reverse"_s, kind == "reverse"_L1 }, { u"dither"_s, kind == "dither"_L1 },
            { u"colorStops"_s, QVariantList { stop(0, u16(0xffff) + u16(0) + u16(0)), stop(4096, u16(0) + u16(0) + u16(0xffff)) } },
        });
    } else if (kind == "bwEmpty"_L1) {
        ali.insert("blwh", var(descriptor("null", {})));
    } else if (blackWhite) {
        const bool range = kind == "bwRange"_L1;
        const bool zero = kind == "bwZero"_L1;
        ali.insert("blwh", var(descriptor("null", {
            { "Rd  ", range ? 300 : zero ? 0 : 40 }, { "Yllw", range ? -200 : zero ? 0 : 60 },
            { "Grn ", range ? -100 : zero ? 0 : 40 }, { "Cyn ", range ? 200 : zero ? 0 : 60 },
            { "Bl  ", range ? 100 : zero ? 0 : 20 }, { "Mgnt", range ? 0 : zero ? 0 : 80 },
            { "useTint", kind == "bwTint"_L1 }, { "tintColor", rgb(QColor(225, 211, 179)) },
        })));
    } else {
        ali.insert("thrs", QVariant::fromValue<quint16>(128));
    }
    Layer adjustment = makeLayer("Adjust", QRect(), QColor(), ali,
                                 kind == "blended"_L1 ? QPsdBlend::Multiply : QPsdBlend::Normal,
                                 kind == "opacity"_L1 ? 128 : 255);
    adjustment.record.setFlags(kind == "hidden"_L1 ? 0x1A : 0x18);
    layers.append(adjustment);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QString error;
    const QString psd = write(dir.path(), u"adjust.psd"_s, layers, mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    QTemporaryDir out;
    const PolicyAssert::ExportResult r = exportReactNative(psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    const QString attribute = u"adjustment layer "_s + (gradientMap ? u"Gradient Map"_s : blackWhite ? u"Black & White"_s : u"Threshold"_s);
    QCOMPARE(PolicyAssert::isReported(r.unsupported, u"Adjust"_s, attribute), !drawn);
    QCOMPARE(PolicyAssert::isReported(r.unsupported, u"Adjust"_s, attribute + u" on iOS"_s), drawn);
    QCOMPARE(PolicyAssert::isReported(r.unsupported, u"Adjust"_s, attribute + u" dither"_s), kind == "dither"_L1);
    QCOMPARE(PolicyAssert::isReported(r.unsupported, u"Adjust"_s, attribute + u" tint"_s), kind == "bwTint"_L1);
    if (!drawn) {
        QVERIFY2(!r.code.contains(u"<Filter "_s), qPrintable(r.code));
        return;
    }
    if (kind == "opacity"_L1) {
        verifyFilter(r.code, { thresholdMatrix,
                               u"<FeComposite in=\"adjusted\" in2=\"source\" k2={0.502} k3={0.498} operator=\"arithmetic\" result=\"mixed\" />"_s },
                     u"mixed"_s);
    } else if (kind == "bwRange"_L1) {
        // the parts go from -1 to 3 and from -2 to 2: only the sum is clamped
        verifyFilter(r.code, blackWhitePrimitives(u"-0.75 0.25 -0.25 0 1"_s, u"-0.5 0 0.5 0 0.5"_s, u"1 4 4 0 -3"_s));
    } else if (kind == "bwZero"_L1) {
        // gray = min
        verifyFilter(r.code, blackWhitePrimitives(u"0 0 0 0 0"_s, u"0 0 0 0 0"_s, u"1 1 1 0 0"_s));
    } else if (blackWhite) {
        verifyFilter(r.code, blackWhitePrimitives(u"-1 -1 -0.5 0 2.5"_s, u"-0.75 -1 -0.75 0 2.5"_s, u"1 0.4 0.8 0 0"_s));
    } else if (gradientMap) {
        verifyFilter(r.code, { u"<FeColorMatrix in=\"source\" result=\"adjusted\" type=\"matrix\" values=\"-0.299 -0.587 -0.114 0 1 0 0 0 0 0 0.299 0.587 0.114 0 0 0 0 0 0 1\" />"_s });
    } else {
        verifyFilter(r.code, { thresholdMatrix });
    }
    if (kind == "hiddenBelow"_L1) {
        // the hidden layer keeps its own element, outside the Svg
        QCOMPARE(r.code.count(u"<SvgImage "_s), 1);
        QVERIFY2(r.code.contains(u"display: 'none'"_s), qPrintable(r.code));
    } else if (kind == "translucentBelow"_L1) {
        QCOMPARE(r.code.count(u"<SvgImage "_s), 2);
        QVERIFY2(r.code.contains(u"opacity={0.502}"_s), qPrintable(r.code));
    } else if (kind == "shapeBelow"_L1) {
        QVERIFY2(r.code.contains(u"<Rect fill=\"#C82828\" height={100} width={100} x={50} y={50} />"_s), qPrintable(r.code));
    }
}

QTEST_MAIN(tst_ReactNativeAdjustLum)
#include "tst_psdexporter_reactnative_adjust_lum.moc"
