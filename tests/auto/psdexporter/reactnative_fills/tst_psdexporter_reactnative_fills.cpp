// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QMutex>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's fills (shapeFill / outputSvgFill in
// src/plugins/psdexporter/reactnative/reactnative.cpp):
//  - solid fills stay a View backgroundColor or an SVG fill colour;
//  - gradient fills are react-native-svg LinearGradient / RadialGradient
//    paints with the sampled stops (interpolation, midpoints, opacity stops,
//    reverse, reflection as mirrored stops) and the geometry of the angle,
//    scale and offset, in a Defs whose ids are unique per layer;
//  - pattern fills are an SVG Pattern of the pattern image (allowed raster);
//  - what React Native cannot draw keeps the shape and leaves the attribute
//    out, reported as "reactnative exporter: layer '<name>': <attribute>":
//    Angle and Diamond gradients (no native construct: the fill is omitted,
//    so those rows score near 0, which is correct) and dither (ignored).
// Nothing is rasterized from the composite. Each file is exported, rendered
// with scripts/reactnative2png.sh and scored against the file's Photoshop
// Image Data (the only ground truth) with the metric of
// tst_psdexporter_similarity.
//
// structure() and scaled() need no toolchain. render() QSKIPs without the
// capture toolchain (tools/reactnative_capture, found via
// $CONNECTED_DEPS_DIR/reactnative_capture). QTPSD_REACTNATIVE_REPORT=1
// prints the scores instead of asserting the floors.
class tst_ReactNativeFills : public QObject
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

void tst_ReactNativeFills::addRows()
{
    QTest::addColumn<QString>("file");
    // The omissions the export must report ("layer '<name>': <attribute>"),
    // empty when it must report none
    QTest::addColumn<QStringList>("omissions");
    // Fragments the export must contain
    QTest::addColumn<QStringList>("expects");
    QTest::addColumn<double>("floorScore");

    const QString linear = u"<LinearGradient id=\"fill"_s;
    const QString radial = u"<RadialGradient id=\"fill"_s;
    const QString pattern = u"<Pattern id=\"fill"_s;
    const auto row = [](const char *file, double floorScore, const QStringList &expects, const QStringList &omissions = {}) {
        QTest::newRow(file) << QString::fromLatin1(file) << omissions << expects << floorScore;
    };

    // Floors: the scores measured with this exporter minus about half a point
    // (all of these measured 100.00 unless noted)
    row("fill/solid_color_fill.psd", 99.5, {});
    row("fill/multiple_solid_colors.psd", 99.5, {});
    row("fill/opacity.psd", 99.5, {});
    row("fill/opacity_1.psd", 99.5, {});
    row("fill/vs_opacity.psd", 99.5, {});

    row("fill/gradient_linear.psd", 99.5, { linear });
    row("fill/gradient_three_stops.psd", 99.5, { linear });
    row("fill/gradient_opacity_stops.psd", 99.5, { linear, u"stopOpacity={"_s });
    row("fill/gradient_reflected.psd", 99.5, { linear });
    row("fill/gradient_radial.psd", 99.5, { radial });
    row("fill/gradient_interp_all_stacked.psd", 99.5, { linear });
    row("fill/gradient_interp_classic.psd", 99.5, { linear });
    row("fill/gradient_interp_classic_midpoint.psd", 99.5, { linear });
    row("fill/gradient_interp_linear.psd", 99.5, { linear });
    row("fill/gradient_interp_perceptual.psd", 99.5, { linear });
    row("fill/gradient_interp_perceptual_radial.psd", 99.5, { radial });
    row("fill/gradient_interp_perceptual_reflected.psd", 99.5, { linear });
    row("fill/gradient_interp_perceptual_scale_offset.psd", 99.5, { radial });
    row("fill/gradient_interp_smooth.psd", 99.5, { linear });
    row("fill/gradient_interp_smooth_transparency.psd", 99.5, { linear, u"stopOpacity={"_s });
    row("fill/gradient_interp_stripes.psd", 99.5, { linear });
    row("fill/gradient_interp_stripes_five.psd", 99.5, { linear });
    row("fill/gradient_interp_stripes_radial.psd", 99.5, { radial });
    row("shape/gradient_fill.psd", 99.5, { linear });
    row("shape/gradient_fill_perceptual.psd", 99.5, { linear });
    row("shape/gradient_fill_stripes.psd", 99.5, { linear });
    row("layer/opacity_gradient.psd", 99.5, {});

    // Dither has no native equivalent: ignored and reported (100.00 each)
    row("fill/gradient_dither.psd", 99.5, { linear },
        { u"layer 'Dithered Gradient': gradient dither unsupported, ignored"_s });
    row("fill/gradient_interp_linear_reverse_dither.psd", 99.5, { linear },
        { u"layer 'Gradient Fill 1': gradient dither unsupported, ignored"_s });

    row("fill/pattern.psd", 99.5, { pattern });
    row("fill/pattern_angle_0.psd", 99.5, { pattern });
    row("fill/pattern_angle_30.psd", 99.5, { pattern, u"patternTransform=\"matrix("_s });   // 99.97
    row("fill/pattern_angle_45_scale_50.psd", 99.4, { pattern });                           // 99.94
    row("fill/pattern_angle_negative_scale_200.psd", 99.5, { pattern });
    row("psb/pattern_fill.psb", 99.5, { pattern });                                         // 99.97
    row("shape/pattern_fill_angle.psd", 99.5, { pattern });                                 // 99.97

    // No native construct: the fill is left out (0.00, 2.03, 0.00 and 0.28
    // measured; the floor only guards the export and the capture)
    row("fill/gradient_angle.psd", 0.0, {},
        { u"layer 'Angle Gradient': gradient fill type Angle unsupported, fill omitted"_s });
    row("fill/gradient_interp_perceptual_angle.psd", 0.0, {},
        { u"layer 'Gradient Fill 1': gradient fill type Angle unsupported, fill omitted"_s });
    row("fill/gradient_diamond.psd", 0.0, {},
        { u"layer 'Diamond Gradient': gradient fill type Diamond unsupported, fill omitted"_s });
    row("fill/gradient_interp_perceptual_diamond.psd", 0.0, {},
        { u"layer 'Gradient Fill 1': gradient fill type Diamond unsupported, fill omitted"_s });
}

