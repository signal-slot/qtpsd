// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include "lvglcapture.h"

using namespace Qt::StringLiterals;

// Scored guard of the LVGL export of the psd-zoo text_warp/, smart/ and
// filter/ files. Per file: the export succeeds, every visible non-adjustment
// layer gets an LVGL object, warped text stays a label with "text warp"
// reported unless it is drawn through the warp itself, images/ holds only allowed images (image layers, which include
// smart objects and linked images), and the render of main_screen.c scores at
// or above the floor against the Photoshop-merged Image Data.
//
// The score part needs a tools/lvgl_capture build (QTPSD_LVGL_CAPTURE,
// LVGL_CAPTURE_ENV, $CONNECTED_DEPS_DIR/lvgl_capture_build) and skips without
// one. QTPSD_LVGL_REPORT=1 prints the scores. Floors are the measured score
// minus 0.5 (Linux offscreen, LVGL v9.4.0), 0 for smoke-only rows.
class tst_LvglGuardWarpSmartFilter : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void score_data();
    void score();

private:
    QString m_zoo;
    QString m_root;
};

namespace {

struct Counts {
    int objects = 0;   // visible, non-adjustment layers with bounds (folders included)
    int labels = 0;    // visible text layers
    int images = 0;    // image layers (visible or not)
    QStringList warped;
    QStringList warpedHidden;
};

void collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, bool shown, Counts *c)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item)
            continue;
        const bool visible = shown && item->isVisible();
        const auto type = item->type();
        if (type == QPsdAbstractLayerItem::Image)
            ++c->images;
        if (visible && type != QPsdAbstractLayerItem::Adjustment && (type == QPsdAbstractLayerItem::Folder || !item->rect().isEmpty()))
            ++c->objects;
        if (type == QPsdAbstractLayerItem::Text && visible && !item->rect().isEmpty()) {
            ++c->labels;
            if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(item); text && text->isWarped())
                c->warped << item->name();
        }
        if (type == QPsdAbstractLayerItem::Folder)
            collect(model, index, visible, c);
    }
}

QStringList zooFiles(const QString &zoo)
{
    QStringList files;
    for (const char *category : { "text_warp", "smart", "filter" }) {
        const QDir dir(zoo + u'/' + QLatin1String(category));
        for (const QString &f : dir.entryList({ u"*.psd"_s, u"*.psb"_s }, QDir::Files, QDir::Name))
            files << QLatin1String(category) + u'/' + f;
    }
    return files;
}

