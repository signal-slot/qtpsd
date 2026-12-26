// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtPsdGui/QPsdAbstractLayerItem>

#include <QtCore/QDirIterator>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Scored guard for the React Native export of the psd-zoo shape/ files.
// Per file: (a) the export succeeds, (b) assets/images holds only allowed
// images (image layers, pattern tiles, the merged image of a PSD without
// layers; never a raster of a shape, text, fill or effect, nor a *_baked.*
// composite) and (c) the score of the capture against the Photoshop-merged
// Image Data (the only ground truth) stays at or above the floor.
// (a) and (b) need no toolchain; (c) QSKIPs without the capture toolchain
// (tools/reactnative_capture, $CONNECTED_DEPS_DIR/reactnative_capture).
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting them.
class tst_ReactNativeGuardShape : public QObject
{
    Q_OBJECT
private slots:
    void coverage();
    void scored_data() { addRows(); }
    void scored();

private:
    void addRows();
    static int countAllowedImages(const QPsdExporterTreeItemModel &model, const QModelIndex &parent);
};

// Floor = measured score - 1.5 (Linux headless, scripts/reactnative2png.sh);
// 0 marks smoke-only rows. The comment records the measured score, the
// omissions reported and the image files written.
struct Row {
    const char *file;
    double floor;
};
static const Row rows[] = {
    {"shape/circle.psd", 98.5}, // 100.00, 0 omissions, 1 image files
    {"shape/ellipse.psd", 98.5}, // 100.00, 0 omissions, 1 image files
    {"shape/ellipse_tall.psd", 98.5}, // 100.00, 0 omissions, 1 image files
    {"shape/ellipse_wide.psd", 98.5}, // 100.00, 0 omissions, 1 image files
    {"shape/gradient_fill.psd", 98.5}, // 100.00, 0 omissions, 1 image files
    {"shape/gradient_fill_perceptual.psd", 98.5}, // 100.00, 0 omissions, 1 image files
    {"shape/gradient_fill_stripes.psd", 98.5}, // 100.00, 0 omissions, 1 image files
    {"shape/multiple_on_layer.psd", 98.5}, // 100.00, 0 omissions, 1 image files
    {"shape/multiple_paths.psd", 98.5}, // 100.00, 0 omissions, 2 image files
    {"shape/no_fill.psd", 98.5}, // 100.00, 0 omissions, 1 image files
    {"shape/path_bezier.psd", 98.5}, // 100.00, 0 omissions, 2 image files
    {"shape/pattern_fill_angle.psd", 98.4}, // 99.97, 0 omissions, 1 image files
    {"shape/rect_full.psd", 98.5}, // 100.00, 0 omissions, 1 image files
    {"shape/rect_small.psd", 98.5}, // 100.00, 0 omissions, 1 image files
    {"shape/saved_path.psd", 98.5}, // 100.00, 0 omissions, 2 image files
    {"shape/square.psd", 98.5}, // 100.00, 0 omissions, 1 image files
    {"shape/stroke_gradient.psd", 98.5}, // 100.00, 0 omissions, 1 image files
    {"shape/stroke_gradient_perceptual.psd", 98.5}, // 100.00, 0 omissions, 1 image files
    {"shape/stroke_pattern_angle.psd", 98.4}, // 99.95, 0 omissions, 1 image files
    {"shape/vector_stroke.psd", 98.5}, // 100.00, 0 omissions, 1 image files
};

void tst_ReactNativeGuardShape::coverage()
{
    const QDir dir(QStringLiteral(PSD_ZOO_DIR "/shape"));
    if (!dir.exists())
        QSKIP("psd-zoo submodule is not checked out");
    QStringList expected;
    for (const QString &file : dir.entryList({ u"*.psd"_s, u"*.psb"_s }, QDir::Files, QDir::Name))
        expected.append(u"shape/"_s + file);
    QStringList listed;
    for (const Row &row : rows)
        listed.append(QString::fromLatin1(row.file));
    expected.sort();
    listed.sort();
    QVERIFY(!expected.isEmpty());
    QCOMPARE(listed, expected);
}

void tst_ReactNativeGuardShape::addRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &row : rows)
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << row.floor;
}

int tst_ReactNativeGuardShape::countAllowedImages(const QPsdExporterTreeItemModel &model, const QModelIndex &parent)
{
    int n = 0;
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex index = model.index(r, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item)
            continue;
        // Image layers and the pixels of a raster layer mask (layer data)
        if (item->type() == QPsdAbstractLayerItem::Image)
            ++n;
        if (!item->layerMask().isNull())
            ++n;
        if (item->type() == QPsdAbstractLayerItem::Folder)
            n += countAllowedImages(model, index);
    }
    return n;
}

void tst_ReactNativeGuardShape::scored()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    // (a) the export succeeds
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    int allowedImages = 0;
    bool layerless = false;
    QString exportDir;
    int omissions = 0;
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        QVERIFY2(!model.size().isEmpty(), "cannot load the file");
        layerless = model.rowCount() == 0;
        allowedImages = countAllowedImages(model, QModelIndex());
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = model.size();
        exportDir = tmp.path() + u"/export"_s;
        QVERIFY(QDir().mkpath(exportDir));
        auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
        QVERIFY2(plugin->exportTo(&model, exportDir, config), "export failed");
        omissions = plugin->unsupportedAttributes().size();
    }

    // (b) only allowed images: no composite raster, and apart from pattern
    // tiles never more image files than image layers plus raster layer masks
    QVERIFY2(ReactNativeReport::compositeRasters(exportDir, layerless).isEmpty(),
             qPrintable(ReactNativeReport::compositeRasters(exportDir, layerless).join(u", "_s)));
    QStringList images;
    QDirIterator it(exportDir + u"/assets/images"_s, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString name = QFileInfo(it.next()).fileName();
        if (!name.startsWith(u"pattern_"_s) && !(layerless && name == u"merged.png"_s))
            images.append(name);
    }
    QVERIFY2(images.size() <= allowedImages,
             qPrintable(u"%1: %2 image files for %3 allowed images (image layers, layer masks): %4"_s.arg(file).arg(images.size())
                        .arg(allowedImages).arg(images.join(u", "_s))));

    // (c) the score
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(u"score skipped: "_s + reason));
    const QImage imageData = ReactNativeCapture::decodeImageData(psd);
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");
    QString error;
    const QImage captured = ReactNativeCapture::exportAndCapture(file, tmp.path(), &error);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), imageData.size());
    const double score = ReactNativeCapture::compareImages(imageData, captured);
    if (ReactNativeCapture::reportOnly()) {
        // Not qInfo: Qt Test stops printing messages after its warning limit
        fprintf(stderr, "SCORE %s %.2f reports %d images %lld\n", qPrintable(file), score, omissions,
                static_cast<long long>(images.size()));
        return;
    }
    QVERIFY2(score >= floor, qPrintable(u"%1: %2 < floor %3"_s.arg(file).arg(score, 0, 'f', 2).arg(floor)));
}

QTEST_MAIN(tst_ReactNativeGuardShape)
#include "tst_psdexporter_reactnative_guard_shape.moc"
