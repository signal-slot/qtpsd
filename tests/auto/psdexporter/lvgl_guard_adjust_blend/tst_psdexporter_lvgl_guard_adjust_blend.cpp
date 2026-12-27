// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include "lvglcapture.h"

using namespace Qt::StringLiterals;

// Scored guard of the LVGL export of the psd-zoo adjustment/ and blend_mode/
// files, modelled on flutter_guard_adjust_blend. Per row:
//  - the export succeeds and every visible non-adjustment layer is emitted
//    (counted as lv_*_create calls in main_screen.c);
//  - images/ holds only the PNGs of image layers (nothing is baked);
//  - each adjustment layer is reported as 'adjustment layer <kind>', unless
//    it is a per-channel kind drawn exactly as blend-mode overlays;
//  - the render of main_screen.c (tools/lvgl_capture, LVGL v9.4.0) scores at
//    or above the floor against the Photoshop-merged Image Data. The score
//    part skips without a capture build (QTPSD_LVGL_CAPTURE,
//    LVGL_CAPTURE_ENV, $CONNECTED_DEPS_DIR/lvgl_capture_build).
// QTPSD_LVGL_REPORT=1 prints scores and reports.
class tst_LvglGuardAdjustBlend : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void exports_data() { addFiles(); }
    void exports();
    void score_data() { addFiles(); }
    void score();

private:
    void addFiles();
    QString m_zoo;
    QString m_root;
};

