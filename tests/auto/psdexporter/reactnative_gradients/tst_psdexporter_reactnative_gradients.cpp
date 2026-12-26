// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Scored guard of the React Native exporter's diamond and angle gradient
// fills (svgGeometricGradientPaint in
// src/plugins/psdexporter/reactnative/reactnative.cpp). react-native-svg
// has no diamond and no conic gradient, so both are native vector geometry
// in an SVG Pattern paint server that is the fill of the shape's path:
//  - a diamond is four quadrant paths, each filled with a LinearGradient
//    perpendicular to its diamond edge ("<id>q0".."<id>q3");
//  - an angle gradient is a fan of solid wedge paths around the centre.
// No image is written for a gradient (no raster of a fill), and the fill is
// no longer reported as omitted. Each file is exported, rendered with
// scripts/reactnative2png.sh and scored against the file's Photoshop Image
// Data (the only ground truth) with the metric of tst_psdexporter_similarity.
//
// structure() and scaled() need no toolchain. render() QSKIPs without the
// capture toolchain (tools/reactnative_capture, found via
// $CONNECTED_DEPS_DIR/reactnative_capture). QTPSD_REACTNATIVE_REPORT=1
// prints the scores instead of asserting the floors.
class tst_ReactNativeGradients : public QObject
{
    Q_OBJECT
private slots:
    void structure_data() { addRows(); }
    void structure();
    void render_data() { addRows(); }
    void render();
    void scaled();

private:
    static void addRows();
};

void tst_ReactNativeGradients::addRows()
{
    QTest::addColumn<QString>("file");
    // Fragments the export must contain
    QTest::addColumn<QStringList>("expects");
    QTest::addColumn<double>("floorScore");

    const QString pattern = u"<Pattern id=\"fill"_s;
    const QString quadrant = u"<LinearGradient id=\"fill"_s;
    const auto row = [](const char *file, double floorScore, const QStringList &expects) {
        QTest::newRow(file) << QString::fromLatin1(file) << expects << floorScore;
    };

    // Floors: the measured score minus about 1.5 points (measured 94.69,
    // 97.26, 98.29, 98.73; final_psd-zoo.tsv had 0.00, 0.28, 0.00, 2.03
    // with the fills omitted)
    row("fill/gradient_diamond.psd", 93.2, { pattern, quadrant });
    row("fill/gradient_interp_perceptual_diamond.psd", 95.7, { pattern, quadrant });
    row("fill/gradient_angle.psd", 96.8, { pattern });
    row("fill/gradient_interp_perceptual_angle.psd", 97.2, { pattern });
}

static QString readComponents(const QString &exportDir)
{
    QString all;
    QDirIterator it(exportDir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
            all += QString::fromUtf8(f.readAll());
    }
    return all;
}

static QString exportFile(const QString &file, const QString &dir, QSize targetSize, QString *reported, bool *ok)
{
    *ok = false;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = targetSize.isEmpty() ? model.size() : targetSize;
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    *ok = plugin->exportTo(&model, dir, config);
    *reported = ReactNativeReport::reported(plugin);
    return readComponents(dir);
}

void tst_ReactNativeGradients::structure()
{
    QFETCH(QString, file);
    QFETCH(QStringList, expects);
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u'/' + file))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString reported;
    bool exported = false;
    const QString tsx = exportFile(file, out.path(), {}, &reported, &exported);
    QVERIFY(exported);
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");

    // The gradient is vector geometry, never a raster: the only image is the
    // file's own Background pixel layer (an image layer)
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(name == u"background.png"_s, qPrintable(u"image written: "_s + name));
    }
    QVERIFY2(!tsx.contains(u"<SvgImage"_s), "an SVG image in a gradient fill");

    // The fill is drawn, not reported as omitted
    QVERIFY2(!reported.contains(u"gradient fill"_s), qPrintable(reported));

    // Every id is unique and every url(#id) refers to one
    static const QRegularExpression idRe(u" id=\"([^\"]+)\""_s);
    QSet<QString> ids;
    for (auto it = idRe.globalMatch(tsx); it.hasNext();) {
        const QString id = it.next().captured(1);
        QVERIFY2(!ids.contains(id), qPrintable(u"duplicate SVG id "_s + id));
        ids.insert(id);
    }
    static const QRegularExpression urlRe(u"url\\(#([^)]+)\\)"_s);
    for (auto it = urlRe.globalMatch(tsx); it.hasNext();) {
        const QString id = it.next().captured(1);
        QVERIFY2(ids.contains(id), qPrintable(u"url to a missing id "_s + id));
    }
    for (const QString &expect : expects)
        QVERIFY2(tsx.contains(expect), qPrintable(u"missing in the export: "_s + expect));
}

// The geometry follows the export scale (it is in layer pixels)
void tst_ReactNativeGradients::scaled()
{
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u"/fill/gradient_diamond.psd"_s))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString reported;
    bool exported = false;
    for (const QString &file : { u"fill/gradient_diamond.psd"_s, u"fill/gradient_angle.psd"_s }) {
        const QString tsx = exportFile(file, out.filePath(QFileInfo(file).baseName()), QSize(400, 400), &reported, &exported);
        QVERIFY(exported);
        QVERIFY2(tsx.contains(u"patternTransform=\"matrix(2 0 0 2 0 0)\""_s), qPrintable(tsx.left(2000)));
    }
}

void tst_ReactNativeGradients::render()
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

QTEST_MAIN(tst_ReactNativeGradients)
#include "tst_psdexporter_reactnative_gradients.moc"
