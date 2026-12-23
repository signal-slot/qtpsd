// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The diamond gradient fill is a texture brush LVGL has no counterpart for.
// What LVGL cannot express stays unsupported (owner, 2026-12-23): the layer
// keeps its native lv_obj at its place without a fill (never one filled with
// the brush colour, solid black), "diamond gradient fill" is reported, and
// no image of the layer is generated. Fixtures: psd-zoo fill/gradient_*.psd.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_PsdExporterLvglDiamond : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void diamondStaysNative_data();
    void diamondStaysNative();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
};

void tst_PsdExporterLvglDiamond::initTestCase()
{
    if (zoo("fill/gradient_diamond.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
}

void tst_PsdExporterLvglDiamond::diamondStaysNative_data()
{
    QTest::addColumn<QString>("psd");
    QTest::newRow("gradient_diamond") << "fill/gradient_diamond.psd";
    QTest::newRow("gradient_interp_perceptual_diamond") << "fill/gradient_interp_perceptual_diamond.psd";
}

void tst_PsdExporterLvglDiamond::diamondStaysNative()
{
    QFETCH(QString, psd);
    QTemporaryDir tmp;
    tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(psd));
    QString fillName;
    QRect fillRect;
    int imageLayers = 0;
    for (int i = 0; i < model.rowCount(); ++i) {
        const auto *item = model.layerItem(model.index(i, 0));
        if (item && item->type() == QPsdAbstractLayerItem::Shape) {
            fillName = item->name();
            fillRect = item->rect();
        } else if (item && item->type() == QPsdAbstractLayerItem::Image) {
            ++imageLayers;
        }
    }
    QVERIFY2(!fillName.isEmpty(), "no gradient fill layer");

    auto exporter = QPsdExporterPlugin::plugin("LVGL");
    QVERIFY(exporter);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    exporter->exportTo(&model, tmp.path(), config);

    QFile f(tmp.filePath("main_screen.c"));
    QVERIFY(f.open(QFile::ReadOnly));
    const QString code = QString::fromUtf8(f.readAll());

    // Kept: an lv_obj at the layer's place ...
    static const QRegularExpression objRe("lv_obj_t \\* (\\w+) = lv_obj_create\\(");
    QString var;
    for (auto it = objRe.globalMatch(code); it.hasNext();) {
        const QString v = it.next().captured(1);
        const auto pm = QRegularExpression("lv_obj_set_pos\\(%1, (-?\\d+), (-?\\d+)\\)"_L1.arg(v)).match(code);
        if (pm.hasMatch() && QPoint(pm.captured(1).toInt(), pm.captured(2).toInt()) == fillRect.topLeft())
            var = v;
    }
    QVERIFY2(!var.isEmpty(), qPrintable(code));
    // ... without a fill: no background colour, transparent
    QVERIFY2(!code.contains("lv_obj_set_style_bg_color(%1,"_L1.arg(var)), qPrintable(code));
    QVERIFY2(code.contains("lv_obj_set_style_bg_opa(%1, 0, 0);"_L1.arg(var)), qPrintable(code));

    // No generated image: only the image layers have one
    QCOMPARE(code.count("lv_image_create("), imageLayers);
    QVERIFY(QDir(tmp.filePath("images")).entryList({ "*.png" }, QDir::Files).size() <= imageLayers);

    // Reported
    const QPsdExporterPlugin::UnsupportedAttribute expected { fillName, "diamond gradient fill" };
    QVERIFY2(exporter->unsupportedAttributes().contains(expected), qPrintable(fillName));
}

QTEST_MAIN(tst_PsdExporterLvglDiamond)
#include "tst_psdexporter_lvgl_diamond.moc"
