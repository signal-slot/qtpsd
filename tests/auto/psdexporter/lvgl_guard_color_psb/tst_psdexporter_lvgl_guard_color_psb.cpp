// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <cstdio>
#include <functional>

#include "lvglcapture.h"

using namespace Qt::StringLiterals;

// Scored guard of the LVGL export of the psd-zoo color_mode/ and psb/ files (.psd and .psb).
// Per file:
//  - the export succeeds and every visible non-adjustment layer has an object
//    in main_screen.c;
//  - the files under images/ are only allowed ones (image layers, the merged
//    image of a PSD without layers): no image of a shape, text or effect;
//  - the render of main_screen.c (tools/lvgl_capture, scripts/lvgl2png.sh)
//    scores at least the row's floor against the Photoshop-merged Image Data.
// The score part skips without an lvgl_capture build (QTPSD_LVGL_CAPTURE,
// LVGL_CAPTURE_ENV, $CONNECTED_DEPS_DIR/lvgl_capture_build).
// Floors are the measured score minus 0.5 (Linux offscreen, LVGL v9.4.0).
// QTPSD_LVGL_REPORT=1 prints every score instead of asserting.
class tst_LvglGuardColorPsb : public QObject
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
};

// imageFileName() is protected; expose it to name the layer assets.
struct FileNames : QPsdExporterPlugin
{
    using QPsdExporterPlugin::imageFileName;
};

namespace {
struct Row {
    const char *file;
    double floor;  // measured score minus 0.5; 0 = smoke-only
    bool objects;  // false: the layer tree of the file is not decoded (see the row)
};

// Each row comment is the baseline record: the measured score (Linux offscreen,
// LVGL v9.4.0 capture harness), the image files written and the omissions reported.
// The psb/ rows were first recorded at 0-14 with black shapes and groups read
// as Image leaves; a clean build of this tree decodes those files (shapes in
// colour, groups and artboards as folders), so the floors and the object
// checks now hold that.
const Row rows[] = {
    { "color_mode/bitmap_1bit.psd", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "color_mode/bitmap_mode.psd", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "color_mode/cmyk_16bit.psd", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "color_mode/cmyk_mode.psd", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "color_mode/cmyk_with_color.psd", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "color_mode/depth_16bit.psd", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported; the empty "16bit Layer" (no pixels, no bounds) is an empty lv_obj
    { "color_mode/depth_16bit_layers.psd", 99.50, true }, // measured 100.00, 3 image files, 0 omissions reported
    { "color_mode/depth_32bit.psd", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "color_mode/depth_32bit_layers.psd", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "color_mode/grayscale_16bit.psd", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "color_mode/grayscale_alpha.psd", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "color_mode/grayscale_mode.psd", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "color_mode/indexed_color.psd", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "color_mode/lab_mode.psd", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "color_mode/lab_with_layers.psd", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "color_mode/multichannel_mode.psd", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "psb/artboards.psb", 99.50, true }, // measured 100.00 (69.76 before the artboards were clipped lv_obj containers with their background), 0 image files, 0 omissions reported
    { "psb/blank.psb", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "psb/clarity_and_grain.psb", 99.40, true }, // measured 99.93, 1 image files, 2 omissions reported (Clarity and dehaze 1: adjustment layer clrd; Grain 1: adjustment layer grnA)
    { "psb/cmyk.psb", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "psb/depth_16bit.psb", 99.50, true }, // measured 100.00, 1 image files, 1 omissions reported (Gradient Fill 1: layer mask)
    { "psb/depth_32bit.psb", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "psb/gradient_and_adjustment.psb", 99.50, true }, // measured 100.00 (smoke-only, floor 0), 1 image files, 1 omissions reported (Invert 1: adjustment layer Invert)
    { "psb/grayscale.psb", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "psb/group_nested.psb", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "psb/lab.psb", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "psb/layer_mask.psb", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "psb/layers.psb", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "psb/many_layers.psb", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "psb/pattern_fill.psb", 99.40, true }, // measured 99.99, 1 image files, 1 omissions reported (Pattern Fill 1: pattern fill)
    { "psb/smart_object.psb", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "psb/tall_40000.psb", 99.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "psb/text_and_effects.psb", 98.50, true }, // measured 99.03 (text shadow as 3x3 copies; was 88.63), 1 image files, 2 omissions reported (Large Document: font family Roboto-Regular; Large Document: drop shadow effect)
    { "psb/text_list.psb", 92.30, true }, // measured 97.49, 92.92 with the built-in Montserrat (96.48, 93.24 before the list markers were drawn), 1 image files, 1 omissions reported (Apples Pears Plums: font family Roboto-Regular)
    { "psb/wide_40000.psb", 99.50, true }, // measured 100.00 (57.71 before the capture harness rendered it in tiles), 1 image files, 0 omissions reported
};
}

void tst_LvglGuardColorPsb::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/color_mode/grayscale_mode.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
}

