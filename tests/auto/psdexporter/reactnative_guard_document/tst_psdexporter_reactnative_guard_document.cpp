// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtPsdGui/QPsdAbstractLayerItem>

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Scored guard for the React Native export of the Photoshop-authored psd-zoo
// files of document/. Each file is exported with the ReactNative plugin, rendered
// with scripts/reactnative2png.sh (tools/reactnative_capture) and scored against
// the Photoshop-merged Image Data with the metric of
// scripts/measure_exporter_similarity.sh (reactnative_common/reactnativecapture.h).
// Per row: the export succeeds, assets/images holds only allowed images (image
// layers; the merged image of a PSD without layers) and the score reaches the
// floor. Without the capture toolchain the score part is skipped; the export
// checks still run. QTPSD_REACTNATIVE_REPORT=1 prints every score and the
// reported omissions instead of asserting the floor.
class tst_ReactNativeGuardDocument : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void guard_data();
    void guard();

private:
    QString m_zoo;
};

struct Row { const char *file; double floor; };

// Floors are the measured score minus 1.5 (React Native through
// scripts/reactnative2png.sh, headless); 0 is a smoke-only row. The comment
// of a row: measured score, image files, omissions reported.
static const Row rows[] = {
    {"document/artboard.psd", 98.5}, // measured 100.00, images 0, omissions 0: none
    {"document/artboard_bg_black.psd", 98.5}, // measured 100.00, images 0, omissions 0: none
    {"document/artboard_bg_custom_color.psd", 98.5}, // measured 100.00, images 0, omissions 0: none
    {"document/artboard_bg_transparent.psd", 98.5}, // measured 100.00, images 0, omissions 0: none
    {"document/artboard_bg_white.psd", 98.5}, // measured 100.00, images 0, omissions 0: none
    {"document/artboard_different_backgrounds.psd", 98.5}, // measured 100.00, images 0, omissions 0: none
    {"document/artboard_with_text_and_adjustment.psd", 98.5}, // measured 100.00, images 0, omissions 1: layer 'Grain 1': adjustment layer Grain
    {"document/artboards_grid_four.psd", 98.5}, // measured 100.00, images 0, omissions 0: none
    {"document/artboards_three_sizes.psd", 98.5}, // measured 100.00, images 0, omissions 0: none
    {"document/artboards_two.psd", 98.5}, // measured 100.00, images 0, omissions 0: none
    {"document/blank_document.psd", 98.5}, // measured 100.00, images 1, omissions 0: none
    {"document/dpi_300.psd", 95.4}, // measured 96.90, images 1, omissions 0: none
    {"document/flattened.psd", 98.5}, // measured 100.00, images 1, omissions 0: none
    {"document/flattened_bg.psd", 98.5}, // measured 100.00, images 1, omissions 0: none
    {"document/foreground_background_color.psd", 98.5}, // measured 100.00, images 2, omissions 0: none
    {"document/frame_ellipse.psd", 98.5}, // measured 100.00, images 1, omissions 0: none
    {"document/frame_hidden.psd", 98.5}, // measured 100.00, images 1, omissions 0: none
    {"document/frame_inside_artboard.psd", 98.5}, // measured 100.00, images 0, omissions 0: none
    {"document/frame_overlapping_canvas_edge.psd", 98.5}, // measured 100.00, images 1, omissions 0: none
    {"document/frame_rect.psd", 98.5}, // measured 100.00, images 1, omissions 0: none
    {"document/frame_two.psd", 98.5}, // measured 100.00, images 1, omissions 0: none
    {"document/guides.psd", 98.5}, // measured 100.00, images 1, omissions 0: none
    {"document/guides_grid.psd", 98.5}, // measured 100.00, images 1, omissions 0: none
    {"document/guides_hv.psd", 98.5}, // measured 100.00, images 2, omissions 0: none
    {"document/guides_multiple.psd", 98.5}, // measured 100.00, images 1, omissions 0: none
    {"document/high_resolution.psd", 97.0}, // measured 98.53, images 1, omissions 0: none
    {"document/icc_adobe_rgb.psd", 98.5}, // measured 100.00, images 2, omissions 0: none
    {"document/icc_none.psd", 98.5}, // measured 100.00, images 2, omissions 0: none
    {"document/icc_prophoto_rgb.psd", 98.5}, // measured 100.00, images 2, omissions 0: none
    {"document/icc_srgb.psd", 98.5}, // measured 100.00, images 2, omissions 0: none
    {"document/pixel_aspect_nonsquare.psd", 98.5}, // measured 100.00, images 2, omissions 0: none
    {"document/resolution_150dpi.psd", 94.0}, // measured 95.53, images 1, omissions 0: none
    {"document/resolution_600dpi.psd", 98.0}, // measured 99.50, images 1, omissions 0: none
    {"document/resolution_96dpi.psd", 98.5}, // measured 100.00, images 2, omissions 0: none
};