// Measured on Linux offscreen, LVGL v9.4.0 lvgl_capture; floor = measured - 0.5
// (0 for smoke-only rows). The measured value follows each row.
// ttfFloor (text_warp rows): the floor when the export loads the text's own
// font file through TinyTTF (fonts/ is not empty; Roboto on the measuring
// host), measured the same way. Each glyph is then a label of its own whose
// coverage is computed at run time through the warp (main_screen_warp_mesh)
// and "text warp" is not reported, except for vdistort, whose geometry is
// unknown. The other floor is measured with QTPSD_LVGL_TTF_FONTS=0 (built-in
// Montserrat): each glyph is a label placed, turned and scaled along the
// warp (main_screen_warp_text), the bending inside a glyph stays left out
// and "text warp" stays reported.
struct Row { const char *file; double floor; double ttfFloor = -1; };
const Row rows[] = {
    { "filter/add_noise.psd", 99.5 }, // measured 100.00
    { "filter/emboss.psd", 99.5 }, // measured 100.00
    { "filter/gaussian_blur.psd", 99.5 }, // measured 100.00
    { "filter/median.psd", 99.5 }, // measured 100.00
    { "filter/motion_blur.psd", 99.5 }, // measured 100.00
    { "filter/radial_blur.psd", 99.5 }, // measured 100.00
    { "filter/spherize.psd", 99.5 }, // measured 100.00
    { "filter/twirl.psd", 99.5 }, // measured 100.00
    { "filter/unsharp_mask.psd", 99.5 }, // measured 100.00
    { "smart/filter_blur.psd", 99.5 }, // measured 100.00
    { "smart/filter_gaussian_20.psd", 99.5 }, // measured 100.00
    { "smart/filter_motion_blur.psd", 99.5 }, // measured 100.00
    { "smart/filter_multiple.psd", 99.5 }, // measured 100.00
    { "smart/filter_noise.psd", 99.5 }, // measured 100.00
    { "smart/filter_sharpen.psd", 99.5 }, // measured 100.00
    { "smart/filter_stack.psd", 99.5 }, // measured 100.00
    { "smart/object_embedded.psd", 99.5 }, // measured 100.00
    { "smart/object_linked.psd", 99.5 }, // measured 100.00
    { "text_warp/arc.psd", 88.5, 98.9 }, // measured 88.98; 99.41 with the font file
    { "text_warp/arclower.psd", 77.4, 99.3 }, // measured 77.91; 99.85 with the font file
    { "text_warp/arcupper.psd", 79.0, 99.2 }, // measured 79.49; 99.77 with the font file
    { "text_warp/bulge.psd", 81.9, 99.2 }, // measured 82.37; 99.76 with the font file
    { "text_warp/fish.psd", 88.2, 98.6 }, // measured 88.73; 99.18 with the font file
    { "text_warp/fisheye.psd", 87.9, 99.2 }, // measured 88.40; 99.76 with the font file
    { "text_warp/flag.psd", 87.2, 98.9 }, // measured 87.75; 99.40 with the font file
    { "text_warp/hdistort.psd", 88.2, 98.6 }, // measured 88.75; 99.10 with the font file
    { "text_warp/inflate.psd", 88.0, 99.3 }, // measured 88.52; 99.81 with the font file
    { "text_warp/negative.psd", 91.1, 99.3 }, // measured 91.63; 99.80 with the font file
    { "text_warp/rise.psd", 81.2, 99.0 }, // measured 81.71; 99.55 with the font file
    { "text_warp/shelllower.psd", 62.8, 99.2 }, // measured 63.25; 99.73 with the font file
    { "text_warp/shellupper.psd", 67.7, 99.2 }, // measured 68.24; 99.77 with the font file
    { "text_warp/squeeze.psd", 91.3, 99.2 }, // measured 91.85; 99.77 with the font file
    { "text_warp/twist.psd", 74.8, 98.1 }, // measured 75.33; 98.65 with the font file
    { "text_warp/vdistort.psd", 93.7, 93.2 }, // measured 94.16; 93.65 with the font file
    { "text_warp/wave.psd", 95.0, 99.1 }, // measured 95.52; 99.66 with the font file
};

} // namespace

void tst_LvglGuardWarpSmartFilter::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/text_warp/arc.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
}

// Every text_warp/, smart/ and filter/ file has a row
void tst_LvglGuardWarpSmartFilter::coverage()
{
    QStringList listed;
    for (const Row &r : rows)
        listed << QString::fromLatin1(r.file);
    listed.sort();
    QStringList files = zooFiles(m_zoo);
    files.sort();
    QCOMPARE(listed, files);
    QCOMPARE(files.size(), 35);
}

void tst_LvglGuardWarpSmartFilter::score_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    QTest::addColumn<double>("ttfFloor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor << r.ttfFloor;
}

