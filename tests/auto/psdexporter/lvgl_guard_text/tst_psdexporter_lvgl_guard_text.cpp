// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include "lvglcapture.h"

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
    void listIndent();
    void allCapsSpacing();
    void dropShadow_data();
    void dropShadow();

private:
    static void collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                        int *textLayers, int *imageLayers);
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
// reported (the list marker) or
// where LVGL's whole-pixel advances wrap a paragraph elsewhere, the sharper
// glyphs overlap the composite less than the wider, blurrier Montserrat did,
// and floor is below builtinFloor.
static const Row rows[] = {
    {"text/align_center.psd", 92.6, 90.2}, // 93.11, 90.73
    {"text/align_justify.psd", 97.8, 96.9}, // 98.35, 97.46
    {"text/align_left.psd", 90.7, 88.3}, // 91.22, 88.82
    {"text/align_right.psd", 89.5, 90.0}, // 90.08, 90.58
    {"text/all_caps.psd", 92.0, 83.2}, // 92.54, 83.77 (80.48, 83.77 before the capital spacing was drawn)
    {"text/anti_alias_crisp.psd", 94.7, 78.6}, // 95.21, 79.11
    {"text/anti_alias_none.psd", 99.4, 83.7}, // 99.91, 84.25
    {"text/anti_alias_sharp.psd", 92.5, 79.8}, // 93.06, 80.39
    {"text/anti_alias_smooth.psd", 97.9, 81.5}, // 98.46, 82.03
    {"text/anti_alias_strong.psd", 96.8, 80.2}, // 97.33, 80.70
    {"text/baseline_shift.psd", 96.4, 76.6}, // 96.97, 77.13 (79.64, 72.59 before the shift was drawn)
    {"text/bold.psd", 96.6, 69.9}, // 97.15, 70.49 (86.55, 70.92 before the faux bold letter space)
    {"text/drop_shadow.psd", 99.4, 98.6}, // 99.97, 99.11
    {"text/emoji.psd", 39.5, 39.8}, // 40.03, 40.34 (Montserrat 40.44 before the spaces between the runs were kept)
    {"text/faux_bold.psd", 95.5, 79.1}, // 96.06, 79.67 (81.20, 78.34 before the faux bold letter space)
    {"text/faux_italic.psd", 88.3, 86.4}, // 88.80, 86.90
    {"text/horizontal_scale.psd", 95.9, 74.6}, // 96.48, 75.11
    {"text/hyphenation.psd", 97.4, 97.0}, // 97.90, 97.51
    {"text/indent_lr.psd", 97.6, 97.5}, // 98.17, 98.09
    {"text/italic.psd", 89.4, 80.8}, // 89.99, 81.31
    {"text/justify_all.psd", 98.1, 97.1}, // 98.60, 97.64
    {"text/large_font.psd", 97.7, 56.1}, // 98.24, 56.64
    {"text/leading.psd", 94.3, 91.9}, // 94.81, 92.45
    {"text/list_alpha_lower.psd", 92.8, 93.0}, // 93.32, 93.59 (90.87, 91.47 before the list indent was drawn; Montserrat 89.64 before the list lines were kept apart)
    {"text/list_alpha_upper.psd", 92.6, 92.9}, // 93.13, 93.44 (92.14, 92.17 before the list indent was drawn; Montserrat 89.50 before the list lines were kept apart)
    {"text/list_bullet.psd", 93.5, 92.6}, // 94.00, 93.15 (92.03, 91.81 before the list indent was drawn; Montserrat 89.54 before the list lines were kept apart)
    {"text/list_bullet_bold_font.psd", 95.3, 88.0}, // 95.88, 88.58 (79.15, 84.15 before the list indent was drawn; Montserrat 79.75 before the list lines were kept apart)
    {"text/list_bullet_centered.psd", 89.3, 89.8}, // 89.80, 90.39 (Montserrat 89.10 before the list lines were kept apart)
    {"text/list_bullet_colored.psd", 97.6, 91.1}, // 98.16, 91.67 (89.89, 91.54 before the list indent was drawn)
    {"text/list_bullet_paragraph_box.psd", 97.3, 94.7}, // 97.82, 95.24 (97.73, 95.69 before the list indent was drawn; Montserrat 95.72 before the list lines were kept apart)
    {"text/list_bullet_three_tiers.psd", 94.3, 94.7}, // 94.82, 95.24 (91.46, 93.89 before the list indent was drawn; Montserrat 93.83 before the list lines were kept apart)
    {"text/list_bullet_with_effect.psd", 97.0, 85.1}, // 97.57, 85.64 (87.97, 82.62 before the drop shadow was drawn; 79.28, 79.02 before the list indent was drawn; Montserrat 74.92 before the list lines were kept apart)
    {"text/list_mixed_with_plain.psd", 96.4, 95.9}, // 96.93, 96.41 (93.53, 94.55 before the list indent was drawn; Montserrat 94.90 before the list lines were kept apart)
    {"text/list_nested.psd", 96.0, 94.1}, // 96.55, 94.69 (92.45, 94.40 before the list indent was drawn; Montserrat 93.58 before the list lines were kept apart)
    {"text/list_numbered.psd", 92.3, 92.7}, // 92.84, 93.24 (90.29, 90.83 before the list indent was drawn; Montserrat 89.58 before the list lines were kept apart)
    {"text/list_numbered_long.psd", 95.1, 95.6}, // 95.67, 96.18 (92.72, 92.33 before the list indent was drawn; Montserrat 92.42 before the list lines were kept apart)
    {"text/list_numbered_mixed_fonts.psd", 94.3, 89.9}, // 94.80, 90.46 (86.08, 88.05 before the list indent was drawn; Montserrat 85.01 before the list lines were kept apart)
    {"text/list_numbered_nested_alpha.psd", 95.3, 94.9}, // 95.83, 95.49 (91.76, 93.96 before the list indent was drawn; Montserrat 94.42 before the list lines were kept apart)
    {"text/list_numbered_paragraph_box.psd", 96.4, 93.8}, // 96.97, 94.35 (96.28, 95.10 before the list indent was drawn; Montserrat 94.88 before the list lines were kept apart)
    {"text/list_numbered_zero_prefix.psd", 94.7, 93.3}, // 95.23, 93.81 (91.76, 92.67 before the list indent was drawn; Montserrat 90.93 before the list lines were kept apart)
    {"text/list_roman_lower.psd", 91.9, 92.4}, // 92.44, 92.93 (91.12, 91.45 before the list indent was drawn; Montserrat 89.88 before the list lines were kept apart)
    {"text/list_roman_upper.psd", 89.9, 91.0}, // 90.49, 91.56 (90.31, 91.46 before the list indent was drawn; Montserrat 88.87 before the list lines were kept apart)
    {"text/list_two_layers.psd", 94.0, 92.8}, // 94.57, 93.39 (92.13, 92.20 before the list indent was drawn; Montserrat 91.18 before the list lines were kept apart)
    {"text/long_content.psd", 97.9, 98.1}, // 98.43, 98.68
    {"text/mixed_fonts.psd", 93.3, 89.1}, // 93.83, 89.69
    {"text/mixed_styles.psd", 93.3, 91.5}, // 93.82, 92.02
    {"text/multiline.psd", 94.8, 91.8}, // 95.34, 92.32
    {"text/multiple_text_layers.psd", 95.5, 91.9}, // 96.07, 92.49
    {"text/nobreak.psd", 99.5, 99.5}, // 100.00, 100.00
    {"text/on_shape.psd", 99.5, 99.1}, // 100.00, 99.61
    {"text/paragraph_box.psd", 97.2, 97.3}, // 97.79, 97.81
    {"text/paragraph_indent.psd", 96.6, 97.5}, // 97.17, 98.09
    {"text/paragraph_spacing.psd", 96.8, 97.6}, // 97.38, 98.13
    {"text/positioned.psd", 94.9, 91.7}, // 95.48, 92.29
    {"text/rasterized.psd", 99.5, 99.5}, // 100.00, 100.00
    {"text/rotated.psd", 98.0, 85.3}, // 98.59, 85.84
    {"text/single_text_layer.psd", 96.5, 92.9}, // 97.09, 93.47
    {"text/small_caps.psd", 82.9, 81.2}, // 83.44, 81.71 (79.04, 80.42 before the small caps were drawn)
    {"text/small_font.psd", 96.6, 97.9}, // 97.18, 98.41
    {"text/strikethrough.psd", 97.1, 85.8}, // 97.69, 86.35
    {"text/tracking.psd", 97.2, 76.3}, // 97.79, 76.81
    {"text/underline.psd", 95.6, 78.2}, // 96.10, 78.75
    {"text/vertical.psd", 89.3, 88.5}, // 89.89, 89.02
    {"text/vertical_scale.psd", 98.4, 77.5}, // 98.93, 78.08
    {"text/white_on_black.psd", 99.3, 98.1}, // 99.89, 98.68
    {"text/with_color.psd", 99.5, 98.9}, // 100.00, 99.42
    {"text/with_effect.psd", 99.4, 82.3}, // 99.92, 82.82 (79.52, 68.70 before the drop shadow was drawn)
};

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
        QCOMPARE(header.contains(u"LV_USE_TINY_TTF 1"_s), !e.fonts.isEmpty());
        QCOMPARE(code.contains(u"#if LV_USE_TINY_TTF && LV_TINY_TTF_FILE_SUPPORT"_s), !e.fonts.isEmpty());
        // All text of these files is in one font family per file, except
        // the emoji runs of emoji.psd
        const bool familyReported = report.filter(u": font family "_s).size() > 0;
        if (textLayers > 0 && file != u"text/emoji.psd"_s)
            QVERIFY2(familyReported == e.fonts.isEmpty(),
                     qPrintable(u"%1: fonts %2, reported %3"_s.arg(file, e.fonts.join(u", "_s), report.join(u"; "_s))));
        if (e.fonts.isEmpty())
            floor = builtinFloor;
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
    QVERIFY(code.contains(u", 6);"_s));

    const QString skip = LvglCapture::skipReason(m_root);
    if (!skip.isEmpty())
        QSKIP(qPrintable(u"render part skipped: "_s + skip));
    const QString plainPng = tmp.path() + u"/plain.png"_s;
    const QString shiftedPng = tmp.path() + u"/shifted.png"_s;
    const LvglCapture::Render rp = LvglCapture::render(plainDir, plainPng, m_root);
    QVERIFY2(rp.ok, qPrintable(rp.log.right(2000)));
    const LvglCapture::Render rs = LvglCapture::render(shiftedDir, shiftedPng, m_root);
    QVERIFY2(rs.ok, qPrintable(rs.log.right(2000)));
    // The box of the dark glyph pixels on the white background
    const auto ink = [](const QString &png) {
        const QImage image = QImage(png).convertToFormat(QImage::Format_Grayscale8);
        QRect box;
        for (int y = 0; y < image.height(); ++y) {
            const uchar *line = image.constScanLine(y);
            for (int x = 0; x < image.width(); ++x) {
                if (line[x] < 128)
                    box |= QRect(x, y, 1, 1);
            }
        }
        return box;
    };
    const QRect plainInk = ink(plainPng);
    const QRect shiftedInk = ink(shiftedPng);
    QVERIFY(!plainInk.isEmpty());
    QCOMPARE(shiftedInk, plainInk.translated(0, -6));
}

