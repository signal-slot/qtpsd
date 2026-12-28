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
// files of text/. Each file is exported with the ReactNative plugin, rendered
// with scripts/reactnative2png.sh (tools/reactnative_capture) and scored against
// the Photoshop-merged Image Data with the metric of
// scripts/measure_exporter_similarity.sh (reactnative_common/reactnativecapture.h).
// Per row: the export succeeds, assets/images holds only allowed images (image
// layers; the merged image of a PSD without layers) and the score reaches the
// floor. Without the capture toolchain the score part is skipped; the export
// checks still run. QTPSD_REACTNATIVE_REPORT=1 prints every score and the
// reported omissions instead of asserting the floor.
class tst_ReactNativeGuardText : public QObject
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

// Floors are the measured score minus 2 (React Native through
// scripts/reactnative2png.sh, headless); 0 is a smoke-only row. The comment
// of a row: measured score, image files, omissions reported.
static const Row rows[] = {
    {"text/align_center.psd", 95.0}, // measured 97.06, images 1, omissions 0: none
    // align_justify and justify_all are set line by line with Photoshop's
    // justified spacing (reactnative_text_paragraph): their glyphs lie within
    // half a pixel of the Image Data (were up to 3.75 px off, the last line of
    // justify_all unstretched), yet the metric scores the anti-aliased stems
    // half a pixel away lower than whole-pixel ones (were 97.25 and 97.50).
    {"text/align_justify.psd", 92.4}, // measured 94.48, images 1, omissions 0: none
    {"text/align_left.psd", 91.6}, // measured 93.63, images 1, omissions 0: none
    {"text/align_right.psd", 90.8}, // measured 92.88, images 1, omissions 0: none
    {"text/all_caps.psd", 77.9}, // measured 79.92, images 1, omissions 0: none
    {"text/anti_alias_crisp.psd", 93.7}, // measured 95.73, images 1, omissions 0: none
    {"text/anti_alias_none.psd", 97.8}, // measured 99.86, images 1, omissions 1: layer 'NoAA': anti-aliasing None
    {"text/anti_alias_sharp.psd", 92.3}, // measured 94.37, images 1, omissions 0: none
    {"text/anti_alias_smooth.psd", 95.1}, // measured 97.13, images 1, omissions 0: none
    {"text/anti_alias_strong.psd", 96.3}, // measured 98.32, images 1, omissions 1: layer 'Strong': anti-aliasing Strong
    {"text/baseline_shift.psd", 95.7}, // measured 97.73, images 1, omissions 0: none
    {"text/bold.psd", 84.4}, // measured 86.49, images 1, omissions 1: layer 'Bold': faux bold
    {"text/drop_shadow.psd", 97.9}, // measured 99.94, images 2, omissions 0: none
    {"text/emoji.psd", 34.1}, // measured 36.18, images 1, omissions 1: layer '😀🚀❤': color emoji glyphs
    {"text/faux_bold.psd", 80.8}, // measured 82.82, images 1, omissions 1: layer 'Faux Bold': faux bold
    {"text/faux_italic.psd", 84.4}, // measured 86.40, images 1, omissions 1: layer 'Faux Italic': faux italic
    {"text/horizontal_scale.psd", 73.0}, // measured 75.02, images 1, omissions 1: layer 'HScale': glyph scale
    {"text/hyphenation.psd", 94.8}, // measured 96.80, images 1, omissions 0: none
    {"text/indent_lr.psd", 93.5}, // measured 95.52, images 1, omissions 0: none
    {"text/italic.psd", 76.5}, // measured 78.54, images 1, omissions 1: layer 'Italic': faux italic
    {"text/justify_all.psd", 92.3}, // measured 94.37, images 1, omissions 0: none (see align_justify)
    {"text/large_font.psd", 94.3}, // measured 96.38, images 1, omissions 0: none
    {"text/leading.psd", 92.2}, // measured 94.26, images 1, omissions 0: none
    {"text/list_alpha_lower.psd", 89.9}, // measured 91.93, images 1, omissions 1: layer 'Apples Pears Plums': list marker
    {"text/list_alpha_upper.psd", 91.3}, // measured 93.30, images 1, omissions 1: layer 'Apples Pears Plums': list marker
    {"text/list_bullet.psd", 91.0}, // measured 93.07, images 1, omissions 1: layer 'Apples Pears Plums': list marker
    {"text/list_bullet_bold_font.psd", 77.9}, // measured 79.94, images 1, omissions 1: layer 'Apples Pears Plums': list marker
    {"text/list_bullet_centered.psd", 89.1}, // measured 91.17, images 1, omissions 1: layer 'One Two Three': list marker
    {"text/list_bullet_colored.psd", 88.7}, // measured 90.77, images 1, omissions 1: layer 'Red Green Blue': list marker
    {"text/list_bullet_paragraph_box.psd", 91.9}, // measured 93.99 with native list markers (97.39 when they were omitted; see reactnative_text_style), images 1, omissions 0: none
    {"text/list_bullet_three_tiers.psd", 89.9}, // measured 91.95, images 1, omissions 1: layer 'Food Fruit Apples Pears Bread': list marker
    {"text/list_bullet_with_effect.psd", 78.1}, // measured 80.13, images 1, omissions 1: layer 'Apples Pears Plums': list marker
    {"text/list_mixed_with_plain.psd", 91.8}, // measured 93.85, images 1, omissions 1: layer 'Steps Mix Bake Serve': list marker
    {"text/list_nested.psd", 91.4}, // measured 93.44, images 1, omissions 1: layer 'Fruit Apples Pears Bread': list marker
    {"text/list_numbered.psd", 89.3}, // measured 91.34, images 1, omissions 1: layer 'Apples Pears Plums': list marker
    {"text/list_numbered_long.psd", 91.0}, // measured 93.02, images 1, omissions 1: layer 'Item 1 Item 2 Item 3 Item 4 Item 5 Item 6 Item 7 Item 8 Item 9 ': list marker
    {"text/list_numbered_mixed_fonts.psd", 84.0}, // measured 86.03, images 1, omissions 1: layer 'Regular Bold Italic': list marker
    {"text/list_numbered_nested_alpha.psd", 90.9}, // measured 92.92, images 1, omissions 1: layer 'Plan Draft Review Build Ship': list marker
    {"text/list_numbered_paragraph_box.psd", 93.8}, // measured 95.88, images 1, omissions 1: layer 'Measure the flour and sugar into a bowl Stir until everything i': list marker
    {"text/list_numbered_zero_prefix.psd", 90.4}, // measured 92.40, images 1, omissions 1: layer 'Apples Pears Plums': list marker
    {"text/list_roman_lower.psd", 90.4}, // measured 92.43, images 1, omissions 1: layer 'Apples Pears Plums': list marker
    {"text/list_roman_upper.psd", 89.1}, // measured 91.15, images 1, omissions 1: layer 'Apples Pears Plums': list marker
    {"text/list_two_layers.psd", 91.8}, // measured 93.82, images 1, omissions 2: layer 'Apples Pears': list marker, layer 'First Second': list marker
    {"text/long_content.psd", 94.3}, // measured 96.30, images 1, omissions 0: none
    {"text/mixed_fonts.psd", 92.6}, // measured 94.63, images 1, omissions 0: none
    {"text/mixed_styles.psd", 93.8}, // measured 95.84, images 1, omissions 0: none
    {"text/multiline.psd", 91.8}, // measured 93.84, images 1, omissions 0: none
    {"text/multiple_text_layers.psd", 94.1}, // measured 96.18, images 1, omissions 0: none
    {"text/nobreak.psd", 98.0}, // measured 100.00, images 1, omissions 0: none
    {"text/on_shape.psd", 98.0}, // measured 100.00, images 1, omissions 0: none
    {"text/paragraph_box.psd", 94.9}, // measured 96.90, images 1, omissions 0: none
    {"text/paragraph_indent.psd", 95.9}, // measured 97.90, images 1, omissions 0: none
    {"text/paragraph_spacing.psd", 95.6}, // measured 97.60, images 1, omissions 0: none
    {"text/positioned.psd", 94.3}, // measured 96.36, images 1, omissions 0: none
    {"text/rasterized.psd", 98.0}, // measured 100.00, images 2, omissions 0: none
    {"text/rotated.psd", 61.5}, // measured 63.50, images 1, omissions 1: layer 'Rotated': text transform
    {"text/single_text_layer.psd", 89.2}, // measured 91.20, images 1, omissions 0: none
    {"text/small_caps.psd", 94.2}, // measured 96.22, images 1, omissions 0: none
    {"text/small_font.psd", 95.8}, // measured 97.82, images 1, omissions 0: none
    {"text/strikethrough.psd", 91.3}, // measured 93.33, images 1, omissions 0: none
    {"text/tracking.psd", 94.8}, // measured 96.85, images 1, omissions 0: none
    {"text/underline.psd", 88.0}, // measured 90.00, images 1, omissions 0: none
    {"text/vertical.psd", 89.5}, // measured 91.52, images 1, omissions 1: layer 'Vertical': vertical text
    {"text/vertical_scale.psd", 74.9}, // measured 76.92, images 1, omissions 1: layer 'VScale': glyph scale
    {"text/white_on_black.psd", 97.9}, // measured 99.95, images 0, omissions 0: none
    {"text/with_color.psd", 98.0}, // measured 100.00, images 1, omissions 0: none
    {"text/with_effect.psd", 97.9}, // measured 99.99, images 1, omissions 0: none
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

void tst_ReactNativeGuardText::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/text/align_center.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("ReactNative"));
}

// The table covers every file of text/
void tst_ReactNativeGuardText::coverage()
{
    const QStringList files = QDir(m_zoo + "/text").entryList({ "*.psd", "*.psb" }, QDir::Files, QDir::Name);
    QStringList onDisk;
    for (const QString &f : files)
        onDisk.append(u"text/"_s + f);
    QStringList listed;
    for (const Row &r : rows)
        listed.append(QString::fromLatin1(r.file));
    listed.sort();
    onDisk.sort();
    QCOMPARE(listed, onDisk);
}

void tst_ReactNativeGuardText::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_ReactNativeGuardText::guard()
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

QTEST_MAIN(tst_ReactNativeGuardText)
#include "tst_psdexporter_reactnative_guard_text.moc"
