// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include "lvglcapture.h"

using namespace Qt::StringLiterals;

// Scored guard for the LVGL export of the Photoshop-authored psd-zoo files of
// fill/ and shape/. Each file is exported, rendered with scripts/lvgl2png.sh
// (tools/lvgl_capture) and scored against the Photoshop-merged Image Data
// with the metric of scripts/measure_exporter_similarity.sh (shared/lvglcapture.h).
// Per row: the export succeeds, every visible layer is emitted in
// main_screen.c, images/ holds only allowed images, and the score is at or
// above the floor. Without an LVGL capture build the score part is skipped.
// Run with QTPSD_LVGL_REPORT=1 (and -maxwarnings 0, the PSD parser is noisy) to print every score and the reported
// unsupported attributes instead of asserting the floor.
class tst_LvglGuardFillsShapes : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void layers_data();
    void layers();
    void capture_data();
    void capture();

private:
    QString m_zoo;
    QTemporaryDir m_out;
    bool m_report = false;
};

struct Row { const char *file; double floor; };

// Floors are the measured score minus 0.5 (LVGL v9.4.0 through scripts/lvgl2png.sh, offscreen); 0 is smoke only.
static const Row rows[] = {
    {"fill/gradient_angle.psd", 99.5}, // measured 100.00
    {"fill/gradient_diamond.psd", 99.5}, // measured 100.00 (four native quadrant gradients)
    {"fill/gradient_dither.psd", 99.5}, // measured 100.00
    {"fill/gradient_interp_all_stacked.psd", 99.5}, // measured 100.00
    {"fill/gradient_interp_classic.psd", 99.5}, // measured 100.00
    {"fill/gradient_interp_classic_midpoint.psd", 99.5}, // measured 100.00
    {"fill/gradient_interp_linear.psd", 99.5}, // measured 100.00
    {"fill/gradient_interp_linear_reverse_dither.psd", 99.5}, // measured 100.00
    {"fill/gradient_interp_perceptual.psd", 99.5}, // measured 100.00
    {"fill/gradient_interp_perceptual_angle.psd", 99.5}, // measured 100.00
    {"fill/gradient_interp_perceptual_diamond.psd", 99.5}, // measured 100.00 (four native quadrant gradients)
    {"fill/gradient_interp_perceptual_radial.psd", 99.5}, // measured 100.00
    {"fill/gradient_interp_perceptual_reflected.psd", 99.5}, // measured 100.00
    {"fill/gradient_interp_perceptual_scale_offset.psd", 99.5}, // measured 100.00
    {"fill/gradient_interp_smooth.psd", 99.5}, // measured 100.00
    {"fill/gradient_interp_smooth_transparency.psd", 99.5}, // measured 100.00
    {"fill/gradient_interp_stripes.psd", 99.5}, // measured 100.00
    {"fill/gradient_interp_stripes_five.psd", 99.5}, // measured 100.00 (one solid lv_obj per stripe)
    {"fill/gradient_interp_stripes_radial.psd", 99.5}, // measured 100.00
    {"fill/gradient_linear.psd", 99.5}, // measured 100.00
    {"fill/gradient_opacity_stops.psd", 99.5}, // measured 100.00
    {"fill/gradient_radial.psd", 99.5}, // measured 100.00
    {"fill/gradient_reflected.psd", 99.5}, // measured 100.00
    {"fill/gradient_three_stops.psd", 99.5}, // measured 100.00
    {"fill/multiple_solid_colors.psd", 99.5}, // measured 100.00
    {"fill/opacity.psd", 99.5}, // measured 100.00
    {"fill/opacity_1.psd", 99.5}, // measured 100.00
    {"fill/pattern.psd", 99.5}, // measured 100.00 (tiled bg_image of the pattern tile, rotated and scaled by style transforms)
    {"fill/pattern_angle_0.psd", 99.5}, // measured 100.00 (tiled bg_image of the pattern tile, rotated and scaled by style transforms)
    {"fill/pattern_angle_30.psd", 99.40}, // measured 99.99 (tiled bg_image of the pattern tile, rotated and scaled by style transforms)
    {"fill/pattern_angle_45_scale_50.psd", 99.40}, // measured 99.98 (tiled bg_image of the pattern tile, rotated and scaled by style transforms)
    {"fill/pattern_angle_negative_scale_200.psd", 99.40}, // measured 99.92 (tiled bg_image of the pattern tile, rotated and scaled by style transforms)
    {"fill/solid_color_fill.psd", 99.5}, // measured 100.00
    {"fill/vs_opacity.psd", 99.5}, // measured 100.00
    {"shape/circle.psd", 99.5}, // measured 100.00
    {"shape/ellipse.psd", 99.5}, // measured 100.00
    {"shape/ellipse_tall.psd", 99.5}, // measured 100.00; vector-drawn ellipse on a premultiplied canvas (was 99.57, 88.00 as a stadium)
    {"shape/ellipse_wide.psd", 99.5}, // measured 100.00; vector-drawn ellipse on a premultiplied canvas (was 99.67, 88.89 as a stadium)
    {"shape/gradient_fill.psd", 99.5}, // measured 100.00
    {"shape/gradient_fill_perceptual.psd", 99.5}, // measured 100.00
    {"shape/gradient_fill_stripes.psd", 99.5}, // measured 100.00
    {"shape/multiple_on_layer.psd", 99.5}, // measured 100.00; vector-drawn path (was 3.31 as an empty object)
    {"shape/multiple_paths.psd", 99.5}, // measured 100.00
    {"shape/no_fill.psd", 99.5}, // measured 100.00
    {"shape/path_bezier.psd", 99.5}, // measured 100.00
    {"shape/pattern_fill_angle.psd", 99.5}, // measured 100.00 (tiled bg_image of the pattern tile, rotated and scaled by style transforms)
    {"shape/rect_full.psd", 99.5}, // measured 100.00
    {"shape/rect_small.psd", 99.5}, // measured 100.00
    {"shape/saved_path.psd", 99.5}, // measured 100.00
    {"shape/square.psd", 99.5}, // measured 100.00
    {"shape/stroke_gradient.psd", 99.5}, // measured 100.00; vector stroke gradient (was 90.88 with the gradient stroke reported)
    {"shape/stroke_gradient_perceptual.psd", 99.5}, // measured 100.00; vector stroke gradient on the box path (was 73.54 with the gradient stroke reported)
    {"shape/stroke_pattern_angle.psd", 99.40}, // measured 99.95; tiled pattern under a run-time mask of the stroke (was 89.45 with the pattern stroke reported)
    {"shape/vector_stroke.psd", 99.5}, // measured 100.00
};