// The omissions the exporter reports while exporting
static QMutex reportsMutex;
static QStringList reports;
static QtMessageHandler previousHandler = nullptr;
static void collectReports(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (type == QtWarningMsg && message.startsWith(u"reactnative exporter: layer '"_s)) {
        QMutexLocker locker(&reportsMutex);
        reports.append(message);
    }
    if (previousHandler)
        previousHandler(type, context, message);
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
    {
        QMutexLocker locker(&reportsMutex);
        reports.clear();
    }
    previousHandler = qInstallMessageHandler(collectReports);
    *ok = QPsdExporterPlugin::plugin("ReactNative")->exportTo(&model, dir, config);
    qInstallMessageHandler(previousHandler);
    previousHandler = nullptr;
    *reported = reports.join(u'\n');
    return readComponents(dir);
}

void tst_ReactNativeFills::structure()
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
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s) && name != u"merged.png"_s,
                 qPrintable(u"composite raster written: "_s + name));
    }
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
void tst_ReactNativeFills::scaled()
{
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u"/fill/gradient_linear.psd"_s))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString reported;
    bool exported = false;
    QString tsx = exportFile(u"fill/gradient_linear.psd"_s, out.filePath(u"linear"_s), QSize(400, 400), &reported, &exported);
    QVERIFY(exported);
    QVERIFY2(tsx.contains(u"gradientTransform=\"matrix(2 0 0 2 0 0)\""_s), qPrintable(tsx.left(2000)));

    tsx = exportFile(u"fill/pattern_angle_0.psd"_s, out.filePath(u"pattern"_s), QSize(400, 400), &reported, &exported);
    QVERIFY(exported);
    QVERIFY2(tsx.contains(u"patternTransform=\"matrix(2 0 0 2 "_s), qPrintable(tsx.left(2000)));
}

void tst_ReactNativeFills::render()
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

QTEST_MAIN(tst_ReactNativeFills)
#include "tst_psdexporter_reactnative_fills.moc"
