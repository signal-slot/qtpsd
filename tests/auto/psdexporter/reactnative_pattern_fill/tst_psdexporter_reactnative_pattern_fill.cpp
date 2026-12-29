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

// Guard of the React Native exporter's pattern fills (outputSvgFill, the
// ShapeFill::Pattern branch, in src/plugins/psdexporter/reactnative/):
//  - a pattern fill layer / pattern-filled shape is an SVG Pattern in
//    userSpaceOnUse units whose tile is the pattern image (an allowed image
//    write), scaled by the pattern scale (tile width/height), rotated by the
//    angle (patternTransform) and anchored on the layer origin; the filled
//    shape itself stays a vector Path, never an image;
//  - the paints follow the export scale.
// No fault found: the measured scores are 99.94..100% on every pattern file.
// Pattern overlay and stroke patterns are other suites. Each file is scored
// against its Photoshop Image Data (the only ground truth).
//
// structure() and scaled() need no toolchain. render() QSKIPs without the
// capture toolchain (tools/reactnative_capture, found via
// $CONNECTED_DEPS_DIR/reactnative_capture). QTPSD_REACTNATIVE_REPORT=1
// prints the scores instead of asserting the floors.
class tst_ReactNativePatternFill : public QObject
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

void tst_ReactNativePatternFill::addRows()
{
    QTest::addColumn<QString>("file");
    // The omissions the export must report ("layer '<name>': <attribute>"),
    // empty when it must report none
    QTest::addColumn<QStringList>("omissions");
    // Fragments the export must contain
    QTest::addColumn<QStringList>("expects");
    QTest::addColumn<double>("floorScore");

    const QString pattern = u"<Pattern id=\"fill"_s;
    const QString units = u"patternUnits=\"userSpaceOnUse\""_s;
    const QString image = u"<SvgImage "_s;
    const auto row = [](const char *file, double floorScore, const QStringList &expects) {
        QTest::newRow(file) << QString::fromLatin1(file) << QStringList() << expects << floorScore;
    };

    // Floors: the measured score minus about half a point
    row("fill/pattern.psd", 99.5, { pattern, units, image });                // 100.00
    row("fill/pattern_angle_0.psd", 99.5, { pattern, units, image });        // 100.00
    row("fill/pattern_angle_30.psd", 99.5, { pattern, units, u"patternTransform=\"matrix(0.866 -0.5 0.5 0.866 0 0)\""_s }); // 99.97
    row("fill/pattern_angle_45_scale_50.psd", 99.4, { pattern, units, u"width={8} height={8}"_s,
        u"patternTransform=\"matrix(0.7071 -0.7071 0.7071 0.7071 0 0)\""_s });                          // 99.94
    row("fill/pattern_angle_negative_scale_200.psd", 99.5, { pattern, units, u"width={32} height={32}"_s,
        u"patternTransform=\"matrix(0.5 0.866 -0.866 0.5 0 0)\""_s });                                  // 100.00
    row("psb/pattern_fill.psb", 99.5, { pattern, units, image });                                         // 99.97
    // A shape not at the origin: the pattern stays anchored on the document
    row("shape/pattern_fill_angle.psd", 99.5, { pattern, units, u"patternTransform=\"matrix(0.866 -0.5 0.5 0.866 -19 -19)\""_s }); // 99.97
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

// Exports file with the given target size (the document size when empty);
// returns the components, the reports in *reported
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
    // unsupported_attributes.txt holds the same omissions, and is not
    // written when there are none
    const QString reportFile = ReactNativeReport::reportFile(dir);
    if (reportFile.isNull() != reported->isEmpty() || (!reported->isEmpty() && reportFile != *reported)) {
        qWarning().noquote() << "unsupported_attributes.txt differs from unsupportedAttributes():"
                             << reportFile << "vs" << *reported;
        *ok = false;
    }
    return readComponents(dir);
}

void tst_ReactNativePatternFill::structure()
{
    QFETCH(QString, file);
    QFETCH(QStringList, omissions);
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
    QVERIFY2(!tsx.contains(u"< />"_s), "invalid empty element in the export");

    // Nothing is rasterized from the composite; a pattern tile is allowed
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    int tiles = 0;
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s) && name != u"merged.png"_s,
                 qPrintable(u"composite raster written: "_s + name));
        if (name.startsWith(u"pattern_"_s))
            ++tiles;
    }
    QVERIFY2(tiles > 0, "no pattern tile image");
    // A gradient fill is never drawn as one of its colours
    QVERIFY2(!reported.contains(u"drawn in one colour"_s), qPrintable(reported));

    // Every SVG definition id is unique (ids are global in the DOM) and
    // every url(#id) refers to one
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
    // react-native-svg's Image is imported under its own name
    if (tsx.contains(u"<SvgImage"_s))
        QVERIFY(tsx.contains(u"Image as SvgImage"_s));

    if (omissions.isEmpty())
        QVERIFY2(reported.isEmpty(), qPrintable(u"unexpected omission: "_s + reported));
    for (const QString &omission : omissions)
        QVERIFY2(reported.contains(omission), qPrintable(u"not reported: "_s + omission + u"\nreported:\n"_s + reported));
    for (const QString &expect : expects)
        QVERIFY2(tsx.contains(expect), qPrintable(u"missing in the export: "_s + expect));
}

// The paints follow the export scale (the geometry is in layer pixels)
void tst_ReactNativePatternFill::scaled()
{
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u"/fill/pattern_angle_0.psd"_s))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString reported;
    bool exported = false;
    const QString tsx = exportFile(u"fill/pattern_angle_0.psd"_s, out.filePath(u"pattern"_s), QSize(400, 400), &reported, &exported);
    QVERIFY(exported);
    QVERIFY2(tsx.contains(u"patternTransform=\"matrix(2 0 0 2 "_s), qPrintable(tsx.left(2000)));
}

void tst_ReactNativePatternFill::render()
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

QTEST_MAIN(tst_ReactNativePatternFill)
#include "tst_psdexporter_reactnative_pattern_fill.moc"
