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

// Guard of the React Native exporter's text output (outputText in
// src/plugins/psdexporter/reactnative/reactnative.cpp):
//  - native text: the first baseline where Photoshop has it (point text at
//    the text origin, box text one ascender height below the frame top),
//    point text that never wraps, lineHeight from the leading, letterSpacing
//    from the tracking, numeric font weights, one textDecorationLine, all /
//    small caps, newlines as a JS string, style runs as nested <Text> spans,
//    faux italic as a skewX of the regular face;
//  - text React Native cannot draw like Photoshop (warped, vertical,
//    faux bold) keeps
//    its native <Text>; the attribute it leaves out is reported through
//    QPsdExporterPlugin::reportUnsupported() (unsupported_attributes.txt,
//    read as "layer '<name>': <attribute>") and nothing is
//    rasterized. Those rows score lower than Photoshop, which is expected.
// Each file is exported, rendered with scripts/reactnative2png.sh and scored
// against the file's Photoshop Image Data (the only ground truth) with the
// metric of tst_psdexporter_similarity.
//
// structure() needs no toolchain. render() QSKIPs without the capture
// toolchain (tools/reactnative_capture, found via
// $CONNECTED_DEPS_DIR/reactnative_capture), and rows QSKIP when the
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
    void italic_data();
    void italic();

private:
    static void addRows();
};

void tst_ReactNativeText::addRows()
{
    QTest::addColumn<QString>("file");
    // The omission the export must report ("layer '<name>': <attribute>"),
    // empty when it must report none
    QTest::addColumn<QString>("omission");
    // Fragments the export must contain
    QTest::addColumn<QStringList>("expects");
    QTest::addColumn<double>("floorScore");

    // Floors: the scores measured with this exporter (Chromium's text
    // rasterization on a host with fonts-roboto) minus about two points
    const auto native = [](const char *name, double floorScore, const QStringList &expects = {}) {
        QTest::newRow(name) << u"text/%1.psd"_s.arg(QLatin1StringView(name)) << QString() << expects << floorScore;
    };
    native("single_text_layer", 89.0);       // 91.20
    native("align_left", 91.5);              // 93.63
    // Box centred on the text origin: strict 46.97 -> 71.73, the project score
    // 97.06 -> 93.05 as its 3x3 search rewarded text half a pixel right
    native("align_center", 91.0);            // 93.05
    native("align_right", 90.5);             // 92.88
    native("multiline", 91.5, { u"{'Line One\\nLine Two\\nLine Three'}"_s, u"lineHeight: 42,"_s });  // 93.84
    native("leading", 92.0, { u"lineHeight: 48,"_s });   // 94.26
    native("tracking", 94.5, { u"letterSpacing: 7.2,"_s });  // 96.85
    native("paragraph_box", 94.5, { u"width: 350,"_s });  // 96.90
    native("paragraph_spacing", 95.5);       // 97.60
    native("large_font", 94.0);              // 96.38
    native("small_font", 95.5);              // 97.82
    native("all_caps", 96.0, { u"textTransform: 'uppercase',"_s });  // 98.24
    native("small_caps", 94.0, { u"fontVariant: ['small-caps'],"_s });  // 96.22
    // Lines drawn as Rects (tst_psdexporter_reactnative_text_decoration)
    native("underline", 90.0, { u"<Rect fill=\"#000000\""_s });  // 92.35
    native("strikethrough", 93.0, { u"<Rect fill=\"#000000\""_s });  // 95.48
    native("baseline_shift", 95.5);          // 97.73
    native("mixed_fonts", 92.5);             // 94.63
    native("mixed_styles", 93.5);            // 95.84
    native("white_on_black", 98.0);          // 99.95
    native("with_color", 98.0);              // 100.00
    native("long_content", 94.0);            // 96.30
    native("multiple_text_layers", 94.0);    // 96.18
    // Faux italic: the regular face slanted 10 degrees (see italic())
    native("italic", 95.5, { u"transform: [{ skewX: '-10deg' }],"_s });       // 97.76
    native("faux_italic", 95.0, { u"transform: [{ skewX: '-10deg' }],"_s });  // 97.30
    // List markers and colour emoji are drawn natively (scored in
    // reactnative_text_style)
    native("emoji", 96.0);                   // 97.99
    native("list_bullet", 93.5);             // 95.45
    native("list_numbered_mixed_fonts", 93.5);  // 95.69

    // Native <Text> with the attribute React Native cannot draw left out and
    // reported. These were the composite raster fallback (100.00 each)
    // before the owner's rule of 2026-12-23; the lower native-only scores
    // are correct.
    const auto omitted = [](const char *file, const char *omission, double floorScore) {
        QTest::newRow(file) << QString::fromLatin1(file) << QString::fromUtf8(omission) << QStringList() << floorScore;
    };
    omitted("text/bold.psd", "layer 'Bold': faux bold", 97.0);                            // 99.13
    // text/italic, rotated, horizontal_scale and vertical_scale are drawn
    // with the transform style: tests/auto/psdexporter/reactnative_text_transform
    // text/vertical is drawn as a column: tests/auto/psdexporter/reactnative_text_vertical
    // Drawn glyph by glyph under the warp (see also
    // tst_psdexporter_reactnative_text_warp_glyphs)
    omitted("text_warp/arc.psd", "layer 'WarpArc': text warp glyph shape", 96.5);          // 98.65
    omitted("text_warp/negative.psd", "layer 'NEGATIVE': text warp glyph shape", 97.1);    // 98.82
    omitted("text_warp/twist.psd", "layer 'TWIST': text warp glyph shape", 96.0);          // 98.08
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

void tst_ReactNativeText::structure()
{
    QFETCH(QString, file);
    QFETCH(QString, omission);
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
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));
    // Each omission is reported once (warning, unsupportedAttributes()) and
    // written to unsupported_attributes.txt, which exists only when
    // something was left out
    const QString reported = ReactNativeReport::reported(plugin);
    const QString reportFile = ReactNativeReport::reportFile(out.path());
    QCOMPARE(reportFile.isNull(), reported.isEmpty());
    QCOMPARE(reportFile, reported);
    // Nothing is rasterized from the Photoshop-merged composite
    QCOMPARE(ReactNativeReport::compositeRasters(out.path()), QStringList());

    const QString tsx = readComponents(out.path());
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    QVERIFY2(!tsx.contains(u"< />"_s), "invalid empty element in the export");

    // Every text stays a native <Text> (warped text: react-native-svg
    // <Text>, imported as SvgText), nothing is rasterized
    QVERIFY2(tsx.contains(u"<Text"_s) || tsx.contains(u"<SvgText"_s), "no <Text> in the export");
    QVERIFY2(!tsx.contains(u"_baked."_s), "text was baked");
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s) && name != u"merged.png"_s,
                 qPrintable(u"composite raster written: "_s + name));
    }
    // Text content is a JS string expression, so "\n" is a line break
    // and not the two characters a JSX text child would show
    static const QRegularExpression rawText(u"<Text[^>]*>[^{<\\s]"_s);
    QVERIFY2(!rawText.match(tsx).hasMatch(), "text content is not a JS string expression");
    // One textDecorationLine per style (a duplicate key is invalid TS)
    static const QRegularExpression styleBlock(u"\\n  \\w+: \\{([^}]*)\\}"_s);
    auto it = styleBlock.globalMatch(tsx);
    while (it.hasNext())
        QVERIFY(it.next().captured(1).count(u"textDecorationLine"_s) <= 1);

    if (omission.isEmpty())
        QVERIFY2(reported.isEmpty(), qPrintable(u"unexpected omission: "_s + reported));
    else
        QVERIFY2(reported.split(u'\n').contains(omission), qPrintable(u"not reported: "_s + omission + u"\nreported:\n"_s + reported));
    for (const QString &expect : expects)
        QVERIFY2(tsx.contains(expect), qPrintable(u"missing in the export: "_s + expect));
}

