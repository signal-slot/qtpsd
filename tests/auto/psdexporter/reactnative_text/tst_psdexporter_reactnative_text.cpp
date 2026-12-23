// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtGui/QFontDatabase>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's text output (outputText in
// src/plugins/psdexporter/reactnative/reactnative.cpp):
//  - native text: the first baseline where Photoshop has it (point text at
//    the text origin, box text one ascender height below the frame top),
//    point text that never wraps, lineHeight from the leading, letterSpacing
//    from the tracking, numeric font weights, one textDecorationLine, all /
//    small caps, newlines as a JS string, style runs as nested <Text> spans;
//  - text React Native cannot draw like Photoshop (warped, vertical,
//    rotated, faux bold/italic, scaled glyphs, list markers, emoji) goes to
//    the composite raster fallback (an *_baked.png <Image>, no <Text>).
// Each file is exported, rendered with scripts/reactnative2png.sh and scored
// against the file's Photoshop Image Data (the only ground truth) with the
// metric of tst_psdexporter_similarity.
//
// structure() needs no toolchain. render() QSKIPs without the capture
// toolchain (tools/reactnative_capture, found via
// $CONNECTED_DEPS_DIR/reactnative_capture), and native rows QSKIP when the
// host has no Roboto (the font of the psd-zoo text files; the renderer would
// substitute another face). QTPSD_REACTNATIVE_REPORT=1 prints the scores
// instead of asserting the floors.
class tst_ReactNativeText : public QObject
{
    Q_OBJECT
private slots:
    void structure_data() { addRows(); }
    void structure();
    void render_data() { addRows(); }
    void render();

private:
    static void addRows();
};

void tst_ReactNativeText::addRows()
{
    QTest::addColumn<QString>("file");
    // true: drawn as a <Text>; false: drawn by the composite raster fallback
    QTest::addColumn<bool>("native");
    // Fragments the export must contain
    QTest::addColumn<QStringList>("expects");
    QTest::addColumn<double>("floorScore");

    // Floors: the scores measured with this exporter (Chromium's text
    // rasterization on a host with fonts-roboto) minus about two points
    const auto native = [](const char *name, double floorScore, const QStringList &expects = {}) {
        QTest::newRow(name) << u"text/%1.psd"_s.arg(QLatin1StringView(name)) << true << expects << floorScore;
    };
    native("single_text_layer", 89.0);       // 91.20
    native("align_left", 91.5);              // 93.63
    native("align_center", 95.0);            // 97.06
    native("align_right", 90.5);             // 92.88
    native("multiline", 91.5, { u"{'Line One\\nLine Two\\nLine Three'}"_s, u"lineHeight: 42,"_s });  // 93.84
    native("leading", 92.0, { u"lineHeight: 48,"_s });   // 94.26
    native("tracking", 94.5, { u"letterSpacing: 7.2,"_s });  // 96.85
    native("paragraph_box", 94.5, { u"width: 350,"_s });  // 96.90
    native("paragraph_spacing", 95.5);       // 97.60
    native("large_font", 94.0);              // 96.38
    native("small_font", 95.5);              // 97.82
    native("all_caps", 77.5, { u"textTransform: 'uppercase',"_s });  // 79.92
    native("small_caps", 94.0, { u"fontVariant: ['small-caps'],"_s });  // 96.22
    native("underline", 88.0, { u"textDecorationLine: 'underline',"_s });  // 90.00
    native("strikethrough", 91.0, { u"textDecorationLine: 'line-through',"_s });  // 93.33
    native("baseline_shift", 95.5);          // 97.73
    native("mixed_fonts", 92.5);             // 94.63
    native("mixed_styles", 93.5);            // 95.84
    native("white_on_black", 98.0);          // 99.95
    native("with_color", 98.0);              // 100.00
    native("long_content", 94.0);            // 96.30
    native("multiple_text_layers", 94.0);    // 96.18

    // Raster fallback: measured 100.00 each
    const auto raster = [](const char *file) {
        QTest::newRow(file) << QString::fromLatin1(file) << false << QStringList() << 98.0;
    };
    raster("text/bold.psd");                 // faux bold
    raster("text/italic.psd");               // faux italic
    raster("text/rotated.psd");
    raster("text/vertical.psd");
    raster("text/emoji.psd");
    raster("text/horizontal_scale.psd");
    raster("text/vertical_scale.psd");
    raster("text/list_bullet.psd");
    raster("text/list_numbered_mixed_fonts.psd");
    raster("text_warp/arc.psd");
    raster("text_warp/negative.psd");
    raster("text_warp/twist.psd");
}

static QString readComponents(const QString &exportDir)
{
    QString all;
    QDirIterator it(exportDir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
            all += QString::fromUtf8(f.readAll());
    }
    return all;
}

void tst_ReactNativeText::structure()
{
    QFETCH(QString, file);
    QFETCH(bool, native);
    QFETCH(QStringList, expects);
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
    QVERIFY(QPsdExporterPlugin::plugin("ReactNative")->exportTo(&model, out.path(), config));

    const QString tsx = readComponents(out.path());
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    QVERIFY2(!tsx.contains(u"< />"_s), "invalid empty element in the export");

    if (native) {
        QVERIFY2(tsx.contains(u"<Text"_s), "no <Text> in the export");
        // Text content is a JS string expression, so "\n" is a line break
        // and not the two characters a JSX text child would show
        static const QRegularExpression rawText(u"<Text[^>]*>[^{<\\s]"_s);
        QVERIFY2(!rawText.match(tsx).hasMatch(), "text content is not a JS string expression");
        QVERIFY2(!tsx.contains(u"_baked.png"_s), "native text was baked");
        // One textDecorationLine per style (a duplicate key is invalid TS)
        static const QRegularExpression styleBlock(u"\\n  \\w+: \\{([^}]*)\\}"_s);
        auto it = styleBlock.globalMatch(tsx);
        while (it.hasNext())
            QVERIFY(it.next().captured(1).count(u"textDecorationLine"_s) <= 1);
    } else {
        QVERIFY2(!tsx.contains(u"<Text"_s), "text that React Native cannot express was emitted as <Text>");
        QVERIFY2(tsx.contains(u"_baked.png"_s), "no *_baked.png raster fallback in the export");
    }
    for (const QString &expect : expects)
        QVERIFY2(tsx.contains(expect), qPrintable(u"missing in the export: "_s + expect));
}

void tst_ReactNativeText::render()
{
    QFETCH(QString, file);
    QFETCH(bool, native);
    QFETCH(double, floorScore);
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));
    if (native && !QFontDatabase::hasFamily(u"Roboto"_s))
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

QTEST_MAIN(tst_ReactNativeText)
#include "tst_psdexporter_reactnative_text.moc"
