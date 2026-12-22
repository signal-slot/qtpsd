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
// a feather (mask/vector_mask_feather): Slint can only clip hard to a path,
// so the exporter draws such a layer into an image whose alpha holds the
// outside density and the feathered edge. Checks the generated .slint and
// compares the exported pixels, drawn as Slint would place them, with the
// Photoshop-merged Image Data over the whole canvas. Hard vector masks keep
// their native element.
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
    QTest::addColumn<QString>("layerImage");
    QTest::addColumn<double>("maxMean");
    QTest::addColumn<int>("maxDiff");
    // Measured against the Image Data: density 0.00 mean / 0 max, feather
    // 0.60 mean / 4 max (Gaussian edge rounding). The hard clip this
    // replaces scored 65.09 % (density: the fill outside the mask was
    // missing) and 92.32 % (feather: a hard edge) in the similarity metric.
    QTest::newRow("vector_mask_density") << u"mask/vector_mask_density.psd"_s
                                         << u"images/density_vector.png"_s << 0.5 << 4;
    QTest::newRow("vector_mask_feather") << u"mask/vector_mask_feather.psd"_s
                                         << u"images/feathered_vector.png"_s << 1.0 << 8;
}

void tst_PsdExporterSlintVectorMask::softMask()
{
    QFETCH(QString, file);
    QFETCH(QString, layerImage);
    QFETCH(double, maxMean);
    QFETCH(int, maxDiff);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString slint = exportFile(file, &dir);
    QVERIFY2(!slint.isEmpty(), qPrintable(file + u": export failed"_s));

    // The masked layer is an Image, not a hard-clipped native fill
    QVERIFY2(!slint.contains("background:"_L1) && !slint.contains(QRegularExpression(u"\\bPath \\{"_s)),
             qPrintable(file + u" should draw its soft vector mask as an image\n"_s + slint));
    QVERIFY2(slint.contains(u"@image-url(\"%1\")"_s.arg(layerImage)), qPrintable(slint));

    const QString psdPath = QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file);
    QPsdParser parser;
    parser.load(psdPath);
    const QImage truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile())
                             .convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!truth.isNull());

    QImage canvas(truth.size(), QImage::Format_ARGB32);
    canvas.fill(Qt::white);
    QPainter painter(&canvas);
    const QRegularExpression imageRe(
        u"Image \\{\\s*height: (-?[0-9.]+)px;[^}]*?source: @image-url\\(\"([^\"]+)\"\\);\\s*"
        "width: (-?[0-9.]+)px;\\s*x: (-?[0-9.]+)px;\\s*y: (-?[0-9.]+)px;"_s);
    QStringList sources;
    for (const auto &m : imageRe.globalMatch(slint)) {
        const QImage img(dir.filePath(m.captured(2)));
        QVERIFY2(!img.isNull(), qPrintable(m.captured(2)));
        const QRect rect(qRound(m.captured(4).toDouble()), qRound(m.captured(5).toDouble()),
                         qRound(m.captured(3).toDouble()), qRound(m.captured(1).toDouble()));
        QCOMPARE(img.size(), rect.size());
        painter.drawImage(rect.topLeft(), img);
        sources.append(m.captured(2));
    }
    painter.end();
    // the background and the masked layer
    QCOMPARE(sources.size(), 2);
    QVERIFY(sources.contains(layerImage));

    // The masked layer's image carries partial alpha (outside density or
    // feathered edge), not only 0 and 255
    {
        const QImage layer = QImage(dir.filePath(layerImage)).convertToFormat(QImage::Format_ARGB32);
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
}

QTEST_MAIN(tst_PsdExporterSlintVectorMask)
#include "tst_psdexporter_slint_vector_mask.moc"