void tst_ReactNativeText::render()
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

// Italic: a run set in an italic face (font.italic()) asks for the family's
// italic face with fontStyle 'italic'; Photoshop's faux italic slants the
// regular face, so it is drawn with the regular face and a skewX transform
// about the first baseline, not with the italic face (whose glyphs are
// narrower and shaped differently). The slant is 10 degrees: the stem of
// the "I" in the Photoshop composite of text/italic.psd leans 4.24 px over
// 24 rows (10.0 degrees), the "F" of text/faux_italic.psd the same.
void tst_ReactNativeText::italic_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    // true: faux italic (skewX on the regular face); false: the italic face
    QTest::addColumn<bool>("faux");

    QTest::newRow("text/italic.psd") << u"text/italic.psd"_s << u"Italic"_s << true;
    QTest::newRow("text/faux_italic.psd") << u"text/faux_italic.psd"_s << u"Faux Italic"_s << true;
    // The run of the layer's last line is set in Roboto Italic
    QTest::newRow("text/list_numbered_mixed_fonts.psd") << u"text/list_numbered_mixed_fonts.psd"_s
                                                       << u"Regular Bold Italic"_s << false;
}

void tst_ReactNativeText::italic()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(bool, faux);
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
    const QString tsx = readComponents(out.path());
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    const QString reported = ReactNativeReport::reported(plugin);

    // Italic or not, the text stays a native <Text> in its own family
    QVERIFY2(tsx.contains(u"<Text"_s), "no <Text> in the export");
    QVERIFY2(tsx.contains(u"fontFamily: 'Roboto'"_s), "the family is not Roboto");
    QCOMPARE(ReactNativeReport::compositeRasters(out.path()), QStringList());
    QVERIFY2(!reported.split(u'\n').contains(u"layer '%1': faux italic"_s.arg(layer)),
             qPrintable(u"faux italic reported as left out:\n"_s + reported));
    if (faux) {
        QVERIFY2(tsx.contains(u"transform: [{ skewX: '-10deg' }]"_s), "faux italic is not a 10 degree skewX");
        QVERIFY2(tsx.contains(u"transformOrigin: '"_s), "the skew has no origin on the baseline");
        QVERIFY2(!tsx.contains(u"fontStyle: 'italic'"_s), "faux italic picks the family's italic face");
    } else {
        QVERIFY2(tsx.contains(u"fontStyle: 'italic'"_s), "the italic face is not asked for");
        QVERIFY2(!tsx.contains(u"skewX"_s), "a real italic face is skewed");
    }
}

QTEST_MAIN(tst_ReactNativeText)
#include "tst_psdexporter_reactnative_text.moc"
