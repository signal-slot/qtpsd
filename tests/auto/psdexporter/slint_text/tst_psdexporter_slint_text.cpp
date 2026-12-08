// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

using namespace Qt::StringLiterals;

// Text Slint cannot express (scale, small caps, baseline shift, emoji, faux
// bold/italic) is drawn from the text layer's own raster as an Image; plain
// text stays a native, editable Text element.
class tst_PsdExporterSlintText : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void textOrImage_data();
    void textOrImage();

private:
    QPsdExporterPlugin *plugin = nullptr;
};

void tst_PsdExporterSlintText::initTestCase()
{
    plugin = QPsdExporterPlugin::plugin("Slint");
    QVERIFY2(plugin, "Slint exporter plugin not found");
    QVERIFY2(QFile::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/text/align_left.psd"_L1)),
             "psd-zoo submodule is not checked out");
}

void tst_PsdExporterSlintText::textOrImage_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("raster");
    for (const char *name : {"align_left", "align_center", "align_right", "all_caps"})
        QTest::newRow(name) << u"text/%1.psd"_s.arg(QLatin1StringView(name)) << false;
    for (const char *name : {"horizontal_scale", "vertical_scale", "small_caps", "baseline_shift",
                             "faux_bold", "faux_italic", "emoji",
                             // bold.psd and italic.psd use Photoshop's faux styles
                             "bold", "italic"})
        QTest::newRow(name) << u"text/%1.psd"_s.arg(QLatin1StringView(name)) << true;
}

void tst_PsdExporterSlintText::textOrImage()
{
    QFETCH(QString, file);
    QFETCH(bool, raster);

    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(plugin->exportTo(&model, dir.path(), config));

    QFile slintFile(dir.filePath(u"MainWindow.slint"_s));
    QVERIFY(slintFile.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString slint = QString::fromUtf8(slintFile.readAll());

    const QRegularExpression textRe(u"\\bText \\{"_s);
    const bool hasText = slint.contains(textRe);
    if (raster)
        QVERIFY2(!hasText, qPrintable(file + u" should be drawn from the layer raster"_s));
    else
        QVERIFY2(hasText, qPrintable(file + u" should stay a native Text"_s));
}

QTEST_MAIN(tst_PsdExporterSlintText)
#include "tst_psdexporter_slint_text.moc"
