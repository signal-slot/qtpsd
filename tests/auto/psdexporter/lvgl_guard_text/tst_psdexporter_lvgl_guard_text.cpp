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
// the score minus 1.5, truncated to 0.1.
// - floor: the export loads the layer's own font files through TinyTTF
//   (fonts/ is not empty; Roboto and Noto Sans on the measuring host). First
//   value in the comment.
// - builtinFloor: the host has no file for the font and the text is drawn
//   with the built-in Montserrat (measured with QTPSD_LVGL_TTF_FONTS=0).
//   Second value in the comment. These are the floors from before TinyTTF,
//   raised where keeping the list lines apart raised the score.
// With the font file the glyphs and their place are Photoshop's, but the
// metric does not always reward that: where an attribute is left out and
// reported (list marker and its indent, the wider all caps) or
// where LVGL's whole-pixel advances wrap a paragraph elsewhere, the sharper
// glyphs overlap the composite less than the wider, blurrier Montserrat did,
// and floor is below builtinFloor.
static const Row rows[] = {
    {"text/align_center.psd", 91.6, 89.2}, // 93.11, 90.73
    {"text/align_justify.psd", 96.8, 96.5}, // 98.35, 97.46
    {"text/align_left.psd", 89.7, 87.3}, // 91.22, 88.82
    {"text/align_right.psd", 88.5, 89.0}, // 90.08, 90.58
    {"text/all_caps.psd", 78.9, 82.2}, // 80.48, 83.77
    {"text/anti_alias_crisp.psd", 93.7, 77.6}, // 95.21, 79.11
    {"text/anti_alias_none.psd", 98.4, 82.7}, // 99.91, 84.25
    {"text/anti_alias_sharp.psd", 91.5, 78.8}, // 93.06, 80.39
    {"text/anti_alias_smooth.psd", 96.9, 80.5}, // 98.46, 82.03
    {"text/anti_alias_strong.psd", 95.8, 79.2}, // 97.33, 80.70
    {"text/baseline_shift.psd", 95.4, 75.6}, // 96.97, 77.13 (79.64, 72.59 before the shift was drawn)
    {"text/bold.psd", 95.6, 72.0}, // 97.15, 73.50 (86.55, 70.92 before the faux bold letter space)
    {"text/drop_shadow.psd", 98.4, 97.6}, // 99.97, 99.11
    {"text/emoji.psd", 38.5, 38.9}, // 40.03, 40.34 (Montserrat 40.44 before the spaces between the runs were kept)
    {"text/faux_bold.psd", 94.5, 79.2}, // 96.06, 80.78 (81.20, 78.34 before the faux bold letter space)
    {"text/faux_italic.psd", 87.3, 85.4}, // 88.80, 86.90
    {"text/horizontal_scale.psd", 94.9, 73.6}, // 96.48, 75.11
    {"text/hyphenation.psd", 96.4, 96.3}, // 97.90, 97.51
    {"text/indent_lr.psd", 96.6, 96.7}, // 98.17, 98.09
    {"text/italic.psd", 88.4, 79.8}, // 89.99, 81.31
    {"text/justify_all.psd", 97.1, 96.6}, // 98.60, 97.64
    {"text/large_font.psd", 96.7, 55.1}, // 98.24, 56.64
    {"text/leading.psd", 93.3, 90.9}, // 94.81, 92.45
    {"text/list_alpha_lower.psd", 89.3, 89.9}, // 90.87, 91.47 (Montserrat 89.64 before the list lines were kept apart)
    {"text/list_alpha_upper.psd", 90.6, 90.6}, // 92.14, 92.17 (Montserrat 89.50 before the list lines were kept apart)
    {"text/list_bullet.psd", 90.5, 90.3}, // 92.03, 91.81 (Montserrat 89.54 before the list lines were kept apart)
    {"text/list_bullet_bold_font.psd", 77.6, 82.6}, // 79.15, 84.15 (Montserrat 79.75 before the list lines were kept apart)
    {"text/list_bullet_centered.psd", 88.3, 88.8}, // 89.80, 90.39 (Montserrat 89.10 before the list lines were kept apart)
    {"text/list_bullet_colored.psd", 88.3, 90.0}, // 89.89, 91.54
    {"text/list_bullet_paragraph_box.psd", 96.2, 94.2}, // 97.73, 95.69 (Montserrat 95.72 before the list lines were kept apart)
    {"text/list_bullet_three_tiers.psd", 89.9, 92.3}, // 91.46, 93.89 (Montserrat 93.83 before the list lines were kept apart)
    {"text/list_bullet_with_effect.psd", 77.7, 77.5}, // 79.28, 79.02 (Montserrat 74.92 before the list lines were kept apart)
    {"text/list_mixed_with_plain.psd", 92.0, 93.4}, // 93.53, 94.55 (Montserrat 94.90 before the list lines were kept apart)
    {"text/list_nested.psd", 90.9, 92.9}, // 92.45, 94.40 (Montserrat 93.58 before the list lines were kept apart)
    {"text/list_numbered.psd", 88.7, 89.3}, // 90.29, 90.83 (Montserrat 89.58 before the list lines were kept apart)
    {"text/list_numbered_long.psd", 91.2, 90.9}, // 92.72, 92.33 (Montserrat 92.42 before the list lines were kept apart)
    {"text/list_numbered_mixed_fonts.psd", 84.5, 86.5}, // 86.08, 88.05 (Montserrat 85.01 before the list lines were kept apart)
    {"text/list_numbered_nested_alpha.psd", 90.2, 92.9}, // 91.76, 93.96 (Montserrat 94.42 before the list lines were kept apart)
    {"text/list_numbered_paragraph_box.psd", 94.7, 93.6}, // 96.28, 95.10 (Montserrat 94.88 before the list lines were kept apart)
    {"text/list_numbered_zero_prefix.psd", 90.2, 91.1}, // 91.76, 92.67 (Montserrat 90.93 before the list lines were kept apart)
    {"text/list_roman_lower.psd", 89.6, 89.9}, // 91.12, 91.45 (Montserrat 89.88 before the list lines were kept apart)
    {"text/list_roman_upper.psd", 88.8, 89.9}, // 90.31, 91.46 (Montserrat 88.87 before the list lines were kept apart)
    {"text/list_two_layers.psd", 90.6, 90.7}, // 92.13, 92.20 (Montserrat 91.18 before the list lines were kept apart)
    {"text/long_content.psd", 96.9, 97.6}, // 98.43, 98.68
    {"text/mixed_fonts.psd", 92.3, 88.1}, // 93.83, 89.69
    {"text/mixed_styles.psd", 92.3, 90.5}, // 93.82, 92.02
    {"text/multiline.psd", 93.8, 90.8}, // 95.34, 92.32
    {"text/multiple_text_layers.psd", 94.5, 90.9}, // 96.07, 92.49
    {"text/nobreak.psd", 98.5, 98.5}, // 100.00, 100.00
    {"text/on_shape.psd", 98.5, 98.1}, // 100.00, 99.61
    {"text/paragraph_box.psd", 96.2, 96.6}, // 97.79, 97.81
    {"text/paragraph_indent.psd", 95.6, 96.9}, // 97.17, 98.09
    {"text/paragraph_spacing.psd", 95.8, 97.5}, // 97.38, 98.13
    {"text/positioned.psd", 93.9, 90.7}, // 95.48, 92.29
    {"text/rasterized.psd", 98.5, 98.5}, // 100.00, 100.00
    {"text/rotated.psd", 97.0, 84.3}, // 98.59, 85.84
    {"text/single_text_layer.psd", 95.5, 91.9}, // 97.09, 93.47
    {"text/small_caps.psd", 81.9, 80.2}, // 83.44, 81.71 (79.04, 80.42 before the small caps were drawn)
    {"text/small_font.psd", 95.6, 96.9}, // 97.18, 98.41
    {"text/strikethrough.psd", 96.1, 84.8}, // 97.69, 86.35
    {"text/tracking.psd", 96.2, 75.3}, // 97.79, 76.81
    {"text/underline.psd", 94.6, 77.2}, // 96.10, 78.75
    {"text/vertical.psd", 88.3, 87.5}, // 89.89, 89.02
    {"text/vertical_scale.psd", 97.4, 76.5}, // 98.93, 78.08
    {"text/white_on_black.psd", 98.3, 97.1}, // 99.89, 98.68
    {"text/with_color.psd", 98.5, 97.9}, // 100.00, 99.42
    {"text/with_effect.psd", 78.0, 67.2}, // 79.52, 68.70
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
    const qsizetype labels = code.count(u"lv_label_create("_s) + code.count(u"lv_spangroup_create("_s);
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

QTEST_MAIN(tst_LvglGuardText)
#include "tst_psdexporter_lvgl_guard_text.moc"
