// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Flutter strikethrough geometry: the line the exporter draws next to the
// Text must be as thick as, and as far above the baseline as, the line in the
// Photoshop composite (the Image Data of text/strikethrough.psd), for the
// font size qtpsd decodes from the file (30 px).

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_FlutterTextStrikePosition : public QObject
{
    Q_OBJECT
private slots:
    void strike();
};

void tst_FlutterTextStrikePosition::strike()
{
    const QString file = QStringLiteral(PSD_ZOO_DIR "/text/strikethrough.psd");
    if (!QFileInfo::exists(file))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));

    // Photoshop's composite
    QPsdParser parser;
    parser.load(file);
    const auto imageData = parser.imageData();
    QVERIFY(imageData.width() > 0);
    QImage img = QtPsdGui::imageDataToImage(imageData, parser.fileHeader(), parser.colorModeData(), parser.iccProfile())
                     .convertToFormat(QImage::Format_ARGB32);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(file);
    const QPsdTextLayerItem *text = nullptr;
    for (int i = 0; i < model.rowCount(); ++i)
        if (const auto *t = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(model.index(i, 0))))
            text = t;
    QVERIFY(text);
    const auto runs = text->runs();
    QCOMPARE(runs.size(), 1);
    QVERIFY(runs.first().strikethrough);
    const double size = runs.first().font.pointSizeF();
    QCOMPARE(size, 30.0);

    // The line in the composite: the rows with the most ink hold the
    // line. Its per-row coverage is the median ink across the columns that
    // the line spans (glyph strokes crossing it are a minority of them).
    const QRect r = text->rect().intersected(img.rect());
    QVERIFY(!r.isEmpty());
    QList<double> rowInk;
    for (int y = r.top(); y <= r.bottom(); ++y) {
        double s = 0;
        for (int x = r.left(); x <= r.right(); ++x)
            s += 1.0 - qGray(img.pixel(x, y)) / 255.0;
        rowInk.append(s);
    }
    const int peak = std::max_element(rowInk.cbegin(), rowInk.cend()) - rowInk.cbegin();
    int x0 = r.right(), x1 = r.left();
    for (int x = r.left(); x <= r.right(); ++x) {
        if (1.0 - qGray(img.pixel(x, r.top() + peak)) / 255.0 > 0.3) {
            x0 = qMin(x0, x);
            x1 = qMax(x1, x);
        }
    }
    QVERIFY(x1 > x0);
    double thickness = 0, weighted = 0;
    for (int i = qMax(0, peak - 3); i <= qMin<int>(rowInk.size() - 1, peak + 3); ++i) {
        QList<double> ink;
        for (int x = x0; x <= x1; ++x)
            ink.append(1.0 - qGray(img.pixel(x, r.top() + i)) / 255.0);
        std::sort(ink.begin(), ink.end());
        const double c = ink.at(ink.size() / 8);
        thickness += c;
        weighted += c * (r.top() + i + 0.5);
    }
    QVERIFY(thickness > 0);
    const double psCentre = weighted / thickness;
    // Photoshop's line is 1.2 px thick (two rows at 153/255 = 0.6 each)
    QVERIFY2(qAbs(thickness * 1.0 - 1.2) < 0.5, qPrintable(QString::number(thickness)));

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, out.path(), config));
    QFile f(out.filePath("main_window.dart"));
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QString code = QString::fromUtf8(f.readAll());
    static const QRegularExpression re(
        u"Positioned\\(\\s*height: ([0-9.e+-]+),\\s*left: 0,\\s*right: 0,\\s*top: ([0-9.e+-]+),"_s);
    const auto m = re.match(code);
    QVERIFY2(m.hasMatch(), qPrintable(code));
    const double height = m.captured(1).toDouble();
    const double top = m.captured(2).toDouble();

    // Thickness: 0.04 em of the decoded size, as in the composite
    QVERIFY2(qAbs(height - 1.2) < 0.5, qPrintable(QString::number(height)));
    QVERIFY2(qAbs(height - thickness) < 0.5, qPrintable(QString::number(height)));

    // Centre: the box sits in the Positioned that holds the Text; its
    // centre in the canvas must be on the line's centre in the composite
    // (0.5 em above the baseline).
    static const QRegularExpression outerRe(
        u"top: ([0-9.e+-]+),\\s*width: [0-9.e+-]+,\\s*child: Align\\("_s);
    const auto o = outerRe.match(code);
    QVERIFY2(o.hasMatch(), qPrintable(code));
    const double outerTop = o.captured(1).toDouble();
    const double exportCentre = outerTop + top + height / 2;
    QVERIFY2(qAbs(exportCentre - psCentre) < 0.5,
             qPrintable(u"export centre %1 vs Photoshop %2"_s.arg(exportCentre).arg(psCentre)));
}

QTEST_MAIN(tst_FlutterTextStrikePosition)
#include "tst_psdexporter_flutter_text_strike_position.moc"
