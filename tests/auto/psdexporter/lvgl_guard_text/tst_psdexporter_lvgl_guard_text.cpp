// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdFontMapper>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QScopeGuard>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include "lvglcapture.h"

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

// Scored guard for the LVGL export of every Photoshop-authored .psd in
// psd-zoo/text/.
//
// Per row: the export succeeds; every text layer of the PSD is drawn as an
// lv_label or lv_spangroup in main_screen.c (never an image); images/ holds no
// more files than the PSD has image layers; with the lvgl_capture harness (see
// shared/lvglcapture.h) the render, made by scripts/lvgl2png.sh, scores at or
// above the floor against the Photoshop-merged Image Data. Without the harness
// the score part is skipped. QTPSD_LVGL_REPORT=1 prints every score, the image
// count and the reported text attributes.
//
// LVGL draws a text with its own font file through TinyTTF when the host has
// one (the exporter copies it to fonts/; LV_USE_TINY_TTF), else with the
// Montserrat fonts built into the harness; spans need LV_USE_SPAN
// (tools/lvgl_capture/lv_conf.h). A row has a floor for either case, and the
// font files, the code and the reported 'font family' have to agree.
class tst_LvglGuardText : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void text_data();
    void text();
    void justification_data();
    void justification();
    void baselineShiftSpans();
    void colorEmoji();
    void colorEmojiFallback_data();
    void colorEmojiFallback();
    void colorEmojiBaselineShift();
    void colorFontNotDrawn_data();
    void colorFontNotDrawn();
    void textGamma_data();
    void textGamma();
    void noGammaTable_data();
    void noGammaTable();
    void antiAliasNone();
    void fauxItalicSlant();
    void slantAndShiftInOneFont();
    void slantNotClipped_data();
    void slantNotClipped();
    void slantNotBroken();
    void missingFontFile();
    void listIndent();
    void listMarkers_data();
    void listMarkers();
    void allCapsSpacing();
    void dropShadow_data();
    void dropShadow();

private:
    static void collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                        int *textLayers, int *imageLayers);
    // main_screen.c of the export in dir
    static QString source(const QString &dir);
    // Whether the harness has LVGL's FreeType driver (LVGL_FREETYPE of its
    // capture_env.sh, set by tools/lvgl_capture/CMakeLists.txt)
    bool hasFreeType() const;
    // The box of the glyph pixels darker than mid grey, of the whole image or
    // of the rows from top to bottom
    static QRect ink(const QString &png, int top = 0, int bottom = -1);
    // The values of the glyph coverage table with the given comment; empty when
    // the code has none
    static QList<int> table(const QString &code, const QString &comment);
    QString m_zoo;
    QString m_root;
    bool m_report = false;
};

struct Row { const char *file; double floor; double builtinFloor; };

// Every text/*.psd of psd-zoo. The scores are measured against the Photoshop
// Image Data (Linux offscreen, LVGL v9.4.0 lvgl_capture harness); a floor is
// the score minus 0.5, truncated to 0.1.
// - floor: the export loads the layer's own font files through TinyTTF
//   (fonts/ is not empty; Roboto and Noto Sans on the measuring host). First
//   value in the comment.
// - builtinFloor: the host has no file for the font and the text is drawn
//   with the built-in Montserrat (measured with QTPSD_LVGL_TTF_FONTS=0).
//   Second value in the comment. These are the floors from before TinyTTF,
//   raised where keeping the list lines apart, drawing the list indent or
//   the All Caps capital spacing raised the score.
// With the font file the glyphs and their place are Photoshop's, but the
// metric does not always reward that: where an attribute is left out and
// reported or where LVGL's whole-pixel advances wrap a paragraph elsewhere, the sharper
// glyphs overlap the composite less than the wider, blurrier Montserrat did,
// and floor is below builtinFloor. The text gamma (textGamma below) takes the
// excess ink off the glyphs, which costs seven files with wrapped or indented
// lines 0.4 to 1.4 points while the glyphs stand up to a few pixels off
// (hyphenation, list_bullet_paragraph_box, list_nested,
// list_numbered_paragraph_box, paragraph_box, paragraph_indent,
// paragraph_spacing): their mean pixel difference is the same or smaller.
// The list markers cost list_mixed_with_plain and list_numbered_nested_alpha
// 0.29 and 0.36 points, while their mean pixel difference falls by a quarter
// and a third. In the built-in Montserrat, whose digits are not Photoshop's,
// they cost numbered lists up to 1.1 points.
//
// text/emoji.psd needs more than that for its emoji: the color font on the
// exporting host and FreeType in the harness. Its floors here are for the
// missing glyphs without them; with both it is emojiFloor.
static const Row rows[] = {
    {"text/align_center.psd", 97.2, 90.2}, // 97.71, 90.73 (93.11 before the text gamma)
    {"text/align_justify.psd", 97.8, 96.9}, // 98.33, 97.46 (98.35 before the text gamma)
    {"text/align_left.psd", 94.7, 88.3}, // 95.20, 88.82 (91.22 before the text gamma)
    {"text/align_right.psd", 94.1, 90.0}, // 94.63, 90.58 (90.08 before the text gamma)
    {"text/all_caps.psd", 92.6, 83.2}, // 93.18, 83.77 (80.48, 83.77 before the capital spacing was drawn; 92.54 before the text gamma)
    {"text/anti_alias_crisp.psd", 98.7, 78.6}, // 99.22, 79.11 (95.21 before the text gamma)
    {"text/anti_alias_none.psd", 99.5, 83.7}, // 100.00, 84.25 (99.91 before the text gamma)
    {"text/anti_alias_sharp.psd", 98.8, 79.8}, // 99.33, 80.39 (93.06 before the text gamma)
    {"text/anti_alias_smooth.psd", 98.2, 81.5}, // 98.75, 82.03 (98.46 before the text gamma)
    {"text/anti_alias_strong.psd", 97.3, 80.2}, // 97.83, 80.70 (97.33 before the text gamma)
    {"text/baseline_shift.psd", 99.1, 76.6}, // 99.64, 77.13 (79.64, 72.59 before the shift was drawn; 96.97 before the text gamma)
    {"text/bold.psd", 99.1, 69.9}, // 99.64, 70.49 (86.55, 70.92 before the faux bold letter space; 97.15 before the text gamma)
    {"text/drop_shadow.psd", 99.4, 98.6}, // 99.97, 99.11
    {"text/emoji.psd", 39.5, 39.8}, // 40.03, 40.34 (Montserrat 40.44 before the spaces between the runs were kept)
    {"text/faux_bold.psd", 97.8, 79.1}, // 98.35, 79.67 (81.20, 78.34 before the faux bold letter space; 96.06 before the text gamma)
    {"text/faux_italic.psd", 98.3, 86.4}, // 98.80, 86.90 (88.80 before the text gamma and the slant)
    {"text/horizontal_scale.psd", 97.3, 74.6}, // 97.87, 75.11 (96.48 before the text gamma)
    {"text/hyphenation.psd", 96.9, 97.0}, // 97.46, 97.51 (97.90 before the text gamma)
    {"text/indent_lr.psd", 97.6, 97.5}, // 98.12, 98.09 (98.17 before the text gamma)
    {"text/italic.psd", 99.2, 80.8}, // 99.73, 81.31 (89.99 before the text gamma and the slant)
    {"text/justify_all.psd", 98.1, 97.1}, // 98.52, 97.64 (98.60 before the text gamma)
    {"text/large_font.psd", 99.2, 56.1}, // 99.77, 56.64 (98.24 before the text gamma)
    {"text/leading.psd", 98.2, 91.9}, // 98.79, 92.45 (94.81 before the text gamma)
    {"text/list_alpha_lower.psd", 97.1, 93.6}, // 97.61, 94.17 (96.92, 93.59 before the list markers were drawn; 90.87, 91.47 before the list indent was drawn; Montserrat 89.64 before the list lines were kept apart; 93.32 before the text gamma)
    {"text/list_alpha_upper.psd", 97.7, 93.5}, // 98.27, 94.04 (96.99, 93.44 before the list markers were drawn; 92.14, 92.17 before the list indent was drawn; Montserrat 89.50 before the list lines were kept apart; 93.13 before the text gamma)
    {"text/list_bullet.psd", 98.3, 93.2}, // 98.84, 93.70 (98.08, 93.15 before the list markers were drawn; 92.03, 91.81 before the list indent was drawn; Montserrat 89.54 before the list lines were kept apart; 94.00 before the text gamma)
    {"text/list_bullet_bold_font.psd", 97.6, 89.2}, // 98.13, 89.71 (96.66, 88.58 before the list markers were drawn; 79.15, 84.15 before the list indent was drawn; Montserrat 79.75 before the list lines were kept apart; 95.88 before the text gamma)
    {"text/list_bullet_centered.psd", 97.3, 90.2}, // 97.86, 90.74 (91.91, 90.39 before the list markers were drawn; Montserrat 89.10 before the list lines were kept apart; 89.80 before the text gamma)
    {"text/list_bullet_colored.psd", 99.4, 92.3}, // 99.96, 92.81 (98.34, 91.67 before the list markers were drawn; 89.89, 91.54 before the list indent was drawn; 98.16 before the text gamma)
    {"text/list_bullet_paragraph_box.psd", 96.6, 94.6}, // 97.17, 95.17 (97.12, 95.24 before the list markers were drawn; 97.73, 95.69 before the list indent was drawn; Montserrat 95.72 before the list lines were kept apart; 97.82 before the text gamma)
    {"text/list_bullet_three_tiers.psd", 95.4, 95.1}, // 95.90, 95.65 (95.34, 95.24 before the list markers were drawn; 91.46, 93.89 before the list indent was drawn; Montserrat 93.83 before the list lines were kept apart; 94.82 before the text gamma)
    {"text/list_bullet_with_effect.psd", 98.9, 86.2}, // 99.43, 86.74 (98.19, 85.64 before the list markers were drawn; 87.97, 82.62 before the drop shadow was drawn; 79.28, 79.02 before the list indent was drawn; Montserrat 74.92 before the list lines were kept apart; 97.57 before the text gamma)
    {"text/list_mixed_with_plain.psd", 96.6, 95.0}, // 97.13, 95.59 (97.42, 96.41 before the list markers were drawn; 93.53, 94.55 before the list indent was drawn; Montserrat 94.90 before the list lines were kept apart; 96.93 before the text gamma)
    {"text/list_nested.psd", 95.7, 94.8}, // 96.22, 95.39 (95.28, 94.69 before the list markers were drawn; 92.45, 94.40 before the list indent was drawn; Montserrat 93.58 before the list lines were kept apart; 96.55 before the text gamma)
    {"text/list_numbered.psd", 96.9, 92.4}, // 97.49, 92.92 (96.48, 93.24 before the list markers were drawn; 90.29, 90.83 before the list indent was drawn; Montserrat 89.58 before the list lines were kept apart; 92.84 before the text gamma)
    {"text/list_numbered_long.psd", 97.4, 94.9}, // 97.95, 95.41 (97.85, 96.18 before the list markers were drawn; 92.72, 92.33 before the list indent was drawn; Montserrat 92.42 before the list lines were kept apart; 95.67 before the text gamma)
    {"text/list_numbered_mixed_fonts.psd", 97.1, 90.6}, // 97.60, 91.17 (95.44, 90.46 before the list markers were drawn; 86.08, 88.05 before the list indent was drawn; Montserrat 85.01 before the list lines were kept apart; 94.80 before the text gamma)
    {"text/list_numbered_nested_alpha.psd", 94.8, 93.8}, // 95.37, 94.39 (95.73, 95.49 before the list markers were drawn; 91.76, 93.96 before the list indent was drawn; Montserrat 94.42 before the list lines were kept apart; 95.83 before the text gamma)
    {"text/list_numbered_paragraph_box.psd", 95.2, 93.8}, // 95.77, 94.36 (95.61, 94.35 before the list markers were drawn; 96.28, 95.10 before the list indent was drawn; Montserrat 94.88 before the list lines were kept apart; 96.97 before the text gamma)
    {"text/list_numbered_zero_prefix.psd", 97.8, 93.5}, // 98.32, 94.09 (97.34, 93.81 before the list markers were drawn; 91.76, 92.67 before the list indent was drawn; Montserrat 90.93 before the list lines were kept apart; 95.23 before the text gamma)
    {"text/list_roman_lower.psd", 97.1, 92.9}, // 97.65, 93.46 (96.02, 92.93 before the list markers were drawn; 91.12, 91.45 before the list indent was drawn; Montserrat 89.88 before the list lines were kept apart; 92.44 before the text gamma)
    {"text/list_roman_upper.psd", 96.5, 93.6}, // 97.05, 94.12 (94.04, 91.56 before the list markers were drawn; 90.31, 91.46 before the list indent was drawn; Montserrat 88.87 before the list lines were kept apart; 90.49 before the text gamma)
    {"text/list_two_layers.psd", 97.8, 92.6}, // 98.35, 93.17 (97.36, 93.39 before the list markers were drawn; 92.13, 92.20 before the list indent was drawn; Montserrat 91.18 before the list lines were kept apart; 94.57 before the text gamma)
    {"text/long_content.psd", 98.0, 98.1}, // 98.54, 98.68 (98.43 before the text gamma)
    {"text/mixed_fonts.psd", 97.3, 89.1}, // 97.80, 89.69 (93.83 before the text gamma)
    {"text/mixed_styles.psd", 96.2, 91.5}, // 96.74, 92.02 (93.82 before the text gamma)
    {"text/multiline.psd", 98.2, 91.8}, // 98.72, 92.32 (95.34 before the text gamma)
    {"text/multiple_text_layers.psd", 97.9, 91.9}, // 98.48, 92.49 (96.07 before the text gamma)
    {"text/nobreak.psd", 99.5, 99.5}, // 100.00, 100.00
    {"text/on_shape.psd", 99.5, 99.1}, // 100.00, 99.61
    {"text/paragraph_box.psd", 96.6, 97.3}, // 97.13, 97.81 (97.79 before the text gamma)
    {"text/paragraph_indent.psd", 96.2, 97.5}, // 96.71, 98.09 (97.17 before the text gamma)
    {"text/paragraph_spacing.psd", 96.1, 97.6}, // 96.64, 98.13 (97.38 before the text gamma)
    {"text/positioned.psd", 96.0, 91.7}, // 96.57, 92.29 (95.48 before the text gamma)
    {"text/rasterized.psd", 99.5, 99.5}, // 100.00, 100.00
    {"text/rotated.psd", 98.2, 85.3}, // 98.77, 85.84 (98.59 before the text gamma)
    {"text/single_text_layer.psd", 98.4, 92.9}, // 98.96, 93.47 (97.09 before the text gamma)
    {"text/small_caps.psd", 84.6, 81.2}, // 85.10, 81.71 (79.04, 80.42 before the small caps were drawn; 83.44 before the text gamma)
    {"text/small_font.psd", 96.6, 97.9}, // 97.14, 98.41 (97.18 before the text gamma)
    {"text/strikethrough.psd", 98.2, 85.8}, // 98.71, 86.35 (97.69 before the text gamma)
    {"text/tracking.psd", 99.2, 76.3}, // 99.74, 76.81 (97.79 before the text gamma)
    {"text/underline.psd", 98.9, 78.2}, // 99.44, 78.75 (96.10 before the text gamma)
    {"text/vertical.psd", 91.3, 88.5}, // 91.81, 89.02 (89.89 before the text gamma)
    {"text/vertical_scale.psd", 99.1, 77.5}, // 99.62, 78.08 (98.93 before the text gamma)
    {"text/white_on_black.psd", 99.4, 98.1}, // 99.99, 98.68 (99.89 before the text gamma)
    {"text/with_color.psd", 99.5, 98.9}, // 100.00, 99.42
    {"text/with_effect.psd", 99.4, 82.3}, // 99.89, 82.82 (79.52, 68.70 before the drop shadow was drawn; 99.92 before the text gamma)
};

