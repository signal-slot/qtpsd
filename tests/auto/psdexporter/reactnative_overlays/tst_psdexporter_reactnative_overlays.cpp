// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Scored guard of the React Native exporter's colour, gradient and pattern
// overlay effects.
//
// Photoshop paints the overlays over the layer's content, limited to its
// pixels. The exporter draws them natively with react-native-svg: on a shape
// layer as paths of the shape over its fill (fill="url(#gradientOverlay<id>)",
// "url(#patternOverlay<id>)" or a colour), on an image layer as a Rect in an
// Svg right above the Image, limited by an alpha Mask of the layer's own image
// when its pixels do not cover the layer rect. A blend mode React Native has
// is the mixBlendMode of such an Svg. The overlay is never baked: no image is
// written for it besides the tile of a pattern (the pattern's own pixels, as
// for a pattern fill), and the effect is not reported as omitted.
//
// Each file is exported, rendered with scripts/reactnative2png.sh and scored
// against the file's Photoshop Image Data (the only ground truth) with the
// metric of tst_psdexporter_similarity. structure() needs no toolchain;
// render() QSKIPs without the capture toolchain (tools/reactnative_capture,
// found via $CONNECTED_DEPS_DIR/reactnative_capture).
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting the floors.
class tst_ReactNativeOverlays : public QObject
{
    Q_OBJECT
private slots:
    void structure_data() { addRows(); }
    void structure();
    void render_data() { addRows(); }
    void render();

private:
    static void addRows();
};

void tst_ReactNativeOverlays::addRows()
{
    QTest::addColumn<QString>("file");
    // What the export must contain, space separated:
    //  "gradient"  an SVG gradient overlay paint
    //  "pattern"   an SVG pattern overlay paint
    //  "color"     a colour overlay Svg right above an image layer
    //  "blend:<m>" an overlay Svg with mixBlendMode '<m>'
    QTest::addColumn<QString>("expect");
    // The overlay that must not be reported as omitted
    QTest::addColumn<QString>("drawn");
    QTest::addColumn<double>("floorScore");

    // Floors: the scores measured against the files' Photoshop Image Data
    // minus about 1.5 points (measured score in the comment, before the
    // native overlays in parentheses)
    const auto row = [](const char *file, const char *expect, const char *drawn, double floorScore) {
        QTest::newRow(file) << QString::fromLatin1(file) << QString::fromLatin1(expect)
                            << QString::fromLatin1(drawn) << floorScore;
    };
    // Shape layers: a path of the shape over the fill
    row("effect/gradient_overlay_classic.psd", "gradient", "layer 'Rectangle 1': gradient overlay effect", 98.5); // 100.00 (33.91)
    row("effect/gradient_overlay_linear.psd", "gradient", "layer 'Rectangle 1': gradient overlay effect", 98.5); // 100.00 (33.91)
    row("effect/gradient_overlay_perceptual.psd", "gradient", "layer 'Rectangle 1': gradient overlay effect", 98.5); // 100.00 (33.91)
    row("effect/gradient_overlay_smooth.psd", "gradient", "layer 'Rectangle 1': gradient overlay effect", 98.5); // 100.00 (33.91)
    row("effect/gradient_overlay_stripes.psd", "gradient", "layer 'Rectangle 1': gradient overlay effect", 98.5); // 100.00 (33.91)
    row("effect/gradient_overlay_perceptual_radial.psd", "gradient", "layer 'Ellipse 1': gradient overlay effect", 98.3); // 99.87 (25.80)
    row("effect/pattern_overlay_angle.psd", "pattern", "layer 'Rectangle 1': pattern overlay effect", 98.4); // 99.96 (1.36)
    // Image layers: a Rect in an Svg above the Image. (The shared
    // saveLayerImage() still reports the gradient overlay of an image layer,
    // so only the colour overlays are checked as not reported.)
    row("effect/gradient_overlay.psd", "gradient", "", 98.5); // 100.00 (0.00)
    row("effect/gradient_overlay2.psd", "gradient", "", 98.5); // 100.00 (0.00)
    row("effect/color_overlay_blendmode.psd", "color blend:overlay", "layer 'ColorOverlayBlend': color overlay effect", 98.5); // 100.00 (55.44)
    row("effect/multiple_effects.psd", "color", "layer 'MultiEffect': color overlay effect", 97.8); // 99.30 (27.91)
}

