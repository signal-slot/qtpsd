// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

using namespace Qt::StringLiterals;

// Vector masks below full density (psd-zoo mask/vector_mask_density) or with
// a feather (mask/vector_mask_feather): Slint can only clip hard to a path.
// Per the export policy (owner, 2026-12-23) the layer stays a native shape
// clipped hard to the mask, the density or feather is left out and reported,
// and no image is drawn for it. Hard vector masks keep their native element
// and report nothing.
class tst_PsdExporterSlintVectorMask : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void softMask_data();
    void softMask();
    void hardMaskStaysNative_data();
    void hardMaskStaysNative();

private:
    QString exportFile(const QString &file, QTemporaryDir *dir);
    QPsdExporterPlugin *plugin = nullptr;
};

void tst_PsdExporterSlintVectorMask::initTestCase()
{
    if (!QFile::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/mask/vector_mask_density.psd"_L1)))
        QSKIP("psd-zoo submodule is not checked out");
    plugin = QPsdExporterPlugin::plugin("Slint");
    QVERIFY2(plugin, "Slint exporter plugin not found");
}

QString tst_PsdExporterSlintVectorMask::exportFile(const QString &file, QTemporaryDir *dir)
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

void tst_PsdExporterSlintVectorMask::softMask_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("attribute");
    QTest::newRow("vector_mask_density") << u"mask/vector_mask_density.psd"_s << u"vector mask density"_s;
    QTest::newRow("vector_mask_feather") << u"mask/vector_mask_feather.psd"_s << u"vector mask feather"_s;
}

void tst_PsdExporterSlintVectorMask::softMask()
{
    QFETCH(QString, file);
    QFETCH(QString, attribute);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString slint = exportFile(file, &dir);
    QVERIFY2(!slint.isEmpty(), qPrintable(file + u": export failed"_s));

    // The masked layer is a native fill; the only Image is the background
    QVERIFY2(slint.contains("background:"_L1) || slint.contains(QRegularExpression(u"\\bPath \\{"_s)),
             qPrintable(file + u" should keep its masked layer native\n"_s + slint));
    QCOMPARE(slint.count(QRegularExpression(u"\\bImage \\{"_s)), 1);
    QCOMPARE(QDir(dir.filePath(u"images"_s)).entryList(QDir::Files).size(), 1);

    const auto reports = plugin->unsupportedAttributes();
    QCOMPARE(reports.size(), 1);
    QCOMPARE(reports.first().attribute, attribute);
    QVERIFY(!reports.first().layerName.isEmpty());
}

void tst_PsdExporterSlintVectorMask::hardMaskStaysNative_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("vector_mask_rectangle") << u"mask/vector_mask_rectangle.psd"_s;
    QTest::newRow("vector_mask_ellipse") << u"mask/vector_mask_ellipse.psd"_s;
    QTest::newRow("vector_mask_combined") << u"mask/vector_mask_combined.psd"_s;
    QTest::newRow("vector_mask_disabled") << u"mask/vector_mask_disabled.psd"_s;
}

// Full density without feather: the native Rectangle stays
void tst_PsdExporterSlintVectorMask::hardMaskStaysNative()
{
    QFETCH(QString, file);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString slint = exportFile(file, &dir);
    QVERIFY2(!slint.isEmpty(), qPrintable(file + u": export failed"_s));
    QVERIFY2(slint.contains("background:"_L1), qPrintable(slint));
    QCOMPARE(slint.count(QRegularExpression(u"\\bImage \\{"_s)), 1);  // the background
    QVERIFY2(plugin->unsupportedAttributes().isEmpty(), qPrintable(file));
}

QTEST_MAIN(tst_PsdExporterSlintVectorMask)
#include "tst_psdexporter_slint_vector_mask.moc"