// text/emoji.psd with its emoji drawn from Noto Color Emoji by FreeType: 99.20.
// The rest is the space of Noto Sans, a pixel wider than that of the PSD's
// Noto Sans JP.
static constexpr double emojiFloor = 98.7;
static constexpr char emojiFontFile[] = "fonts/NotoColorEmoji.ttf";

bool tst_LvglGuardText::hasFreeType() const
{
    QFile env(LvglCapture::captureEnv(m_root));
    return env.open(QIODevice::ReadOnly) && env.readAll().contains("LVGL_FREETYPE=\"1\"");
}

void tst_LvglGuardText::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/text/single_text_layer.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
    m_report = qEnvironmentVariableIsSet("QTPSD_LVGL_REPORT");
}

// The table covers every file of the directory, and only those
void tst_LvglGuardText::coverage()
{
    QStringList onDisk = QDir(m_zoo + "/text").entryList({ "*.psd" }, QDir::Files, QDir::Name);
    QStringList listed;
    for (const Row &r : rows)
        listed.append(QString::fromLatin1(r.file).mid(5));
    listed.sort();
    QCOMPARE(listed, onDisk);
}

void tst_LvglGuardText::text_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    QTest::addColumn<double>("builtinFloor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor << r.builtinFloor;
}

// Counts the text layers that have runs (the exporter makes a label or span
// group for each, hidden ones included, marked hidden) and the image layers
void tst_LvglGuardText::collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                                int *textLayers, int *imageLayers)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item)
            continue;
        if (item->type() == QPsdAbstractLayerItem::Folder)
            collect(model, index, textLayers, imageLayers);
        else if (item->type() == QPsdAbstractLayerItem::Image)
            ++*imageLayers;
        else if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(item)) {
            if (!text->runs().isEmpty())
                ++*textLayers;
        }
    }
}

