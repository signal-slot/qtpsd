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

// Guard of the React Native exporter's shape geometry and vector masks
// (outputShape / vectorMaskFill in src/plugins/psdexporter/reactnative/reactnative.cpp):
//  - rectangles and rounded rectangles are Views at the path rect
//    (path.rect is relative to the layer rect, which Photoshop grows by the
//    antialiased edge), grown by the part of the stroke outside the path,
//    with borderRadius for circular corners;
//  - other paths are a react-native-svg Path in layer coordinates, the Svg
//    reaching the path's right and bottom edge; every subpath is closed and
//    an even-odd path with several subpaths keeps fillRule="evenodd";
//  - a vector mask below full density or feathered is an SVG Mask of the
//    fill: white at the density share across the canvas, the path in white,
//    blurred by a FeGaussianBlur of the feather;
//  - what React Native cannot draw keeps the shape and leaves the attribute
//    out, reported as "<exporter> exporter: layer '<name>': <attribute>"
//    (gradient and pattern strokes here; those belong to the stroke items).
// Nothing is rasterized from the composite. Each file is exported, rendered
// with scripts/reactnative2png.sh and scored against the file's Photoshop
// Image Data (the only ground truth) with the metric of
// tst_psdexporter_similarity.
//
// structure() and scaled() need no toolchain. render() QSKIPs without the
// capture toolchain (tools/reactnative_capture, found via
// $CONNECTED_DEPS_DIR/reactnative_capture). QTPSD_REACTNATIVE_REPORT=1
// prints the scores instead of asserting the floors.
class tst_ReactNativeShapes : public QObject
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

void tst_ReactNativeShapes::addRows()
{
    QTest::addColumn<QString>("file");
    // Words of omissions the export must report for a layer
    // ("layer '<name>': ...<words>..."), empty when no row is required
    QTest::addColumn<QStringList>("omissions");
    // Fragments the export must contain
    QTest::addColumn<QStringList>("expects");
    QTest::addColumn<double>("floorScore");

    const auto row = [](const char *file, double floorScore, const QStringList &expects, const QStringList &omissions = {}) {
        QTest::newRow(file) << QString::fromLatin1(file) << omissions << expects << floorScore;
    };
    const QString vectorMask = u"<Mask id=\"vectorMask"_s;

    // Floors: the scores measured with this exporter minus about half a point
    // (all of these measured 100.00 unless noted)

    // Rectangles: Views at the path rect, not the layer rect; circles: an Svg Path (ellipse)
    row("shape/square.psd", 99.5, { u"left: 25,"_s, u"top: 25,"_s, u"width: 150,"_s, u"height: 150,"_s });
    row("shape/rect_small.psd", 99.5, { u"left: 80,"_s, u"width: 40,"_s, u"height: 40,"_s });
    row("shape/rect_full.psd", 99.5, {});
    row("shape/circle.psd", 99.5, { u"<Path"_s, u" C "_s });
    row("shape/ellipse.psd", 99.5, { u"<Path"_s, u" C "_s });
    // Centred 3 px strokes: the box is the path rect grown by half the width
    row("shape/vector_stroke.psd", 99.5, { u"left: 28.5,"_s, u"width: 143,"_s, u"borderWidth: 3,"_s });
    row("shape/no_fill.psd", 99.5, { u"left: 28.5,"_s, u"width: 143,"_s, u"borderWidth: 3,"_s });

    // Ellipses that are not circles: an Svg Path reaching the path's edge
    row("shape/ellipse_tall.psd", 99.5, { u"<Svg width={102} height={262}"_s, u"<Path"_s });
    row("shape/ellipse_wide.psd", 99.5, { u"<Path"_s });
    // Several shapes on one layer: each subpath closed, even-odd kept
    row("shape/multiple_on_layer.psd", 99.5, { u" Z M "_s, u"fillRule=\"evenodd\""_s });
    // Image layers (allowed rasters)
    row("shape/multiple_paths.psd", 99.5, {});
    row("shape/path_bezier.psd", 99.5, {});
    row("shape/saved_path.psd", 99.5, {});

    // Gradient and pattern fills are rn-fills'; guarded here for geometry
    row("shape/gradient_fill.psd", 99.5, {});
    row("shape/gradient_fill_perceptual.psd", 99.5, {});
    row("shape/gradient_fill_stripes.psd", 99.5, {});
    row("shape/pattern_fill_angle.psd", 99.4, {});                        // 99.97
    // Linear, radial and pattern strokes are SVG paints of the stroke
    // (reactnative_effects; 90.89, 72.79 and 89.45 while left out)
    const QString svgStroke = u"stroke=\"url(#stroke"_s;
    row("shape/stroke_gradient.psd", 99.5, { svgStroke });
    row("shape/stroke_gradient_perceptual.psd", 99.5, { svgStroke });
    row("shape/stroke_pattern_angle.psd", 99.4, { svgStroke });

    // Vector masks of fill layers
    row("mask/vector_mask_rectangle.psd", 99.5, { u"left: 30,"_s, u"width: 140,"_s });
    row("mask/vector_mask_ellipse.psd", 99.5, {});
    row("mask/vector_mask_combined.psd", 99.5, {});
    row("mask/vector_mask_disabled.psd", 99.5, {});
    row("mask/vector_mask_triangle.psd", 99.5, {});
    // 50 % density: the fill shows across the canvas at the density share
    // (66.72 before)
    row("mask/vector_mask_density.psd", 99.5, { vectorMask, u"fillOpacity={0.498}"_s,
                                                u"viewBox=\"-19 -19 200 200\""_s });
    // Feather 15: the mask path blurred with that sigma (92.38 before)
    row("mask/vector_mask_feather.psd", 99.5, { vectorMask, u"<FeGaussianBlur stdDeviation={15}"_s,
                                                u"filter=\"url(#vectorMaskFeather"_s });

    // Shapes in other contexts
    row("document/frame_rect.psd", 99.5, {});
    row("document/frame_ellipse.psd", 99.5, {});
    row("group/with_vector_mask.psd", 99.5, {});
    row("layer/transparency_shapes_layer.psd", 99.5, {});
    row("text/on_shape.psd", 99.5, {});
    row("misc/mixed_text_shape_raster.psd", 99.3, {});                    // 99.85
    row("misc/complex_layout.psd", 99.4, {});                             // 99.95
}

