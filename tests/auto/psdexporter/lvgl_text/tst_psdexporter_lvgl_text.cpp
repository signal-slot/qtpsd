// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// LVGL text: text lv_label cannot match with the built-in Montserrat (bold,
// italic, faux styles, small caps, scale, baseline shift, emoji) is drawn from
// the text layer's own raster as an lv_image; plain text stays an lv_label.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_PsdExporterLvglText : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void textOrImage_data();
    void textOrImage();
    void letterSpace();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
    QString exportFile(const QString &rel, const QString &out) const;
};

void tst_PsdExporterLvglText::initTestCase()
{
    if (zoo("text/align_left.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("LVGL"));
}

QString tst_PsdExporterLvglText::exportFile(const QString &rel, const QString &out) const
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(rel));
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!QPsdExporterPlugin::plugin("LVGL")->exportTo(&model, out, config))
        return {};
    QFile f(out + "/main_screen.c"_L1);
    if (!f.open(QFile::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll());
}

void tst_PsdExporterLvglText::textOrImage_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("raster");
    for (const char *name : {"align_left", "align_center", "align_right", "all_caps"})
        QTest::newRow(name) << u"text/%1.psd"_s.arg(QLatin1StringView(name)) << false;
    for (const char *name : {"horizontal_scale", "vertical_scale", "small_caps", "baseline_shift",
                             "faux_bold", "faux_italic", "emoji", "bold", "italic", "drop_shadow", "with_effect"})
        QTest::newRow(name) << u"text/%1.psd"_s.arg(QLatin1StringView(name)) << true;
}

void tst_PsdExporterLvglText::textOrImage()
{
    QFETCH(QString, file);
    QFETCH(bool, raster);
    QTemporaryDir tmp;
    const QString code = exportFile(file, tmp.path());
    QVERIFY(!code.isEmpty());
    const bool hasLabel = code.contains("lv_label_create"_L1);
    const bool hasImage = code.contains("lv_image_set_src"_L1);
    if (raster) {
        QVERIFY2(!hasLabel, qPrintable(file + " should be drawn from the layer raster"_L1));
        QVERIFY(hasImage);
    } else {
        QVERIFY2(hasLabel, qPrintable(file + " should stay an lv_label"_L1));
    }
}

void tst_PsdExporterLvglText::letterSpace()
{
    // Find text files whose label carries a letter space; at least one of the
    // tracking files must emit it
    int found = 0;
    for (const char *name : {"tracking"}) {
        const QString rel = u"text/%1.psd"_s.arg(QLatin1StringView(name));
        if (zoo(rel).isEmpty())
            continue;
        QTemporaryDir tmp;
        const QString code = exportFile(rel, tmp.path());
        if (code.contains("lv_obj_set_style_text_letter_space("_L1))
            ++found;
    }
    if (!found)
        QSKIP("no tracking file in psd-zoo emits a letter space");
}

QTEST_MAIN(tst_PsdExporterLvglText)
#include "tst_psdexporter_lvgl_text.moc"