void tst_LvglGuardText::text()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    QFETCH(double, builtinFloor);
    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");

    int textLayers = 0;
    int imageLayers = 0;
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        collect(model, QModelIndex(), &textLayers, &imageLayers);
    }

    const QString skip = LvglCapture::skipReason(m_root);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    LvglCapture::Score s;
    LvglCapture::Export e;
    QString outDir;
    if (skip.isEmpty()) {
        s = LvglCapture::score(psd, tmp.path(), m_root);
        e = s.exportInfo;
        outDir = tmp.path() + u"/export"_s;
        QVERIFY2(s.exported, qPrintable(s.log));
    } else {
        // Without the harness: export only
        outDir = tmp.path() + u"/export"_s;
        e = LvglCapture::exportLvgl(psd, outDir);
        QVERIFY2(e.ok, qPrintable(e.error));
    }

    // Every text layer is a native label or, for runs of mixed styles, a
    // span group, not an image
    QFile c(outDir + u"/main_screen.c"_s);
    QVERIFY(c.open(QIODevice::ReadOnly));
    const QString code = QString::fromUtf8(c.readAll());
    // (without the copies that draw a drop shadow, commented as such)
    const qsizetype labels = code.count(u"lv_label_create("_s) + code.count(u"lv_spangroup_create("_s)
        - code.count(u"/* drop shadow of the text */"_s);
    QVERIFY2(labels >= textLayers,
             qPrintable(u"%1: %2 text layers, %3 lv_label or lv_spangroup"_s.arg(file).arg(textLayers).arg(labels)));
    // images/ holds only image layers (no baked text)
    const QStringList unallowed = LvglCapture::unallowedImages(psd, e.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer (image layer, linked image, pattern, LUT/weight, merged, export hint): "_s
                        + unallowed.join(u", "_s)));
    QVERIFY2(e.images.size() <= imageLayers,
             qPrintable(u"%1: %2 image layers, images/ holds %3"_s.arg(file).arg(imageLayers)
                            .arg(e.images.join(u", "_s))));

    QStringList report;
    for (const auto &u : std::as_const(e.report))
        report.append(u.layerName + u": "_s + u.attribute);

    // Font files (TinyTTF): every file the code loads is in fonts/ and the
    // other way round, the header says what lv_conf.h needs, and a text
    // drawn without a font file reports its font family
    {
        QStringList loaded;
        static const QRegularExpression load(uR"re(MAIN_SCREEN_FONT_DIR "([^"]+)")re"_s);
        auto it = load.globalMatch(code);
        while (it.hasNext()) {
            const QString name = u"fonts/"_s + it.next().captured(1);
            if (!loaded.contains(name))
                loaded.append(name);
        }
        loaded.sort();
        QCOMPARE(loaded, e.fonts);
        QFile h(outDir + u"/main_screen.h"_s);
        QVERIFY(h.open(QIODevice::ReadOnly));
        const QString header = QString::fromUtf8(h.readAll());
        // The color emoji font is FreeType's, every other one TinyTTF's
        const bool emojiFont = e.fonts.contains(QLatin1StringView(emojiFontFile));
        const bool tinyTtf = e.fonts.size() > (emojiFont ? 1 : 0);
        QCOMPARE(header.contains(u"LV_USE_TINY_TTF 1"_s), tinyTtf);
        QCOMPARE(code.contains(u"#if LV_USE_TINY_TTF && LV_TINY_TTF_FILE_SUPPORT"_s), tinyTtf);
        QCOMPARE(header.contains(u"LV_USE_FREETYPE 1"_s), emojiFont);
        QCOMPARE(code.contains(u"#if LV_USE_FREETYPE"_s), emojiFont);
        // All text of these files is in one font family per file, except
        // the emoji runs of emoji.psd
        const bool familyReported = report.filter(u": font family "_s).size() > 0;
        if (textLayers > 0 && file != u"text/emoji.psd"_s)
            QVERIFY2(familyReported == e.fonts.isEmpty(),
                     qPrintable(u"%1: fonts %2, reported %3"_s.arg(file, e.fonts.join(u", "_s), report.join(u"; "_s))));
        if (e.fonts.isEmpty())
            floor = builtinFloor;
        else if (emojiFont && tinyTtf && hasFreeType())
            floor = emojiFloor;
    }
    if (m_report)
        qInfo().noquote() << "SCORE" << file << (s.rendered ? QString::number(s.score, 'f', 2) : u"-"_s)
                          << "labels" << labels << "images" << e.images.size()
                          << "fonts" << e.fonts.join(u","_s)
                          << "omitted" << report.join(u"; "_s);

    if (!skip.isEmpty())
        QSKIP(qPrintable(u"score part skipped: "_s + skip));
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < floor %3"_s.arg(file).arg(s.score).arg(floor)));
}

// LVGL aligns lines left, right or centered and does not stretch them:
// Photoshop's paragraph justification (Justify Left / Center / Right / All)
// is reported for the text layer by name, and plain alignment is not
void tst_LvglGuardText::justification_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("justified");
    QTest::newRow("align_justify") << u"text/align_justify.psd"_s << true;
    QTest::newRow("justify_all") << u"text/justify_all.psd"_s << true;
    QTest::newRow("align_left") << u"text/align_left.psd"_s << false;
    QTest::newRow("align_center") << u"text/align_center.psd"_s << false;
    QTest::newRow("align_right") << u"text/align_right.psd"_s << false;
}

void tst_LvglGuardText::justification()
{
    QFETCH(QString, file);
    QFETCH(bool, justified);
    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");

    QStringList textLayers;
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        for (int row = 0; row < model.rowCount({}); ++row) {
            const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(model.index(row, 0, {})));
            if (text && !text->runs().isEmpty())
                textLayers.append(text->name());
        }
    }
    QVERIFY(!textLayers.isEmpty());

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const LvglCapture::Export e = LvglCapture::exportLvgl(psd, tmp.path() + u"/export"_s);
    QVERIFY2(e.ok, qPrintable(e.error));
    QStringList reported;
    for (const auto &u : std::as_const(e.report)) {
        if (u.attribute == "text justification"_L1)
            reported.append(u.layerName);
    }
    if (justified)
        QCOMPARE(reported, textLayers);
    else
        QVERIFY2(reported.isEmpty(), qPrintable(reported.join(u", "_s)));
}

// The emoji of text/emoji.psd: with the color font on the host they are spans
// drawn by lv_freetype, and only the other font file is reported; without it,
// or with the fonts switched off, the missing glyphs are
void tst_LvglGuardText::colorEmoji()
{
    const QString psd = m_zoo + u"/text/emoji.psd"_s;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");
    const auto check = [](const LvglCapture::Export &e, const QString &code, bool drawn) {
        QStringList report;
        for (const auto &u : e.report)
            report.append(u.attribute);
        QCOMPARE(report.contains(u"color emoji glyphs"_s), !drawn);
        // Drawn from Noto Color Emoji in place of the PSD's font
        QVERIFY2(report.contains(u"font family NotoColorEmoji-SVG"_s), qPrintable(report.join(u"; "_s)));
        QCOMPARE(code.contains(u"lv_freetype_font_create("_s), drawn);
        QCOMPARE(code.count(QRegularExpression(u"lv_style_set_text_font\\(span_style, emoji_"_s)), drawn ? 4 : 0);
    };
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const LvglCapture::Export e = LvglCapture::exportLvgl(psd, tmp.path() + u"/host"_s);
    QVERIFY2(e.ok, qPrintable(e.error));
    check(e, source(tmp.path() + u"/host"_s), e.fonts.contains(QLatin1StringView(emojiFontFile)));
    if (QTest::currentTestFailed())
        return;

    const bool set = qEnvironmentVariableIsSet("QTPSD_LVGL_TTF_FONTS");
    const QByteArray value = qgetenv("QTPSD_LVGL_TTF_FONTS");
    qputenv("QTPSD_LVGL_TTF_FONTS", "0");
    const LvglCapture::Export off = LvglCapture::exportLvgl(psd, tmp.path() + u"/off"_s);
    if (set)
        qputenv("QTPSD_LVGL_TTF_FONTS", value);
    else
        qunsetenv("QTPSD_LVGL_TTF_FONTS");
    QVERIFY2(off.ok, qPrintable(off.error));
    QVERIFY(off.fonts.isEmpty());
    check(off, source(tmp.path() + u"/off"_s), false);
}

// The generated code compiles and draws the text as before in a project
// without FreeType, and when the color font's file is not there
void tst_LvglGuardText::colorEmojiFallback_data()
{
    QTest::addColumn<bool>("freeType");
    QTest::newRow("no FreeType") << false;
    QTest::newRow("no font file") << true;
}

void tst_LvglGuardText::colorEmojiFallback()
{
    QFETCH(bool, freeType);
    const QString psd = m_zoo + u"/text/emoji.psd"_s;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");
    const QString skip = LvglCapture::skipReason(m_root);
    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString dir = tmp.path() + u"/export"_s;
    const LvglCapture::Export e = LvglCapture::exportLvgl(psd, dir);
    QVERIFY2(e.ok, qPrintable(e.error));
    if (!e.fonts.contains(QLatin1StringView(emojiFontFile)))
        QSKIP("the host has no Noto Color Emoji with color bitmaps");
    if (freeType) {
        QVERIFY(QFile::remove(dir + u'/' + QLatin1StringView(emojiFontFile)));
    } else {
        QString code = source(dir);
        code.replace(u"#if LV_USE_FREETYPE"_s, u"#if 0"_s);
        QFile out(dir + u"/main_screen.c"_s);
        QVERIFY(out.open(QIODevice::WriteOnly));
        QVERIFY(out.write(code.toUtf8()) > 0);
    }
    const QString png = tmp.path() + u"/render.png"_s;
    const LvglCapture::Render r = LvglCapture::render(dir, png, m_root);
    QVERIFY2(r.ok, qPrintable(r.log.right(2000)));
    const double score = LvglCapture::compareImages(LvglCapture::decodeImageData(psd), QImage(png));
    if (m_report)
        qInfo() << "SCORE fallback" << score;
    // The floor of the row in rows, and far from the drawn emoji
    QVERIFY2(score >= 39.5 && score < 60, qPrintable(QString::number(score)));
}

// The emoji of a copy of text/emoji.psd with a baseline shift of 6 pt (see
// baselineShiftSpans) stand 6 px higher, whole: the wrapper font of a shift
// passes the color bitmaps on, and the group has room for them
void tst_LvglGuardText::colorEmojiBaselineShift()
{
    const QString psd = m_zoo + u"/text/emoji.psd"_s;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");
    const QString skip = LvglCapture::skipReason(m_root);
    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));
    if (!hasFreeType())
        QSKIP("the lvgl_capture build has no FreeType");
    QFile in(psd);
    QVERIFY(in.open(QIODevice::ReadOnly));
    QByteArray data = in.readAll();
    // The style sheets of the runs come first in the engine data, one font
    // size of 36 each; all of them are shifted
    const QByteArray key = "/BaselineShift 0.0";
    int shifted = 0;
    for (qsizetype at = data.indexOf("/FontSize 36.0"); at > 0; at = data.indexOf("/FontSize 36.0", at + 1)) {
        const qsizetype shift = data.indexOf(key, at);
        QVERIFY(shift > 0 && shift - at < 400);
        data[shift + key.size() - 3] = '6';
        ++shifted;
    }
    QVERIFY(shifted > 0);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString shiftedPsd = tmp.path() + u"/emoji_shift.psd"_s;
    QFile out(shiftedPsd);
    QVERIFY(out.open(QIODevice::WriteOnly));
    QCOMPARE(out.write(data), data.size());
    out.close();

    const LvglCapture::Export plain = LvglCapture::exportLvgl(psd, tmp.path() + u"/plain"_s);
    const LvglCapture::Export moved = LvglCapture::exportLvgl(shiftedPsd, tmp.path() + u"/moved"_s);
    QVERIFY2(plain.ok, qPrintable(plain.error));
    QVERIFY2(moved.ok, qPrintable(moved.error));
    if (!plain.fonts.contains(QLatin1StringView(emojiFontFile)))
        QSKIP("the host has no Noto Color Emoji with color bitmaps");
    QVERIFY(source(tmp.path() + u"/moved"_s).contains(u"shifted_emoji_"_s));
    const QString plainPng = tmp.path() + u"/plain.png"_s;
    const QString movedPng = tmp.path() + u"/moved.png"_s;
    const LvglCapture::Render a = LvglCapture::render(tmp.path() + u"/plain"_s, plainPng, m_root);
    const LvglCapture::Render b = LvglCapture::render(tmp.path() + u"/moved"_s, movedPng, m_root);
    QVERIFY2(a.ok, qPrintable(a.log.right(2000)));
    QVERIFY2(b.ok, qPrintable(b.log.right(2000)));
    const QImage plainImage = QImage(plainPng).convertToFormat(QImage::Format_ARGB32);
    const QImage movedImage = QImage(movedPng).convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(movedImage.copy(0, 0, movedImage.width(), movedImage.height() - 6),
             plainImage.copy(0, 6, plainImage.width(), plainImage.height() - 6));
}