// Renders an export directory with scripts/reactnative2png.sh. (The shared
// ReactNativeCapture::exportAndCapture() refuses a PSD without layers, which
// the exporter still draws from the merged image.)
static QImage capture(const QString &exportDir, const QString &workDir, QString *error)
{
    const QString png = exportDir + QStringLiteral("/capture.png");
    QString script = qEnvironmentVariable("QTPSD_REACTNATIVE_CAPTURE_SCRIPT");
    if (script.isEmpty())
        script = QStringLiteral(REACTNATIVE_CAPTURE_SCRIPT);
    QProcess process;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    if (!env.contains(QStringLiteral("TMPDIR")))
        env.insert(QStringLiteral("TMPDIR"), workDir);
    process.setProcessEnvironment(env);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(QStandardPaths::findExecutable(QStringLiteral("bash")), { script, exportDir, png });
    if (!process.waitForStarted()) {
        *error = QStringLiteral("cannot start reactnative2png.sh");
        return {};
    }
    if (!process.waitForFinished(600000)) {
        process.kill();
        *error = QStringLiteral("reactnative2png.sh timed out");
        return {};
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        *error = QStringLiteral("reactnative2png.sh failed:\n") + QString::fromUtf8(process.readAll().right(4000));
        return {};
    }
    const QImage image(png);
    if (image.isNull())
        *error = QStringLiteral("no capture");
    return image;
}

struct Layers {
    int images = 0; // image layers, hidden ones included
    int leaves = 0; // every non-folder layer
};

static void walk(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, Layers *out)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item)
            continue;
        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder:
            walk(model, index, out);
            break;
        case QPsdAbstractLayerItem::Adjustment:
            break;
        default:
            ++out->leaves;
            if (item->type() == QPsdAbstractLayerItem::Image)
                ++out->images;
        }
    }
}

void tst_ReactNativeGuardDocument::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/document/artboard.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("ReactNative"));
}

// The table covers every file of document/
void tst_ReactNativeGuardDocument::coverage()
{
    const QStringList files = QDir(m_zoo + "/document").entryList({ "*.psd", "*.psb" }, QDir::Files, QDir::Name);
    QStringList onDisk;
    for (const QString &f : files)
        onDisk.append(u"document/"_s + f);
    QStringList listed;
    for (const Row &r : rows)
        listed.append(QString::fromLatin1(r.file));
    listed.sort();
    onDisk.sort();
    QCOMPARE(listed, onDisk);
}

void tst_ReactNativeGuardDocument::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_ReactNativeGuardDocument::guard()
{
    QFETCH(QString, file);
    QFETCH(double, floor);

    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");
    const bool report = ReactNativeCapture::reportOnly();

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    Layers layers;
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        QVERIFY(model.size().isValid());
        walk(model, QModelIndex(), &layers);
    }

    QPsdExporterPlugin *plugin = QPsdExporterPlugin::plugin("ReactNative");
    const QString exportDir = tmp.path() + "/export";
    QVERIFY(QDir().mkpath(exportDir));
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = model.size();
        QVERIFY2(plugin->exportTo(&model, exportDir, config), "ReactNative export failed");
    }
    QString skip;
    const bool haveToolchain = ReactNativeCapture::toolchainAvailable(&skip);
    QImage captured;
    if (haveToolchain) {
        QString error;
        captured = capture(exportDir, tmp.path(), &error);
        QVERIFY2(!captured.isNull(), qPrintable(error));
    }

    // Nothing is baked: only image layers, or the merged image of a PSD without layers
    QStringList images;
    QDirIterator it(exportDir + "/assets/images", QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        images.append(QFileInfo(it.next()).fileName());
    const int allowedImages = layers.leaves == 0 ? 1 : layers.images;
    QVERIFY2(ReactNativeReport::compositeRasters(exportDir, layers.leaves == 0).isEmpty(),
             qPrintable(u"composite raster: "_s + images.join(u", "_s)));
    QVERIFY2(images.size() <= allowedImages,
             qPrintable(u"assets/images: %1 files for %2 image layers: %3"_s.arg(images.size()).arg(allowedImages)
                                .arg(images.join(u", "_s))));

    double score = 0;
    if (haveToolchain) {
        const QImage truth = ReactNativeCapture::decodeImageData(psd);
        QVERIFY2(!truth.isNull(), "no Image Data");
        score = ReactNativeCapture::compareImages(truth, captured);
    }

    if (report) {
        const QString omitted = ReactNativeReport::reported(plugin).replace(u'\n', u"; "_s);
        qInfo().noquote() << "SCORE" << file << QString::number(score, 'f', 2)
                          << "images" << images.size() << "|" << omitted;
        return;
    }
    if (!haveToolchain)
        QSKIP(qPrintable(skip));
    if (floor <= 0)
        return; // smoke only: must export and render without crashing
    QVERIFY2(score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(score).arg(floor)));
}

QTEST_MAIN(tst_ReactNativeGuardDocument)
#include "tst_psdexporter_reactnative_guard_document.moc"