namespace {

// Measured score (Linux offscreen, LVGL v9.4.0 lvgl_capture, fresh build) minus 1.5 (minus 0.5 for the native blend recipes);
// 0 for smoke-only rows. Files not listed here are smoke-only.
const QHash<QString, double> &floors()
{
    static const QHash<QString, double> f = {
        { u"adjustment/black_white"_s, 8.3 }, // measured 9.80
        { u"adjustment/brightness"_s, 98.5 }, // measured 100.00 (native adjustment overlays)
        { u"adjustment/brightness_legacy"_s, 98.5 }, // measured 100.00 (native adjustment overlays)
        { u"adjustment/clarity_clipped"_s, 98.5 }, // measured 100.00
        { u"adjustment/clarity_dehaze"_s, 98.5 }, // measured 100.00
        { u"adjustment/clarity_dehaze_both"_s, 96.7 }, // measured 98.25
        { u"adjustment/clarity_dehaze_max"_s, 38.6 }, // measured 40.15
        { u"adjustment/clarity_grain_stacked"_s, 97.7 }, // measured 99.21 (native adjustment overlays)
        { u"adjustment/clarity_negative"_s, 98.5 }, // measured 100.00
        { u"adjustment/clarity_positive"_s, 98.5 }, // measured 100.00
        { u"adjustment/clipped"_s, 98.5 }, // measured 100.00 (native adjustment overlays)
        { u"adjustment/color_balance"_s, 98.5 }, // measured 100.00
        { u"adjustment/color_lookup"_s, 98.5 }, // measured 100.00
        { u"adjustment/curves"_s, 98.5 }, // measured 100.00
        { u"adjustment/curves_perchannel"_s, 98.5 }, // measured 100.00 (native adjustment overlays)
        { u"adjustment/dehaze_negative"_s, 97.8 }, // measured 99.34
        { u"adjustment/dehaze_positive"_s, 90.1 }, // measured 91.64
        { u"adjustment/disabled"_s, 98.5 }, // measured 100.00
        { u"adjustment/exposure"_s, 98.5 }, // measured 100.00 (native adjustment overlays)
        { u"adjustment/gradient_map"_s, 84.9 }, // measured 86.45
        { u"adjustment/gradient_map_custom"_s, 38.7 }, // measured 40.21
        { u"adjustment/gradient_map_perceptual"_s, 0.0 }, // smoke only, measured 0.09
        { u"adjustment/grain"_s, 98.5 }, // measured 100.00
        { u"adjustment/grain_blend_overlay"_s, 98.5 }, // measured 100.00
        { u"adjustment/grain_clipped"_s, 98.4 }, // measured 99.98
        { u"adjustment/grain_coarse"_s, 98.4 }, // measured 99.92
        { u"adjustment/grain_fine"_s, 98.5 }, // measured 100.00
        { u"adjustment/grain_hidden"_s, 98.5 }, // measured 100.00
        { u"adjustment/grain_max"_s, 98.0 }, // measured 99.57
        { u"adjustment/grain_smooth_large"_s, 98.1 }, // measured 99.63
        { u"adjustment/hue_saturation"_s, 98.5 }, // measured 100.00
        { u"adjustment/invert"_s, 98.5 }, // measured 100.00 (native adjustment overlays)
        { u"adjustment/levels"_s, 98.5 }, // measured 100.00
        { u"adjustment/levels_perchannel"_s, 98.5 }, // measured 100.00 (native adjustment overlays)
        { u"adjustment/photo_filter"_s, 98.5 }, // measured 100.00
        { u"adjustment/posterize"_s, 36.8 }, // measured 38.32
        { u"adjustment/selective_color"_s, 98.5 }, // measured 100.00
        { u"adjustment/selective_perchannel"_s, 98.5 }, // measured 100.00
        { u"adjustment/threshold"_s, 0.0 }, // smoke only, measured 0.00
        { u"adjustment/vibrance"_s, 98.5 }, // measured 100.00
        { u"adjustment/with_mask"_s, 98.5 }, // measured 100.00 (native adjustment overlays)
        { u"blend_mode/blend_interior_effects"_s, 98.4 }, // measured 99.98
        { u"blend_mode/color"_s, 0.0 }, // smoke only, measured 0.00
        { u"blend_mode/colorburn"_s, 0.0 }, // smoke only, measured 0.00
        { u"blend_mode/colordodge"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/darken"_s, 98.5 }, // measured 100.00
        { u"blend_mode/darkercolor"_s, 98.5 }, // measured 100.00
        { u"blend_mode/difference"_s, 98.5 }, // measured 100.00
        { u"blend_mode/dissolve"_s, 65.0 }, // measured 66.55
        { u"blend_mode/divide"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/exclusion"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/hardlight"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/hardmix"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/hue"_s, 0.0 }, // smoke only, measured 0.00
        { u"blend_mode/lighten"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/lightercolor"_s, 13.6 }, // measured 15.15
        { u"blend_mode/linearburn"_s, 98.5 }, // measured 100.00
        { u"blend_mode/lineardodge"_s, 98.5 }, // measured 100.00
        { u"blend_mode/linearlight"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/luminosity"_s, 0.0 }, // smoke only, measured 0.00
        { u"blend_mode/multiply"_s, 98.5 }, // measured 100.00
        { u"blend_mode/opacity_fill_blend_combined"_s, 0.0 }, // measured 1.58
        { u"blend_mode/overlay"_s, 0.0 }, // smoke only, measured 0.00
        { u"blend_mode/pinlight"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/saturation"_s, 0.0 }, // smoke only, measured 0.00
        { u"blend_mode/screen"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/softlight"_s, 4.7 }, // measured 6.24
        { u"blend_mode/subtract"_s, 98.5 }, // measured 100.00
        { u"blend_mode/vividlight"_s, 99.5 }, // measured 100.00 (native blend recipe)
    };
    return f;
}

struct Visible {
    int leaves = 0;                // visible non-adjustment, non-folder layers
    QStringList images;            // names of visible image layers
    QStringList adjustments;       // names of adjustment layers (any visibility)
    QStringList adjustmentKinds;
};

QString adjustmentName(const QByteArray &key)
{
    // names reported by the exporter (lvglAdjustmentName); only compared by
    // prefix so unknown keys are matched through the key text
    return QString::fromLatin1(key).trimmed();
}

void walk(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, bool shown, Visible *v)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item)
            continue;
        const bool vis = shown && item->isVisible();
        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder:
            walk(model, index, vis, v);
            break;
        case QPsdAbstractLayerItem::Adjustment:
            v->adjustments.append(item->name());
            v->adjustmentKinds.append(adjustmentName(static_cast<const QPsdAdjustmentLayerItem *>(item)->adjustmentKey()));
            break;
        default:
            if (vis) {
                ++v->leaves;
                if (item->type() == QPsdAbstractLayerItem::Image)
                    v->images.append(item->name());
            }
            break;
        }
    }
}

} // namespace

void tst_LvglGuardAdjustBlend::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/blend_mode/multiply.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
}

void tst_LvglGuardAdjustBlend::addFiles()
{
    QTest::addColumn<QString>("category");
    QTest::addColumn<QString>("name");
    for (const char *category : { "adjustment", "blend_mode" }) {
        const QDir dir(m_zoo + u"/"_s + QLatin1String(category));
        for (const QString &file : dir.entryList({ "*.psd" }, QDir::Files, QDir::Name)) {
            const QString name = file.chopped(4);
            QTest::newRow(qPrintable(QLatin1String(category) + "/" + name))
                    << QString::fromLatin1(category) << name;
        }
    }
}

