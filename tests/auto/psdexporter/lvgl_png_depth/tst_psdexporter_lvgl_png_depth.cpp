// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// LVGL's PNG decoder corrupts its heap on 16-bit-per-channel PNGs, so the
// LVGL exporter must write 8-bit PNGs only. Exports the 16-bit psd-zoo files
// and checks the IHDR bit depth of every PNG, and that a layer image matches
// the Photoshop-merged Image Data. Only psd-zoo files are used.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_PsdExporterLvglPngDepth : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void pngsAreEightBit_data();
    void pngsAreEightBit();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
};

void tst_PsdExporterLvglPngDepth::initTestCase()
{
    if (zoo("color_mode/depth_16bit_layers.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("LVGL"));
}

void tst_PsdExporterLvglPngDepth::pngsAreEightBit_data()
{
    QTest::addColumn<QString>("psd");
    QTest::newRow("depth_16bit_layers") << u"color_mode/depth_16bit_layers.psd"_s;
    QTest::newRow("depth_16bit") << u"color_mode/depth_16bit.psd"_s;
}

void tst_PsdExporterLvglPngDepth::pngsAreEightBit()
{
    QFETCH(QString, psd);
    const QString path = zoo(psd);
    QVERIFY(!path.isEmpty());

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(path);
    const QImage truth = model.guiLayerTreeItemModel()->mergedImage().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!truth.isNull());

    auto exporter = QPsdExporterPlugin::plugin("LVGL");
    QVERIFY(exporter);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, tmp.path(), config));

    const auto pngs = QDir(tmp.filePath("images")).entryInfoList({ u"*.png"_s }, QDir::Files);
    QVERIFY(!pngs.isEmpty());
    QList<QImage> canvasSized;
    for (const QFileInfo &fi : pngs) {
        QFile f(fi.absoluteFilePath());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray head = f.read(26);
        QVERIFY2(head.size() >= 25, qPrintable(fi.fileName()));
        // IHDR: 8 signature + 4 length + 4 type + 4 width + 4 height, then the bit depth
        QVERIFY2(head.mid(12, 4) == "IHDR", qPrintable(fi.fileName()));
        QVERIFY2(static_cast<quint8>(head.at(24)) == 8,
                 qPrintable(u"%1 has %2 bits per channel"_s.arg(fi.fileName()).arg(static_cast<quint8>(head.at(24)))));
        QImage img(fi.absoluteFilePath());
        QVERIFY(!img.isNull());
        if (img.size() == truth.size())
            canvasSized.append(img.convertToFormat(QImage::Format_ARGB32));
    }

    // At least one layer image covering the canvas (the background layer)
    // matches the Photoshop-merged Image Data. Pixels transparent in either
    // image are skipped.
    if (canvasSized.isEmpty())
        QSKIP("no canvas-sized image was written");
    double best = 1e9;
    for (const QImage &img : std::as_const(canvasSized)) {
        qint64 sum = 0, n = 0;
        for (int y = 0; y < truth.height(); ++y) {
            const QRgb *a = reinterpret_cast<const QRgb *>(truth.constScanLine(y));
            const QRgb *b = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            for (int x = 0; x < truth.width(); ++x) {
                if (qAlpha(b[x]) < 255 || qAlpha(a[x]) < 255)
                    continue;
                sum += qAbs(qRed(a[x]) - qRed(b[x])) + qAbs(qGreen(a[x]) - qGreen(b[x]))
                     + qAbs(qBlue(a[x]) - qBlue(b[x]));
                n += 3;
            }
        }
        if (n > 0)
            best = qMin(best, double(sum) / double(n));
    }
    QVERIFY2(best < 4.0, qPrintable(u"best mean error %1"_s.arg(best)));
}

QTEST_MAIN(tst_PsdExporterLvglPngDepth)
#include "tst_psdexporter_lvgl_png_depth.moc"
