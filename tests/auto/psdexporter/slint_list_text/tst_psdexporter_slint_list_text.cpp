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

// Bulleted and numbered list paragraphs (psd-zoo text/list_*): a Slint Text
// draws neither the list markers nor their indent, and the items' paragraphs
// would be joined into one line, so a text layer with list items is drawn
// from its own layer raster. Checks the generated .slint and compares the
// fallback pixels, drawn over the exported background, with the
// Photoshop-merged Image Data in each Image's region.
class tst_PsdExporterSlintListText : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void listText_data();
    void listText();
    void plainTextStaysNative();

private:
    QString exportFile(const QString &file, QTemporaryDir *dir);
    QPsdExporterPlugin *plugin = nullptr;
};

static const char *const listFiles[] = {
    "list_alpha_lower", "list_alpha_upper", "list_bullet", "list_bullet_bold_font",
    "list_bullet_centered", "list_bullet_colored", "list_bullet_paragraph_box",
    "list_bullet_three_tiers", "list_bullet_with_effect", "list_mixed_with_plain",
    "list_nested", "list_numbered", "list_numbered_long", "list_numbered_mixed_fonts",
    "list_numbered_nested_alpha", "list_numbered_paragraph_box", "list_numbered_zero_prefix",
    "list_roman_lower", "list_roman_upper", "list_two_layers",
};

void tst_PsdExporterSlintListText::initTestCase()
{
    if (!QFile::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/text/list_bullet.psd"_L1)))
        QSKIP("psd-zoo submodule is not checked out");
    plugin = QPsdExporterPlugin::plugin("Slint");
    QVERIFY2(plugin, "Slint exporter plugin not found");
}

QString tst_PsdExporterSlintListText::exportFile(const QString &file, QTemporaryDir *dir)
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

void tst_PsdExporterSlintListText::listText_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("maxMean");
    for (const char *name : listFiles) {
        // The layer raster holds no layer effects: the drop shadow of
        // list_bullet_with_effect is missing from the fallback (measured
        // 16.4 mean abs difference; the others measure 2.3 to 4.7).
        const double maxMean = qstrcmp(name, "list_bullet_with_effect") == 0 ? 20.0 : 6.0;
        QTest::newRow(name) << u"text/%1.psd"_s.arg(QLatin1StringView(name)) << maxMean;
    }
}

void tst_PsdExporterSlintListText::listText()
{
    QFETCH(QString, file);
    QFETCH(double, maxMean);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString slint = exportFile(file, &dir);
    QVERIFY2(!slint.isEmpty(), qPrintable(file + u": export failed"_s));

    // No native Text: every list layer is an Image of its layer raster
    QVERIFY2(!slint.contains(QRegularExpression(u"\\bText \\{"_s)),
             qPrintable(file + u" should draw its list text from the layer raster"_s));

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
    QList<QRect> layerRects;
    for (const auto &m : imageRe.globalMatch(slint)) {
        const QImage img(dir.filePath(m.captured(2)));
        QVERIFY2(!img.isNull(), qPrintable(m.captured(2)));
        const QRect rect(qRound(m.captured(4).toDouble()), qRound(m.captured(5).toDouble()),
                         qRound(m.captured(3).toDouble()), qRound(m.captured(1).toDouble()));
        // drawn at its natural size: the exporter sizes each Image to its raster
        QCOMPARE(img.size(), rect.size());
        painter.drawImage(rect.topLeft(), img);
        layerRects.append(rect);
    }
    painter.end();
    // the opaque background first, then at least one list text layer
    QVERIFY2(layerRects.size() >= 2, qPrintable(file));
    layerRects.removeFirst();

    for (const QRect &r : std::as_const(layerRects)) {
        const QRect region = r.intersected(truth.rect());
        QVERIFY(!region.isEmpty());
        qint64 diff = 0;
        for (int y = region.top(); y <= region.bottom(); ++y) {
            const QRgb *a = reinterpret_cast<const QRgb *>(truth.constScanLine(y));
            const QRgb *b = reinterpret_cast<const QRgb *>(canvas.constScanLine(y));
            for (int x = region.left(); x <= region.right(); ++x)
                diff += qAbs(qRed(a[x]) - qRed(b[x])) + qAbs(qGreen(a[x]) - qGreen(b[x]))
                        + qAbs(qBlue(a[x]) - qBlue(b[x]));
        }
        const double mean = double(diff) / (3.0 * region.width() * region.height());
        qDebug() << file << region << "mean abs diff" << mean;
        // The layer raster differs from the merged composite in text
        // anti-aliasing (up to about 40 levels on edge pixels); the joined
        // native Text this replaces left whole items and markers out.
        QVERIFY2(mean < maxMean, qPrintable(u"%1 %2,%3 %4x%5: mean abs difference %6"_s
                                            .arg(file).arg(region.x()).arg(region.y())
                                            .arg(region.width()).arg(region.height()).arg(mean)));
    }
}

// Text without list items keeps a native Text element.
void tst_PsdExporterSlintListText::plainTextStaysNative()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString slint = exportFile(u"text/align_left.psd"_s, &dir);
    QVERIFY(!slint.isEmpty());
    QVERIFY(slint.contains(QRegularExpression(u"\\bText \\{"_s)));
}

QTEST_MAIN(tst_PsdExporterSlintListText)
#include "tst_psdexporter_slint_list_text.moc"