// Every adjustment/ and blend_mode/ file has a floor entry (0 = smoke only)
void tst_LvglGuardAdjustBlend::coverage()
{
    for (const char *category : { "adjustment", "blend_mode" }) {
        const QDir dir(m_zoo + u"/"_s + QLatin1String(category));
        for (const QString &file : dir.entryList({ "*.psd" }, QDir::Files, QDir::Name)) {
            const QString key = QLatin1String(category) + u"/"_s + file.chopped(4);
            QVERIFY2(floors().contains(key), qPrintable(key + u" has no floor row"_s));
        }
    }
    for (auto it = floors().cbegin(); it != floors().cend(); ++it)
        QVERIFY2(QFileInfo::exists(m_zoo + u"/"_s + it.key() + u".psd"_s), qPrintable(it.key()));
}

void tst_LvglGuardAdjustBlend::exports()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const QString psd = m_zoo + "/" + category + "/" + name + ".psd";

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const LvglCapture::Export e = LvglCapture::exportLvgl(psd, out.path());
    QVERIFY2(e.ok, qPrintable(e.error));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    Visible v;
    walk(model, QModelIndex(), true, &v);

    QFile file(out.path() + "/main_screen.c");
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString c = QString::fromUtf8(file.readAll());
    static const QRegularExpression create(u"lv_(obj|label|image|button)_create\\("_s);
    // the screen's own root object is one create call
    const int objects = int(c.count(create)) - 1;
    QVERIFY2(objects >= v.leaves,
             qPrintable(u"%1 visible layers but %2 objects emitted"_s.arg(v.leaves).arg(objects)));

    // images/ holds only image-layer PNGs: never more files than image layers
    // (adjustment LUT/weight images, if ever written, would be extra and are
    // allowed, so they are counted separately)
    QStringList lut;
    for (const QString &image : e.images)
        if (image.contains(u"lut"_s, Qt::CaseInsensitive) || image.contains(u"weight"_s, Qt::CaseInsensitive))
            lut.append(image);
    QVERIFY2(e.images.size() - lut.size() <= v.images.size(),
             qPrintable(u"%1 files in images/ for %2 image layers: %3"_s
                        .arg(e.images.size()).arg(v.images.size()).arg(e.images.join(u", "_s))));

    // every adjustment layer is reported, except a per-channel kind
    // (Brightness/Contrast, Levels, Curves, Exposure, Invert) that the
    // exporter draws exactly as LVGL blend-mode overlays
    static const QStringList separable = { u"brit"_s, u"levl"_s, u"curv"_s, u"expA"_s, u"nvrt"_s };
    const bool overlays = c.contains(u"LV_BLEND_MODE_"_s);
    for (qsizetype i = 0; i < v.adjustments.size(); ++i) {
        const QString &layer = v.adjustments.at(i);
        bool found = false;
        for (const auto &u : e.report)
            found |= u.layerName == layer && u.attribute.startsWith(u"adjustment layer "_s);
        if (!found && overlays && separable.contains(v.adjustmentKinds.at(i)))
            continue;
        QVERIFY2(found, qPrintable(u"adjustment layer %1 (%2) is not reported"_s.arg(layer, v.adjustmentKinds.at(i))));
    }
}

void tst_LvglGuardAdjustBlend::score()
{
    const QString reason = LvglCapture::skipReason(m_root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    QFETCH(QString, category);
    QFETCH(QString, name);
    const QString key = category + "/" + name;
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const LvglCapture::Score s = LvglCapture::score(m_zoo + "/" + key + ".psd", tmp.path(), m_root);
    QVERIFY2(s.exported, qPrintable(s.log));
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    if (qEnvironmentVariableIntValue("QTPSD_LVGL_REPORT") != 0) {
        qInfo().noquote() << "SCORE" << key << QString::number(s.score, 'f', 2) << "images" << s.imageCount;
        for (const auto &u : s.exportInfo.report)
            qInfo().noquote() << "REPORT" << key << QString(u.layerName).remove(QChar(0)) << "|" << QString(u.attribute).remove(QChar(0));
    }
    const double floor = floors().value(key, 0.0);
    QVERIFY2(s.score >= floor, qPrintable(u"%1: score %2 < floor %3"_s.arg(key).arg(s.score).arg(floor)));
}

QTEST_MAIN(tst_LvglGuardAdjustBlend)
#include "tst_psdexporter_lvgl_guard_adjust_blend.moc"
