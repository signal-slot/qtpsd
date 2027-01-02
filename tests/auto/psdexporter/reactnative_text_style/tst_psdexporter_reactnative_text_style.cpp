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

// Scored guard of the run styles, list markers and emoji of the React Native
// exporter's text (textRunStyles, outputListItems and lineAscentDescent in
// src/plugins/psdexporter/reactnative/reactnative.cpp):
//  - All Caps: textTransform 'uppercase' plus the font's capital spacing
//    ("cpsp", which Photoshop applies to All Caps) as letterSpacing;
//  - faux bold: the Bold face (fontWeight '700') for a lighter face, and
//    Photoshop's wider faux bold advances (0.0267 em) as letterSpacing; the
//    outline emboldening itself stays reported as "faux bold";
//  - list markers: a View column of paragraphs, each list item a row of its
//    marker (a <Text> in the marker's font for numbers and letters, a View
//    dot, square or ring for Photoshop's bullets) and its indented text;
//  - colour emoji: drawn by the run's emoji font, placed with the font's own
//    em (the head table's unitsPerEm, not a bitmap strike's ppem).
// Nothing is rasterized. Each file is exported, rendered with
// scripts/reactnative2png.sh and scored against the file's Photoshop Image
// Data (the only ground truth) with the metric of tst_psdexporter_similarity.
//
// structure() needs no toolchain. render() QSKIPs without the capture
// toolchain (tools/reactnative_capture, found via
// $CONNECTED_DEPS_DIR/reactnative_capture) and when the host has no Roboto
// (the font of the psd-zoo text files). QTPSD_REACTNATIVE_REPORT=1 prints the
// scores instead of asserting the floors.
class tst_ReactNativeTextStyle : public QObject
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