void tst_LvglGuardColorPsb::coverage()
{
    QSet<QString> have;
    for (const Row &r : rows)
        have.insert(QString::fromLatin1(r.file));
    QStringList missing;
    for (const QString &dir : { u"color_mode"_s, u"psb"_s }) {
        const auto files = QDir(m_zoo + u"/"_s + dir).entryList({ u"*.psd"_s, u"*.psb"_s }, QDir::Files, QDir::Name);
        for (const QString &f : files) {
            if (!have.contains(dir + u"/"_s + f))
                missing << dir + u"/"_s + f;
        }
    }
    QVERIFY2(missing.isEmpty(), qPrintable(u"files without a row: "_s + missing.join(u", "_s)));
}

void tst_LvglGuardColorPsb::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    QTest::addColumn<bool>("objects");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor << r.objects;
}

void tst_LvglGuardColorPsb::guard()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    QFETCH(bool, objects);
    const QString psd = m_zoo + u"/"_s + file;
    QVERIFY(QFileInfo::exists(psd));

    // Visible non-adjustment, non-folder layers, and the image layers
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    int leaves = 0;
    bool anyLayer = false;
    QStringList imageLayerNames, names;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int row = 0; row < model.rowCount(parent); ++row) {
            const QModelIndex index = model.index(row, 0, parent);
            const auto *item = model.layerItem(index);
            if (!item)
                continue;
            anyLayer = true;
            if (item->type() == QPsdAbstractLayerItem::Image)
                imageLayerNames << item->name();
            // The tile of a pattern fill (pattern_<id>, saved once per id)
            if (const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item)) {
                if (!shape->vscgPatternId().isEmpty())
                    imageLayerNames << u"pattern_"_s + shape->vscgPatternId();
            }
            if (!item->isVisible())
                continue; // a hidden layer hides its subtree
            if (item->type() == QPsdAbstractLayerItem::Folder)
                walk(index);
            else if (item->type() != QPsdAbstractLayerItem::Adjustment) {
                ++leaves;
                names << QString::fromLatin1(item->name().toUtf8().toPercentEncoding()) + u"(type "_s + QString::number(int(item->type())) + u")"_s;
            }
        }
    };
    walk({});

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString reason = LvglCapture::skipReason(m_root);
    LvglCapture::Score s;
    if (reason.isEmpty()) {
        s = LvglCapture::score(psd, tmp.path(), m_root);
    } else {
        s.exportInfo = LvglCapture::exportLvgl(psd, tmp.path() + u"/export"_s);
        s.exported = s.exportInfo.ok;
        s.log = s.exportInfo.error;
        for (const auto &u : std::as_const(s.exportInfo.report))
            s.report.append(u.layerName + u": "_s + u.attribute);
    }
    QVERIFY2(s.exported, qPrintable(s.log));

    // Every visible leaf layer has an object in main_screen.c (the root is one)
    QFile c(tmp.path() + u"/export/main_screen.c"_s);
    QVERIFY(c.open(QIODevice::ReadOnly));
    const QString code = QString::fromUtf8(c.readAll());
    static const QRegularExpression create(u"lv_(?:obj|label|image|button)_create\\("_s);
    const int objectCount = code.count(create) - 1;
    if (objects) {
    QVERIFY2(objectCount >= leaves,
             qPrintable(u"%1 visible layers but only %2 objects: %3"_s.arg(leaves).arg(objectCount).arg(names.join(u", "_s))));
    }

    // Only allowed images, by exception (shared rules of lvgl_image_policy)
    const QStringList unallowed = LvglCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer (image layer, linked image, pattern, LUT/weight, merged, export hint): "_s
                        + unallowed.join(u", "_s)));

    if (!reason.isEmpty())
        QSKIP(qPrintable(u"score: "_s + reason));
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    // stderr, not qInfo: QtTest stops printing messages after its warning limit
    if (qEnvironmentVariableIsSet("QTPSD_LVGL_REPORT")) {
        fprintf(stderr, "SCORE\t%s\t%.2f\t%d\t%s\t%s\n", qPrintable(file), s.score, int(s.imageCount),
                qPrintable(s.exportInfo.images.join(u","_s)), qPrintable(s.report.join(u"; "_s)));
        return;
    }
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < floor %3"_s.arg(file).arg(s.score).arg(floor)));
}

QTEST_MAIN(tst_LvglGuardColorPsb)
#include "tst_psdexporter_lvgl_guard_color_psb.moc"
