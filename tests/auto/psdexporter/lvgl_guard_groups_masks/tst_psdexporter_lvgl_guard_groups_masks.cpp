// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include "lvglcapture.h"

using namespace Qt::StringLiterals;

// Scored guard of the LVGL export of the psd-zoo group/, mask/ and channel/
// files. Each file is exported, rendered with scripts/lvgl2png.sh (LVGL v9.4.0,
// tools/lvgl_capture) and scored against the Photoshop-merged Image Data.
// Without an lvgl_capture build the score part is skipped; the export checks
// (layers emitted, only allowed images) still run.
// QTPSD_LVGL_REPORT=1 prints every score and the reported attributes instead
// of asserting the floor.
class tst_LvglGuardGroupsMasks : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void capture_data();
    void capture();

private:
    QString m_zoo;
    QString m_root;
    QTemporaryDir m_out;
};

struct Row { const char *file; double floor; };

// Floors are the measured score minus 1.5 (0.5 for the native group Screen; Linux offscreen, LVGL v9.4.0 lvgl_capture);
// 0 marks a smoke-only row. The measured value is in the comment.
static const Row rows[] = {
    {"channel/alpha.psd", 98.5},  // measured 100.00
    {"channel/multiple_alpha.psd", 98.5},  // measured 100.00
    {"channel/selection.psd", 98.5},  // measured 100.00
    {"channel/spot_color.psd", 98.5},  // measured 100.00
    {"group/blend_clipped.psd", 98.5},  // measured 100.00
    {"group/blend_mode.psd", 36.82},  // measured 38.32
    {"group/blend_multiply.psd", 98.5},  // measured 100.00 (native group Multiply)
    {"group/blend_normal.psd", 98.5},  // measured 100.00
    {"group/deep_nesting_10.psd", 98.5},  // measured 100.00
    {"group/empty_group.psd", 98.5},  // measured 100.00
    {"group/group.psd", 98.5},  // measured 100.00
    {"group/group_closed.psd", 98.5},  // measured 100.00
    {"group/many_groups.psd", 98.5},  // measured 100.00
    {"group/nested_groups.psd", 98.5},  // measured 100.00
    {"group/nested_groups_blend.psd", 99.5},  // measured 100.00 (native group Screen)
    {"group/nesting_5_levels.psd", 98.5},  // measured 100.00
    {"group/opacity.psd", 66.95},  // measured 68.45
    {"group/pass_through_group.psd", 98.5},  // measured 100.00
    {"group/passthrough.psd", 98.5},  // measured 100.00
    {"group/siblings.psd", 98.5},  // measured 100.00
    {"group/with_vector_mask.psd", 98.5},  // measured 100.00
    {"mask/clipping_chain.psd", 98.5},  // measured 100.00 (native clip; was 37.21)
    {"mask/clipping_mask.psd", 98.5},  // measured 100.00 (native clip; was 26.01)
    {"mask/clipping_mask_chain.psd", 98.5},  // measured 100.00 (native clip; was 50.41)
    {"mask/density.psd", 98.5},  // measured 100.00
    {"mask/disabled.psd", 98.5},  // measured 100.00
    {"mask/feather.psd", 98.5},  // measured 100.00
    {"mask/mask.psd", 98.5},  // measured 100.00
    {"mask/mask_disabled.psd", 98.5},  // measured 100.00
    {"mask/mask_inverted.psd", 98.5},  // measured 100.00
    {"mask/multiple_layer_masks.psd", 98.5},  // measured 100.00
    {"mask/multiple_masks.psd", 0.95},  // measured 2.45
    {"mask/vector_mask_combined.psd", 0.95},  // measured 2.45
    {"mask/vector_mask_density.psd", 0},  // smoke only: measured 0.00
    {"mask/vector_mask_disabled.psd", 0},  // smoke only: measured 0.00
    {"mask/vector_mask_ellipse.psd", 0.95},  // measured 2.45
    {"mask/vector_mask_feather.psd", 41.19},  // measured 42.69
    {"mask/vector_mask_rectangle.psd", 1.3},  // measured 2.80
    {"mask/vector_mask_triangle.psd", 98.5},  // measured 100.00
};

