// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include "lvglcapture.h"

using namespace Qt::StringLiterals;

// Scored guard for the LVGL export of the Photoshop-authored psd-zoo files of
// document/, canvas/ and misc/. Each file is exported, rendered with
// scripts/lvgl2png.sh (tools/lvgl_capture, LVGL v9.4.0) and scored against the
// Photoshop-merged Image Data with the metric of
// scripts/measure_exporter_similarity.sh (shared/lvglcapture.h). Without an
// LVGL capture build the score part is skipped; the export checks still run.
// Per row: the export succeeds, every visible non-adjustment layer is emitted
// as an LVGL object, images/ holds only allowed images (image layers; the
// merged image of a PSD without layers) and the score reaches the floor.
// Run with QTPSD_LVGL_REPORT=1 to print every score and the reported
// omissions instead of asserting the floor.
class tst_LvglGuardDocument : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void guard_data();
    void guard();

private:
    QString m_zoo;
    QString m_root;
    bool m_report = false;
};

struct Row { const char *file; double floor; };

// Floors are the measured score minus 0.5 (LVGL v9.4.0 through
// scripts/lvgl2png.sh, Linux offscreen); 0 is a smoke-only row
static const Row rows[] = {
    {"document/artboard.psd", 99.5}, // measured 100.00
    {"document/artboard_bg_black.psd", 99.5}, // measured 100.00
    {"document/artboard_bg_custom_color.psd", 99.5}, // measured 100.00
    {"document/artboard_bg_transparent.psd", 99.5}, // measured 100.00
    {"document/artboard_bg_white.psd", 99.5}, // measured 100.00
    {"document/artboard_different_backgrounds.psd", 99.5}, // measured 100.00
    {"document/artboard_with_text_and_adjustment.psd", 99.5}, // measured 100.00
    {"document/artboards_grid_four.psd", 99.5}, // measured 100.00
    {"document/artboards_three_sizes.psd", 99.5}, // measured 100.00
    {"document/artboards_two.psd", 99.5}, // measured 100.00
    {"document/blank_document.psd", 99.5}, // measured 100.00
    {"document/dpi_300.psd", 96.7}, // measured 97.27
    {"document/flattened.psd", 99.5}, // measured 100.00
    {"document/flattened_bg.psd", 99.5}, // measured 100.00
    {"document/foreground_background_color.psd", 99.5}, // measured 100.00
    {"document/frame_ellipse.psd", 99.5}, // measured 100.00
    {"document/frame_hidden.psd", 99.5}, // measured 100.00
    {"document/frame_inside_artboard.psd", 99.5}, // measured 100.00
    {"document/frame_overlapping_canvas_edge.psd", 99.5}, // measured 100.00
    {"document/frame_rect.psd", 99.5}, // measured 100.00
    {"document/frame_two.psd", 99.5}, // measured 100.00
    {"document/guides.psd", 99.5}, // measured 100.00
    {"document/guides_grid.psd", 99.5}, // measured 100.00
    {"document/guides_hv.psd", 99.5}, // measured 100.00
    {"document/guides_multiple.psd", 99.5}, // measured 100.00
    {"document/high_resolution.psd", 97.5}, // measured 98.04
    {"document/icc_adobe_rgb.psd", 99.5}, // measured 100.00
    {"document/icc_none.psd", 99.5}, // measured 100.00
    {"document/icc_prophoto_rgb.psd", 99.5}, // measured 100.00
    {"document/icc_srgb.psd", 99.5}, // measured 100.00
    {"document/pixel_aspect_nonsquare.psd", 99.5}, // measured 100.00
    {"document/resolution_150dpi.psd", 95.1}, // measured 95.69
    {"document/resolution_600dpi.psd", 99.2}, // measured 99.72
    {"document/resolution_96dpi.psd", 99.5}, // measured 100.00
    {"canvas/1024.psd", 99.5}, // measured 100.00
    {"canvas/1x1.psd", 99.5}, // measured 100.00
    {"canvas/1x1_rgb.psd", 99.5}, // measured 100.00
    {"canvas/4000.psd", 99.5}, // measured 100.00
    {"canvas/4000x3000.psd", 99.5}, // measured 100.00
    {"canvas/512.psd", 99.5}, // measured 100.00
    {"canvas/landscape.psd", 97.6}, // measured 98.12
    {"canvas/large.psd", 97.1}, // measured 97.63
    {"canvas/no_background.psd", 99.5}, // measured 100.00
    {"canvas/portrait.psd", 97.5}, // measured 98.05
    {"canvas/purple_bg.psd", 99.5}, // measured 100.00
    {"canvas/tall.psd", 99.5}, // measured 100.00
    {"canvas/transparent.psd", 99.5}, // measured 100.00
    {"canvas/transparent_background.psd", 99.5}, // measured 100.00
    {"canvas/wide.psd", 99.5}, // measured 100.00
    {"misc/complex_layout.psd", 99.4}, // measured 99.95
    {"misc/mixed_text_shape_raster.psd", 99.2}, // measured 99.77
    {"misc/normal_content.psd", 99.5}, // measured 100.00
};

