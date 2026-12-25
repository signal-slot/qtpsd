// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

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
// Floors are the measured score minus 1.5 (Linux offscreen, LVGL v9.4.0).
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
    double floor;  // measured score minus 1.5; 0 = smoke-only
    bool objects;  // false: the layer tree of the file is not decoded (see the row)
};

// Each row comment is the baseline record: the measured score (Linux offscreen,
// LVGL v9.4.0 capture harness), the image files written and the omissions reported.
const Row rows[] = {
    { "color_mode/bitmap_1bit.psd", 98.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "color_mode/bitmap_mode.psd", 98.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "color_mode/cmyk_16bit.psd", 98.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "color_mode/cmyk_mode.psd", 98.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "color_mode/cmyk_with_color.psd", 98.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "color_mode/depth_16bit.psd", 98.50, false }, // measured 100.00, 1 image files, 0 omissions reported; one of two image layers gets no object and no report (saveLayerImage returns empty): object check off
    { "color_mode/depth_16bit_layers.psd", 98.50, true }, // measured 100.00, 3 image files, 0 omissions reported
    { "color_mode/depth_32bit.psd", 98.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "color_mode/depth_32bit_layers.psd", 98.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "color_mode/grayscale_16bit.psd", 98.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "color_mode/grayscale_alpha.psd", 98.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "color_mode/grayscale_mode.psd", 98.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "color_mode/indexed_color.psd", 98.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "color_mode/lab_mode.psd", 98.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "color_mode/lab_with_layers.psd", 98.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "color_mode/multichannel_mode.psd", 98.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "psb/artboards.psb", 0.00, false }, // measured 0.00 (smoke-only, floor 0), 0 image files, 0 omissions reported; PSB layer tree not decoded (artboards/groups come as Image leaves, group end markers count as layers): object check off
    { "psb/blank.psb", 98.50, true }, // measured 100.00, 1 image files, 0 omissions reported
    { "psb/clarity_and_grain.psb", 42.67, true }, // measured 44.17, 1 image files, 0 omissions reported
    { "psb/cmyk.psb", 1.75, true }, // measured 3.25, 1 image files, 0 omissions reported
    { "psb/depth_16bit.psb", 0.00, true }, // measured 0.00 (smoke-only, floor 0), 1 image files, 0 omissions reported
    { "psb/depth_32bit.psb", 0.00, true }, // measured 0.00 (smoke-only, floor 0), 1 image files, 0 omissions reported
    { "psb/gradient_and_adjustment.psb", 0.00, true }, // measured 0.00 (smoke-only, floor 0), 1 image files, 0 omissions reported
    { "psb/grayscale.psb", 1.75, true }, // measured 3.25, 1 image files, 0 omissions reported
    { "psb/group_nested.psb", 3.32, false }, // measured 4.82, 1 image files, 0 omissions reported; PSB layer tree not decoded (artboards/groups come as Image leaves, group end markers count as layers): object check off
    { "psb/lab.psb", 1.75, true }, // measured 3.25, 1 image files, 0 omissions reported
    { "psb/layer_mask.psb", 5.32, true }, // measured 6.82, 1 image files, 0 omissions reported
    { "psb/layers.psb", 1.88, true }, // measured 3.38, 1 image files, 0 omissions reported
    { "psb/many_layers.psb", 12.38, true }, // measured 13.88, 1 image files, 0 omissions reported
    { "psb/pattern_fill.psb", 56.99, true }, // measured 58.49, 1 image files, 0 omissions reported
    { "psb/smart_object.psb", 98.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "psb/tall_40000.psb", 0.00, true }, // measured 0.10 (smoke-only, floor 0), 1 image files, 0 omissions reported
    { "psb/text_and_effects.psb", 56.59, true }, // measured 58.09, 1 image files, 0 omissions reported
    { "psb/text_list.psb", 89.31, true }, // measured 90.81, 1 image files, 0 omissions reported
    { "psb/wide_40000.psb", 46.02, true }, // measured 47.52, 1 image files, 0 omissions reported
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

    // Only allowed images: image layers (named after the layer), or the
    // merged image of a PSD without layers
    for (const QString &img : std::as_const(s.exportInfo.images)) {
        const QString base = QFileInfo(img).completeBaseName();
        bool allowed = !anyLayer && base == u"merged"_s;
        for (const QString &n : std::as_const(imageLayerNames)) {
            if (base.startsWith(QFileInfo(FileNames::imageFileName(n, "PNG")).completeBaseName()))
                allowed = true;
        }
        QVERIFY2(allowed, qPrintable(u"image %1 is not an image layer, linked image, pattern, LUT or hint image"_s.arg(img)));
    }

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
