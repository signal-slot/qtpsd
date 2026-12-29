// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtGui/QFontDatabase>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Scored guard of the React Native exporter's warped text (outputWarpedText
// in src/plugins/psdexporter/reactnative/reactnative.cpp) over every file of
// psd-zoo text_warp/:
//  - Arc (also with a negative bend or a horizontal distortion) is a
//    react-native-svg <Text> with a <TextPath> on the image of the baseline;
//  - Arc Lower, Arc Upper, Rise and Flag are a react-native-svg <Text> with
//    the baseline height of every character (y list), glyphs upright;
//    both keep the glyph shapes, which the warp deforms in Photoshop: that is
//    reported as "text warp glyph shape";
//  - every other warp (Bulge, Inflate, Fisheye, Squeeze, Twist, Fish, Shell
//    Lower/Upper, Wave, a vertical distortion) keeps the flat native <Text>
//    and is reported as "text warp".
// Nothing is rasterized. Each file is exported, rendered with
// scripts/reactnative2png.sh and scored against the file's Photoshop Image
// Data (the only ground truth) with the metric of tst_psdexporter_similarity.
//
// structure() needs no toolchain. render() QSKIPs without the capture
// toolchain (tools/reactnative_capture, found via
// $CONNECTED_DEPS_DIR/reactnative_capture) or without Roboto (the font of the
// files). QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting
// the floors.
class tst_ReactNativeTextWarp : public QObject
{
    Q_OBJECT
private slots:
    void structure_data() { addRows(); }
    void structure();
    void render_data() { addRows(); }
    void render();

private:
    enum Drawing { OnPath, PerGlyph, Flat };
    static void addRows();
};

void tst_ReactNativeTextWarp::addRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<int>("drawing");
    QTest::addColumn<double>("floorScore");

    // Floors: the scores measured with this exporter (Chromium's text
    // rasterization on a host with fonts-roboto) minus about 1.5 points
    const auto row = [](const char *name, const char *layer, Drawing drawing, double floorScore) {
        QTest::newRow(name) << u"text_warp/%1.psd"_s.arg(QLatin1StringView(name)) << QString::fromLatin1(layer)
                            << int(drawing) << floorScore;
    };
    row("arc", "WarpArc", OnPath, 96.0);            // 97.57 (flat: 66.98)
    row("negative", "NEGATIVE", OnPath, 97.1);      // 98.62 (flat: 48.99)
    row("hdistort", "DISTORT", OnPath, 86.1);       // 87.64 (flat: 63.79)
    row("arclower", "ARCLOWER", PerGlyph, 72.0);    // 73.57 (flat: 64.59)
    row("arcupper", "ARCUPPER", PerGlyph, 69.5);    // 71.04 (flat: 60.53)
    row("rise", "RISE", PerGlyph, 91.6);            // 93.15 (flat: 59.46)
    row("flag", "WarpFlag", PerGlyph, 92.0);        // 93.56 (flat: 77.26)
    // Flat native <Text>, the warp reported
    row("bulge", "BULGE", Flat, 67.5);              // 69.09
    row("fish", "FISH", Flat, 83.8);                // 85.35
    row("fisheye", "FISHEYE", Flat, 70.4);          // 71.92
    row("inflate", "INFLATE", Flat, 63.3);          // 64.80
    row("shelllower", "SHELLLOWER", Flat, 62.2);    // 63.78
    row("shellupper", "SHELLUPPER", Flat, 59.1);    // 60.62
    row("squeeze", "SQUEEZE", Flat, 70.3);          // 71.80
    row("twist", "TWIST", Flat, 73.3);              // 74.81
    row("vdistort", "VDISTORT", Flat, 66.5);        // 68.05
    row("wave", "WarpWave", Flat, 91.2);            // 92.76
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

void tst_ReactNativeTextWarp::structure()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(int, drawing);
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

    // The report: what is in unsupported_attributes.txt is what the plugin
    // reported, and the warp is in it under exactly one of the two names
    const QString reported = ReactNativeReport::reported(plugin);
    QCOMPARE(ReactNativeReport::reportFile(out.path()), reported);
    const QStringList lines = reported.split(u'\n');
    const QString flat = u"layer '%1': text warp"_s.arg(layer);
    const QString glyphShape = u"layer '%1': text warp glyph shape"_s.arg(layer);
    QCOMPARE(lines.contains(flat), drawing == Flat);
    QCOMPARE(lines.contains(glyphShape), drawing != Flat);

    // Nothing is rasterized: no composite raster, no image of the text
    QCOMPARE(ReactNativeReport::compositeRasters(out.path()), QStringList());
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s) && name != u"merged.png"_s
                     && !name.contains(layer, Qt::CaseInsensitive),
                 qPrintable(u"raster written: "_s + name));
    }

    const QString tsx = readComponents(out.path());
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    QVERIFY2(!tsx.contains(u"< />"_s), "invalid empty element in the export");
    // The text stays text, its content a JS string expression
    static const QRegularExpression content(u"<(Text|SvgText|TextPath)[^>]*>\\{'[^']+'\\}</\\1>"_s);
    QVERIFY2(content.match(tsx).hasMatch(), "no text element with the text in the export");

    static const QRegularExpression perGlyph(u"<SvgText x=\\{[-0-9.]+\\} y=\"[-0-9. ]+\""_s);
    switch (Drawing(drawing)) {
    case OnPath:
        QVERIFY(tsx.contains(u"Text as SvgText"_s) && tsx.contains(u"TextPath"_s));
        QVERIFY2(tsx.contains(u"<TextPath href=\"#warp"_s), "no TextPath on the warp curve");
        QVERIFY2(tsx.contains(u"id=\"warp"_s), "no warp curve");
        QVERIFY(tsx.contains(u"lengthAdjust=\"spacingAndGlyphs\""_s));
        QVERIFY(!tsx.contains(u"<Text "_s));
        break;
    case PerGlyph:
        QVERIFY(tsx.contains(u"Text as SvgText"_s));
        QVERIFY2(perGlyph.match(tsx).hasMatch(), "no per-character baseline heights");
        QVERIFY(!tsx.contains(u"TextPath"_s));
        QVERIFY(!tsx.contains(u"<Text "_s));
        break;
    case Flat:
        QVERIFY2(tsx.contains(u"<Text style="_s), "no native <Text>");
        QVERIFY(!tsx.contains(u"SvgText"_s) && !tsx.contains(u"TextPath"_s));
        break;
    }
}

void tst_ReactNativeTextWarp::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));
    if (!QFontDatabase::hasFamily(u"Roboto"_s))
        QSKIP("Roboto is not installed; the renderer would substitute another face");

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

QTEST_MAIN(tst_ReactNativeTextWarp)
#include "tst_psdexporter_reactnative_text_warp.moc"