void tst_LvglGuardGroupsMasks::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/group/group.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
    QVERIFY(m_out.isValid());
}

// The table covers every file of the three directories
void tst_LvglGuardGroupsMasks::coverage()
{
    QStringList onDisk;
    for (const QString &dir : { u"channel"_s, u"group"_s, u"mask"_s }) {
        const QStringList files = QDir(m_zoo + "/" + dir).entryList({ "*.psd" }, QDir::Files, QDir::Name);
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

void tst_LvglGuardGroupsMasks::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

// Visible leaf layers (own eye and all ancestors') that must be emitted, and
// the number of image layers that may write a file to images/
static void walk(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, bool shown,
                 int *visibleLeaves, int *imageLayers)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item)
            continue;
        const bool vis = shown && item->isVisible();
        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder:
            walk(model, index, vis, visibleLeaves, imageLayers);
            break;
        case QPsdAbstractLayerItem::Adjustment:
            break;
        default:
            // A layer without pixels (a group's end marker) is not emitted
            if (item->rect().isEmpty())
                break;
            if (item->type() == QPsdAbstractLayerItem::Image)
                ++*imageLayers;
            if (vis)
                ++*visibleLeaves;
        }
    }
}

void tst_LvglGuardGroupsMasks::capture()
{
    QFETCH(QString, file);
    QFETCH(double, floor);

    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");

    int visibleLeaves = 0;
    int imageLayers = 0;
    bool noLayers = false;
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        walk(model, QModelIndex(), true, &visibleLeaves, &imageLayers);
        noLayers = model.rowCount() == 0;
    }

    const QString work = m_out.filePath(QString(file).replace(u'/', u'_'));
    QDir().mkpath(work);
    const QString skip = LvglCapture::skipReason(m_root);
    const bool report = qEnvironmentVariableIsSet("QTPSD_LVGL_REPORT");

    LvglCapture::Score s;
    if (skip.isEmpty()) {
        s = LvglCapture::score(psd, work, m_root);
    } else {
        s.exportInfo = LvglCapture::exportLvgl(psd, work + "/export");
        s.exported = s.exportInfo.ok;
        s.imageCount = s.exportInfo.images.size();
        for (const auto &u : s.exportInfo.report)
            s.report.append(u.layerName + u": "_s + u.attribute);
    }
    QVERIFY2(s.exported, qPrintable(s.log));

    // Every visible non-adjustment layer is emitted as an object
    QFile code(work + "/export/main_screen.c");
    QVERIFY(code.open(QIODevice::ReadOnly));
    const QString c = QString::fromUtf8(code.readAll());
    const int created = c.count(u"_create("_s);
    if (!report)
        QVERIFY2(created >= visibleLeaves, qPrintable(u"%1: %2 objects for %3 visible layers"_s
                                                          .arg(file).arg(created).arg(visibleLeaves)));

    // images/ holds only the allowed images: image layers, or the merged
    // image of a PSD without layers; nothing is baked
    const int allowed = imageLayers + (noLayers ? 1 : 0);
    const QStringList unallowed = LvglCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer (image layer, linked image, pattern, LUT/weight, merged, export hint): "_s
                        + unallowed.join(u", "_s)));
    if (!report)
        QVERIFY2(s.imageCount <= allowed, qPrintable(u"%1: %2 images, %3 allowed (%4)"_s
                     .arg(file).arg(s.imageCount).arg(allowed).arg(s.exportInfo.images.join(u','))));

    if (report)
        qInfo().noquote() << "REPORT" << file << QDebug::toString(s.report);

    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    if (report) {
        qInfo().noquote() << "SCORE" << file << QString::number(s.score, 'f', 2)
                          << "images" << s.imageCount;
        return;
    }
    if (floor <= 0)
        return; // smoke only: must export and render without crashing
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(s.score).arg(floor)));
}

QTEST_MAIN(tst_LvglGuardGroupsMasks)
#include "tst_psdexporter_lvgl_guard_groups_masks.moc"
