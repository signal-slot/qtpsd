// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's inner glow and satin.
//
// Both effects of a pixel layer are drawn natively with react-native-svg
// filter primitives (FeFlood, FeComposite, FeOffset, FeGaussianBlur,
// FeColorMatrix): an Svg of the layer box above the <Image> shows the layer
// PNG as an SvgImage whose filter draws only the effect's mask in its colour
// (the inner glow from the edge or the center, the satin as two offset copies
// of the alpha xor'ed, blurred and inverted), with the effect blend mode as
// mixBlendMode. The effect is never baked into an image: the export writes
// no image beyond the layer's own pixels. What the filter lacks (range,
// noise, jitter, contour, gradient glow, precise technique, a blend mode
// React Native lacks) is reported as "layer '<name>': <effect> effect
// <attribute>".
//
// Each file is exported, rendered with scripts/reactnative2png.sh and scored
// against the file's Photoshop Image Data (the only ground truth) with the
// metric of tst_psdexporter_similarity. structure() needs no toolchain;
// render() QSKIPs without the capture toolchain (tools/reactnative_capture,
// found via $CONNECTED_DEPS_DIR/reactnative_capture).
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting the floors.
class tst_ReactNativeGlow : public QObject
{
    Q_OBJECT
private slots:
    void structure_data() { addRows(); }
    void structure();
    void render_data() { addRows(); }
    void render();
    void componentGlow();

private:
    static void addRows();
};

void tst_ReactNativeGlow::addRows()
{
    QTest::addColumn<QString>("file");
    // The filter ids the export must contain ("innerGlow", "satin")
    QTest::addColumn<QStringList>("filters");
    // The mixBlendMode of the effect Svg ("" for none)
    QTest::addColumn<QString>("blend");
    // Exactly what is reported, sorted ("layer '<name>': <attribute>")
    QTest::addColumn<QStringList>("reported");
    QTest::addColumn<double>("floorScore");

    // Floors: the native scores measured against the files' Photoshop Image
    // Data minus about 1.5 points (the measured score in the comment; in
    // parentheses before the filters, when both effects were left out)
    QTest::newRow("effect/inner_glow.psd")
        << u"effect/inner_glow.psd"_s << QStringList{ u"innerGlow"_s } << u"screen"_s
        << QStringList{} << 98.3; // 99.83 (93.40)
    // The range is not 50%: drawn with the linear mapping, reported
    QTest::newRow("effect/inner_glow_center.psd")
        << u"effect/inner_glow_center.psd"_s << QStringList{ u"innerGlow"_s } << u"screen"_s
        << QStringList{ u"layer 'Inner Glow Center': inner glow effect range"_s } << 98.5; // 100.00 (15.30)
    QTest::newRow("effect/satin.psd")
        << u"effect/satin.psd"_s << QStringList{ u"satin"_s } << u"multiply"_s
        << QStringList{} << 98.5; // 99.98 (12.86)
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

void tst_ReactNativeGlow::structure()
{
    QFETCH(QString, file);
    QFETCH(QStringList, filters);
    QFETCH(QString, blend);
    QFETCH(QStringList, reported);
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

    // Reported exactly once each, in the report file too; the effects
    // themselves are not reported
    const QString report = ReactNativeReport::reported(plugin);
    QCOMPARE(ReactNativeReport::reportFile(out.path()), report);
    QStringList lines = report.split(u'\n', Qt::SkipEmptyParts);
    lines.sort();
    QCOMPARE(lines, reported);

    // Nothing is rasterized: no composite raster and no image beyond the
    // document background and the layer's own pixels
    QCOMPARE(ReactNativeReport::compositeRasters(out.path()), QStringList());
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    int imageFiles = 0;
    while (images.hasNext()) {
        images.next();
        ++imageFiles;
    }
    QCOMPARE(imageFiles, 2);

    const QString tsx = readComponents(out.path());
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    QVERIFY2(!tsx.contains(u"< />"_s), "invalid empty element in the export");
    QVERIFY2(tsx.contains(u"from 'react-native-svg'"_s), "react-native-svg is not imported");
    for (const QString &kind : std::as_const(filters)) {
        QVERIFY2(tsx.contains(u"<Filter id=\"%1"_s.arg(kind)), qPrintable(u"no filter "_s + kind));
        QVERIFY2(tsx.contains(u"filter=\"url(#%1"_s.arg(kind)), qPrintable(u"filter not applied: "_s + kind));
    }
    QVERIFY2(tsx.contains(u"<FeGaussianBlur"_s), "no blur");
    QVERIFY2(tsx.contains(u"<FeFlood"_s) && tsx.contains(u"<FeComposite"_s), "no coloured mask");
    if (filters.contains(u"satin"_s))
        QVERIFY2(tsx.contains(u"<FeOffset"_s) && tsx.contains(u"operator=\"xor\""_s), "no offset copies");
    if (!blend.isEmpty())
        QVERIFY2(tsx.contains(u"mixBlendMode: '%1'"_s.arg(blend)), qPrintable(u"no mixBlendMode "_s + blend));
}

void tst_ReactNativeGlow::render()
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

// A pixel layer exported as its own component keeps the Svg that draws its
// inner glow: the component's root holds both
void tst_ReactNativeGlow::componentGlow()
{
    const QString file = u"effect/inner_glow.psd"_s;
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u'/' + file))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    bool hinted = false;
    for (int i = 0; i < model.rowCount({}); ++i) {
        const QModelIndex index = model.index(i, 0, {});
        const auto *item = model.layerItem(index);
        if (item && item->name() == u"Inner Glow Layer"_s) {
            auto hint = model.layerHint(index);
            hint.type = QPsdExporterTreeItemModel::ExportHint::Component;
            hint.componentName = u"GlowComponent"_s;
            model.setLayerHint(index, hint);
            hinted = true;
        }
    }
    QVERIFY(hinted);

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));
    QCOMPARE(ReactNativeReport::reported(plugin), QString());
    QFile component(out.filePath(u"components/GlowComponent.tsx"_s));
    QVERIFY2(component.open(QIODevice::ReadOnly | QIODevice::Text), "no component written");
    const QString tsx = QString::fromUtf8(component.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    QVERIFY2(tsx.contains(u"<Filter id=\"innerGlow"_s), "the component lost the inner glow");
    QVERIFY2(tsx.contains(u"from 'react-native-svg'"_s), "the component does not import react-native-svg");
    QVERIFY2(tsx.contains(u"<Image"_s), "the component lost the image");
}

QTEST_MAIN(tst_ReactNativeGlow)
#include "tst_psdexporter_reactnative_glow.moc"
