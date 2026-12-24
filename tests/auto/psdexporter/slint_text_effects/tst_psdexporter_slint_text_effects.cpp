// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

using namespace Qt::StringLiterals;

// A list text with a layer effect (psd-zoo text/list_bullet_with_effect: a
// drop shadow) stays a native Text (export policy, owner 2026-12-23): the
// list markers are left out and reported, the drop shadow is drawn the way
// Slint draws a text shadow, and nothing is cut from the merged composite.
class tst_PsdExporterSlintTextEffects : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void listWithEffect();
    void listWithoutEffect();

private:
    struct Exported {
        QString slint;
        QStringList images;
        QList<QPsdExporterPlugin::UnsupportedAttribute> reports;
        QString textLayer;
    };
    bool exportFile(const QString &file, QTemporaryDir *dir, Exported *out);
    QPsdExporterPlugin *plugin = nullptr;
};

static QString zooPath(const QString &file)
{
    return QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file);
}

void tst_PsdExporterSlintTextEffects::initTestCase()
{
    if (!QFile::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/text/list_bullet_with_effect.psd"_L1)))
        QSKIP("psd-zoo submodule is not checked out");
    plugin = QPsdExporterPlugin::plugin("Slint");
    QVERIFY2(plugin, "Slint exporter plugin not found");
}

bool tst_PsdExporterSlintTextEffects::exportFile(const QString &file, QTemporaryDir *dir, Exported *out)
{
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(zooPath(file));
    for (int r = 0; r < model.rowCount(); ++r) {
        const auto *it = model.layerItem(model.index(r, 0));
        if (it && it->type() == QPsdAbstractLayerItem::Text)
            out->textLayer = it->name();
    }
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!plugin->exportTo(&model, dir->path(), config))
        return false;
    QFile slintFile(dir->filePath(u"MainWindow.slint"_s));
    if (!slintFile.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    out->slint = QString::fromUtf8(slintFile.readAll());
    out->images = QDir(dir->filePath(u"images"_s)).entryList(QDir::Files);
    out->reports = plugin->unsupportedAttributes();
    return true;
}

void tst_PsdExporterSlintTextEffects::listWithEffect()
{
    const QString file = u"text/list_bullet_with_effect.psd"_s;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Exported exported;
    QVERIFY2(exportFile(file, &dir, &exported), qPrintable(file + u": export failed"_s));
    QVERIFY(!exported.textLayer.isEmpty());

    // A native Text, nothing baked, no image of the text
    QVERIFY2(exported.slint.contains(QRegularExpression(u"\\bText \\{"_s)), qPrintable(exported.slint));
    QVERIFY2(!exported.slint.contains("_baked"_L1), qPrintable(exported.slint));
    for (const QString &image : std::as_const(exported.images))
        QVERIFY2(!image.contains("_baked"_L1), qPrintable(image));
    QVERIFY2(exported.images.size() <= 1, qPrintable(exported.images.join(u", "_s))); // the background

    // The markers are reported. The text has several runs: Slint draws
    // their shadow colour as an outline, which is no drop shadow, so the
    // drop shadow is reported too
    QVERIFY(exported.reports.contains(QPsdExporterPlugin::UnsupportedAttribute { exported.textLayer, u"list marker"_s }));
    QVERIFY(exported.reports.contains(QPsdExporterPlugin::UnsupportedAttribute { exported.textLayer, u"drop shadow effect"_s }));
}

// List text without layer effects is a native Text as well
void tst_PsdExporterSlintTextEffects::listWithoutEffect()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Exported exported;
    QVERIFY(exportFile(u"text/list_bullet.psd"_s, &dir, &exported));
    QVERIFY(exported.slint.contains(QRegularExpression(u"\\bText \\{"_s)));
    QVERIFY(exported.reports.contains(QPsdExporterPlugin::UnsupportedAttribute { exported.textLayer, u"list marker"_s }));
    QVERIFY2(exported.images.size() <= 1, qPrintable(exported.images.join(u", "_s)));
}

QTEST_MAIN(tst_PsdExporterSlintTextEffects)
#include "tst_psdexporter_slint_text_effects.moc"