void tst_ReactNativeTextStyle::addRows()
{
    QTest::addColumn<QString>("file");
    // The omission the export must report ("layer '<name>': <attribute>"),
    // empty when it must report none
    QTest::addColumn<QString>("omission");
    // Fragments the export must contain
    QTest::addColumn<QStringList>("expects");
    QTest::addColumn<double>("floorScore");
    // Fragments whose values come from a font installed on the host (the
    // capital spacing measured on Roboto, the colour emoji family the font
    // mapper picks and its metrics), checked only when the family is
    // installed: elsewhere Qt measures a substitute face, and the emoji
    // family is the host's own (Apple Color Emoji, Segoe UI Emoji)
    QTest::addColumn<QString>("fontFamily");
    QTest::addColumn<QStringList>("fontExpects");

    // Floors: the scores measured with this exporter (Chromium's text
    // rasterization on a host with fonts-roboto) minus about 1.5 points;
    // the score before this guard (tools/reactnative_capture/final_psd-zoo.tsv)
    // in brackets
    const auto row = [](const char *file, double floorScore, const QStringList &expects,
                        const char *omission = "", const QString &fontFamily = {},
                        const QStringList &fontExpects = {}) {
        QTest::newRow(file) << QString::fromLatin1(file) << QString::fromUtf8(omission) << expects << floorScore
                            << fontFamily << fontExpects;
    };
    row("text/all_caps.psd", 96.7, { u"textTransform: 'uppercase',"_s }, "",
        u"Roboto"_s, { u"letterSpacing: 1.11,"_s });                                                    // 98.24 [79.92]
    row("text/bold.psd", 97.6, { u"fontWeight: '700',"_s, u"letterSpacing: 0.96,"_s },
        "layer 'Bold': faux bold");                                                                     // 99.13 [86.49]
    row("text/faux_bold.psd", 97.8, { u"fontWeight: '700',"_s, u"letterSpacing: 0.8,"_s },
        "layer 'Faux Bold': faux bold");                                                                // 99.30 [82.82]
    row("text/emoji.psd", 96.4, { u"fontFamily: '"_s }, "",
        u"Noto Color Emoji"_s, { u"fontFamily: 'Noto Color Emoji',"_s, u"top: 55,"_s });             // 97.99 [36.18]

    // List markers: numbers and letters as <Text>, bullets as View shapes
    const QStringList bullets = { u"flexDirection: 'row',"_s, u"borderRadius:"_s };
    row("text/list_bullet.psd", 93.9, bullets);                                                         // 95.45 [93.07]
    row("text/list_bullet_bold_font.psd", 94.3, bullets);                                               // 95.85 [79.94]
    // Box centred on the text origin: strict 48.08 -> 71.43, the project score
    // 96.98 -> 95.27 as its 3x3 search rewarded text half a pixel right
    row("text/list_bullet_centered.psd", 93.7, bullets + QStringList { u"justifyContent: 'center',"_s }); // 95.27 [91.17]
    row("text/list_bullet_colored.psd", 97.5, bullets);                                                 // 99.09 [90.77]
    // Below the old score although closer to Photoshop: the old export left
    // out the bullets and indent (text 8 px left, other line breaks), which
    // the metric's 3x3 search largely forgives in dense text; now every line
    // lies within 0.7 px of Photoshop's and the mean pixel error is a third
    row("text/list_bullet_paragraph_box.psd", 92.4, bullets);                                        // 93.99 [97.39]
    row("text/list_bullet_three_tiers.psd", 93.3, bullets + QStringList { u"borderWidth:"_s });         // 94.82 [91.95]
    row("text/list_bullet_with_effect.psd", 97.5, bullets + QStringList { u"boxShadow:"_s });           // 99.04 [80.13]
    row("text/list_nested.psd", 92.7, bullets);                                                         // 94.23 [93.44]
    row("text/list_numbered.psd", 92.3, { u"{'1.'}"_s, u"{'3.'}"_s });                                  // 93.85 [91.34]
    row("text/list_numbered_long.psd", 96.5, { u"{'12.'}"_s });                                         // 98.09 [93.02]
    row("text/list_numbered_mixed_fonts.psd", 94.1, { u"{'2.'}"_s, u"fontStyle: 'italic',"_s });       // 95.69 [86.03]
    row("text/list_numbered_nested_alpha.psd", 94.6, { u"{'1.'}"_s });                                  // 96.12 [92.92]
    row("text/list_numbered_paragraph_box.psd", 94.6, { u"{'3.'}"_s, u"flex: 1,"_s });                  // 96.19 [95.88]
    row("text/list_numbered_zero_prefix.psd", 93.2, { u"flexDirection: 'row',"_s });                    // 94.78 [92.40]
    row("text/list_alpha_lower.psd", 92.4, { u"flexDirection: 'row',"_s });                             // 93.91 [91.93]
    row("text/list_alpha_upper.psd", 93.4, { u"{'A.'}"_s, u"{'C.'}"_s });                              // 94.97 [93.30]
    row("text/list_roman_lower.psd", 91.8, { u"{'iii.'}"_s });                                          // 93.39 [92.43]
    row("text/list_roman_upper.psd", 90.9, { u"flexDirection: 'row',"_s });                             // 92.44 [91.15]
    row("text/list_mixed_with_plain.psd", 94.9, { u"{'Steps'}"_s, u"{'1.'}"_s });                       // 96.45 [93.85]
    row("text/list_two_layers.psd", 94.0, { u"flexDirection: 'row',"_s });                              // 95.56 [93.82]
    row("psb/text_list.psb", 92.3, { u"flexDirection: 'row',"_s });                                     // 93.85 [91.34]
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

void tst_ReactNativeTextStyle::structure()
{
    QFETCH(QString, file);
    QFETCH(QString, omission);
    QFETCH(QStringList, expects);
    QFETCH(QString, fontFamily);
    QFETCH(QStringList, fontExpects);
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

    // Each omission is reported once and written to unsupported_attributes.txt
    const QString reported = ReactNativeReport::reported(plugin);
    QCOMPARE(ReactNativeReport::reportFile(out.path()), reported);
    if (omission.isEmpty())
        QVERIFY2(reported.isEmpty(), qPrintable(u"unexpected omission: "_s + reported));
    else
        QCOMPARE(reported, omission);
    // List markers and colour emoji are drawn, not reported
    QVERIFY(!reported.contains(u"list marker"_s));
    QVERIFY(!reported.contains(u"emoji"_s));

    // Nothing is rasterized from the Photoshop-merged composite
    QCOMPARE(ReactNativeReport::compositeRasters(out.path()), QStringList());

    const QString tsx = readComponents(out.path());
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    QVERIFY2(!tsx.contains(u"< />"_s), "invalid empty element in the export");
    QVERIFY2(tsx.contains(u"<Text"_s), "no <Text> in the export");
    // Text content is a JS string expression
    static const QRegularExpression rawText(u"<Text[^>]*>[^{<\\s]"_s);
    QVERIFY2(!rawText.match(tsx).hasMatch(), "text content is not a JS string expression");
    // A style key at most once per style block (a duplicate key is invalid TS)
    static const QRegularExpression styleBlock(u"\\n  \\w+: \\{([^}]*)\\}"_s);
    static const QRegularExpression key(u"\\n\\s+(\\w+):"_s);
    auto blocks = styleBlock.globalMatch(tsx);
    while (blocks.hasNext()) {
        const QString block = blocks.next().captured(1);
        QStringList keys;
        auto keyIt = key.globalMatch(block);
        while (keyIt.hasNext()) {
            const QString name = keyIt.next().captured(1);
            QVERIFY2(!keys.contains(name), qPrintable(u"duplicate style key "_s + name + u" in:"_s + block));
            keys.append(name);
        }
    }
    for (const QString &expect : expects)
        QVERIFY2(tsx.contains(expect), qPrintable(u"missing in the export: "_s + expect));
    if (!fontFamily.isEmpty() && !QFontDatabase::hasFamily(fontFamily)) {
        qInfo("%s is not installed; its font-dependent values are not checked", qPrintable(fontFamily));
        return;
    }
    for (const QString &expect : fontExpects)
        QVERIFY2(tsx.contains(expect), qPrintable(u"missing in the export: "_s + expect));
}

void tst_ReactNativeTextStyle::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));
    if (!QFontDatabase::hasFamily(u"Roboto"_s))
        QSKIP("Roboto is not installed; the renderer would substitute another face");
    if (file.endsWith(u"emoji.psd"_s) && !QFontDatabase::hasFamily(u"Noto Color Emoji"_s))
        QSKIP("Noto Color Emoji is not installed; the emoji would be drawn by another font");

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

QTEST_MAIN(tst_ReactNativeTextStyle)
#include "tst_psdexporter_reactnative_text_style.moc"