void tst_LvglGuardFillsShapes::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/fill/solid_color_fill.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
    m_report = qEnvironmentVariableIsSet("QTPSD_LVGL_REPORT");
}

// The table covers every file of the two directories
void tst_LvglGuardFillsShapes::coverage()
{
    QStringList onDisk;
    for (const QString &dir : { u"fill"_s, u"shape"_s }) {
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

void tst_LvglGuardFillsShapes::layers_data()
{
    QTest::addColumn<QString>("file");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file);
}

// Export only: every visible layer is emitted and images/ holds only allowed images
void tst_LvglGuardFillsShapes::layers()
{
    QFETCH(QString, file);
    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QVERIFY(model.rowCount() > 0);

    int visible = 0;
    int allowedImages = 0;
    for (int row = 0; row < model.rowCount(); ++row) {
        const auto *item = model.layerItem(model.index(row, 0));
        QVERIFY(item);
        QVERIFY2(item->type() == QPsdAbstractLayerItem::Shape || item->type() == QPsdAbstractLayerItem::Image,
                 "unexpected layer type in a fill/shape file");
        if (!item->isVisible())
            continue;
        ++visible;
        if (item->type() == QPsdAbstractLayerItem::Image) {
            ++allowedImages; // image layer
        } else {
            const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
            if (!shape->vscgPatternId().isEmpty())
                ++allowedImages; // pattern fill tile
            if (!shape->strokePatternId().isEmpty())
                ++allowedImages; // pattern stroke tile
        }
        if (model.layerHint(model.index(row, 0)).type == QPsdExporterTreeItemModel::ExportHint::Merged)
            ++allowedImages; // marked as image by export hint
    }
    QVERIFY(visible > 0);

    const QString to = m_out.filePath(QString(file).replace(u'/', u'_'));
    const LvglCapture::Export e = LvglCapture::exportLvgl(psd, to);
    QVERIFY2(e.ok, qPrintable(e.error));

    QFile c(to + "/main_screen.c");
    QVERIFY(c.open(QIODevice::ReadOnly));
    const QString code = QString::fromUtf8(c.readAll());
    // Every visible layer owns an object (lv_obj, lv_image or lv_label ...)
    // besides the root the screen is created into.
    static const QRegularExpression create(uR"(lv_obj_t \* \w+ = lv_\w+_create\()"_s);
    const qsizetype objects = code.count(create);
    QVERIFY2(objects - 1 >= visible,
             qPrintable(u"%1: %2 visible layers, %3 objects emitted"_s.arg(file).arg(visible).arg(objects - 1)));

    const QStringList unallowed = LvglCapture::unallowedImages(psd, e.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer (image layer, linked image, pattern, LUT/weight, merged, export hint): "_s
                        + unallowed.join(u", "_s)));
    QVERIFY2(e.images.size() <= allowedImages,
             qPrintable(u"%1: %2 images written, %3 allowed (%4)"_s.arg(file).arg(e.images.size()).arg(allowedImages)
                            .arg(e.images.join(u", "_s))));
}

void tst_LvglGuardFillsShapes::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_LvglGuardFillsShapes::capture()
{
    QFETCH(QString, file);
    QFETCH(double, floor);

    const QString skip = LvglCapture::skipReason(QStringLiteral(PROJECT_ROOT));
    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));
    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");

    const QString work = m_out.filePath("capture_" + QString(file).replace(u'/', u'_'));
    const LvglCapture::Score s = LvglCapture::score(psd, work, QStringLiteral(PROJECT_ROOT));
    QVERIFY2(s.exported, qPrintable(s.log));
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));

    if (m_report) {
        qInfo().noquote() << "SCORE" << file << QString::number(s.score, 'f', 2)
                          << "reports" << s.report.size() << "images" << s.imageCount;
        for (const QString &r : s.report)
            qInfo().noquote() << "UNSUPPORTED" << file << r;
        return;
    }
    if (floor <= 0)
        return; // smoke only: must export and render without crashing
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(s.score).arg(floor)));
}

QTEST_MAIN(tst_LvglGuardFillsShapes)
#include "tst_psdexporter_lvgl_guard_fills_shapes.moc"