// Text in a color font whose emoji are not drawn by FreeType (warped, vertical,
// with a drop shadow, or when the font file cannot be copied) is exported as
// without the font: the same widgets, warp and list markers in the built-in
// font. psd-zoo has no such emoji, so Roboto is mapped to the color font.
void tst_LvglGuardText::colorFontNotDrawn_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("copyFails");
    QTest::addColumn<QString>("expected"); // in the generated code
    QTest::newRow("warp arc") << u"text_warp/arc.psd"_s << false << u"main_screen_warp_text(obj_"_s;
    QTest::newRow("warp flag") << u"text_warp/flag.psd"_s << false << u"main_screen_warp_text(obj_"_s;
    QTest::newRow("drop shadow") << u"text/drop_shadow.psd"_s << false << u"lv_label_create("_s;
    QTest::newRow("vertical") << u"text/vertical.psd"_s << false << u"lv_label_create("_s;
    QTest::newRow("no copy") << u"text/align_left.psd"_s << true << u"lv_label_create("_s;
    QTest::newRow("no copy, centered list") << u"text/list_bullet_centered.psd"_s << true << u"/* list marker */"_s;
    QTest::newRow("no copy, list in a box") << u"text/list_bullet_paragraph_box.psd"_s << true << u"/* list marker */"_s;
}

void tst_LvglGuardText::colorFontNotDrawn()
{
    QFETCH(QString, file);
    QFETCH(bool, copyFails);
    QFETCH(QString, expected);
    const QString psd = m_zoo + u'/' + file;
    const QString emoji = m_zoo + u"/text/emoji.psd"_s;
    if (!QFileInfo::exists(psd) || !QFileInfo::exists(emoji))
        QSKIP("file is not in this psd-zoo checkout");
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const LvglCapture::Export drawn = LvglCapture::exportLvgl(emoji, tmp.path() + u"/emoji"_s);
    QVERIFY2(drawn.ok, qPrintable(drawn.error));
    if (!drawn.fonts.contains(QLatin1StringView(emojiFontFile)))
        QSKIP("the host has no Noto Color Emoji with color bitmaps");

    auto *mapper = QPsdFontMapper::instance();
    const QStringList mapped { u"Roboto-Regular"_s, u"Roboto-Bold"_s };
    const auto before = mapper->globalMappings();
    const bool set = qEnvironmentVariableIsSet("QTPSD_LVGL_TTF_FONTS");
    const QByteArray value = qgetenv("QTPSD_LVGL_TTF_FONTS");
    const auto restore = qScopeGuard([&] {
        for (const QString &name : mapped) {
            if (before.contains(name))
                mapper->setGlobalMapping(name, before.value(name));
            else
                mapper->removeGlobalMapping(name);
        }
        if (set)
            qputenv("QTPSD_LVGL_TTF_FONTS", value);
        else
            qunsetenv("QTPSD_LVGL_TTF_FONTS");
    });
    for (const QString &name : mapped)
        mapper->setGlobalMapping(name, u"Noto Color Emoji"_s);

    const QString colorDir = tmp.path() + u"/color"_s;
    if (copyFails) {
        // A file in the place of the fonts directory
        QVERIFY(QDir().mkpath(colorDir));
        QFile blocker(colorDir + u"/fonts"_s);
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"cannot copy .*NotoColorEmoji"_s));
    }
    qunsetenv("QTPSD_LVGL_TTF_FONTS");
    const LvglCapture::Export color = LvglCapture::exportLvgl(psd, colorDir);
    QVERIFY2(color.ok, qPrintable(color.error));
    qputenv("QTPSD_LVGL_TTF_FONTS", "0");
    const LvglCapture::Export off = LvglCapture::exportLvgl(psd, tmp.path() + u"/off"_s);
    QVERIFY2(off.ok, qPrintable(off.error));

    const QString code = source(colorDir);
    QVERIFY2(code.contains(expected), qPrintable(code));
    QVERIFY(code.contains(u"lv_label_create("_s));
    QVERIFY(!code.contains(u"lv_spangroup_create("_s));
    QVERIFY(!code.contains(u"lv_freetype_font_create("_s));
    QVERIFY(color.fonts.isEmpty());
    QCOMPARE(code, source(tmp.path() + u"/off"_s));
    const auto attributes = [](const LvglCapture::Export &e) {
        QStringList list;
        for (const auto &u : e.report)
            list.append(u.layerName + u": "_s + u.attribute);
        return list;
    };
    QCOMPARE(attributes(color), attributes(off));
}

// psd-zoo has no text whose runs differ in baseline shift, so the span path
// (a span drawn with a shifted font, outputTextSpans/shiftedFont) is checked
// on a copy of text/small_caps.psd (an lv_spangroup) whose run is given a
// baseline shift of 6 pt (the engine data's "/BaselineShift 0.0" of the
// Small Caps run becomes "6.0"). This checks LVGL's drawing against itself,
// not against Photoshop: the export keeps its spans, reports no baseline
// shift, and its glyphs stand 6 px higher than those of the unshifted file,
// at the same x.
void tst_LvglGuardText::baselineShiftSpans()
{
    const QString psd = m_zoo + u"/text/small_caps.psd"_s;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    QFile in(psd);
    QVERIFY(in.open(QIODevice::ReadOnly));
    QByteArray data = in.readAll();
    // The run's style sheet: the shift right before "/FontCaps 1"
    const qsizetype caps = data.indexOf("/FontCaps 1");
    QVERIFY(caps > 0);
    const QByteArray key = "/BaselineShift 0.0";
    const qsizetype at = data.lastIndexOf(key, caps);
    QVERIFY(at > 0 && caps - at < 64);
    data[at + key.size() - 3] = '6';
    const QString shiftedPsd = tmp.path() + u"/small_caps_shift.psd"_s;
    QFile out(shiftedPsd);
    QVERIFY(out.open(QIODevice::WriteOnly));
    QCOMPARE(out.write(data), data.size());
    out.close();

    const QString plainDir = tmp.path() + u"/plain"_s;
    const QString shiftedDir = tmp.path() + u"/shifted"_s;
    const LvglCapture::Export plain = LvglCapture::exportLvgl(psd, plainDir);
    const LvglCapture::Export shifted = LvglCapture::exportLvgl(shiftedPsd, shiftedDir);
    QVERIFY2(plain.ok, qPrintable(plain.error));
    QVERIFY2(shifted.ok, qPrintable(shifted.error));
    QCOMPARE(shifted.images, plain.images);
    for (const auto &u : std::as_const(shifted.report))
        QVERIFY2(u.attribute != "baseline shift"_L1, qPrintable(u.layerName));

    QFile c(shiftedDir + u"/main_screen.c"_s);
    QVERIFY(c.open(QIODevice::ReadOnly));
    const QString code = QString::fromUtf8(c.readAll());
    QCOMPARE(code.count(u"lv_spangroup_create("_s), 1);
    QVERIFY(code.contains(u"main_screen_shifted_font(&"_s));
    QVERIFY(code.contains(u"lv_obj_set_style_pad_top(obj_1, 6, 0);"_s));
    QVERIFY(code.contains(u", 6, 0);"_s));

    const QString skip = LvglCapture::skipReason(m_root);
    if (!skip.isEmpty())
        QSKIP(qPrintable(u"render part skipped: "_s + skip));
    const QString plainPng = tmp.path() + u"/plain.png"_s;
    const QString shiftedPng = tmp.path() + u"/shifted.png"_s;
    const LvglCapture::Render rp = LvglCapture::render(plainDir, plainPng, m_root);
    QVERIFY2(rp.ok, qPrintable(rp.log.right(2000)));
    const LvglCapture::Render rs = LvglCapture::render(shiftedDir, shiftedPng, m_root);
    QVERIFY2(rs.ok, qPrintable(rs.log.right(2000)));
    const QRect plainInk = ink(plainPng);
    const QRect shiftedInk = ink(shiftedPng);
    QVERIFY(!plainInk.isEmpty());
    QCOMPARE(shiftedInk, plainInk.translated(0, -6));
}

QString tst_LvglGuardText::source(const QString &dir)
{
    QFile c(dir + u"/main_screen.c"_s);
    return c.open(QIODevice::ReadOnly) ? QString::fromUtf8(c.readAll()) : QString();
}

QRect tst_LvglGuardText::ink(const QString &png, int top, int bottom)
{
    const QImage image = QImage(png).convertToFormat(QImage::Format_Grayscale8);
    QRect box;
    for (int y = top; y <= (bottom < 0 ? image.height() - 1 : bottom); ++y) {
        const uchar *line = image.constScanLine(y);
        for (int x = 0; x < image.width(); ++x) {
            if (line[x] < 128)
                box |= QRect(x, y, 1, 1);
        }
    }
    return box;
}

QList<int> tst_LvglGuardText::table(const QString &code, const QString &comment)
{
    const QRegularExpression re(u"/\\* Glyph coverage: %1 \\*/\\nstatic const uint8_t \\w+\\[256\\] = \\{([^}]*)\\}"_s
                                    .arg(QRegularExpression::escape(comment)));
    QList<int> values;
    const QStringList numbers = re.match(code).captured(1).split(u',', Qt::SkipEmptyParts);
    for (const QString &n : numbers) {
        if (!n.trimmed().isEmpty())
            values.append(n.trimmed().toInt());
    }
    return values;
}

