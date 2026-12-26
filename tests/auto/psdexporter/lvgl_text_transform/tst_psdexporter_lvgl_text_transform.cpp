// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The rotation and scale of point text are LVGL label transforms
// (style_transform_rotation in 0.1 degrees, style_transform_scale_x/y with
// 256 = 1.0) about style_transform_pivot_x/y, the point of the first baseline
// that Photoshop puts on the text origin. The label is placed so that the
// pivot lies on the origin. Glyph scale (Horizontal / Vertical Scale) is a
// label scale as well. What is drawn this way is no longer reported; the
// text stays an lv_label, never an image.
//
// Positions were checked against the Photoshop-merged Image Data of the
// psd-zoo files (tst_psdexporter_lvgl_guard_text scores them).

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::StringLiterals;

class tst_PsdExporterLvglTextTransform : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void transform_data();
    void transform();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
};

void tst_PsdExporterLvglTextTransform::initTestCase()
{
    if (zoo("text/rotated.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("LVGL"));
}

void tst_PsdExporterLvglTextTransform::transform_data()
{
    QTest::addColumn<QString>("file");
    // Expected style values; -1 when the style must not be set
    QTest::addColumn<int>("rotation");
    QTest::addColumn<int>("scaleX");
    QTest::addColumn<int>("scaleY");

    // Turned 45 degrees clockwise (transform 0.7071 0.7071 -0.7071 0.7071)
    QTest::newRow("rotated") << u"text/rotated.psd"_s << 450 << -1 << -1;
    // Horizontal Scale 150 %
    QTest::newRow("horizontal_scale") << u"text/horizontal_scale.psd"_s << -1 << 384 << -1;
    // Vertical Scale 200 %
    QTest::newRow("vertical_scale") << u"text/vertical_scale.psd"_s << -1 << -1 << 512;
}

// The value of lv_obj_set_style_<name>(obj, value, 0) in code, -1 if absent
static int styleValue(const QString &code, const QString &name)
{
    const QRegularExpression re(u"lv_obj_set_style_%1\\(\\w+, (-?\\d+), 0\\);"_s.arg(name));
    const auto m = re.match(code);
    return m.hasMatch() ? m.captured(1).toInt() : -1;
}

void tst_PsdExporterLvglTextTransform::transform()
{
    QFETCH(QString, file);
    QFETCH(int, rotation);
    QFETCH(int, scaleX);
    QFETCH(int, scaleY);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(file));
    QVERIFY(model.rowCount() > 0);

    const QPsdTextLayerItem *text = nullptr;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int r = 0; r < model.rowCount(parent); ++r) {
            const QModelIndex index = model.index(r, 0, parent);
            if (const auto *t = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(index)))
                text = t;
            walk(index);
        }
    };
    walk({});
    QVERIFY(text);
    QCOMPARE(text->textType(), QPsdTextLayerItem::TextType::PointText);

    QTemporaryDir tmp;
    auto *plugin = QPsdExporterPlugin::plugin("LVGL");
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(plugin->exportTo(&model, tmp.path(), config));
    QFile f(tmp.filePath(u"main_screen.c"_s));
    QVERIFY(f.open(QFile::ReadOnly));
    const QString source = QString::fromUtf8(f.readAll());

    // The text is one label, not an image
    QCOMPARE(source.count("lv_label_create("_L1), 1);
    const qsizetype start = source.indexOf("lv_label_create("_L1);
    const qsizetype end = source.indexOf(u'}', start);
    const QString label = source.mid(start, end - start);

    QCOMPARE(styleValue(label, u"transform_rotation"_s), rotation);
    QCOMPARE(styleValue(label, u"transform_scale_x"_s), scaleX);
    QCOMPARE(styleValue(label, u"transform_scale_y"_s), scaleY);

    // The pivot is the left end of the first baseline (left aligned text)
    // and lies on the text origin
    const int pivotX = styleValue(label, u"transform_pivot_x"_s);
    const int pivotY = styleValue(label, u"transform_pivot_y"_s);
    QCOMPARE(pivotX, 0);
    QVERIFY2(pivotY > 0, qPrintable(label));
    const auto pos = QRegularExpression(u"lv_obj_set_pos\\(\\w+, (-?\\d+), (-?\\d+)\\);"_s).match(label);
    QVERIFY2(pos.hasMatch(), qPrintable(label));
    QCOMPARE(pos.captured(1).toInt() + pivotX, qRound(text->textOrigin().x()));
    QCOMPARE(pos.captured(2).toInt() + pivotY, qRound(text->textOrigin().y()));

    // What the label draws is not reported
    for (const auto &u : plugin->unsupportedAttributes()) {
        QVERIFY2(u.attribute != "text transform rotation"_L1 && u.attribute != "text transform"_L1
                     && u.attribute != "glyph scale"_L1,
                 qPrintable(u.layerName + u": "_s + u.attribute));
    }
}

QTEST_MAIN(tst_PsdExporterLvglTextTransform)
#include "tst_psdexporter_lvgl_text_transform.moc"
