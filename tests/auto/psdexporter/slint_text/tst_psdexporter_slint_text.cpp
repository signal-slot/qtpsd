// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

using namespace Qt::StringLiterals;

// Text features a Slint Text cannot draw (glyph scale, small caps, baseline
// shift, emoji, rotation) are left out and reported (export policy, owner
// 2026-12-23): the text layer stays a native, editable Text element and no
// image is drawn for it. Faux bold and faux italic are drawn as a bold weight
// and an italic style, so they are not reported.
class tst_PsdExporterSlintText : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void nativeText_data();
    void nativeText();

private:
    QPsdExporterPlugin *plugin = nullptr;
};

void tst_PsdExporterSlintText::initTestCase()
{
    plugin = QPsdExporterPlugin::plugin("Slint");
    QVERIFY2(plugin, "Slint exporter plugin not found");
    if (!QFile::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/text/align_left.psd"_L1)))
        QSKIP("psd-zoo submodule is not checked out");
}

void tst_PsdExporterSlintText::nativeText_data()
{
    QTest::addColumn<QString>("file");
    // The attribute reported for the text layer; empty: nothing reported
    QTest::addColumn<QString>("attribute");
    for (const char *name : {"align_left", "align_center", "align_right", "all_caps",
                             "faux_bold", "faux_italic",
                             // bold.psd and italic.psd use Photoshop's faux styles
                             "bold", "italic"})
        QTest::newRow(name) << u"text/%1.psd"_s.arg(QLatin1StringView(name)) << QString();
    QTest::newRow("horizontal_scale") << u"text/horizontal_scale.psd"_s << u"glyph scale"_s;
    QTest::newRow("vertical_scale") << u"text/vertical_scale.psd"_s << u"glyph scale"_s;
    QTest::newRow("small_caps") << u"text/small_caps.psd"_s << u"small caps"_s;
    QTest::newRow("baseline_shift") << u"text/baseline_shift.psd"_s << u"baseline shift"_s;
    QTest::newRow("emoji") << u"text/emoji.psd"_s << u"color emoji glyphs"_s;
    QTest::newRow("rotated") << u"text/rotated.psd"_s << u"text transform"_s;
}

void tst_PsdExporterSlintText::nativeText()
{
    QFETCH(QString, file);
    QFETCH(QString, attribute);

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

    // The text layer is a native Text
    QVERIFY2(slint.contains(QRegularExpression(u"\\bText \\{"_s)), qPrintable(file + u" should stay a native Text"_s));

    // No image but those of the image layers
    int imageLayers = 0;
    QStringList textLayers;
    for (int r = 0; r < model.rowCount(); ++r) {
        const auto *item = model.layerItem(model.index(r, 0));
        if (item->type() == QPsdAbstractLayerItem::Image)
            ++imageLayers;
        else if (item->type() == QPsdAbstractLayerItem::Text)
            textLayers << item->name();
    }
    QVERIFY(!textLayers.isEmpty());
    const QStringList images = QDir(dir.filePath(u"images"_s)).entryList(QDir::Files);
    QVERIFY2(images.size() <= imageLayers, qPrintable(images.join(u", "_s)));

    const auto reports = plugin->unsupportedAttributes();
    QStringList attributes;
    for (const auto &r : reports) {
        if (textLayers.contains(r.layerName))
            attributes << r.attribute;
    }
    if (attribute.isEmpty())
        QVERIFY2(attributes.isEmpty(), qPrintable(attributes.join(u", "_s)));
    else
        QVERIFY2(attributes.contains(attribute), qPrintable(attribute + u" not in: "_s + attributes.join(u", "_s)));
}

QTEST_MAIN(tst_PsdExporterSlintText)
#include "tst_psdexporter_slint_text.moc"
