// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The diamond gradient fill is a texture brush. The LVGL exporter must emit
// it as an image of the layer, not as an lv_obj filled with the brush colour
// (solid black). The image is compared with the Photoshop-merged Image Data
// of the same file, the only ground truth used here.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

class tst_PsdExporterLvglDiamond : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void diamondIsImage_data();
    void diamondIsImage();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
};

void tst_PsdExporterLvglDiamond::initTestCase()
{
    if (zoo("fill/gradient_diamond.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
}

void tst_PsdExporterLvglDiamond::diamondIsImage_data()
{
    QTest::addColumn<QString>("psd");
    QTest::newRow("gradient_diamond") << "fill/gradient_diamond.psd";
    QTest::newRow("gradient_interp_perceptual_diamond") << "fill/gradient_interp_perceptual_diamond.psd";
}

void tst_PsdExporterLvglDiamond::diamondIsImage()
{
    QFETCH(QString, psd);
    QTemporaryDir tmp;
    tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(psd));
    const QImage truth = model.guiLayerTreeItemModel()->mergedImage();
    QVERIFY(!truth.isNull());

    auto exporter = QPsdExporterPlugin::plugin("LVGL");
    QVERIFY(exporter);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    exporter->exportTo(&model, tmp.path(), config);

    QFile f(tmp.filePath("main_screen.c"));
    QVERIFY(f.open(QFile::ReadOnly));
    const QString code = QString::fromUtf8(f.readAll());

    // The fill is an image ...
    static const QRegularExpression srcRe("lv_image_set_src\\((\\w+), \"A:([^\"]+)\"\\)");
    // The topmost image is the fill; the one below it is the background layer.
    QRegularExpressionMatch m;
    for (auto it = srcRe.globalMatch(code); it.hasNext();)
        m = it.next();
    QVERIFY2(m.hasMatch(), "the fill is not emitted as lv_image");
    // ... and no lv_obj carries a black background
    static const QRegularExpression blackRe(R"(lv_obj_set_style_bg_color\(\w+, lv_color_hex\(0x0{6}\), 0\))");
    QVERIFY2(!blackRe.match(code).hasMatch(), "a solid black object is emitted for the fill");

    static const QRegularExpression varRe("lv_obj_set_pos\\(%1, (-?\\d+), (-?\\d+)\\)");
    const QString var = m.captured(1);
    const auto pm = QRegularExpression(varRe.pattern().arg(var)).match(code);
    QVERIFY(pm.hasMatch());
    const QImage img(tmp.filePath(m.captured(2)));
    QVERIFY(!img.isNull());
    const QPoint origin(pm.captured(1).toInt(), pm.captured(2).toInt());

    // Pixels of the written image inside the layer rect are compared with the
    // merged composite flattened on white. A channel counts as equal within
    // 16 of 255 (the layer image is rendered by Qt, Photoshop's gradient
    // interpolation differs slightly); 90 % of pixels must match.
    QImage flat(truth.size(), QImage::Format_RGB32);
    flat.fill(Qt::white);
    { QPainter p(&flat); p.drawImage(0, 0, truth); }
    const QImage src = img.convertToFormat(QImage::Format_ARGB32);
    qint64 good = 0, total = 0;
    for (int y = 0; y < src.height(); ++y) {
        for (int x = 0; x < src.width(); ++x) {
            const QPoint p = origin + QPoint(x, y);
            if (!flat.rect().contains(p))
                continue;
            const QRgb a = src.pixel(x, y);
            const int al = qAlpha(a);
            const QRgb b = flat.pixel(p);
            auto ch = [al](int c) { return (c * al + 255 * (255 - al)) / 255; };
            ++total;
            if (qAbs(ch(qRed(a)) - qRed(b)) <= 16 && qAbs(ch(qGreen(a)) - qGreen(b)) <= 16
                && qAbs(ch(qBlue(a)) - qBlue(b)) <= 16)
                ++good;
        }
    }
    QVERIFY(total > 0);
    const qreal s = qreal(good) / total;
    qInfo() << psd << "similarity to Image Data" << s;
    QVERIFY2(s >= 0.9, qPrintable(QString::number(s)));
}

QTEST_MAIN(tst_PsdExporterLvglDiamond)
#include "tst_psdexporter_lvgl_diamond.moc"
