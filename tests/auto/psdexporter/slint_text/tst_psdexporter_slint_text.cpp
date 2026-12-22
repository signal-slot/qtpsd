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

// Text Slint cannot express (scale, small caps, baseline shift, emoji, faux
// bold/italic) is drawn from the text layer's own raster as an Image; plain
// text stays a native, editable Text element.
class tst_PsdExporterSlintText : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void textOrImage_data();
    void textOrImage();
    void rotatedMatchesImageData();

private:
    QPsdExporterPlugin *plugin = nullptr;
};

void tst_PsdExporterSlintText::initTestCase()
{
    plugin = QPsdExporterPlugin::plugin("Slint");
    QVERIFY2(plugin, "Slint exporter plugin not found");
    QVERIFY2(QFile::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/text/align_left.psd"_L1)),
             "psd-zoo submodule is not checked out");
}

void tst_PsdExporterSlintText::textOrImage_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("raster");
    for (const char *name : {"align_left", "align_center", "align_right", "all_caps"})
        QTest::newRow(name) << u"text/%1.psd"_s.arg(QLatin1StringView(name)) << false;
    for (const char *name : {"horizontal_scale", "vertical_scale", "small_caps", "baseline_shift",
                             "faux_bold", "faux_italic", "emoji", "rotated",
                             // bold.psd and italic.psd use Photoshop's faux styles
                             "bold", "italic"})
        QTest::newRow(name) << u"text/%1.psd"_s.arg(QLatin1StringView(name)) << true;
}

void tst_PsdExporterSlintText::textOrImage()
{
    QFETCH(QString, file);
    QFETCH(bool, raster);

    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(plugin->exportTo(&model, dir.path(), config));

    QFile slintFile(dir.filePath(u"MainWindow.slint"_s));
    QVERIFY(slintFile.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString slint = QString::fromUtf8(slintFile.readAll());

    const QRegularExpression textRe(u"\\bText \\{"_s);
    const bool hasText = slint.contains(textRe);
    if (raster)
        QVERIFY2(!hasText, qPrintable(file + u" should be drawn from the layer raster"_s));
    else
        QVERIFY2(hasText, qPrintable(file + u" should stay a native Text"_s));
}

// text/rotated.psd: the rotated text layer is an Image whose pixels, drawn
// over the (white) background, match the Photoshop-merged Image Data.
void tst_PsdExporterSlintText::rotatedMatchesImageData()
{
    const QString psdPath = QFINDTESTDATA("../../3rdparty/psd-zoo/text/rotated.psd"_L1);
    QPsdParser parser;
    parser.load(psdPath);
    const QImage truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile())
                             .convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!truth.isNull());

    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psdPath);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(plugin->exportTo(&model, dir.path(), config));

    QFile slintFile(dir.filePath(u"MainWindow.slint"_s));
    QVERIFY(slintFile.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString slint = QString::fromUtf8(slintFile.readAll());

    QImage canvas(truth.size(), QImage::Format_ARGB32);
    canvas.fill(Qt::white);
    QPainter painter(&canvas);
    const QRegularExpression imageRe(
        u"Image \\{[^}]*?source: @image-url\\(\"([^\"]+)\"\\);[^}]*?x: (-?[0-9.]+)px;\\s*y: (-?[0-9.]+)px;"_s);
    int drawn = 0;
    for (const auto &m : imageRe.globalMatch(slint)) {
        const QImage img(dir.filePath(m.captured(1)));
        QVERIFY2(!img.isNull(), qPrintable(m.captured(1)));
        // the first Image is the opaque background; layers follow in order
        painter.drawImage(QPointF(m.captured(2).toDouble(), m.captured(3).toDouble()), img);
        ++drawn;
    }
    painter.end();
    QVERIFY(drawn >= 2);

    qint64 diff = 0;
    for (int y = 0; y < truth.height(); ++y) {
        const QRgb *a = reinterpret_cast<const QRgb *>(truth.constScanLine(y));
        const QRgb *b = reinterpret_cast<const QRgb *>(canvas.constScanLine(y));
        for (int x = 0; x < truth.width(); ++x)
            diff += qAbs(qRed(a[x]) - qRed(b[x])) + qAbs(qGreen(a[x]) - qGreen(b[x]))
                    + qAbs(qBlue(a[x]) - qBlue(b[x]));
    }
    const double mean = double(diff) / (3.0 * truth.width() * truth.height());
    qDebug() << "mean abs diff" << mean;
    QVERIFY2(mean < 0.5, qPrintable(u"mean abs difference %1"_s.arg(mean)));
}

QTEST_MAIN(tst_PsdExporterSlintText)
#include "tst_psdexporter_slint_text.moc"
