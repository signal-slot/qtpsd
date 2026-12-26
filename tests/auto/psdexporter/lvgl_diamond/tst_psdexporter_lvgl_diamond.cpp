// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The diamond gradient fill is a texture brush; LVGL 9.4 has no diamond
// gradient, but the L1 distance is linear in each quadrant: the layer keeps
// its native lv_obj at its place without a fill colour of its own (never one
// filled with the brush colour, solid black) and draws the diamond with four
// quadrant children, each a native linear gradient. Nothing is reported for
// the fill and no image of the layer is generated (owner, 2026-12-23).
// Fixtures: psd-zoo fill/gradient_*diamond.psd (both at angle 0).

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
    // ... never filled with the brush colour
    QVERIFY2(!code.contains("lv_obj_set_style_bg_color("_L1), qPrintable(code));
    // ... with four quadrants, each a native linear gradient from the centre
    QCOMPARE(code.count("lv_grad_linear_init("_L1), 4);
    QCOMPARE(code.count("lv_obj_set_style_bg_grad("_L1), 4);
    static const QRegularExpression gradRe(uR"(lv_grad_linear_init\(&\w+, (-?\d+), (-?\d+), (-?\d+), (-?\d+), LV_GRAD_EXTEND_PAD\))"_s);
    QSet<QPair<int, int>> directions;
    for (auto it = gradRe.globalMatch(code); it.hasNext();) {
        const auto m = it.next();
        const int dx = m.captured(3).toInt() - m.captured(1).toInt();
        const int dy = m.captured(4).toInt() - m.captured(2).toInt();
        QVERIFY2(dx != 0 && qAbs(dx) == qAbs(dy), qPrintable(m.captured(0)));
        directions.insert({ dx > 0 ? 1 : -1, dy > 0 ? 1 : -1 });
    }
    QCOMPARE(directions.size(), 4);

    // No generated image: only the image layers have one
    QCOMPARE(code.count("lv_image_create("), imageLayers);
    QVERIFY(QDir(tmp.filePath("images")).entryList({ "*.png" }, QDir::Files).size() <= imageLayers);

    // Drawn, so not reported
    const QPsdExporterPlugin::UnsupportedAttribute omitted { fillName, "diamond gradient fill" };
    QVERIFY2(!exporter->unsupportedAttributes().contains(omitted), qPrintable(fillName));
}

QTEST_MAIN(tst_PsdExporterLvglDiamond)
#include "tst_psdexporter_lvgl_diamond.moc"