void tst_LvglGuardWarpSmartFilter::score()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    QFETCH(double, ttfFloor);
    const QString psd = m_zoo + u'/' + file;

    // Layers as Photoshop stored them
    Counts counts;
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        QVERIFY(!model.size().isEmpty());
        collect(model, QModelIndex(), true, &counts);
    }

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString reason = LvglCapture::skipReason(m_root);
    const bool capture = reason.isEmpty();

    // Export (and render when a harness exists)
    LvglCapture::Score s;
    if (capture) {
        s = LvglCapture::score(psd, tmp.path(), m_root);
        QVERIFY2(s.exported, qPrintable(s.log));
    } else {
        s.exportInfo = LvglCapture::exportLvgl(psd, tmp.path() + u"/export"_s);
        s.exported = s.exportInfo.ok;
        QVERIFY2(s.exported, qPrintable(s.exportInfo.error));
        for (const auto &u : std::as_const(s.exportInfo.report))
            s.report.append(u.layerName + u": "_s + u.attribute);
    }
    const QString outDir = tmp.path() + u"/export"_s;

    QFile code(outDir + u"/main_screen.c"_s);
    QVERIFY(code.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString c = QString::fromUtf8(code.readAll());
    auto count = [&c](const QString &pattern) {
        return c.count(QRegularExpression(pattern));
    };
    // The root screen container is the only unnumbered object
    const int created = count(uR"(lv_obj_t \* obj_\d+ = lv_\w+_create\()"_s);
    const int labels = count(uR"(lv_obj_t \* obj_\d+ = lv_label_create\()"_s);
    QVERIFY2(created >= counts.objects, qPrintable(u"%1 visible layers, %2 objects"_s.arg(counts.objects).arg(created)));
    QVERIFY2(labels >= counts.labels, qPrintable(u"%1 visible text layers, %2 labels"_s.arg(counts.labels).arg(labels)));

    // Warped text stays a label (never baked). With its font file it is drawn
    // through the warp itself (main_screen_warp_mesh) and the warp is not
    // reported; the vertical distortion, and every warp on the built-in
    // Montserrat, stays an approximation and reported.
    const bool meshed = !s.exportInfo.fonts.isEmpty() && file != u"text_warp/vdistort.psd"_s;
    for (const QString &name : std::as_const(counts.warped)) {
        const bool reported = s.exportInfo.report.contains(QPsdExporterPlugin::UnsupportedAttribute{ name, u"text warp"_s });
        QVERIFY2(reported != meshed, qPrintable(u"text warp of %1 is %2"_s.arg(name, reported ? u"reported"_s : u"not reported"_s)));
    }
    if (!counts.warped.isEmpty()) {
        QCOMPARE(count(uR"(main_screen_warp_mesh\(obj_\d+, )"_s), meshed ? int(counts.warped.size()) : 0);
        // The glyph placement helper stays for a host without the font file
        QCOMPARE(count(uR"(main_screen_warp_text\(obj_\d+, )"_s), int(counts.warped.size()));
    }
    if (!counts.warped.isEmpty())
        QVERIFY2(labels >= counts.warped.size(), "warped text is not a label");

    // images/ holds only image layers (smart objects and linked images are image layers)
    const QStringList unallowed = LvglCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer (image layer, linked image, pattern, LUT/weight, merged, export hint): "_s
                        + unallowed.join(u", "_s)));
    QVERIFY2(s.exportInfo.images.size() <= counts.images,
             qPrintable(u"%1 image files for %2 image layers: %3"_s.arg(s.exportInfo.images.size())
                                .arg(counts.images).arg(s.exportInfo.images.join(u", "_s))));
    for (const QString &img : std::as_const(s.exportInfo.images))
        QVERIFY2(!img.contains(u"baked"_s) && !img.contains(u"merged"_s), qPrintable(img));

    const bool report = qEnvironmentVariableIntValue("QTPSD_LVGL_REPORT") != 0;
    if (!capture) {
        if (report)
            qInfo().noquote() << "REPORT" << file << "(capture skipped)" << s.report;
        QSKIP(qPrintable(u"score skipped: "_s + reason));
    }
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    if (report)
        qInfo().noquote() << "SCORE" << file << QString::number(s.score, 'f', 2) << "images"
                          << s.imageCount << "reported" << s.report;
    if (ttfFloor >= 0 && !s.exportInfo.fonts.isEmpty())
        floor = ttfFloor;
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < floor %3"_s.arg(file).arg(s.score).arg(floor)));
}

QTEST_MAIN(tst_LvglGuardWarpSmartFilter)
#include "tst_psdexporter_lvgl_guard_warp_smart_filter.moc"
