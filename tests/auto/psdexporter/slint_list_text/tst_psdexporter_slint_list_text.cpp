// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

#include <functional>

using namespace Qt::StringLiterals;

// Bulleted and numbered list paragraphs (psd-zoo text/list_*): a Slint Text
// draws neither the list markers nor their indent. Per the export policy
// (owner, 2026-12-23) the layer stays a native Text, the markers are left
// out and reported as "list marker", and no image is drawn for the text.
class tst_PsdExporterSlintListText : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void listText_data();
    void listText();
    void plainTextStaysNative();

private:
    QString exportFile(const QString &file, QTemporaryDir *dir);
    QPsdExporterPlugin *plugin = nullptr;
};

static const char *const listFiles[] = {
    "list_alpha_lower", "list_alpha_upper", "list_bullet", "list_bullet_bold_font",
    "list_bullet_centered", "list_bullet_colored", "list_bullet_paragraph_box",
    "list_bullet_three_tiers", "list_bullet_with_effect", "list_mixed_with_plain",
    "list_nested", "list_numbered", "list_numbered_long", "list_numbered_mixed_fonts",
    "list_numbered_nested_alpha", "list_numbered_paragraph_box", "list_numbered_zero_prefix",
    "list_roman_lower", "list_roman_upper", "list_two_layers",
};

void tst_PsdExporterSlintListText::initTestCase()
{
    if (!QFile::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/text/list_bullet.psd"_L1)))
        QSKIP("psd-zoo submodule is not checked out");
    plugin = QPsdExporterPlugin::plugin("Slint");
    QVERIFY2(plugin, "Slint exporter plugin not found");
}

QString tst_PsdExporterSlintListText::exportFile(const QString &file, QTemporaryDir *dir)
{
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file));
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!plugin->exportTo(&model, dir->path(), config))
        return {};
    QFile slintFile(dir->filePath(u"MainWindow.slint"_s));
    if (!slintFile.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(slintFile.readAll());
}

void tst_PsdExporterSlintListText::listText_data()
{
    QTest::addColumn<QString>("file");
    for (const char *name : listFiles)
        QTest::newRow(name) << u"text/%1.psd"_s.arg(QLatin1StringView(name));
}

void tst_PsdExporterSlintListText::listText()
{
    QFETCH(QString, file);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString slint = exportFile(file, &dir);
    QVERIFY2(!slint.isEmpty(), qPrintable(file + u": export failed"_s));

    // The list text is a native Text
    QVERIFY2(slint.contains(QRegularExpression(u"\\bText \\{"_s)),
             qPrintable(file + u" should keep its list text native"_s));
    // The markers are reported for a text layer
    bool reported = false;
    for (const auto &r : plugin->unsupportedAttributes())
        reported = reported || (r.attribute == u"list marker"_s && !r.layerName.isEmpty());
    QVERIFY2(reported, qPrintable(file + u": list marker not reported"_s));
    // No image is drawn for a text layer: at most one per image layer
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file));
    int imageLayers = 0;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int r = 0; r < model.rowCount(parent); ++r) {
            const QModelIndex index = model.index(r, 0, parent);
            if (model.layerItem(index)->type() == QPsdAbstractLayerItem::Image)
                ++imageLayers;
            walk(index);
        }
    };
    walk({});
    const QStringList images = QDir(dir.filePath(u"images"_s)).entryList(QDir::Files);
    QVERIFY2(images.size() <= imageLayers, qPrintable(file + u": "_s + images.join(u", "_s)));
}

// Text without list items keeps a native Text element.
void tst_PsdExporterSlintListText::plainTextStaysNative()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString slint = exportFile(u"text/align_left.psd"_s, &dir);
    QVERIFY(!slint.isEmpty());
    QVERIFY(slint.contains(QRegularExpression(u"\\bText \\{"_s)));
}

QTEST_MAIN(tst_PsdExporterSlintListText)
#include "tst_psdexporter_slint_list_text.moc"