// List items are drawn at Photoshop's indent (widest marker of the list plus
// the list gap) while the marker itself stays left out and reported. A
// one-level list is one label moved right; a nested list is a plain lv_obj
// with one label per run of paragraphs at one indent, the nested items
// further right than the top-level ones.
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

    // One level: the label starts right of the text origin (x 45)
    {
        const LvglCapture::Export e = LvglCapture::exportLvgl(flat, tmp.path() + u"/flat"_s);
        QVERIFY2(e.ok, qPrintable(e.error));
        const QString c = code(tmp.path() + u"/flat"_s);
        const QString label = labelOf(c, u"Apples\\nPears\\nPlums"_s);
        QVERIFY2(!label.isEmpty(), qPrintable(c));
        QVERIFY2(positions(c).value(label).x() > 45 + 18, qPrintable(c));
        bool marker = false;
        for (const auto &u : std::as_const(e.report))
            marker = marker || u.attribute == "list marker"_L1;
        QVERIFY(marker);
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
        QVERIFY(marker);
    }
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
    static const QRegularExpression color(u"text_color\\(\\w+, lv_color_hex\\((\\w+)\\)"_s);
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

    // The layer opacity and the id are the container's
    QCOMPARE(code.contains(u"lv_obj_set_style_opa_layered(%1, 128, 0);"_s.arg(parent)), layer.contains(u"opacity"_s));
    QVERIFY2(!code.contains(u"lv_obj_set_style_opa("_s), qPrintable(code));
    QCOMPARE(code.contains(u"s_probe = %1;"_s.arg(parent)), layer.contains(u"id"_s));
}

QTEST_MAIN(tst_LvglGuardText)
#include "tst_psdexporter_lvgl_guard_text.moc"