static QString readComponents(const QString &exportDir)
{
    QString all;
    QDirIterator it(exportDir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
            all += QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    }
    return all;
}

void tst_ReactNativeOverlays::structure()
{
    QFETCH(QString, file);
    QFETCH(QString, expect);
    QFETCH(QString, drawn);
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u'/' + file))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));
    const QString reported = ReactNativeReport::reported(plugin);
    QCOMPARE(ReactNativeReport::reportFile(out.path()), reported);
    QCOMPARE(ReactNativeReport::compositeRasters(out.path()), QStringList());

    const QString tsx = readComponents(out.path());
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    QVERIFY2(!tsx.contains(u"< />"_s), "invalid empty element in the export");

    // The images of the layers (an <Image> source)
    QSet<QString> layerImages;
    static const QRegularExpression imageRe(u"<Image\\n\\s*source=\\{require\\('\\.\\./assets/images/([^']+)'\\)\\}"_s);
    for (auto m = imageRe.globalMatch(tsx); m.hasNext();)
        layerImages.insert(m.next().captured(1));
    // Every other image an overlay uses is a layer's own image (an alpha
    // mask) or a pattern tile
    static const QRegularExpression requireRe(u"require\\('\\.\\./assets/images/([^']+)'\\)"_s);
    for (auto m = requireRe.globalMatch(tsx); m.hasNext();) {
        const QString name = m.next().captured(1);
        QVERIFY2(QFileInfo::exists(out.filePath(u"assets/images/"_s + name)), qPrintable(name));
        QVERIFY2(layerImages.contains(name) || name.startsWith(u"pattern_"_s),
                 qPrintable(u"image written for an overlay: "_s + name));
    }
    // and nothing else is written: no baked overlay
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(layerImages.contains(name) || name.startsWith(u"pattern_"_s),
                 qPrintable(u"image written for an overlay: "_s + name));
    }

    for (const QString &marker : expect.split(u' ', Qt::SkipEmptyParts)) {
        if (marker == u"gradient"_s) {
            QVERIFY2(tsx.contains(u"fill=\"url(#gradientOverlay"_s), "no SVG gradient overlay");
        } else if (marker == u"pattern"_s) {
            QVERIFY2(tsx.contains(u"fill=\"url(#patternOverlay"_s), "no SVG pattern overlay");
            QVERIFY2(tsx.contains(u"<Pattern id=\"patternOverlay"_s), "no SVG Pattern definition");
        } else if (marker == u"color"_s) {
            static const QRegularExpression colorRe(u"<Svg [^>]*pointerEvents=\"none\"[^>]*>\\s*<Rect fill=\"#[0-9A-F]{6}\""_s);
            QVERIFY2(colorRe.match(tsx).hasMatch(), "no colour overlay Svg above the image");
        } else if (marker.startsWith(u"blend:"_s)) {
            const QString style = u"mixBlendMode: '%1'"_s.arg(marker.mid(6));
            QVERIFY2(tsx.contains(style), qPrintable(u"no "_s + style));
        } else {
            QFAIL(qPrintable(u"unknown marker "_s + marker));
        }
    }
    if (!drawn.isEmpty()) {
        QVERIFY2(!reported.split(u'\n').contains(drawn),
                 qPrintable(u"drawn natively but reported: "_s + drawn));
    }
}

void tst_ReactNativeOverlays::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));

    const QImage imageData = ReactNativeCapture::decodeImageData(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString error;
    const QImage captured = ReactNativeCapture::exportAndCapture(file, out.path(), &error);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), imageData.size());

    const double score = ReactNativeCapture::compareImages(imageData, captured);
    if (ReactNativeCapture::reportOnly()) {
        qInfo("%s: %.2f", qPrintable(file), score);
        return;
    }
    QVERIFY2(score >= floorScore, qPrintable(u"%1: %2% < floor %3%"_s.arg(file).arg(score, 0, 'f', 2).arg(floorScore)));
}

QTEST_MAIN(tst_ReactNativeOverlays)
#include "tst_psdexporter_reactnative_overlays.moc"