// Photoshop blends text at gamma 1.45: the glyphs of a font file go through a
// table for the text color on the flat color beneath it
void tst_LvglGuardText::textGamma_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("comment");
    // 0: black on white, 1: white on black, -1: only that the table is there
    QTest::addColumn<int>("whiteText");
    QTest::newRow("black on white") << u"text/align_center.psd"_s << u"0x000000 on 0xffffff"_s << 0;
    QTest::newRow("white on black") << u"text/white_on_black.psd"_s << u"0xffffff on 0x000000"_s << 1;
    // The backdrop is the solid layer beneath the text
    QTest::newRow("white on blue") << u"text/drop_shadow.psd"_s << QString() << -1;
    // Three spans in three colors
    QTest::newRow("spans") << u"text/list_bullet_colored.psd"_s << u"0x009600 on 0xffffff"_s << -1;
}

void tst_LvglGuardText::textGamma()
{
    QFETCH(QString, file);
    QFETCH(QString, comment);
    QFETCH(int, whiteText);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const LvglCapture::Export e = LvglCapture::exportLvgl(m_zoo + u"/"_s + file, tmp.path());
    QVERIFY2(e.ok, qPrintable(e.error));
    if (e.fonts.isEmpty())
        QSKIP("the host has no file of the font: drawn with Montserrat, without a table");
    const QString code = source(tmp.path());
    if (comment.isEmpty()) {
        // White text, but not on the black an unknown backdrop would give
        static const QRegularExpression onFlat(u"text gamma for 0xffffff on 0x(?!000000)[0-9a-f]{6} "_s);
        QVERIFY2(code.contains(onFlat), qPrintable(code.left(3000)));
        return;
    }
    const QList<int> values = table(code, u"Photoshop's text gamma for "_s + comment);
    QCOMPARE(values.size(), 256);
    QCOMPARE(values.first(), 0);
    QCOMPARE(values.last(), 255);
    QVERIFY(std::is_sorted(values.cbegin(), values.cend()));
    if (whiteText < 0)
        return;
    // With black and white one side of the blend is 0, so the color is the
    // sRGB encoding of the other side's coverage to the power of 1.45
    for (int c = 0; c < 256; ++c) {
        const double light = std::pow((whiteText ? c : 255 - c) / 255.0, 1.45);
        const double color = light <= 0.0031308 ? 12.92 * light : 1.055 * std::pow(light, 1 / 2.4) - 0.055;
        QCOMPARE(values.at(c), qRound(255 * (whiteText ? color : 1 - color)));
    }
}

// No table where the glyphs do not have Photoshop's ink to begin with
void tst_LvglGuardText::noGammaTable_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("builtin");
    QTest::newRow("built-in Montserrat") << u"text/align_center.psd"_s << true;
    QTest::newRow("warped text") << u"text_warp/fish.psd"_s << false;
    QTest::newRow("200 px") << u"document/resolution_600dpi.psd"_s << false;
}

void tst_LvglGuardText::noGammaTable()
{
    QFETCH(QString, file);
    QFETCH(bool, builtin);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QByteArray before = qgetenv("QTPSD_LVGL_TTF_FONTS");
    const bool wasSet = qEnvironmentVariableIsSet("QTPSD_LVGL_TTF_FONTS");
    if (builtin)
        qputenv("QTPSD_LVGL_TTF_FONTS", "0");
    const LvglCapture::Export e = LvglCapture::exportLvgl(m_zoo + u"/"_s + file, tmp.path());
    if (builtin) {
        if (wasSet)
            qputenv("QTPSD_LVGL_TTF_FONTS", before);
        else
            qunsetenv("QTPSD_LVGL_TTF_FONTS");
    }
    QVERIFY2(e.ok, qPrintable(e.error));
    const QString code = source(tmp.path());
    QVERIFY(code.contains(u"lv_obj_set_style_text_font("_s));
    QVERIFY2(!code.contains(u"Glyph coverage"_s) && !code.contains(u"_shifted_font"_s), qPrintable(code.left(3000)));
}

// Anti-aliasing None: every pixel of the glyphs is either drawn or not
void tst_LvglGuardText::antiAliasNone()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const LvglCapture::Export e = LvglCapture::exportLvgl(m_zoo + u"/text/anti_alias_none.psd"_s, tmp.path());
    QVERIFY2(e.ok, qPrintable(e.error));
    if (e.fonts.isEmpty())
        QSKIP("the host has no file of the font: drawn with Montserrat, without a table");
    const QList<int> values = table(source(tmp.path()), u"anti-aliasing None"_s);
    QCOMPARE(values, QList<int>(128, 0) + QList<int>(128, 255));

    const QString skip = LvglCapture::skipReason(m_root);
    if (!skip.isEmpty())
        QSKIP(qPrintable(u"render part skipped: "_s + skip));
    const QString png = tmp.path() + u"/render.png"_s;
    const LvglCapture::Render r = LvglCapture::render(tmp.path(), png, m_root);
    QVERIFY2(r.ok, qPrintable(r.log.right(2000)));
    const QImage image = QImage(png).convertToFormat(QImage::Format_Grayscale8);
    int drawn = 0;
    for (int y = 0; y < image.height(); ++y) {
        const uchar *line = image.constScanLine(y);
        for (int x = 0; x < image.width(); ++x) {
            QVERIFY2(line[x] == 0 || line[x] == 255, qPrintable(u"%1 at %2,%3"_s.arg(line[x]).arg(x).arg(y)));
            drawn += line[x] == 0;
        }
    }
    QVERIFY(drawn > 0);
}

// Faux italic is drawn, and not reported, with a font file; with the built-in
// Montserrat it stays reported (tst_psdexporter_lvgl_text). In "Faux Italic"
// the stem of the F leans as far as Photoshop's.
void tst_LvglGuardText::fauxItalicSlant()
{
    const QString psd = m_zoo + u"/text/faux_italic.psd"_s;
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const LvglCapture::Export e = LvglCapture::exportLvgl(psd, tmp.path());
    QVERIFY2(e.ok, qPrintable(e.error));
    bool reported = false;
    for (const auto &u : std::as_const(e.report))
        reported = reported || u.attribute == "faux italic"_L1;
    QCOMPARE(reported, e.fonts.isEmpty());
    if (e.fonts.isEmpty())
        QSKIP("the host has no file of the font: drawn upright with Montserrat");

    const QString skip = LvglCapture::skipReason(m_root);
    if (!skip.isEmpty())
        QSKIP(qPrintable(u"render part skipped: "_s + skip));
    const QString png = tmp.path() + u"/render.png"_s;
    const QString truth = tmp.path() + u"/truth.png"_s;
    const LvglCapture::Render r = LvglCapture::render(tmp.path(), png, m_root);
    QVERIFY2(r.ok, qPrintable(r.log.right(2000)));
    QVERIFY(LvglCapture::decodeImageData(psd).save(truth));
    // The left edge of the text (the F's stem) in its top and bottom rows
    const auto lean = [](const QString &file) {
        const QRect all = ink(file);
        return ink(file, all.top() + 1, all.top() + 1).left() - ink(file, all.bottom() - 1, all.bottom() - 1).left();
    };
    QVERIFY(lean(truth) >= 3);
    QVERIFY2(qAbs(lean(png) - lean(truth)) <= 1, qPrintable(u"%1, Photoshop %2"_s.arg(lean(png)).arg(lean(truth))));
}

// Slant, baseline shift and coverage table are one font around the font
// file's: a copy of text/small_caps.psd (spans) made faux italic, with and
// without a baseline shift of 6 pt (see baselineShiftSpans), draws the same
// glyphs 6 px apart
void tst_LvglGuardText::slantAndShiftInOneFont()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QFile in(m_zoo + u"/text/small_caps.psd"_s);
    QVERIFY(in.open(QIODevice::ReadOnly));
    QByteArray data = in.readAll();
    const qsizetype caps = data.indexOf("/FontCaps 1");
    QVERIFY(caps > 0);
    const QByteArray italic = "/FauxItalic false";
    const qsizetype at = data.lastIndexOf(italic, caps);
    QVERIFY(at > 0 && caps - at < 256);
    data.replace(at, italic.size(), "/FauxItalic true ");
    const auto write = [&](const QString &name) {
        QFile out(tmp.path() + u"/"_s + name);
        return out.open(QIODevice::WriteOnly) && out.write(data) == data.size();
    };
    QVERIFY(write(u"italic.psd"_s));
    const QByteArray shift = "/BaselineShift 0.0";
    const qsizetype shiftAt = data.lastIndexOf(shift, caps);
    QVERIFY(shiftAt > 0 && caps - shiftAt < 64);
    data[shiftAt + shift.size() - 3] = '6';
    QVERIFY(write(u"both.psd"_s));

    const QString italicDir = tmp.path() + u"/italic"_s;
    const QString bothDir = tmp.path() + u"/both"_s;
    const LvglCapture::Export i = LvglCapture::exportLvgl(tmp.path() + u"/italic.psd"_s, italicDir);
    const LvglCapture::Export b = LvglCapture::exportLvgl(tmp.path() + u"/both.psd"_s, bothDir);
    QVERIFY2(i.ok && b.ok, qPrintable(i.error + b.error));
    if (b.fonts.isEmpty())
        QSKIP("the host has no file of the font: drawn upright with Montserrat");
    for (const auto &u : std::as_const(b.report))
        QVERIFY2(u.attribute != "faux italic"_L1 && u.attribute != "baseline shift"_L1, qPrintable(u.attribute));
    // Every wrapper is around a font file's font and does all three
    static const QRegularExpression call(u"main_screen_shifted_font\\(&\\w+, (\\w+), (\\w+), (\\w+), (-?\\d+), (-?\\d+)\\);"_s);
    int wrappers = 0;
    int moved = 0; // for the strip beside the group
    for (auto it = call.globalMatch(source(bothDir)); it.hasNext(); ++wrappers) {
        const auto m = it.next();
        QVERIFY2(m.captured(1).startsWith(u"font_"_s), qPrintable(m.captured()));
        QCOMPARE(m.captured(2), u"main_screen_ink0"_s);
        QCOMPARE(m.captured(3), u"true"_s);
        QCOMPARE(m.captured(4), u"6"_s);
        moved += m.captured(5) != "0"_L1;
    }
    QCOMPARE(wrappers, 4); // full size and small capitals, each also in the strip
    QCOMPARE(moved, 2);

    const QString skip = LvglCapture::skipReason(m_root);
    if (!skip.isEmpty())
        QSKIP(qPrintable(u"render part skipped: "_s + skip));
    const QString italicPng = tmp.path() + u"/italic.png"_s;
    const QString bothPng = tmp.path() + u"/both.png"_s;
    const LvglCapture::Render ri = LvglCapture::render(italicDir, italicPng, m_root);
    QVERIFY2(ri.ok, qPrintable(ri.log.right(2000)));
    const LvglCapture::Render rb = LvglCapture::render(bothDir, bothPng, m_root);
    QVERIFY2(rb.ok, qPrintable(rb.log.right(2000)));
    const QImage italicImage(italicPng);
    const QImage bothImage(bothPng);
    const QRect box = ink(italicPng);
    QVERIFY(!box.isEmpty());
    QCOMPARE(ink(bothPng), box.translated(0, -6));
    QCOMPARE(bothImage.copy(box.translated(0, -6)), italicImage.copy(box));
}

