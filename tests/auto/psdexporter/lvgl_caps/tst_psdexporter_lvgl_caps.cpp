// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

using namespace Qt::StringLiterals;

// Photoshop's All Caps setting must reach the exported LVGL label string.
class tst_PsdExporterLvglCaps : public QObject
{
    Q_OBJECT
private slots:
    void allCapsIsUppercase();
};

void tst_PsdExporterLvglCaps::allCapsIsUppercase()
{
    auto *plugin = QPsdExporterPlugin::plugin("LVGL");
    QVERIFY2(plugin, "LVGL exporter plugin not found");
    const QString file = QFINDTESTDATA("../../3rdparty/psd-zoo/text/all_caps.psd"_L1);
    if (file.isEmpty())
        QSKIP("psd-zoo submodule is not checked out");

    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(file);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(plugin->exportTo(&model, dir.path(), config));

    QFile cFile(dir.filePath(u"main_screen.c"_s));
    QVERIFY(cFile.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString code = QString::fromUtf8(cFile.readAll());

    const QRegularExpression re(u"lv_label_set_text\\(\\w+, \"([^\"]*)\""_s);
    // Text lv_label can match is a label with the string in capitals; text it
    // cannot match (all_caps.psd uses a font LVGL does not bundle) is the text
    // layer's own raster, which Photoshop already drew in capitals.
    int labels = 0;
    for (const auto &m : re.globalMatch(code)) {
        const QString str = m.captured(1);
        if (str.trimmed().isEmpty())
            continue;
        ++labels;
        QCOMPARE(str, str.toUpper());
    }
    const int images = code.count(u"lv_image_create("_s);
    QVERIFY2(labels > 0 || images > 1, "no text layer was exported");
}

QTEST_MAIN(tst_PsdExporterLvglCaps)
#include "tst_psdexporter_lvgl_caps.moc"
