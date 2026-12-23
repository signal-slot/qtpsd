// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QtPsdGui>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

using namespace Qt::StringLiterals;

// Vector masks below full density (psd-zoo mask/vector_mask_density) or with
// a feather (mask/vector_mask_feather): an lv_obj or the layer raster only
// shows the hard mask shape, so the LVGL exporter draws such a layer into an
// lv_image whose alpha holds the outside density and the feathered edge.
// Checks the generated main_screen.c and composes the exported images as
// LVGL places them, comparing the result with the Photoshop-merged Image
// Data over the whole canvas. Hard vector masks keep their native object.
class tst_PsdExporterLvglVectorMask : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void softMask_data();
    void softMask();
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
    const QString code = QString::fromUtf8(source.readAll());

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

void tst_PsdExporterLvglVectorMask::softMask_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layerImage");
    QTest::addColumn<double>("maxMean");
    QTest::addColumn<int>("maxDiff");
    // Measured against the Image Data: density 0.00 mean / 0 max, feather
    // 0.60 mean / 4 max (Gaussian edge rounding). The hard lv_obj this
    // replaces scored 66.72 % (density: the fill outside the mask was
    // missing) and 92.38 % (feather: a hard edge) in the similarity metric.
    QTest::newRow("vector_mask_density") << u"mask/vector_mask_density.psd"_s
                                         << u"density_vector.png"_s << 0.5 << 4;
    QTest::newRow("vector_mask_feather") << u"mask/vector_mask_feather.psd"_s
                                         << u"feathered_vector.png"_s << 1.0 << 8;
}

void tst_PsdExporterLvglVectorMask::softMask()
{
    QFETCH(QString, file);
    QFETCH(QString, layerImage);
    QFETCH(double, maxMean);
    QFETCH(int, maxDiff);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto objects = exportFile(file, &dir);
    QVERIFY2(!objects.isEmpty(), qPrintable(file + u": export failed"_s));

    // The masked layer is an lv_image, not a hard-edged filled lv_obj; the
    // root view, the background and the masked layer
    QStringList sources;
    for (const auto &o : objects) {
        QVERIFY2(!o.hasBgColor, qPrintable(file + u" should draw its soft vector mask as an image"_s));
        if (o.type == "lv_image"_L1)
            sources.append(o.src);
    }
    QCOMPARE(sources.size(), 2);
    QVERIFY2(sources.contains(layerImage), qPrintable(sources.join(u", "_s)));

    const QString psdPath = QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file);
    QPsdParser parser;
    parser.load(psdPath);
    const QImage truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile())
                             .convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!truth.isNull());

    // Compose the images as LVGL places them (children of the root view at
    // their position and size, style_opa applied)
    QImage canvas(truth.size(), QImage::Format_ARGB32);
    canvas.fill(Qt::white);
    QPainter painter(&canvas);
    for (const auto &o : objects) {
        if (o.type != "lv_image"_L1)
            continue;
        QCOMPARE(o.parent, u"root"_s);
        const QImage img(dir.filePath(u"images/"_s + o.src));
        QVERIFY2(!img.isNull(), qPrintable(o.src));
        QCOMPARE(img.size(), o.size);
        painter.setOpacity(o.opa / 255.0);
        painter.drawImage(o.pos, img);
    }
    painter.end();

    // The masked layer's image carries partial alpha (outside density or
    // feathered edge), not only 0 and 255
    {
        const QImage layer = QImage(dir.filePath(u"images/"_s + layerImage)).convertToFormat(QImage::Format_ARGB32);
        bool partial = false;
        for (int y = 0; y < layer.height() && !partial; ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(layer.constScanLine(y));
            for (int x = 0; x < layer.width(); ++x) {
                if (qAlpha(line[x]) > 0 && qAlpha(line[x]) < 255) {
                    partial = true;
                    break;
                }
            }
        }
        QVERIFY2(partial, qPrintable(layerImage + u" has no partial alpha"_s));
    }

    qint64 diff = 0;
    int worst = 0;
    for (int y = 0; y < truth.height(); ++y) {
        const QRgb *a = reinterpret_cast<const QRgb *>(truth.constScanLine(y));
        const QRgb *b = reinterpret_cast<const QRgb *>(canvas.constScanLine(y));
        for (int x = 0; x < truth.width(); ++x) {
            for (const int d : { qAbs(qRed(a[x]) - qRed(b[x])), qAbs(qGreen(a[x]) - qGreen(b[x])),
                                 qAbs(qBlue(a[x]) - qBlue(b[x])) }) {
                diff += d;
                worst = std::max(worst, d);
            }
        }
    }
    const double mean = double(diff) / (3.0 * truth.width() * truth.height());
    qDebug() << file << "mean abs diff" << mean << "max" << worst;
    QVERIFY2(mean < maxMean && worst <= maxDiff,
             qPrintable(u"%1: mean abs difference %2, max %3"_s.arg(file).arg(mean).arg(worst)));
}

void tst_PsdExporterLvglVectorMask::hardMaskStaysNative_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("vector_mask_rectangle") << u"mask/vector_mask_rectangle.psd"_s;
    QTest::newRow("vector_mask_ellipse") << u"mask/vector_mask_ellipse.psd"_s;
    QTest::newRow("vector_mask_combined") << u"mask/vector_mask_combined.psd"_s;
    QTest::newRow("vector_mask_disabled") << u"mask/vector_mask_disabled.psd"_s;
}

// Full density without feather: the native filled lv_obj stays, and the
// only image is the background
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
}

QTEST_MAIN(tst_PsdExporterLvglVectorMask)
#include "tst_psdexporter_lvgl_vector_mask.moc"