// The slant reaches beyond the advances of the first and the last glyph, to the
// left below the base line and to the right above it. Neither side is cut off
// where the text ends at its object's edge: a copy of a Photoshop file made
// faux italic, with a text that starts below the base line and ends in an H,
// draws the same pixels aligned to the left, to the right and in the center,
// where there is room on both sides.
void tst_LvglGuardText::slantNotClipped_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("start");
    QTest::addColumn<bool>("spans"); // Small Caps
    QTest::addColumn<bool>("underline");
    QTest::newRow("label") << u"text/faux_italic.psd"_s << u"j"_s << false << false;
    QTest::newRow("label, underlined") << u"text/faux_italic.psd"_s << u"j"_s << false << true;
    QTest::newRow("spans") << u"text/faux_italic.psd"_s << u"_"_s << true << false;
    QTest::newRow("spans, underlined") << u"text/faux_italic.psd"_s << u"_"_s << true << true;
    QTest::newRow("paragraph label") << u"text/align_justify.psd"_s << u"j"_s << false << false;
    QTest::newRow("paragraph spans") << u"text/align_justify.psd"_s << u"_"_s << true << false;
}

void tst_LvglGuardText::slantNotClipped()
{
    QFETCH(QString, file);
    QFETCH(QString, start);
    QFETCH(bool, spans);
    QFETCH(bool, underline);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QFile in(m_zoo + u"/"_s + file);
    QVERIFY(in.open(QIODevice::ReadOnly));
    QByteArray data = in.readAll();
    // The text, at its length: UTF-16BE between "(FE FF" and the paragraph end
    const QByteArray head = "/Text (\xfe\xff";
    const qsizetype textAt = data.indexOf(head) + head.size();
    QVERIFY(textAt > head.size());
    const qsizetype textEnd = data.indexOf(QByteArray("\0\r)", 3), textAt);
    const QString text = (start + u"aux ItaH"_s).leftJustified((textEnd - textAt) / 2);
    QCOMPARE(text.size() * 2, textEnd - textAt);
    for (qsizetype i = 0; i < text.size(); ++i) {
        data[textAt + 2 * i] = '\0';
        data[textAt + 2 * i + 1] = text.at(i).toLatin1();
    }
    // The first value of a key after the text is that of its first run
    const auto set = [&](const QByteArray &key, const QByteArray &value) {
        const qsizetype at = data.indexOf('/' + key + ' ', textEnd) + key.size() + 2;
        const qsizetype end = data.indexOf('\n', at);
        if (at < textEnd || end - at < value.size())
            return false;
        data.replace(at, end - at, value.leftJustified(end - at));
        return true;
    };
    QVERIFY(set("FauxItalic", data.mid(data.indexOf("/FauxItalic ", textEnd) + 12, 4) == "true" ? "true" : "true "));
    if (spans)
        QVERIFY(set("FontCaps", "1"));
    if (underline)
        QVERIFY(set("Underline", "true "));

    const QString skip = LvglCapture::skipReason(m_root);
    QHash<QByteArray, QImage> drawn;
    for (const QByteArray justification : { "2", "0", "1" }) { // center, left, right
        QVERIFY(set("Justification", justification));
        const QString name = tmp.path() + u"/"_s + QString::fromLatin1(justification);
        QFile out(name + u".psd"_s);
        QVERIFY(out.open(QIODevice::WriteOnly) && out.write(data) == data.size());
        out.close();
        const LvglCapture::Export e = LvglCapture::exportLvgl(name + u".psd"_s, name);
        QVERIFY2(e.ok, qPrintable(e.error));
        if (e.fonts.isEmpty())
            QSKIP("the host has no file of the font: drawn upright with Montserrat");
        QCOMPARE(source(name).contains(u"lv_spangroup_create("_s), spans);
        for (const auto &u : std::as_const(e.report))
            QVERIFY2(u.attribute != "faux italic"_L1, qPrintable(u.attribute));
        if (!skip.isEmpty())
            continue;
        const QString png = name + u".png"_s;
        const LvglCapture::Render r = LvglCapture::render(name, png, m_root);
        QVERIFY2(r.ok, qPrintable(r.log.right(2000)));
        // Every pixel that is not the white background
        const QImage image = QImage(png).convertToFormat(QImage::Format_Grayscale8);
        QRect box;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (image.constScanLine(y)[x] != 255)
                    box |= QRect(x, y, 1, 1);
            }
        }
        QVERIFY(!box.isEmpty() && box.left() > 0 && box.right() < image.width() - 1);
        drawn.insert(justification, image.copy(box));
    }
    if (!skip.isEmpty())
        QSKIP(qPrintable(u"render part skipped: "_s + skip));
    QCOMPARE(drawn.value("0"), drawn.value("2"));
    QCOMPARE(drawn.value("1"), drawn.value("2"));
}

// Right-aligned vertical text, which is drawn as a horizontal line longer than
// the layer's box is wide, stays on one line when it is slanted: text/vertical
// made faux italic draws one line, as high as the left-aligned one
void tst_LvglGuardText::slantNotBroken()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QFile in(m_zoo + u"/text/vertical.psd"_s);
    QVERIFY(in.open(QIODevice::ReadOnly));
    QByteArray data = in.readAll();
    const qsizetype italic = data.indexOf("/FauxItalic false");
    const qsizetype justification = data.indexOf("/Justification 0");
    QVERIFY(italic > 0 && justification > 0);
    data.replace(italic, 17, "/FauxItalic true ");
    const QString skip = LvglCapture::skipReason(m_root);
    QSize drawn[2];
    for (int right = 0; right < 2; ++right) {
        data[justification + 15] = char('0' + right);
        const QString name = tmp.path() + u"/%1"_s.arg(right);
        QFile out(name + u".psd"_s);
        QVERIFY(out.open(QIODevice::WriteOnly) && out.write(data) == data.size());
        out.close();
        const LvglCapture::Export e = LvglCapture::exportLvgl(name + u".psd"_s, name);
        QVERIFY2(e.ok, qPrintable(e.error));
        if (e.fonts.isEmpty())
            QSKIP("the host has no file of the font: drawn upright with Montserrat");
        if (!skip.isEmpty())
            continue;
        const LvglCapture::Render r = LvglCapture::render(name, name + u".png"_s, m_root);
        QVERIFY2(r.ok, qPrintable(r.log.right(2000)));
        drawn[right] = ink(name + u".png"_s).size();
    }
    if (!skip.isEmpty())
        QSKIP(qPrintable(u"render part skipped: "_s + skip));
    QVERIFY(!drawn[0].isEmpty());
    QCOMPARE(drawn[1], drawn[0]);
}

// Without its font file the generated code falls back to the built-in
// Montserrat at run time: the wrapper then leaves the glyphs upright
void tst_LvglGuardText::missingFontFile()
{
    const QString skip = LvglCapture::skipReason(m_root);
    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const LvglCapture::Export e = LvglCapture::exportLvgl(m_zoo + u"/text/faux_italic.psd"_s, tmp.path());
    QVERIFY2(e.ok, qPrintable(e.error));
    if (e.fonts.isEmpty())
        QSKIP("the host has no file of the font");
    QVERIFY(QDir(tmp.path() + u"/fonts"_s).removeRecursively());
    const QString png = tmp.path() + u"/render.png"_s;
    const LvglCapture::Render r = LvglCapture::render(tmp.path(), png, m_root);
    QVERIFY2(r.ok, qPrintable(r.log.right(2000)));
    const QRect all = ink(png);
    QVERIFY(!all.isEmpty());
    // The F's stem
    QCOMPARE(ink(png, all.top() + 1, all.top() + 1).left(), ink(png, all.bottom() - 1, all.bottom() - 1).left());
}

