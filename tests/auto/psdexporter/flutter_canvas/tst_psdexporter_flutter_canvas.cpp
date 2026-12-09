// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Canvas size and DPI handling of the Flutter exporter. The facts asserted
// (canvas size, text origin, font size in pixels) are decoded by qtpsd from
// the Photoshop-authored psd-zoo files; the generated Dart must carry them
// unchanged: the root SizedBox is the canvas, the background fills it, the
// font size is not scaled by the document resolution, and point text sits at
// the Photoshop origin without wrapping. The merged Image Data of the file is
// the pixel ground truth for the canvas size.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_PsdExporterFlutterCanvas : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void canvasText_data();
    void canvasText();
};

void tst_PsdExporterFlutterCanvas::initTestCase()
{
    if (QFINDTESTDATA("../../3rdparty/psd-zoo/canvas/landscape.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("Flutter"));
}

void tst_PsdExporterFlutterCanvas::canvasText_data()
{
    QTest::addColumn<QString>("psd");
    QTest::newRow("canvas/landscape") << "canvas/landscape.psd";
    QTest::newRow("canvas/portrait") << "canvas/portrait.psd";
    QTest::newRow("document/dpi_300") << "document/dpi_300.psd";
    QTest::newRow("document/resolution_150dpi") << "document/resolution_150dpi.psd";
}

static qreal number(const QString &dart, const QString &key, qsizetype from = 0)
{
    const QRegularExpression re(u"\\b"_s + key + u": (-?[0-9.]+),"_s);
    const auto m = re.match(dart, from);
    return m.hasMatch() ? m.captured(1).toDouble() : qQNaN();
}

void tst_PsdExporterFlutterCanvas::canvasText()
{
    QFETCH(QString, psd);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QFINDTESTDATA("../../3rdparty/psd-zoo/" + psd));

    // Facts decoded by qtpsd from the Photoshop-authored file
    const QSize canvas = model.size();
    QVERIFY(!canvas.isEmpty());
    QCOMPARE(model.guiLayerTreeItemModel()->mergedImage().size(), canvas);
    const QPsdTextLayerItem *text = nullptr;
    for (int i = 0; i < model.rowCount() && !text; ++i)
        text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(model.index(i, 0)));
    QVERIFY(text);
    QVERIFY(!text->runs().isEmpty());
    const qreal fontSize = text->runs().first().font.pointSizeF();
    QVERIFY(fontSize > 0);
    const QPointF origin = text->textOrigin();
    QCOMPARE(text->textType(), QPsdTextLayerItem::TextType::PointText);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto exporter = QPsdExporterPlugin::plugin("Flutter");
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = canvas;
    QVERIFY(exporter->exportTo(&model, dir.path(), config));
    QFile file(dir.filePath("main_window.dart"));
    QVERIFY(file.open(QFile::ReadOnly));
    const QString dart = QString::fromUtf8(file.readAll());

    // The root SizedBox is the canvas, whatever the resolution
    const qsizetype root = dart.indexOf("SizedBox("_L1);
    QVERIFY(root >= 0);
    QCOMPARE(number(dart, "width", root), canvas.width());
    QCOMPARE(number(dart, "height", root), canvas.height());

    // The background raster fills the canvas
    const qsizetype bg = dart.indexOf("Positioned("_L1);
    QVERIFY(bg >= 0);
    QCOMPARE(number(dart, "left", bg), 0.0);
    QCOMPARE(number(dart, "top", bg), 0.0);
    QCOMPARE(number(dart, "width", bg), canvas.width());
    QCOMPARE(number(dart, "height", bg), canvas.height());

    // The text: Photoshop pixel size (not scaled by the document dpi), left
    // edge at the text origin, one ascent above the baseline, never wrapped
    const qsizetype t = dart.indexOf("Text("_L1);
    QVERIFY(t >= 0);
    const qsizetype pos = dart.lastIndexOf("Positioned("_L1, t);
    QVERIFY(pos > bg);
    QCOMPARE(number(dart, "fontSize", t), fontSize);
    QCOMPARE(number(dart, "left", pos), origin.x());
    const qreal top = number(dart, "top", pos);
    const qreal ascent = origin.y() - top;
    QVERIFY2(ascent > 0.7 * fontSize && ascent < 1.2 * fontSize, qPrintable(QString::number(ascent)));
    QVERIFY(dart.contains("softWrap: false"_L1));
    QVERIFY(dart.contains("overflow: TextOverflow.visible"_L1));
    // the box is wide enough for the text Photoshop laid out
    QVERIFY(number(dart, "width", pos) >= text->bounds().width() - 1);
}

QTEST_MAIN(tst_PsdExporterFlutterCanvas)
#include "tst_psdexporter_flutter_canvas.moc"
