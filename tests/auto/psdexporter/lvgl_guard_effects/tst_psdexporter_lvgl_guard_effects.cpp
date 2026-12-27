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

// Scored guard of the LVGL export of the psd-zoo effect/ and bevel/ files.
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
class tst_LvglGuardEffects : public QObject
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
    { "bevel/chisel_hard.psd", 96.32, true }, // measured 97.82, 2 image files, 0 omissions reported
    { "bevel/chisel_soft.psd", 96.32, true }, // measured 97.82, 2 image files, 0 omissions reported
    { "bevel/emboss.psd", 94.43, true }, // measured 95.93, 2 image files, 0 omissions reported
    { "bevel/emboss_style.psd", 97.14, true }, // measured 98.64, 2 image files, 0 omissions reported
    { "bevel/outer.psd", 98.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "bevel/pillow.psd", 97.67, true }, // measured 99.17, 2 image files, 0 omissions reported
    { "bevel/stroke_emboss.psd", 98.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "bevel/texture.psd", 96.32, true }, // measured 97.82, 2 image files, 0 omissions reported
    { "effect/color_overlay.psd", 0, true }, // measured 0.00 (smoke-only, floor 0), 2 image files, 0 omissions reported
    { "effect/color_overlay_blendmode.psd", 53.94, true }, // measured 55.44, 2 image files, 0 omissions reported
    { "effect/combined_3.psd", 93.57, true }, // measured 95.07 (native inner shadow; was 94.11), 2 image files, 2 omissions reported
    { "effect/disabled.psd", 98.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "effect/drop_shadow.psd", 93.26, true }, // measured 94.76, 2 image files, 0 omissions reported
    { "effect/drop_shadow_knockout.psd", 90.12, true }, // measured 91.62, 2 image files, 0 omissions reported
    { "effect/drop_shadow_noise.psd", 98.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "effect/drop_shadow_spread.psd", 98.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "effect/global_light.psd", 98.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "effect/gradient_overlay.psd", 0, true }, // measured 0.00 (smoke-only, floor 0), 2 image files, 0 omissions reported
    { "effect/gradient_overlay2.psd", 0, true }, // measured 0.00 (smoke-only, floor 0), 2 image files, 0 omissions reported
    { "effect/gradient_overlay_classic.psd", 98.50, true }, // measured 100.00 (native bg_grad, was 2.80), 1 image files, 0 omissions reported
    { "effect/gradient_overlay_linear.psd", 98.50, true }, // measured 100.00 (native bg_grad, was 2.80), 1 image files, 0 omissions reported
    { "effect/gradient_overlay_perceptual.psd", 98.50, true }, // measured 100.00 (native bg_grad, was 2.80), 1 image files, 0 omissions reported
    { "effect/gradient_overlay_perceptual_radial.psd", 98.50, true }, // measured 100.00 (native bg_grad, was 2.80), 1 image files, 0 omissions reported
    { "effect/gradient_overlay_smooth.psd", 98.50, true }, // measured 100.00 (native bg_grad, was 2.80), 1 image files, 0 omissions reported
    { "effect/gradient_overlay_stripes.psd", 98.50, true }, // measured 100.00 (native bg_grad, was 2.80), 1 image files, 0 omissions reported
    { "effect/inner_glow.psd", 98.50, true }, // measured 100.00 (native inner glow; was 93.40), 2 image files, 0 omissions reported
    { "effect/inner_glow_center.psd", 13.80, true }, // measured 15.30, 2 image files, 0 omissions reported
    { "effect/inner_shadow.psd", 98.28, true }, // measured 99.78 (native inner shadow; was 94.73), 2 image files, 0 omissions reported
    { "effect/knockout_deep.psd", 98.50, false }, // measured 100.00; layer tree not decoded (names carry a descriptor prefix, groups are not folders): object check off, 3 image files, 0 omissions reported
    { "effect/knockout_shallow.psd", 98.50, false }, // measured 100.00; layer tree not decoded (names carry a descriptor prefix, groups are not folders): object check off, 3 image files, 0 omissions reported
    { "effect/multiple_effects.psd", 16.61, true }, // measured 18.11, 2 image files, 0 omissions reported
    { "effect/multiple_styled_layers.psd", 95.37, true }, // measured 96.87, 4 image files, 0 omissions reported
    { "effect/outer_glow.psd", 98.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "effect/outer_glow_spread.psd", 98.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "effect/pattern_overlay_angle.psd", 1.30, true }, // measured 2.80, 1 image files, 0 omissions reported
    { "effect/satin.psd", 11.36, true }, // measured 12.86, 2 image files, 0 omissions reported
    { "effect/scaled.psd", 93.26, true }, // measured 94.76, 2 image files, 0 omissions reported
    { "effect/stroke_center.psd", 97.45, true }, // measured 98.95, 2 image files, 0 omissions reported
    { "effect/stroke_effect.psd", 94.05, true }, // measured 95.55, 2 image files, 0 omissions reported
    { "effect/stroke_gradient.psd", 98.50, true }, // measured 100.00, 2 image files, 1 omission reported (gradient stroke, no longer drawn as a solid black border; it falls off the canvas)
    { "effect/stroke_gradient_smooth.psd", 98.50, true }, // measured 100.00 (native bg_grad container; was 76.25), 1 image files, 0 omissions reported
    { "effect/stroke_gradient_stripes.psd", 98.50, true }, // measured 100.00 (native bg_grad container; was 60.87), 1 image files, 0 omissions reported
    { "effect/stroke_inside.psd", 87.40, true }, // measured 88.90, 2 image files, 0 omissions reported
    { "effect/stroke_outside.psd", 89.56, true }, // measured 91.06, 2 image files, 0 omissions reported
    { "effect/stroke_pattern_angle.psd", 8.83, true }, // measured 10.33, 1 image files, 0 omissions reported
};
}

void tst_LvglGuardEffects::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/effect/drop_shadow.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
}

void tst_LvglGuardEffects::coverage()
{
    QSet<QString> have;
    for (const Row &r : rows)
        have.insert(QString::fromLatin1(r.file));
    QStringList missing;
    for (const QString &dir : { u"effect"_s, u"bevel"_s }) {
        const auto files = QDir(m_zoo + u"/"_s + dir).entryList({ u"*.psd"_s }, QDir::Files, QDir::Name);
        for (const QString &f : files) {
            if (!have.contains(dir + u"/"_s + f))
                missing << dir + u"/"_s + f;
        }
    }
    QVERIFY2(missing.isEmpty(), qPrintable(u"files without a row: "_s + missing.join(u", "_s)));
}

void tst_LvglGuardEffects::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    QTest::addColumn<bool>("objects");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor << r.objects;
}

void tst_LvglGuardEffects::guard()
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

QTEST_MAIN(tst_LvglGuardEffects)
#include "tst_psdexporter_lvgl_guard_effects.moc"