// The omissions the exporter reports while exporting
static QMutex reportsMutex;
static QStringList reports;
static QtMessageHandler previousHandler = nullptr;
static void collectReports(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (type == QtWarningMsg && message.contains(u" exporter: layer '"_s)) {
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
            all += QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    }
    return all;
}

// Exports file with the given target size (the document size when empty);
// returns the components, the reports in *reported
static QString exportFile(const QString &file, const QString &dir, QSize targetSize, QStringList *reported, bool *ok)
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
    *reported = reports;
    return readComponents(dir);
}

void tst_ReactNativeShapes::structure()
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
    QStringList reported;
    bool exported = false;
    const QString tsx = exportFile(file, out.path(), {}, &reported, &exported);
    QVERIFY(exported);
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    QVERIFY2(!tsx.contains(u"< />"_s), "invalid empty element in the export");
    const QString allReports = reported.join(u'\n');

    // Nothing is rasterized from the composite
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s) && name != u"merged.png"_s,
                 qPrintable(u"composite raster written: "_s + name));
    }
    // The vector mask of a shape is its geometry (and density/feather a
    // native SVG mask): never left out
    QVERIFY2(!allReports.contains(u"vector mask"_s), qPrintable(allReports));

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
    // Every react-native-svg element used is imported
    static const QRegularExpression importRe(u"import Svg, \\{([^}]*)\\} from 'react-native-svg'"_s);
    QStringList svgImports;
    for (auto it = importRe.globalMatch(tsx); it.hasNext();) {
        for (const QString &name : it.next().captured(1).split(u','))
            svgImports.append(name.trimmed());
    }
    for (const QString &type : { u"Mask"_s, u"Rect"_s, u"Filter"_s, u"FeGaussianBlur"_s, u"Path"_s, u"Defs"_s }) {
        static const QRegularExpression tagEnd(u"[\\s/>]"_s);
        const QRegularExpression used(u"<"_s + type + tagEnd.pattern());
        if (used.match(tsx).hasMatch())
            QVERIFY2(svgImports.contains(type), qPrintable(u"not imported: "_s + type));
    }

    for (const QString &words : omissions) {
        bool found = false;
        for (const QString &r : reported)
            found = found || r.contains(words);
        QVERIFY2(found, qPrintable(u"not reported: "_s + words + u"\nreported:\n"_s + allReports));
    }
    for (const QString &expect : expects)
        QVERIFY2(tsx.contains(expect), qPrintable(u"missing in the export: "_s + expect));
}

// The geometry follows the export scale
void tst_ReactNativeShapes::scaled()
{
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u"/shape/square.psd"_s))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QStringList reported;
    bool exported = false;
    QString tsx = exportFile(u"shape/square.psd"_s, out.filePath(u"square"_s), QSize(400, 400), &reported, &exported);
    QVERIFY(exported);
    for (const QString &expect : { u"left: 50,"_s, u"width: 300,"_s })
        QVERIFY2(tsx.contains(expect), qPrintable(expect + u'\n' + tsx.right(1000)));

    tsx = exportFile(u"mask/vector_mask_density.psd"_s, out.filePath(u"density"_s), QSize(400, 400), &reported, &exported);
    QVERIFY(exported);
    QVERIFY2(tsx.contains(u"viewBox=\"-38 -38 400 400\""_s), qPrintable(tsx.left(2000)));

    tsx = exportFile(u"mask/vector_mask_feather.psd"_s, out.filePath(u"feather"_s), QSize(400, 400), &reported, &exported);
    QVERIFY(exported);
    QVERIFY2(tsx.contains(u"<FeGaussianBlur stdDeviation={30}"_s), qPrintable(tsx.left(2000)));
}

void tst_ReactNativeShapes::render()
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

QTEST_MAIN(tst_ReactNativeShapes)
#include "tst_psdexporter_reactnative_shapes.moc"
