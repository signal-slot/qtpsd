// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QtPsdGui>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

using namespace Qt::StringLiterals;

// A flat shape's vector mask below full density (psd-zoo
// mask/vector_mask_density) is its fill over the canvas at reduced opacity
// under the shape, exactly and unreported. The feather of a flat box
// (mask/vector_mask_feather) is LVGL's box shadow, close to Photoshop's
// Gaussian but not equal, so it stays reported. No image is drawn for either
// layer (owner, 2026-12-23). Hard vector masks keep their native object
// without any report.
class tst_PsdExporterLvglVectorMask : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void softMaskStaysNative_data();
    void softMaskStaysNative();
    void hardMaskStaysNative_data();
    void hardMaskStaysNative();

private:
    struct Object {
        QString type;   // lv_obj, lv_image, ...
        QString parent;
        QPoint pos;
        QSize size;
        QString src;    // images/<src> of an lv_image
        int opa = 255;  // style_opa
        bool hasBgColor = false;
    };
    QList<Object> exportFile(const QString &file, QTemporaryDir *dir);
    QString shapeName(const QString &file) const;
    QPsdExporterPlugin *plugin = nullptr;
};

void tst_PsdExporterLvglVectorMask::initTestCase()
{
    if (!QFile::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/mask/vector_mask_density.psd"_L1)))
        QSKIP("psd-zoo submodule is not checked out");
    plugin = QPsdExporterPlugin::plugin("LVGL");
    QVERIFY2(plugin, "LVGL exporter plugin not found");
}

// Exports file and reads the objects of main_screen.c in creation order
QList<tst_PsdExporterLvglVectorMask::Object> tst_PsdExporterLvglVectorMask::exportFile(const QString &file, QTemporaryDir *dir)
{
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file));
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!plugin->exportTo(&model, dir->path(), config))
        return {};
    QFile source(dir->filePath(u"main_screen.c"_s));
    if (!source.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    const QString code = QString::fromUtf8(source.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));

    static const QRegularExpression create(uR"re(lv_obj_t \* (\w+) = (lv_\w+)_create\((\w+)\);)re"_s);
    static const QRegularExpression pos(uR"re(lv_obj_set_pos\((\w+), (-?\d+), (-?\d+)\);)re"_s);
    static const QRegularExpression size(uR"re(lv_obj_set_size\((\w+), (-?\d+), (-?\d+)\);)re"_s);
    static const QRegularExpression src(u"lv_image_set_src\\((\\w+), \"A:images/([^\"]+)\"\\);"_s);
    static const QRegularExpression opa(uR"re(lv_obj_set_style_opa\((\w+), (\d+), 0\);)re"_s);
    static const QRegularExpression bg(uR"re(lv_obj_set_style_bg_color\((\w+), )re"_s);

    QList<Object> objects;
    QHash<QString, qsizetype> byVar;
    for (const QString &line : code.split(u'\n')) {
        if (const auto m = create.match(line); m.hasMatch()) {
            Object o;
            o.type = m.captured(2);
            o.parent = m.captured(3);
            byVar.insert(m.captured(1), objects.size());
            objects.append(o);
        } else if (const auto m = pos.match(line); m.hasMatch() && byVar.contains(m.captured(1))) {
            objects[byVar.value(m.captured(1))].pos = QPoint(m.captured(2).toInt(), m.captured(3).toInt());
        } else if (const auto m = size.match(line); m.hasMatch() && byVar.contains(m.captured(1))) {
            objects[byVar.value(m.captured(1))].size = QSize(m.captured(2).toInt(), m.captured(3).toInt());
        } else if (const auto m = src.match(line); m.hasMatch() && byVar.contains(m.captured(1))) {
            objects[byVar.value(m.captured(1))].src = m.captured(2);
        } else if (const auto m = opa.match(line); m.hasMatch() && byVar.contains(m.captured(1))) {
            objects[byVar.value(m.captured(1))].opa = m.captured(2).toInt();
        } else if (const auto m = bg.match(line); m.hasMatch() && byVar.contains(m.captured(1))) {
            objects[byVar.value(m.captured(1))].hasBgColor = true;
        }
    }
    return objects;
}