// List items are drawn at Photoshop's indent (widest marker of the list plus
// the list gap) beside their markers (listMarkers): a plain lv_obj with one
// label per run of paragraphs at one indent, the nested items further right
// than the top-level ones.
void tst_LvglGuardText::listIndent()
{
    const QString nested = m_zoo + u"/text/list_numbered_nested_alpha.psd"_s;
    const QString flat = m_zoo + u"/text/list_numbered.psd"_s;
    if (!QFileInfo::exists(nested) || !QFileInfo::exists(flat))
        QSKIP("file is not in this psd-zoo checkout");
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const auto code = [](const QString &dir) {
        QFile c(dir + u"/main_screen.c"_s);
        return c.open(QIODevice::ReadOnly) ? QString::fromUtf8(c.readAll()) : QString();
    };
    static const QRegularExpression pos(uR"re(lv_obj_set_pos\((obj_\d+), (-?\d+), (-?\d+)\);)re"_s);
    const auto positions = [](const QString &c) {
        QHash<QString, QPoint> p;
        auto it = pos.globalMatch(c);
        while (it.hasNext()) {
            const auto m = it.next();
            p.insert(m.captured(1), QPoint(m.captured(2).toInt(), m.captured(3).toInt()));
        }
        return p;
    };
    const auto labelOf = [](const QString &c, const QString &text) {
        static const QRegularExpression set(uR"re(lv_label_set_text\((obj_\d+), "([^"]*)"\);)re"_s);
        auto it = set.globalMatch(c);
        while (it.hasNext()) {
            const auto m = it.next();
            if (m.captured(2) == text)
                return m.captured(1);
        }
        return QString();
    };

    // One level: the container starts at the text origin (x 45)
    {
        const LvglCapture::Export e = LvglCapture::exportLvgl(flat, tmp.path() + u"/flat"_s);
        QVERIFY2(e.ok, qPrintable(e.error));
        const QString c = code(tmp.path() + u"/flat"_s);
        const QString label = labelOf(c, u"Apples\\nPears\\nPlums"_s);
        QVERIFY2(!label.isEmpty(), qPrintable(c));
        QCOMPARE(positions(c).value(u"obj_1"_s).x(), 45);
        QVERIFY(c.contains(u"%1 = lv_label_create(obj_1)"_s.arg(label)));
        QVERIFY2(positions(c).value(label).x() > 18, qPrintable(c));
        // As the text itself, the container takes no clicks
        QVERIFY2(c.contains(u"lv_obj_remove_flag(obj_1, LV_OBJ_FLAG_CLICKABLE);"_s), qPrintable(c));
        bool marker = false;
        for (const auto &u : std::as_const(e.report))
            marker = marker || u.attribute == "list marker"_L1;
        QVERIFY(!marker);
    }
    // Nested: a container with one label per indent, nested items further right
    {
        const LvglCapture::Export e = LvglCapture::exportLvgl(nested, tmp.path() + u"/nested"_s);
        QVERIFY2(e.ok, qPrintable(e.error));
        const QString c = code(tmp.path() + u"/nested"_s);
        const auto p = positions(c);
        const QString plan = labelOf(c, u"Plan"_s);
        const QString draft = labelOf(c, u"Draft\\nReview"_s);
        const QString build = labelOf(c, u"Build\\nShip"_s);
        QVERIFY2(!plan.isEmpty() && !draft.isEmpty() && !build.isEmpty(), qPrintable(c));
        QVERIFY(c.contains(u"lv_label_create(obj_1)"_s));
        QVERIFY2(c.contains(u"lv_obj_remove_flag(obj_1, LV_OBJ_FLAG_CLICKABLE);"_s), qPrintable(c));
        QCOMPARE(p.value(build).x(), p.value(plan).x());
        QVERIFY2(p.value(draft).x() > p.value(plan).x(), qPrintable(c));
        // Lines 1, 2 and 4 of the text: Photoshop's auto leading of 20 px
        // (24 px) apart
        QCOMPARE(p.value(draft).y() - p.value(plan).y(), 24);
        QCOMPARE(p.value(build).y() - p.value(plan).y(), 72);
        QCOMPARE(c.count(u"lv_obj_set_style_opa("_s), 0);
        bool marker = false;
        for (const auto &u : std::as_const(e.report))
            marker = marker || u.attribute == "list marker"_L1;
        QVERIFY(!marker);
    }
}

// The markers of list items are native objects beside the text: an lv_label for
// numbers and letters, a plain lv_obj for bullets (round, square or a ring). In
// wrapped and centered text LVGL places them at run time, at the character
// their item starts with. A marker that cannot be drawn is reported.
void tst_LvglGuardText::listMarkers_data()
{
    QTest::addColumn<QString>("file");
    // Changes the runs before the export
    QTest::addColumn<QString>("change");
    QTest::addColumn<QStringList>("labels");  // texts of the marker labels
    QTest::addColumn<QStringList>("bullets"); // dot, square or ring
    QTest::addColumn<QList<int>>("placed");   // characters, for run time placement
    QTest::addColumn<bool>("reported");

    const QStringList none;
    const QList<int> fixed;
    const auto row = [](const char *name, const char *file) -> QTestData & {
        return QTest::newRow(name) << u"text/%1.psd"_s.arg(QLatin1StringView(file));
    };
    row("decimal", "list_numbered") << QString() << QStringList { u"1."_s, u"2."_s, u"3."_s } << none << fixed << false;
    row("upper roman", "list_roman_upper") << QString() << QStringList { u"I."_s, u"II."_s, u"III."_s }
                                           << none << fixed << false;
    row("dots", "list_bullet_colored") << QString() << none << QStringList(3, u"dot"_s) << fixed << false;
    row("tiers", "list_bullet_three_tiers") << QString() << none
        << QStringList { u"dot"_s, u"square"_s, u"ring"_s, u"ring"_s, u"square"_s } << fixed << false;
    // "One", "Two", "Three"
    row("centered", "list_bullet_centered") << QString() << none << QStringList(3, u"dot"_s) << QList<int> { 0, 4, 8 } << false;
    row("paragraph box", "list_bullet_paragraph_box") << QString() << none << QStringList(3, u"dot"_s)
        << QList<int> { 0, 52, 97 } << false;
    row("mixed", "list_mixed_with_plain") << QString() << QStringList { u"1."_s, u"2."_s, u"3."_s } << none << fixed << false;
    // Not drawn
    row("right-aligned", "list_bullet") << u"right"_s << none << none << fixed << true;
    row("centered spans", "list_bullet_colored") << u"center"_s << none << none << fixed << true;
    row("unknown bullet", "list_bullet") << u"glyph"_s << none << none << fixed << true;
    // The other markers are
    row("item without text", "list_bullet_colored") << u"empty"_s << none << QStringList(2, u"dot"_s) << fixed << true;
}

void tst_LvglGuardText::listMarkers()
{
    QFETCH(QString, file);
    QFETCH(QString, change);
    QFETCH(QStringList, labels);
    QFETCH(QStringList, bullets);
    QFETCH(QList<int>, placed);
    QFETCH(bool, reported);
    if (!QFileInfo::exists(m_zoo + u"/"_s + file))
        QSKIP("file is not in this psd-zoo checkout");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + u"/"_s + file);
    QPsdTextLayerItem *text = nullptr;
    for (int i = 0; i < model.rowCount({}) && !text; ++i)
        text = const_cast<QPsdTextLayerItem *>(dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(model.index(i, 0, {}))));
    QVERIFY(text);
    auto runs = text->runs();
    for (auto &run : runs) {
        if (change == "right"_L1 || change == "center"_L1) {
            run.alignment = (run.alignment & ~Qt::AlignHorizontal_Mask)
                | (change == "right"_L1 ? Qt::AlignRight : Qt::AlignHCenter);
        } else if (change == "glyph"_L1 && !run.listMarker.isEmpty()) {
            run.listMarker = QChar(0xE000); // private use
        }
    }
    if (change == "empty"_L1) {
        QCOMPARE(runs.size(), 3);
        runs[1].text = u"\n"_s;
    }
    if (!change.isEmpty())
        text->setRuns(runs);

    auto *exporter = QPsdExporterPlugin::plugin("LVGL");
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, tmp.path(), config));
    QFile f(tmp.filePath(u"main_screen.c"_s));
    QVERIFY(f.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString code = QString::fromUtf8(f.readAll());

    QStringList drawnLabels;
    QStringList drawnBullets;
    QList<int> drawnPlaced;
    const QStringList markers = code.split(u"/* list marker */"_s).mid(1);
    for (const QString &rest : markers) {
        const QString marker = rest.left(rest.indexOf(u'}'));
        static const QRegularExpression label(uR"re(lv_label_set_text\(\w+, "([^"]*)"\))re"_s);
        static const QRegularExpression place(uR"re(_place_marker\(\w+, (\d+)\))re"_s);
        if (const auto m = label.match(marker); m.hasMatch())
            drawnLabels << m.captured(1);
        else if (marker.contains(u"style_border_color("_s))
            drawnBullets << u"ring"_s;
        else if (marker.contains(u"LV_RADIUS_CIRCLE"_s))
            drawnBullets << u"dot"_s;
        else
            drawnBullets << u"square"_s;
        if (const auto m = place.match(marker); m.hasMatch())
            drawnPlaced << m.captured(1).toInt();
    }
    QCOMPARE(drawnLabels, labels);
    QCOMPARE(drawnBullets, bullets);
    QCOMPARE(drawnPlaced, placed);
    // Every lv_obj takes clicks by default; the list's container and its
    // bullets leave them to what lies beneath
    static const QRegularExpression object(uR"re((\w+) = lv_obj_create\(\w+\);)re"_s);
    for (auto it = object.globalMatch(code); it.hasNext();) {
        const QString name = it.next().captured(1);
        if (name.startsWith(u"obj_"_s))
            QVERIFY2(code.contains(u"lv_obj_remove_flag(%1, LV_OBJ_FLAG_CLICKABLE);"_s.arg(name)), qPrintable(name));
    }
    bool omitted = false;
    for (const auto &u : exporter->unsupportedAttributes())
        omitted = omitted || (u.layerName == text->name() && u.attribute == "list marker"_L1);
    QCOMPARE(omitted, reported);
}

// All Caps with the font's own file: the capital spacing (OpenType cpsp)
// Photoshop applies is the label's letter space. With the built-in
// Montserrat there is none.
void tst_LvglGuardText::allCapsSpacing()
{
    const QString psd = m_zoo + u"/text/all_caps.psd"_s;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const LvglCapture::Export e = LvglCapture::exportLvgl(psd, tmp.path() + u"/export"_s);
    QVERIFY2(e.ok, qPrintable(e.error));
    QFile c(tmp.path() + u"/export/main_screen.c"_s);
    QVERIFY(c.open(QIODevice::ReadOnly));
    const QString code = QString::fromUtf8(c.readAll());
    QVERIFY(code.contains(u"lv_label_set_text(obj_1, \"ALL CAPS\");"_s));
    if (!e.fonts.contains(u"fonts/Roboto-Regular.ttf"_s)) {
        QVERIFY2(!code.contains(u"lv_obj_set_style_text_letter_space("_s), qPrintable(code));
        QSKIP("the export has no Roboto-Regular.ttf: drawn with Montserrat");
    }
    // Roboto's cpsp: about 1.1 px per character at 36 px
    QVERIFY2(code.contains(u"lv_obj_set_style_text_letter_space(obj_1, 1, 0);"_s), qPrintable(code));
}

// The drop shadow of a text is drawn as copies of its object in the shadow's
// color behind it: one without a size, 3x3 for a size, which stays reported
void tst_LvglGuardText::dropShadow_data()
{
    QTest::addColumn<QString>("file");
    // Changes to a black Multiply shadow at 60%, 120 degrees, distance 10
    // and size 0
    QTest::addColumn<QVariantMap>("shadow");
    // Changes to the layer: opacity, fillOpacity, blend, and to its export
    // hint: id, interactive
    QTest::addColumn<QVariantMap>("layer");
    QTest::addColumn<int>("copies");
    // The attributes with "shadow" in them reported for the layer
    QTest::addColumn<QStringList>("reported");

    const QString file = u"text/single_text_layer.psd"_s;
    const QVariantMap none;
    const QStringList whole { u"drop shadow effect"_s };
    QTest::newRow("no size") << file << none << none << 1 << QStringList();
    QTest::newRow("size") << file << QVariantMap { { u"size"_s, 5.0 } } << none << 9 << whole;
    QTest::newRow("noise") << file << QVariantMap { { u"noise"_s, 0.2 } } << none << 1
                           << QStringList { u"drop shadow effect noise"_s };
    QTest::newRow("normal red") << file << QVariantMap { { u"mode"_s, u"Nrml"_s }, { u"color"_s, u"#ff0000"_s } } << none
                                << 1 << QStringList();
    // Multiply in a color is not Normal
    QTest::newRow("multiply red") << file << QVariantMap { { u"color"_s, u"#ff0000"_s } } << none << 0 << whole;
    QTest::newRow("spans") << u"text/mixed_styles.psd"_s << none << none << 1 << QStringList();
    // One container with several labels
    QTest::newRow("nested list") << u"text/list_nested.psd"_s << none << none << 1 << QStringList();
    // The bullets cast it too
    QTest::newRow("bullet list") << u"text/list_bullet.psd"_s
                                 << QVariantMap { { u"mode"_s, u"Nrml"_s }, { u"color"_s, u"#ff0000"_s } } << none
                                 << 1 << QStringList();
    // Not drawn: transformed and vertical text
    QTest::newRow("rotated") << u"text/rotated.psd"_s << none << none << 0 << whole;
    QTest::newRow("vertical") << u"text/vertical.psd"_s << none << none << 0 << whole;
    // The layer opacity fades the text and its shadow as a whole
    QTest::newRow("opacity") << file << none << QVariantMap { { u"opacity"_s, 0.5 } } << 1 << QStringList();
    // The shadow would show through the faded glyphs
    QTest::newRow("fill opacity") << file << none << QVariantMap { { u"fillOpacity"_s, 0.5 } } << 0 << whole;
    QTest::newRow("multiply layer") << file << none << QVariantMap { { u"blend"_s, u"mul "_s } } << 0 << whole;
    QTest::newRow("id") << file << none << QVariantMap { { u"id"_s, u"probe"_s } } << 1 << QStringList();
    // The touch area is the text's box and would clip the shadow
    QTest::newRow("interactive") << file << none
                                 << QVariantMap { { u"id"_s, u"probe"_s }, { u"interactive"_s, true } } << 0 << whole;
}

void tst_LvglGuardText::dropShadow()
{
    QFETCH(QString, file);
    QFETCH(QVariantMap, shadow);
    QFETCH(QVariantMap, layer);
    QFETCH(int, copies);
    QFETCH(QStringList, reported);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + u"/"_s + file);
    QPersistentModelIndex index;
    for (int row = 0; row < model.rowCount({}) && !index.isValid(); ++row) {
        const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(model.index(row, 0, {})));
        if (text && !text->runs().isEmpty())
            index = model.index(row, 0, {});
    }
    QVERIFY(index.isValid());
    auto *item = const_cast<QPsdAbstractLayerItem *>(model.layerItem(index));
    QCborMap map { { u"mode"_s, u"Mltp"_s }, { u"color"_s, u"#000000"_s }, { u"opacity"_s, 0.6 },
                   { u"angle"_s, 120.0 }, { u"useGlobalLight"_s, false }, { u"distance"_s, 10.0 },
                   { u"size"_s, 0.0 }, { u"spread"_s, 0.0 }, { u"noise"_s, 0.0 } };
    for (auto it = shadow.constBegin(); it != shadow.constEnd(); ++it)
        map.insert(it.key(), QCborValue::fromVariant(it.value()));
    item->setDropShadow(map);
    if (layer.contains(u"opacity"_s))
        item->setOpacity(layer.value(u"opacity"_s).toDouble());
    if (layer.contains(u"fillOpacity"_s))
        item->setFillOpacity(layer.value(u"fillOpacity"_s).toDouble());
    if (layer.contains(u"blend"_s)) {
        QPsdLayerRecord record = item->record();
        record.setBlendMode(QPsdBlend::from(layer.value(u"blend"_s).toString().toLatin1()));
        item->setRecord(record);
    }
    if (layer.contains(u"id"_s)) {
        auto hint = model.layerHint(index);
        hint.id = layer.value(u"id"_s).toString();
        hint.interactive = layer.value(u"interactive"_s).toBool();
        hint.properties.insert(u"visible"_s);
        model.setLayerHint(index, hint);
    }

    auto *exporter = QPsdExporterPlugin::plugin("LVGL");
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, tmp.path(), config));
    QFile f(tmp.filePath(u"main_screen.c"_s));
    QVERIFY(f.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString code = QString::fromUtf8(f.readAll());

    QStringList attributes;
    for (const auto &u : exporter->unsupportedAttributes()) {
        if (u.layerName == item->name() && u.attribute.contains("shadow"_L1))
            attributes << u.attribute;
    }
    QCOMPARE(attributes, reported);

    // The objects behind the text and the text itself, siblings in this order
    static const QRegularExpression shadowObject(
        uR"(/\* drop shadow of the text \*/\n\s*lv_obj_t \* (obj_\d+) = (\w+)\((\w+)\);)"_s);
    QStringList behind;
    QString type, parent;
    auto it = shadowObject.globalMatch(code);
    while (it.hasNext()) {
        const auto m = it.next();
        behind << m.captured(1);
        type = m.captured(2);
        parent = m.captured(3);
    }
    QCOMPARE(behind.size(), copies);
    if (copies == 0)
        return;
    const QRegularExpression sibling(uR"(lv_obj_t \* (obj_\d+) = %1\(%2\);)"_s.arg(type, parent));
    QString text;
    for (auto s = sibling.globalMatch(code); s.hasNext();)
        text = s.next().captured(1);
    QVERIFY2(!text.isEmpty() && !behind.contains(text), qPrintable(code));

    const auto pos = [&](const QString &var) {
        const auto m = QRegularExpression(u"lv_obj_set_pos\\(%1, (-?\\d+), (-?\\d+)\\);"_s.arg(var)).match(code);
        return QPointF(m.captured(1).toInt(), m.captured(2).toInt());
    };
    // Their middle lies 10 px from the text, away from the light at 120 degrees
    QPointF middle;
    for (const QString &var : std::as_const(behind))
        middle += pos(var) / copies;
    QCOMPARE(middle - pos(text), QPointF(5, 9));

    // The shadow's color and nothing else, at its opacity where all overlap
    const QString copy = code.mid(code.indexOf(u"lv_obj_t * %1 = "_s.arg(behind.last())),
                                  code.indexOf(u"lv_obj_t * %1 = "_s.arg(text))
                                      - code.indexOf(u"lv_obj_t * %1 = "_s.arg(behind.last())));
    static const QRegularExpression color(u"(?:text|bg|border)_color\\(\\w+, lv_color_hex\\((\\w+)\\)"_s);
    int colors = 0;
    for (auto c = color.globalMatch(copy); c.hasNext(); ++colors)
        QCOMPARE(c.next().captured(1), u"0x"_s + QColor(map.value(u"color"_s).toString()).name().mid(1));
    QVERIFY(colors > 0);
    static const QRegularExpression opa(u"text_opa\\(\\w+, (\\d+)"_s);
    qreal clear = 1;
    if (copies == 1) {
        QCOMPARE(opa.match(copy).captured(1).toInt(), 153);
    } else {
        for (auto o = opa.globalMatch(code); o.hasNext();)
            clear *= 1 - o.next().captured(1).toInt() / 255.0;
        QVERIFY2(qAbs(1 - clear - 0.6) < 0.02, qPrintable(QString::number(1 - clear)));
    }

    // The text gamma is for the text's own colors: the copies are drawn with
    // the same font without it
    if (code.contains(u"text gamma"_s)) {
        const auto fontOf = [&](const QString &object) {
            static const QRegularExpression font(u"set(?:_style)?_text_font\\(\\w+, (shifted_\\w+|font_\\w+)"_s);
            QStringList fonts;
            for (auto it = font.globalMatch(object); it.hasNext();)
                fonts << it.next().captured(1);
            return fonts;
        };
        const QStringList copyFonts = fontOf(copy);
        QVERIFY(!copyFonts.isEmpty());
        QVERIFY2(copyFonts.filter(u"_ink"_s).isEmpty(), qPrintable(copyFonts.join(u", "_s)));
        QVERIFY(!fontOf(code.mid(code.indexOf(u"lv_obj_t * %1 = "_s.arg(text)))).filter(u"_ink"_s).isEmpty());
    }

    // The layer opacity and the id are the container's
    QCOMPARE(code.contains(u"lv_obj_set_style_opa_layered(%1, 128, 0);"_s.arg(parent)), layer.contains(u"opacity"_s));
    QVERIFY2(!code.contains(u"lv_obj_set_style_opa("_s), qPrintable(code));
    QCOMPARE(code.contains(u"s_probe = %1;"_s.arg(parent)), layer.contains(u"id"_s));
}

QTEST_MAIN(tst_LvglGuardText)
#include "tst_psdexporter_lvgl_guard_text.moc"
