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
// files of effect/. Each file is exported with the ReactNative plugin, rendered
// with scripts/reactnative2png.sh (tools/reactnative_capture) and scored against
// the Photoshop-merged Image Data with the metric of
// scripts/measure_exporter_similarity.sh (reactnative_common/reactnativecapture.h).
// Per row: the export succeeds, assets/images holds only allowed images (image
// layers, pattern fill tiles; the merged image of a PSD without layers) and the score reaches the
// floor. Without the capture toolchain the score part is skipped; the export
// checks still run. QTPSD_REACTNATIVE_REPORT=1 prints every score and the
// reported omissions instead of asserting the floor.
class tst_ReactNativeGuardEffect : public QObject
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
// of a row: measured score, image files, omissions reported.
static const Row rows[] = {
    {"effect/color_overlay.psd", 98.0}, // measured 100.00, images 2, omissions 0: none
    {"effect/color_overlay_blendmode.psd", 53.4}, // measured 55.44, images 2, omissions 1: layer 'ColorOverlayBlend': color overlay effect
    {"effect/combined_3.psd", 95.7}, // measured 97.70, images 2, omissions 1: layer 'Multi Effects': outer glow effect
    {"effect/disabled.psd", 98.0}, // measured 100.00, images 2, omissions 0: none
    {"effect/drop_shadow.psd", 98.0}, // measured 100.00, images 2, omissions 0: none
    {"effect/drop_shadow_knockout.psd", 98.0}, // measured 100.00, images 2, omissions 0: none
    {"effect/drop_shadow_noise.psd", 98.0}, // measured 100.00, images 2, omissions 1: layer 'Noise': drop shadow effect noise
    {"effect/drop_shadow_spread.psd", 98.0}, // measured 100.00, images 2, omissions 0: none
    {"effect/global_light.psd", 98.0}, // measured 100.00, images 2, omissions 0: none
    {"effect/gradient_overlay.psd", 0}, // measured 0.00, images 2, omissions 1: layer 'Gradient Overlay Target': gradient overlay effect
    {"effect/gradient_overlay2.psd", 0}, // measured 0.00, images 2, omissions 1: layer 'GradOverlay': gradient overlay effect
    {"effect/gradient_overlay_classic.psd", 31.9}, // measured 33.91, images 1, omissions 1: layer 'Rectangle 1': gradient overlay effect
    {"effect/gradient_overlay_linear.psd", 31.9}, // measured 33.91, images 1, omissions 1: layer 'Rectangle 1': gradient overlay effect
    {"effect/gradient_overlay_perceptual.psd", 31.9}, // measured 33.91, images 1, omissions 1: layer 'Rectangle 1': gradient overlay effect
    {"effect/gradient_overlay_perceptual_radial.psd", 23.8}, // measured 25.80, images 1, omissions 1: layer 'Ellipse 1': gradient overlay effect
    {"effect/gradient_overlay_smooth.psd", 31.9}, // measured 33.91, images 1, omissions 1: layer 'Rectangle 1': gradient overlay effect
    {"effect/gradient_overlay_stripes.psd", 31.9}, // measured 33.91, images 1, omissions 1: layer 'Rectangle 1': gradient overlay effect
    {"effect/inner_glow.psd", 98.0}, // measured 99.83, images 2, omissions 0: none
    {"effect/inner_glow_center.psd", 98.0}, // measured 100.00, images 2, omissions 1: layer 'Inner Glow Center': inner glow effect range
    {"effect/inner_shadow.psd", 98.0}, // measured 100.00, images 2, omissions 0: none
    {"effect/knockout_deep.psd", 98.0}, // measured 100.00, images 3, omissions 0: none
    {"effect/knockout_shallow.psd", 98.0}, // measured 100.00, images 3, omissions 0: none
    {"effect/multiple_effects.psd", 25.9}, // measured 27.91, images 2, omissions 1: layer 'MultiEffect': color overlay effect
    {"effect/multiple_styled_layers.psd", 98.0}, // measured 100.00, images 4, omissions 0: none
    {"effect/outer_glow.psd", 98.0}, // measured 100.00, images 2, omissions 1: layer 'Outer Glow Layer': outer glow effect
    {"effect/outer_glow_spread.psd", 98.0}, // measured 100.00, images 2, omissions 1: layer 'GlowSpread': outer glow effect
    {"effect/pattern_overlay_angle.psd", 0}, // measured 1.36, images 1, omissions 1: layer 'Rectangle 1': pattern overlay effect
    {"effect/satin.psd", 98.0}, // measured 99.98, images 2, omissions 0: none
    {"effect/scaled.psd", 98.0}, // measured 100.00, images 2, omissions 0: none
    {"effect/stroke_center.psd", 98.0}, // measured 100.00, images 2, omissions 0: none
    {"effect/stroke_effect.psd", 98.0}, // measured 100.00, images 2, omissions 0: none
    {"effect/stroke_gradient.psd", 98.0}, // measured 100.00, images 2, omissions 1: layer 'GradStroke': stroke effect
    {"effect/stroke_gradient_smooth.psd", 98.0}, // measured 100.00, images 1, omissions 0: none
    {"effect/stroke_gradient_stripes.psd", 98.0}, // measured 100.00, images 1, omissions 0: none
    {"effect/stroke_inside.psd", 98.0}, // measured 100.00, images 2, omissions 0: none
    {"effect/stroke_outside.psd", 98.0}, // measured 100.00, images 2, omissions 0: none
    {"effect/stroke_pattern_angle.psd", 98.0}, // measured 99.97, images 1, omissions 0: none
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

void tst_ReactNativeGuardEffect::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/effect/color_overlay.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("ReactNative"));
}

// The table covers every file of effect/
void tst_ReactNativeGuardEffect::coverage()
{
    const QStringList files = QDir(m_zoo + "/effect").entryList({ "*.psd", "*.psb" }, QDir::Files, QDir::Name);
    QStringList onDisk;
    for (const QString &f : files)
        onDisk.append(u"effect/"_s + f);
    QStringList listed;
    for (const Row &r : rows)
        listed.append(QString::fromLatin1(r.file));
    listed.sort();
    onDisk.sort();
    QCOMPARE(listed, onDisk);
}

void tst_ReactNativeGuardEffect::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_ReactNativeGuardEffect::guard()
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
        if (!name.startsWith(u"pattern_"_s)) // pattern fill tiles are allowed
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

QTEST_MAIN(tst_ReactNativeGuardEffect)
#include "tst_psdexporter_reactnative_guard_effect.moc"