struct Layers {
    int visibleLeaves = 0; // visible non-adjustment, non-folder layers with a rect
    int images = 0;        // image layers, hidden ones included
    int leaves = 0;        // every non-folder layer
};

static void walk(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, bool shown, Layers *out)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item)
            continue;
        const bool visible = shown && item->isVisible();
        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder:
            walk(model, index, visible, out);
            break;
        case QPsdAbstractLayerItem::Adjustment:
            break;
        default:
            ++out->leaves;
            if (item->type() == QPsdAbstractLayerItem::Image)
                ++out->images;
            if (visible && !item->rect().isEmpty())
                ++out->visibleLeaves;
        }
    }
}

void tst_LvglGuardDocument::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/document/guides.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
    m_report = qEnvironmentVariableIsSet("QTPSD_LVGL_REPORT");
}

// The table covers every file of document/, canvas/ and misc/
void tst_LvglGuardDocument::coverage()
{
    QStringList onDisk;
    for (const QString &dir : { u"document"_s, u"canvas"_s, u"misc"_s }) {
        const QStringList files = QDir(m_zoo + "/" + dir).entryList({ "*.psd", "*.psb" }, QDir::Files, QDir::Name);
        for (const QString &f : files)
            onDisk.append(dir + "/" + f);
    }
    QStringList listed;
    for (const Row &r : rows)
        listed.append(QString::fromLatin1(r.file));
    listed.sort();
    onDisk.sort();
    QCOMPARE(listed, onDisk);
}

void tst_LvglGuardDocument::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_LvglGuardDocument::guard()
{
    QFETCH(QString, file);
    QFETCH(double, floor);

    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    // The layers the exporter has to emit
    Layers layers;
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        QVERIFY(model.size().isValid());
        walk(model, QModelIndex(), true, &layers);
    }

    const QString skip = LvglCapture::skipReason(m_root);
    LvglCapture::Score s;
    LvglCapture::Export e;
    if (skip.isEmpty()) {
        s = LvglCapture::score(psd, tmp.path(), m_root);
        e = s.exportInfo;
        QVERIFY2(s.exported, qPrintable(s.log));
        QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    } else {
        e = LvglCapture::exportLvgl(psd, tmp.path() + "/export");
        QVERIFY2(e.ok, qPrintable(e.error));
    }

    // Every visible non-adjustment layer becomes an LVGL object of the root
    QFile c(tmp.path() + "/export/main_screen.c");
    QVERIFY(c.open(QIODevice::ReadOnly));
    const QString code = QString::fromUtf8(c.readAll());
    const qsizetype created = code.count(QRegularExpression(uR"(\blv_\w+_create\()"_s)) - 1; // minus root
    QVERIFY2(created >= layers.visibleLeaves,
             qPrintable(u"%1 visible layers, %2 objects"_s.arg(layers.visibleLeaves).arg(created)));

    // Nothing is baked: only image layers, or the merged image of a PSD without layers
    const int allowedImages = layers.leaves == 0 ? 1 : layers.images;
    const QStringList unallowed = LvglCapture::unallowedImages(psd, e.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer (image layer, linked image, pattern, LUT/weight, merged, export hint): "_s
                        + unallowed.join(u", "_s)));
    QVERIFY2(e.images.size() <= allowedImages,
             qPrintable(u"images/: %1 files for %2 image layers: %3"_s.arg(e.images.size()).arg(allowedImages)
                                .arg(e.images.join(u", "_s))));

    if (m_report) {
        QStringList omitted;
        for (const auto &u : std::as_const(e.report))
            omitted.append(u.layerName + u": "_s + u.attribute);
        qInfo().noquote() << "SCORE" << file << QString::number(s.score, 'f', 2)
                          << "omissions" << omitted.size() << "images" << e.images.size()
                          << "|" << omitted.join(u"; "_s);
        return;
    }
    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));
    if (floor <= 0)
        return; // smoke only: must export and render without crashing
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(s.score).arg(floor)));
}

QTEST_MAIN(tst_LvglGuardDocument)
#include "tst_psdexporter_lvgl_guard_document.moc"
