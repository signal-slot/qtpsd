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
// files of fill/. Each file is exported with the ReactNative plugin, rendered
// with scripts/reactnative2png.sh (tools/reactnative_capture) and scored against
// the Photoshop-merged Image Data with the metric of
// scripts/measure_exporter_similarity.sh (reactnative_common/reactnativecapture.h).
// Per row: the export succeeds, assets/images holds only allowed images (image
// layers; the merged image of a PSD without layers) and the score reaches the
// floor. Without the capture toolchain the score part is skipped; the export
// checks still run. QTPSD_REACTNATIVE_REPORT=1 prints every score and the
// reported omissions instead of asserting the floor.
class tst_ReactNativeGuardFill : public QObject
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

// Floors are the measured score minus about 2 (React Native through
// scripts/reactnative2png.sh, headless); 0 is a smoke-only row. The comment
// of a row: the measured score.
static const Row rows[] = {
    {"fill/gradient_angle.psd", 98.0}, // measured 100.00
    {"fill/gradient_diamond.psd", 98.0}, // measured 100.00
    {"fill/gradient_dither.psd", 98.0}, // measured 100.00
    {"fill/gradient_interp_all_stacked.psd", 98.0}, // measured 100.00
    {"fill/gradient_interp_classic.psd", 98.0}, // measured 100.00
    {"fill/gradient_interp_classic_midpoint.psd", 98.0}, // measured 100.00
    {"fill/gradient_interp_linear.psd", 98.0}, // measured 100.00
    {"fill/gradient_interp_linear_reverse_dither.psd", 98.0}, // measured 100.00
    {"fill/gradient_interp_perceptual.psd", 98.0}, // measured 100.00
    {"fill/gradient_interp_perceptual_angle.psd", 98.0}, // measured 100.00
    {"fill/gradient_interp_perceptual_diamond.psd", 98.0}, // measured 100.00
    {"fill/gradient_interp_perceptual_radial.psd", 98.0}, // measured 100.00
    {"fill/gradient_interp_perceptual_reflected.psd", 98.0}, // measured 100.00
    {"fill/gradient_interp_perceptual_scale_offset.psd", 98.0}, // measured 100.00
    {"fill/gradient_interp_smooth.psd", 98.0}, // measured 100.00
    {"fill/gradient_interp_smooth_transparency.psd", 98.0}, // measured 100.00
    {"fill/gradient_interp_stripes.psd", 98.0}, // measured 100.00
    {"fill/gradient_interp_stripes_five.psd", 98.0}, // measured 100.00
    {"fill/gradient_interp_stripes_radial.psd", 98.0}, // measured 100.00
    {"fill/gradient_linear.psd", 98.0}, // measured 100.00
    {"fill/gradient_opacity_stops.psd", 98.0}, // measured 100.00
    {"fill/gradient_radial.psd", 98.0}, // measured 100.00
    {"fill/gradient_reflected.psd", 98.0}, // measured 100.00
    {"fill/gradient_three_stops.psd", 98.0}, // measured 100.00
    {"fill/multiple_solid_colors.psd", 98.0}, // measured 100.00
    {"fill/opacity.psd", 98.0}, // measured 100.00
    {"fill/opacity_1.psd", 98.0}, // measured 100.00
    {"fill/pattern.psd", 98.0}, // measured 100.00
    {"fill/pattern_angle_0.psd", 98.0}, // measured 100.00
    {"fill/pattern_angle_30.psd", 97.9}, // measured 99.97
    {"fill/pattern_angle_45_scale_50.psd", 97.9}, // measured 99.94
    {"fill/pattern_angle_negative_scale_200.psd", 98.0}, // measured 100.00
    {"fill/solid_color_fill.psd", 98.0}, // measured 100.00
    {"fill/vs_opacity.psd", 98.0}, // measured 100.00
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

void tst_ReactNativeGuardFill::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/fill/solid_color_fill.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("ReactNative"));
}

// The table covers every file of fill/
void tst_ReactNativeGuardFill::coverage()
{
    const QStringList files = QDir(m_zoo + "/fill").entryList({ "*.psd", "*.psb" }, QDir::Files, QDir::Name);
    QStringList onDisk;
    for (const QString &f : files)
        onDisk.append(u"fill/"_s + f);
    QStringList listed;
    for (const Row &r : rows)
        listed.append(QString::fromLatin1(r.file));
    listed.sort();
    onDisk.sort();
    QCOMPARE(listed, onDisk);
}

void tst_ReactNativeGuardFill::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_ReactNativeGuardFill::guard()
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
    while (it.hasNext()) {
        const QString name = QFileInfo(it.next()).fileName();
        if (!name.startsWith(u"pattern_"_s)) // pattern fills may write their tile
            images.append(name);
    }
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

QTEST_MAIN(tst_ReactNativeGuardFill)
#include "tst_psdexporter_reactnative_guard_fill.moc"
