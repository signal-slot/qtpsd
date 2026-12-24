// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtCore/QDirIterator>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

#include "policyfixtures.h"

using namespace Qt::StringLiterals;

// What the SwiftUI exporter keeps under the no-rasterization policy
// (docs/export_unsupported_inventory.md section 7): image layers stay
// Image assets (W1); text and shapes are native views with no image
// fallback (W3); a document without layers writes its merged image.
// Only the generated Swift text and the written assets are checked (no
// macOS/Xcode here). Report lines are not asserted: swiftui_unsupported and
// swiftui_policy do that.
class tst_PsdExporterSwiftUIKept : public QObject
{
    Q_OBJECT
private slots:
    void pixelLayerIsImageAsset();
    void textIsTextView();
    void shapesAreNativeViews_data();
    void shapesAreNativeViews();
    void noLayersWritesMergedImage();

private:
    struct Result {
        QString code;
        QStringList imageNames; // names in Image("...")
        QStringList pngs;       // asset PNG files
        QString root;
    };
    bool run(const QString &psd, const QString &outDir, Result *r);
    static QString assetPng(const QString &root, const QString &name);
};

bool tst_PsdExporterSwiftUIKept::run(const QString &psd, const QString &outDir, Result *r)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    auto *exporter = QPsdExporterPlugin::plugin("SwiftUI");
    if (!exporter) {
        qWarning() << "SwiftUI exporter is not available";
        return false;
    }
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!exporter->exportTo(&model, outDir, config))
        return false;

    r->root = outDir;
    QDirIterator it(outDir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString file = it.next();
        if (file.endsWith(u".swift"_s)) {
            QFile f(file);
            if (f.open(QIODevice::ReadOnly))
                r->code += QString::fromUtf8(f.readAll());
        } else if (file.endsWith(u".png"_s) && file.contains(u".imageset/"_s)) {
            r->pngs << file;
        }
    }
    static const QRegularExpression imageRe(uR"re(Image\("([^"]+)"\))re"_s);
    for (auto m = imageRe.globalMatch(r->code); m.hasNext();)
        r->imageNames << m.next().captured(1);
    return !r->code.isEmpty();
}

QString tst_PsdExporterSwiftUIKept::assetPng(const QString &root, const QString &name)
{
    return QDir(root).filePath(u"Assets.xcassets/Images/%1.imageset/%1.png"_s.arg(name));
}

void tst_PsdExporterSwiftUIKept::pixelLayerIsImageAsset()
{
    QTemporaryDir src, out;
    QVERIFY(src.isValid() && out.isValid());
    QString error;
    const QString psd = PolicyFixtures::writeMultiplyBlend(src.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    Result r;
    QVERIFY(run(psd, out.path(), &r));

    // (a) "Policy Pixel" is an Image("...") whose asset exists with its pixels
    QVERIFY2(!r.imageNames.isEmpty(), qPrintable(r.code));
    bool found = false;
    for (const QString &name : std::as_const(r.imageNames)) {
        const QImage image(assetPng(out.path(), name));
        if (image.isNull())
            continue;
        const QImage rgba = image.convertToFormat(QImage::Format_ARGB32);
        if (rgba.size() == QSize(PolicyFixtures::CanvasWidth, PolicyFixtures::CanvasHeight)
            && QColor(rgba.pixel(100, 100)) == PolicyFixtures::PixelLayerColor
            && QColor(rgba.pixel(0, 0)) == PolicyFixtures::PixelLayerColor
            && qAlpha(rgba.pixel(100, 100)) == 255) {
            found = true;
            break;
        }
    }
    QVERIFY2(found, qPrintable(r.code));
}

void tst_PsdExporterSwiftUIKept::textIsTextView()
{
    QTemporaryDir src, out;
    QVERIFY(src.isValid() && out.isValid());
    QString error;
    const QString psd = PolicyFixtures::writeTextStroke(src.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    Result r;
    QVERIFY(run(psd, out.path(), &r));

    // (b) a Text view with the content; (d) the only asset is the pixel layer's
    QVERIFY2(r.code.contains(u"Text(\"%1\")"_s.arg(QLatin1StringView(PolicyFixtures::TextContent))),
             qPrintable(r.code));
    QCOMPARE(r.imageNames.size(), 1);
    QCOMPARE(r.pngs.size(), 1);
}

void tst_PsdExporterSwiftUIKept::shapesAreNativeViews_data()
{
    QTest::addColumn<QString>("id");
    QTest::newRow("gradient_diamond") << QString::fromLatin1(PolicyFixtures::GradientDiamondId);
    QTest::newRow("gradient_angle") << QString::fromLatin1(PolicyFixtures::GradientAngleId);
    QTest::newRow("effects_shape") << QString::fromLatin1(PolicyFixtures::EffectsShapeId);
}

void tst_PsdExporterSwiftUIKept::shapesAreNativeViews()
{
    QFETCH(QString, id);
    QTemporaryDir src, out;
    QVERIFY(src.isValid() && out.isValid());
    QString error;
    const auto all = PolicyFixtures::writeAll(src.path(), &error);
    QVERIFY2(all.contains(id), qPrintable(error));
    Result r;
    QVERIFY(run(all.value(id), out.path(), &r));

    // (c) a native shape view for the shape layer, besides the pixel image
    static const QRegularExpression shapeRe(
            uR"(\b(Rectangle|RoundedRectangle|Ellipse|Circle|Path|Capsule)\b)"_s);
    QVERIFY2(shapeRe.match(r.code).hasMatch(), qPrintable(r.code));
    // (d) no image asset for the shape: only the ordinary pixel layer has one
    QCOMPARE(r.imageNames.size(), 1);
    QCOMPARE(r.pngs.size(), 1);
}

void tst_PsdExporterSwiftUIKept::noLayersWritesMergedImage()
{
    QTemporaryDir src, out;
    QVERIFY(src.isValid() && out.isValid());
    QString error;
    const QString psd = PolicyFixtures::writeNoLayers(src.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    Result r;
    QVERIFY(run(psd, out.path(), &r));

    // (e) the merged image is written as the one asset and shown by Image("...").
    // Known gap: the SwiftUI exporter walks the (empty) layer tree only and
    // writes nothing for a document without layers (no mergedImage() use, unlike
    // Slint, Flutter, LVGL and React Native). Fixing it needs a change in
    // swiftui.cpp, outside this test item; QEXPECT_FAIL turns into an XPASS
    // (a failure) once it is fixed, so the marker gets removed then.
    QEXPECT_FAIL("", "SwiftUI exporter does not write the merged image of a document without layers", Abort);
    QCOMPARE(r.pngs.size(), 1);
    QVERIFY2(!r.imageNames.isEmpty(), qPrintable(r.code));
    const QImage image(r.pngs.first());
    QVERIFY(!image.isNull());
    QCOMPARE(image.size(), QSize(PolicyFixtures::CanvasWidth, PolicyFixtures::CanvasHeight));
    const QImage rgba = image.convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(QColor(rgba.pixel(100, 100)), PolicyFixtures::NoLayersSquareColor);
    QCOMPARE(QColor(rgba.pixel(10, 10)), QColor(Qt::white));
}

QTEST_MAIN(tst_PsdExporterSwiftUIKept)
#include "tst_psdexporter_swiftui_kept.moc"
