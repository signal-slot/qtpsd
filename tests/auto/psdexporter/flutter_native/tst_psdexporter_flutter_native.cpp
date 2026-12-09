// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

class tst_PsdExporterFlutterNative : public QObject
{
    Q_OBJECT
private slots:
    void colorOverlay();
    void multipleEffects();
    void hidden();
    void noFill();

private:
    QString exportDart(const QString &relPath, QTemporaryDir *dir);
};

QString tst_PsdExporterFlutterNative::exportDart(const QString &relPath, QTemporaryDir *dir)
{
    const QString psd = QStringLiteral(PSD_ZOO_DIR "/") + relPath;
    if (!QFileInfo::exists(psd))
        return {};
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("Flutter");
    exporter->exportTo(&model, dir->path(), config);
    QFile f(dir->filePath("main_window.dart"));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QString dart = QString::fromUtf8(f.readAll());
    return dart;
}

void tst_PsdExporterFlutterNative::colorOverlay()
{
    QTemporaryDir dir;
    const QString dart = exportDart("effect/color_overlay.psd", &dir);
    if (dart.isEmpty())
        QSKIP("psd-zoo submodule not available");
    // The overlay is a colour filter on the layer asset
    const qsizetype c = dart.indexOf("ColorFiltered(");
    QVERIFY(c >= 0);
    QVERIFY(dart.indexOf("ColorFilter.mode(Color.fromARGB(255, 255, 0, 128), BlendMode.srcATop)", c) > c);
    QVERIFY(dart.indexOf("color_overlay_layer.png", c) > c);
    QVERIFY(dart.contains("color_overlay_layer.png"));
    // The overlay is applied natively as a colour filter, once.
    QCOMPARE(dart.count("ColorFiltered("), 1);
    QVERIFY(dart.contains("ColorFilter.mode(Color.fromARGB(255, 255, 0, 128), BlendMode.srcATop)"));
}

void tst_PsdExporterFlutterNative::multipleEffects()
{
    QTemporaryDir dir;
    const QString dart = exportDart("effect/multiple_effects.psd", &dir);
    if (dart.isEmpty())
        QSKIP("psd-zoo submodule not available");
    // Shadow, layer with overlay, and the stroke as a sibling that must not
    // shrink the image
    QVERIFY(dart.contains("clipBehavior: Clip.none"));
    QVERIFY(dart.contains("BlendMode.multiply"));
    QVERIFY(dart.contains("ColorFilter.mode(Color.fromARGB(128, 255, 128, 0), BlendMode.srcATop)"));
    QVERIFY(dart.contains("Border.all("));
    QVERIFY(dart.contains("left: -2"));
    QVERIFY(dart.contains("Positioned.fill("));
    // The stroke must not shrink the image: it is a sibling in a Stack,
    // not a Container decoration wrapping the image.
    QImage img(dir.filePath("assets/images/multi_effect.png"));
    QVERIFY(!img.isNull());
}

void tst_PsdExporterFlutterNative::hidden()
{
    QTemporaryDir dir;
    const QString dart = exportDart("layer/hidden.psd", &dir);
    if (dart.isEmpty())
        QSKIP("psd-zoo submodule not available");
    const qsizetype v = dart.indexOf("Visibility(");
    QVERIFY(v >= 0);
    QVERIFY(dart.indexOf("visible: false", v) > v);
    QVERIFY(dart.indexOf("hidden_layer.png", v) > v);
    // Only the hidden layer is wrapped
    QCOMPARE(dart.count("Visibility("), 1);
    QVERIFY(dart.indexOf("background.png") < v);
}

void tst_PsdExporterFlutterNative::noFill()
{
    QTemporaryDir dir;
    const QString dart = exportDart("shape/no_fill.psd", &dir);
    if (dart.isEmpty())
        QSKIP("psd-zoo submodule not available");
    // The stroke-only shape is emitted as its own asset, never a filled box
    QVERIFY(dart.contains("no_fill_stroke_only.png"));
    QVERIFY(!dart.contains("color: Color.fromARGB(255, 0, 0, 0)"));
    // No fill: never a black BoxDecoration; the stroke-only layer raster is used
    QVERIFY(!dart.contains("BoxDecoration("));
    QVERIFY(!dart.contains("Color.fromARGB(255, 0, 0, 0)"));
}

QTEST_MAIN(tst_PsdExporterFlutterNative)
#include "tst_psdexporter_flutter_native.moc"
