// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

using namespace Qt::StringLiterals;

// A Slint Text has no line spacing, so multi-line text with leading other
// than the default (psd-zoo text/leading, text/multiline) is drawn from its
// layer raster; single-line text stays a native Text.
class tst_PsdExporterSlintLeading : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void leadingUsesRaster_data();
    void leadingUsesRaster();
    void singleLineStaysNative_data();
    void singleLineStaysNative();

private:
    QString exportFile(const QString &file, QTemporaryDir *dir);
    QPsdExporterPlugin *plugin = nullptr;
};

void tst_PsdExporterSlintLeading::initTestCase()
{
    if (!QFile::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/text/leading.psd"_L1)))
        QSKIP("psd-zoo submodule is not checked out");
    plugin = QPsdExporterPlugin::plugin("Slint");
    QVERIFY2(plugin, "Slint exporter plugin not found");
}

QString tst_PsdExporterSlintLeading::exportFile(const QString &file, QTemporaryDir *dir)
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

void tst_PsdExporterSlintLeading::leadingUsesRaster_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("leading") << u"text/leading.psd"_s;
    QTest::newRow("multiline") << u"text/multiline.psd"_s;
    // A Text draws neither underlines nor vertical writing.
    QTest::newRow("underline") << u"text/underline.psd"_s;
    QTest::newRow("vertical") << u"text/vertical.psd"_s;
}

void tst_PsdExporterSlintLeading::leadingUsesRaster()
{
    QFETCH(QString, file);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString slint = exportFile(file, &dir);
    QVERIFY2(!slint.isEmpty(), qPrintable(file + u": export failed"_s));
    QVERIFY2(!slint.contains(QRegularExpression(u"\\bText \\{"_s)),
             qPrintable(file + u" should draw its text from the layer raster"_s));
    QVERIFY(slint.contains(u"@image-url"_s));
}

void tst_PsdExporterSlintLeading::singleLineStaysNative_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("align_left") << u"text/align_left.psd"_s;
    QTest::newRow("paragraph_spacing") << u"text/paragraph_spacing.psd"_s;
}

void tst_PsdExporterSlintLeading::singleLineStaysNative()
{
    QFETCH(QString, file);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString slint = exportFile(file, &dir);
    QVERIFY(!slint.isEmpty());
    QVERIFY(slint.contains(QRegularExpression(u"\\bText \\{"_s)));
}

QTEST_MAIN(tst_PsdExporterSlintLeading)
#include "tst_psdexporter_slint_leading.moc"
