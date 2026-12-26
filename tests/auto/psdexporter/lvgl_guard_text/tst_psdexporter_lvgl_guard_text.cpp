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
// LVGL draws with the Montserrat fonts built into the harness, and spans need
// LV_USE_SPAN (tools/lvgl_capture/lv_conf.h).
class tst_LvglGuardText : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void text_data();
    void text();

private:
    static void collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                        int *textLayers, int *imageLayers);
    QString m_zoo;
    QString m_root;
    bool m_report = false;
};

struct Row { const char *file; double floor; };

// Every text/*.psd of psd-zoo. floor = the score measured against the
// Photoshop Image Data (Linux offscreen, LVGL v9.4.0 lvgl_capture harness)
// minus 1.5, truncated to 0.1; the measured value is in the comment. Rows
// whose score fell when Photoshop's leading became the line space (the line
// pitch matches the composite; the wider Montserrat wraps differently) keep
// their earlier floor; both values are in the comment.
static const Row rows[] = {
    {"text/align_center.psd", 89.2}, // 90.73
    {"text/align_justify.psd", 96.5}, // 97.46 (Photoshop leading as line space; 98.03 with Montserrat's own line height)
    {"text/align_left.psd", 87.3}, // 88.82
    {"text/align_right.psd", 89.0}, // 90.58
    {"text/all_caps.psd", 82.2}, // 83.77
    {"text/anti_alias_crisp.psd", 77.6}, // 79.11
    {"text/anti_alias_none.psd", 82.7}, // 84.25
    {"text/anti_alias_sharp.psd", 78.8}, // 80.39
    {"text/anti_alias_smooth.psd", 80.5}, // 82.03
    {"text/anti_alias_strong.psd", 79.2}, // 80.70
    {"text/baseline_shift.psd", 71.0}, // 72.59
    {"text/bold.psd", 69.4}, // 70.92
    {"text/drop_shadow.psd", 97.6}, // 99.11
    {"text/emoji.psd", 38.9}, // 40.44
    {"text/faux_bold.psd", 76.8}, // 78.34
    {"text/faux_italic.psd", 85.4}, // 86.90
    {"text/horizontal_scale.psd", 73.6}, // 75.11 (label transform scale; 74.24 unscaled)
    {"text/hyphenation.psd", 96.3}, // 97.51 (Photoshop leading as line space; 97.84 with Montserrat's own line height)
    {"text/indent_lr.psd", 96.7}, // 98.09 (Photoshop leading as line space; 98.28 with Montserrat's own line height)
    {"text/italic.psd", 79.8}, // 81.31
    {"text/justify_all.psd", 96.6}, // 97.64 (Photoshop leading as line space; 98.13 with Montserrat's own line height)
    {"text/large_font.psd", 55.1}, // 56.64
    {"text/leading.psd", 90.9}, // 92.45
    {"text/list_alpha_lower.psd", 88.1}, // 89.64
    {"text/list_alpha_upper.psd", 88.0}, // 89.50
    {"text/list_bullet.psd", 88.0}, // 89.54
    {"text/list_bullet_bold_font.psd", 78.2}, // 79.75
    {"text/list_bullet_centered.psd", 87.6}, // 89.10
    {"text/list_bullet_colored.psd", 90.0}, // 91.54 (lv_spangroup; 91.21 as one lv_label)
    {"text/list_bullet_paragraph_box.psd", 94.2}, // 95.72 (auto leading as line space; 95.43 without)
    {"text/list_bullet_three_tiers.psd", 92.3}, // 93.83
    {"text/list_bullet_with_effect.psd", 73.4}, // 74.92
    {"text/list_mixed_with_plain.psd", 93.4}, // 94.90
    {"text/list_nested.psd", 92.0}, // 93.58
    {"text/list_numbered.psd", 88.0}, // 89.58
    {"text/list_numbered_long.psd", 90.9}, // 92.42
    {"text/list_numbered_mixed_fonts.psd", 83.5}, // 85.01
    {"text/list_numbered_nested_alpha.psd", 92.9}, // 94.42
    {"text/list_numbered_paragraph_box.psd", 93.3}, // 94.88 (auto leading as line space; 94.81 without)
    {"text/list_numbered_zero_prefix.psd", 89.4}, // 90.93
    {"text/list_roman_lower.psd", 88.3}, // 89.88
    {"text/list_roman_upper.psd", 87.3}, // 88.87
    {"text/list_two_layers.psd", 89.6}, // 91.18
    {"text/long_content.psd", 97.6}, // 98.68 (Photoshop leading as line space; 99.14 with Montserrat's own line height)
    {"text/mixed_fonts.psd", 88.1}, // 89.69
    {"text/mixed_styles.psd", 90.5}, // 92.02
    {"text/multiline.psd", 90.8}, // 92.32 (auto leading as line space; 90.01 without)
    {"text/multiple_text_layers.psd", 90.9}, // 92.49
    {"text/nobreak.psd", 98.5}, // 100.00
    {"text/on_shape.psd", 98.1}, // 99.61
    {"text/paragraph_box.psd", 96.6}, // 97.81 (Photoshop leading as line space; 98.10 with Montserrat's own line height)
    {"text/paragraph_indent.psd", 96.9}, // 98.09 (Photoshop leading as line space; 98.48 with Montserrat's own line height)
    {"text/paragraph_spacing.psd", 97.5}, // 98.13 (Photoshop leading as line space; 99.09 with Montserrat's own line height)
    {"text/positioned.psd", 90.7}, // 92.29
    {"text/rasterized.psd", 98.5}, // 100.00
    {"text/rotated.psd", 84.3}, // 85.84 (label transform rotation; 71.69 unrotated)
    {"text/single_text_layer.psd", 91.9}, // 93.47
    {"text/small_caps.psd", 78.9}, // 80.42
    {"text/small_font.psd", 96.9}, // 98.41
    {"text/strikethrough.psd", 84.8}, // 86.35
    {"text/tracking.psd", 75.3}, // 76.81
    {"text/underline.psd", 77.2}, // 78.75
    {"text/vertical.psd", 87.5}, // 89.02
    {"text/vertical_scale.psd", 76.5}, // 78.08 (label transform scale; 68.18 unscaled)
    {"text/white_on_black.psd", 97.1}, // 98.68
    {"text/with_color.psd", 97.9}, // 99.42
    {"text/with_effect.psd", 67.2}, // 68.70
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
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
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
    QVERIFY2(e.images.size() <= imageLayers,
             qPrintable(u"%1: %2 image layers, images/ holds %3"_s.arg(file).arg(imageLayers)
                            .arg(e.images.join(u", "_s))));

    QStringList report;
    for (const auto &u : std::as_const(e.report))
        report.append(u.layerName + u": "_s + u.attribute);
    if (m_report)
        qInfo().noquote() << "SCORE" << file << (s.rendered ? QString::number(s.score, 'f', 2) : u"-"_s)
                          << "labels" << labels << "images" << e.images.size()
                          << "omitted" << report.join(u"; "_s);

    if (!skip.isEmpty())
        QSKIP(qPrintable(u"score part skipped: "_s + skip));
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < floor %3"_s.arg(file).arg(s.score).arg(floor)));
}

QTEST_MAIN(tst_LvglGuardText)
#include "tst_psdexporter_lvgl_guard_text.moc"
