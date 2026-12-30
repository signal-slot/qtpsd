// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// LVGL text is always a native lv_label, never an image of the text layer
// (owner, 2026-12-23: what LVGL cannot express stays unsupported). What
// lv_label cannot draw with the built-in Montserrat (another font, bold,
// italic, faux styles, emoji, anti-aliasing None or Strong, layer effects)
// is left out of the label and reported as "layer name + attribute"
// (QPsdExporterPlugin::reportUnsupported). Underline, strikethrough and
// tracking are native label styles; glyph scale and the rotation of point
// text are label transforms; a baseline shift moves the label; small caps
// are an lv_spangroup of capitals at two sizes.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::StringLiterals;

class tst_PsdExporterLvglText : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void textIsLabel_data();
    void textIsLabel();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
};

void tst_PsdExporterLvglText::initTestCase()
{
    // The expectations are those of the built-in Montserrat fonts, whatever
    // font files the host has for TinyTTF
    qputenv("QTPSD_LVGL_TTF_FONTS", "0");
    if (zoo("text/align_left.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("LVGL"));
}

void tst_PsdExporterLvglText::textIsLabel_data()
{
    QTest::addColumn<QString>("file");
    // Attributes that must be reported for the text layer
    QTest::addColumn<QStringList>("reported");
    // Code the label must contain
    QTest::addColumn<QString>("code");

    QTest::newRow("nobreak") << u"text/nobreak.psd"_s << QStringList() << QString();
    for (const char *name : {"align_left", "align_center", "align_right", "all_caps", "paragraph_box"})
        QTest::newRow(name) << u"text/%1.psd"_s.arg(QLatin1StringView(name)) << QStringList { u"font family"_s } << QString();
    QTest::newRow("tracking") << u"text/tracking.psd"_s << QStringList { u"font family"_s }
                              << u"lv_obj_set_style_text_letter_space("_s;
    QTest::newRow("underline") << u"text/underline.psd"_s << QStringList { u"font family"_s }
                               << u"LV_TEXT_DECOR_UNDERLINE"_s;
    QTest::newRow("strikethrough") << u"text/strikethrough.psd"_s << QStringList { u"font family"_s }
                                   << u"LV_TEXT_DECOR_STRIKETHROUGH"_s;
    QTest::newRow("anti_alias_none") << u"text/anti_alias_none.psd"_s << QStringList { u"anti-aliasing None"_s } << QString();
    QTest::newRow("anti_alias_strong") << u"text/anti_alias_strong.psd"_s << QStringList { u"anti-aliasing Strong"_s } << QString();
    // Glyph scale is a label transform (tst_psdexporter_lvgl_text_transform)
    QTest::newRow("horizontal_scale") << u"text/horizontal_scale.psd"_s << QStringList { u"font family"_s }
                                      << u"lv_obj_set_style_transform_scale_x("_s;
    QTest::newRow("vertical_scale") << u"text/vertical_scale.psd"_s << QStringList { u"font family"_s }
                                    << u"lv_obj_set_style_transform_scale_y("_s;
    QTest::newRow("small_caps") << u"text/small_caps.psd"_s << QStringList { u"font family"_s }
                                << u"lv_spangroup_create("_s;
    QTest::newRow("baseline_shift") << u"text/baseline_shift.psd"_s << QStringList { u"font family"_s } << QString();
    QTest::newRow("faux_bold") << u"text/faux_bold.psd"_s << QStringList { u"faux bold"_s } << QString();
    QTest::newRow("faux_italic") << u"text/faux_italic.psd"_s << QStringList { u"faux italic"_s } << QString();
    QTest::newRow("emoji") << u"text/emoji.psd"_s << QStringList { u"color emoji glyphs"_s } << QString();
    QTest::newRow("bold") << u"text/bold.psd"_s << QStringList { u"font family"_s } << QString();
    QTest::newRow("italic") << u"text/italic.psd"_s << QStringList { u"font family"_s } << QString();
    QTest::newRow("drop_shadow") << u"text/drop_shadow.psd"_s << QStringList { u"drop shadow effect"_s } << QString();
    QTest::newRow("with_effect") << u"text/with_effect.psd"_s
                                 << QStringList { u"drop shadow effect"_s, u"font weight bold"_s } << QString();
}

void tst_PsdExporterLvglText::textIsLabel()
{
    QFETCH(QString, file);
    QFETCH(QStringList, reported);
    QFETCH(QString, code);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(file));
    QVERIFY(model.rowCount() > 0);

    // The names of the text layers with characters, and how many other
    // layers may show an image
    QStringList textLayers;
    int otherLayers = 0;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int r = 0; r < model.rowCount(parent); ++r) {
            const QModelIndex index = model.index(r, 0, parent);
            const auto *item = model.layerItem(index);
            if (item && item->type() == QPsdAbstractLayerItem::Text
                && !static_cast<const QPsdTextLayerItem *>(item)->runs().isEmpty())
                textLayers << item->name();
            else if (item && item->type() != QPsdAbstractLayerItem::Folder && item->type() != QPsdAbstractLayerItem::Text)
                ++otherLayers;
            walk(index);
        }
    };
    walk({});
    QVERIFY(!textLayers.isEmpty());

    QTemporaryDir tmp;
    auto *plugin = QPsdExporterPlugin::plugin("LVGL");
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(plugin->exportTo(&model, tmp.path(), config));
    QFile f(tmp.filePath(u"main_screen.c"_s));
    QVERIFY(f.open(QFile::ReadOnly));
    const QString source = QString::fromUtf8(f.readAll());

    // Every text layer is a label (or a span group), and no image is
    // generated for it: the images belong to the other layers (the
    // background)
    // The copies that draw a drop shadow are commented as such
    QCOMPARE(source.count("lv_label_create("_L1) + source.count("lv_spangroup_create("_L1)
                 - source.count("/* drop shadow of the text */"_L1),
             textLayers.size());
    const int imageObjects = source.count("lv_image_create("_L1);
    QVERIFY2(imageObjects <= otherLayers, qPrintable(u"%1 images for %2 other layers"_s.arg(imageObjects).arg(otherLayers)));
    const QDir images(tmp.filePath(u"images"_s));
    QVERIFY2(images.entryList(QDir::Files).size() <= otherLayers, qPrintable(images.entryList(QDir::Files).join(u", "_s)));
    if (!code.isEmpty())
        QVERIFY2(source.contains(code), qPrintable(code));

    // What the label leaves out is reported for the text layer
    const auto omitted = plugin->unsupportedAttributes();
    for (const QString &attribute : std::as_const(reported)) {
        bool found = false;
        for (const auto &u : omitted)
            found |= textLayers.contains(u.layerName) && u.attribute.startsWith(attribute);
        QVERIFY2(found, qPrintable(u"'%1' is not reported for %2"_s.arg(attribute, textLayers.join(u", "_s))));
    }
    // Native label styles are not reported
    for (const auto &u : omitted) {
        QVERIFY2(u.attribute != "underline"_L1 && u.attribute != "strikethrough"_L1 && u.attribute != "tracking"_L1
                     && u.attribute != "small caps"_L1 && u.attribute != "baseline shift"_L1,
                 qPrintable(u.attribute));
    }
    if (!omitted.isEmpty())
        QVERIFY(QFile::exists(tmp.filePath(QPsdExporterPlugin::unsupportedReportFileName())));
}

QTEST_MAIN(tst_PsdExporterLvglText)
#include "tst_psdexporter_lvgl_text.moc"
