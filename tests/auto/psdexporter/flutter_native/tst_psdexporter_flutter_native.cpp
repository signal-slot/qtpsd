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
    QVERIFY(dart.contains("color_overlay_layer.png"));
    // The overlay colour is applied to the layer's own pixels
    const qsizetype f = dart.indexOf("ColorFilter.mode(Color.fromARGB(255, 255, 0, 128), BlendMode.srcATop)");
    QVERIFY(f >= 0);
    QVERIFY(dart.indexOf("color_overlay_layer.png", f) > f);
}

void tst_PsdExporterFlutterNative::multipleEffects()
{
    QTemporaryDir dir;
    const QString dart = exportDart("effect/multiple_effects.psd", &dir);
    if (dart.isEmpty())
        QSKIP("psd-zoo submodule not available");
    // The stroke must not shrink the image: it is a sibling in a Stack,
    // not a Container decoration wrapping the image.
    QVERIFY(dart.contains("clipBehavior: Clip.none"));
    QVERIFY(dart.contains("Border.all("));
    QVERIFY(dart.contains("left: -2"));
    QVERIFY(dart.contains("Positioned.fill("));
    // Drop shadow, colour overlay and stroke are all present, shadow first
    const qsizetype shadow = dart.indexOf("BlendMode.multiply");
    const qsizetype overlay = dart.indexOf("Color.fromARGB(128, 255, 128, 0), BlendMode.srcATop");
    const qsizetype stroke = dart.indexOf("Color.fromARGB(255, 255, 255, 0)");
    QVERIFY(shadow >= 0 && overlay > shadow && stroke > overlay);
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
    // Without any fill there is no BoxDecoration colour (it would paint
    // black); the layer's own raster is drawn instead.
    QVERIFY(dart.contains("no_fill_stroke_only.png"));
    QVERIFY(!dart.contains("BoxDecoration("));
}

QTEST_MAIN(tst_PsdExporterFlutterNative)
#include "tst_psdexporter_flutter_native.moc"