// The name of the file's only shape layer
QString tst_PsdExporterLvglVectorMask::shapeName(const QString &file) const
{
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file));
    for (int i = 0; i < model.rowCount(); ++i) {
        const auto *item = model.layerItem(model.index(i, 0));
        if (item && item->type() == QPsdAbstractLayerItem::Shape)
            return item->name();
    }
    return {};
}

void tst_PsdExporterLvglVectorMask::softMaskStaysNative_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QStringList>("attributes");
    QTest::addColumn<int>("fills");
    QTest::newRow("vector_mask_density") << u"mask/vector_mask_density.psd"_s << QStringList() << 2;
    QTest::newRow("vector_mask_feather") << u"mask/vector_mask_feather.psd"_s
                                         << QStringList { u"vector mask feather"_s } << 1;
}

void tst_PsdExporterLvglVectorMask::softMaskStaysNative()
{
    QFETCH(QString, file);
    QFETCH(QStringList, attributes);
    QFETCH(int, fills);

    const QString name = shapeName(file);
    QVERIFY2(!name.isEmpty(), qPrintable(file + u": no shape layer"_s));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto objects = exportFile(file, &dir);
    QVERIFY2(!objects.isEmpty(), qPrintable(file + u": export failed"_s));

    // Kept: the shape is a filled lv_obj with the mask shape, with a density
    // over a second one that fills the canvas; the only image is the
    // background layer
    int images = 0;
    int filled = 0;
    for (const auto &o : objects) {
        if (o.type == "lv_image"_L1)
            ++images;
        if (o.type == "lv_obj"_L1 && o.hasBgColor)
            ++filled;
    }
    QCOMPARE(images, 1);
    QCOMPARE(filled, fills);
    QCOMPARE(QDir(dir.filePath(u"images"_s)).entryList({ u"*.png"_s }, QDir::Files).size(), 1);

    // Reported, once each, and nothing else for this layer
    QStringList reported;
    for (const auto &u : plugin->unsupportedAttributes()) {
        if (u.layerName == name)
            reported.append(u.attribute);
    }
    QCOMPARE(reported, attributes);
}

void tst_PsdExporterLvglVectorMask::hardMaskStaysNative_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("vector_mask_rectangle") << u"mask/vector_mask_rectangle.psd"_s;
    QTest::newRow("vector_mask_ellipse") << u"mask/vector_mask_ellipse.psd"_s;
    QTest::newRow("vector_mask_combined") << u"mask/vector_mask_combined.psd"_s;
    QTest::newRow("vector_mask_disabled") << u"mask/vector_mask_disabled.psd"_s;
}

// Full density without feather: the native filled lv_obj stays, the only
// image is the background, and nothing is reported
void tst_PsdExporterLvglVectorMask::hardMaskStaysNative()
{
    QFETCH(QString, file);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto objects = exportFile(file, &dir);
    QVERIFY2(!objects.isEmpty(), qPrintable(file + u": export failed"_s));
    int images = 0;
    int filled = 0;
    for (const auto &o : objects) {
        if (o.type == "lv_image"_L1)
            ++images;
        if (o.type == "lv_obj"_L1 && o.hasBgColor)
            ++filled;
    }
    QCOMPARE(images, 1);
    QCOMPARE(filled, 1);
    for (const auto &u : plugin->unsupportedAttributes())
        QVERIFY2(!u.attribute.startsWith(u"vector mask"_s), qPrintable(u.layerName + u": "_s + u.attribute));
}

QTEST_MAIN(tst_PsdExporterLvglVectorMask)
#include "tst_psdexporter_lvgl_vector_mask.moc"
