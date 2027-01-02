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
#include "policyfixtures.h"

using namespace Qt::StringLiterals;

// Scored guard of the LVGL export of the psd-zoo adjustment/ and blend_mode/
// files, modelled on flutter_guard_adjust_blend. Per row:
//  - the export succeeds and every visible non-adjustment layer is emitted
//    (counted as lv_*_create calls in main_screen.c);
//  - images/ holds only the PNGs of image layers (nothing is baked);
//  - each adjustment layer is reported as 'adjustment layer <kind>', unless
//    it is a kind drawn exactly as blend-mode overlays fitted on the
//    covered colours;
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
    void dissolveDots();
    void dissolveMask_data();
    void dissolveMask();

private:
    void addFiles();
    QString m_zoo;
    QString m_root;
};

namespace {

// Measured score (Linux offscreen, LVGL v9.4.0 lvgl_capture, fresh build) minus 0.5;
// 0 for smoke-only rows. Files not listed here are smoke-only.
const QHash<QString, double> &floors()
{
    static const QHash<QString, double> f = {
        { u"adjustment/black_white"_s, 99.5 }, // measured 100.00 (overlays fitted on the covered colours)
        { u"adjustment/brightness"_s, 99.5 }, // measured 100.00 (native adjustment overlays)
        { u"adjustment/brightness_legacy"_s, 99.5 }, // measured 100.00 (native adjustment overlays)
        { u"adjustment/clarity_clipped"_s, 99.5 }, // measured 100.00
        { u"adjustment/clarity_dehaze"_s, 99.5 }, // measured 100.00
        { u"adjustment/clarity_dehaze_both"_s, 99.5 }, // measured 100.00 (overlays fitted on the covered colours)
        { u"adjustment/clarity_dehaze_max"_s, 99.5 }, // measured 100.00 (radial overlay per covered layer)
        { u"adjustment/clarity_grain_stacked"_s, 99.4 }, // measured 99.98 (overlays fitted on the covered colours)
        { u"adjustment/clarity_negative"_s, 99.5 }, // measured 100.00
        { u"adjustment/clarity_positive"_s, 99.5 }, // measured 100.00
        { u"adjustment/clipped"_s, 99.5 }, // measured 100.00 (native adjustment overlays)
        { u"adjustment/color_balance"_s, 99.5 }, // measured 100.00
        { u"adjustment/color_lookup"_s, 99.5 }, // measured 100.00
        { u"adjustment/curves"_s, 99.5 }, // measured 100.00
        { u"adjustment/curves_perchannel"_s, 99.5 }, // measured 100.00 (native adjustment overlays)
        { u"adjustment/dehaze_negative"_s, 99.5 }, // measured 100.00 (overlays fitted on the covered colours)
        { u"adjustment/dehaze_positive"_s, 99.5 }, // measured 100.00 (radial overlay per covered layer)
        { u"adjustment/disabled"_s, 99.5 }, // measured 100.00
        { u"adjustment/exposure"_s, 99.5 }, // measured 100.00 (native adjustment overlays)
        { u"adjustment/gradient_map"_s, 99.5 }, // measured 100.00 (overlays fitted on the covered colours)
        { u"adjustment/gradient_map_custom"_s, 99.5 }, // measured 100.00 (overlays fitted on the covered colours)
        { u"adjustment/gradient_map_perceptual"_s, 99.5 }, // measured 100.00 (overlays fitted on the covered colours)
        { u"adjustment/grain"_s, 99.5 }, // measured 100.00
        { u"adjustment/grain_blend_overlay"_s, 99.5 }, // measured 100.00
        { u"adjustment/grain_clipped"_s, 99.4 }, // measured 99.98
        { u"adjustment/grain_coarse"_s, 99.4 }, // measured 99.92
        { u"adjustment/grain_fine"_s, 99.5 }, // measured 100.00
        { u"adjustment/grain_hidden"_s, 99.5 }, // measured 100.00
        { u"adjustment/grain_max"_s, 99.0 }, // measured 99.57
        { u"adjustment/grain_smooth_large"_s, 99.1 }, // measured 99.63
        { u"adjustment/hue_saturation"_s, 99.5 }, // measured 100.00
        { u"adjustment/invert"_s, 99.5 }, // measured 100.00 (native adjustment overlays)
        { u"adjustment/levels"_s, 99.5 }, // measured 100.00
        { u"adjustment/levels_perchannel"_s, 99.5 }, // measured 100.00 (native adjustment overlays)
        { u"adjustment/photo_filter"_s, 99.5 }, // measured 100.00
        { u"adjustment/posterize"_s, 99.5 }, // measured 100.00 (overlays fitted on the covered colours)
        { u"adjustment/selective_color"_s, 99.5 }, // measured 100.00
        { u"adjustment/selective_perchannel"_s, 99.5 }, // measured 100.00
        { u"adjustment/threshold"_s, 99.5 }, // measured 100.00 (overlays fitted on the covered colours)
        { u"adjustment/vibrance"_s, 99.5 }, // measured 100.00
        { u"adjustment/with_mask"_s, 99.5 }, // measured 100.00 (native adjustment overlays)
        { u"blend_mode/blend_interior_effects"_s, 99.5 }, // measured 100.00
        { u"blend_mode/color"_s, 99.5 }, // measured 100.00 (fitted blend stack, R2)
        { u"blend_mode/colorburn"_s, 99.5 }, // measured 100.00 (fitted blend stack, R2)
        { u"blend_mode/colordodge"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/darken"_s, 99.5 }, // measured 100.00 (Darken over a backdrop copy, R3)
        { u"blend_mode/darkercolor"_s, 99.5 }, // measured 100.00
        { u"blend_mode/difference"_s, 99.5 }, // measured 100.00
        // measured 100.00 (run-time dot mask). Flattered by the metric's 1 px
        // tolerance: the dots are not Photoshop's, so some dot always has a match
        // next to it. What does match is tested by dissolveDots.
        { u"blend_mode/dissolve"_s, 99.5 },
        { u"blend_mode/divide"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/exclusion"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/hardlight"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/hardmix"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/hue"_s, 99.5 }, // measured 100.00 (fitted blend stack, R2)
        { u"blend_mode/lighten"_s, 99.5 }, // measured 100.00 (Lighten over a backdrop copy, R3)
        { u"blend_mode/lightercolor"_s, 99.5 }, // measured 100.00 (fitted blend stack, R2)
        { u"blend_mode/linearburn"_s, 99.5 }, // measured 100.00
        { u"blend_mode/lineardodge"_s, 99.5 }, // measured 100.00
        { u"blend_mode/linearlight"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/luminosity"_s, 99.5 }, // measured 100.00 (fitted blend stack, R2)
        { u"blend_mode/multiply"_s, 99.5 }, // measured 100.00
        { u"blend_mode/opacity_fill_blend_combined"_s, 99.5 }, // measured 100.00 (Overlay over a backdrop copy, R1)
        { u"blend_mode/overlay"_s, 99.5 }, // measured 100.00 (Overlay over a backdrop copy, R1)
        { u"blend_mode/pinlight"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/saturation"_s, 99.5 }, // measured 100.00 (fitted blend stack, R2)
        { u"blend_mode/screen"_s, 99.5 }, // measured 100.00 (native blend recipe)
        { u"blend_mode/softlight"_s, 99.5 }, // measured 100.00 (fitted blend stack, R2)
        { u"blend_mode/subtract"_s, 99.5 }, // measured 100.00
        { u"blend_mode/vividlight"_s, 99.5 }, // measured 100.00 (native blend recipe)
    };
    return f;
}

struct Visible {
    int leaves = 0;                // visible non-adjustment, non-folder layers
    QStringList images;            // names of visible image layers
    QStringList adjustments;       // names of adjustment layers not hidden themselves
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
            if (!item->isVisible())
                break; // nothing is lost without it, so nothing is reported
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

    // images/ holds only allowed images (shared rules of lvgl_image_policy)
    const QStringList unallowed = LvglCapture::unallowedImages(psd, e.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer (image layer, linked image, pattern, LUT/weight, merged, export hint): "_s
                        + unallowed.join(u", "_s)));

    // every adjustment layer is reported, except a kind the exporter fits on
    // the covered colours and draws exactly there as LVGL blend-mode
    // overlays (Clarity/Dehaze, which looks at neighbours, and Grain are
    // always reported)
    static const QStringList fitted = {
        u"brit"_s, u"levl"_s, u"curv"_s, u"expA"_s, u"nvrt"_s, u"thrs"_s, u"post"_s, u"blwh"_s, u"grdm"_s,
        u"hue2"_s, u"selc"_s, u"phfl"_s, u"blnc"_s, u"vibA"_s, u"mixr"_s, u"clrL"_s,
    };
    const bool overlays = c.contains(u"LV_BLEND_MODE_"_s);
    for (qsizetype i = 0; i < v.adjustments.size(); ++i) {
        const QString &layer = v.adjustments.at(i);
        bool found = false;
        for (const auto &u : e.report)
            found |= u.layerName == layer && u.attribute.startsWith(u"adjustment layer "_s);
        if (!found && overlays && fitted.contains(v.adjustmentKinds.at(i)))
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

// The score cannot tell Photoshop's noise from another one, so this tests what
// the run-time mask of a Dissolve layer has to match: the captured layer holds
// only hard pixels, its own colour or the one beneath, and covers as much of
// its box as in the Photoshop composite, within 2 percentage points
void tst_LvglGuardAdjustBlend::dissolveDots()
{
    const QString reason = LvglCapture::skipReason(m_root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const QString psd = m_zoo + "/blend_mode/dissolve.psd";

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    const QPsdAbstractLayerItem *layer = nullptr;
    for (int row = 0; row < model.rowCount(); ++row) {
        const auto *item = model.layerItem(model.index(row, 0));
        if (item && item->record().blendMode() == QPsdBlend::Dissolve)
            layer = item;
    }
    QVERIFY(layer);

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const LvglCapture::Score s = LvglCapture::score(psd, tmp.path(), m_root);
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    bool reported = false;
    for (const auto &u : s.exportInfo.report)
        reported |= u.layerName == layer->name() && u.attribute == u"blend mode Dissolve"_s;
    QVERIFY(reported);

    const QImage truth = LvglCapture::decodeImageData(psd).convertToFormat(QImage::Format_RGB32);
    const QImage captured = QImage(tmp.path() + "/render.png").convertToFormat(QImage::Format_RGB32);
    QCOMPARE(captured.size(), truth.size());
    const QRect box = layer->rect() & truth.rect();
    QVERIFY(!box.isEmpty());

    const auto near = [](QRgb a, QRgb b) {
        return qAbs(qRed(a) - qRed(b)) <= 2 && qAbs(qGreen(a) - qGreen(b)) <= 2 && qAbs(qBlue(a) - qBlue(b)) <= 2;
    };
    const QRgb dot = layer->image().pixel(layer->image().rect().center());
    // The colour beneath: the composite's other colour
    std::optional<QRgb> beneath;
    const auto coverage = [&](const QImage &image, int *soft) {
        int dots = 0;
        for (int y = box.top(); y <= box.bottom(); ++y) {
            for (int x = box.left(); x <= box.right(); ++x) {
                const QRgb p = image.pixel(x, y);
                if (near(p, dot)) {
                    ++dots;
                    continue;
                }
                if (!beneath)
                    beneath = p;
                if (!near(p, *beneath))
                    ++*soft;
            }
        }
        return 100.0 * dots / (double(box.width()) * box.height());
    };
    int softTruth = 0;
    const double wanted = coverage(truth, &softTruth);
    QCOMPARE(softTruth, 0); // Photoshop's own dots are hard
    int soft = 0;
    const double covered = coverage(captured, &soft);
    if (qEnvironmentVariableIntValue("QTPSD_LVGL_REPORT") != 0)
        qInfo() << "DISSOLVE box" << box << "coverage" << covered << "Photoshop" << wanted << "soft pixels" << soft;
    QCOMPARE(soft, 0);
    QVERIFY2(qAbs(covered - wanted) <= 2.0,
             qPrintable(u"coverage %1 %, Photoshop %2 %"_s.arg(covered).arg(wanted)));
}

void tst_LvglGuardAdjustBlend::dissolveMask_data()
{
    QTest::addColumn<int>("opacity");
    QTest::addColumn<bool>("soft");
    QTest::addColumn<bool>("masked");
    QTest::newRow("opaque pixels") << 128 << false << true;
    QTest::newRow("full opacity") << 255 << false << false; // every pixel shows
    QTest::newRow("varying alpha") << 128 << true << false;
}

// Only a layer that is opaque over its box gets the dot mask; any other keeps
// its opacity. Either way the blend mode is reported and the layer's own PNG
// is the only image written for it
void tst_LvglGuardAdjustBlend::dissolveMask()
{
    QFETCH(int, opacity);
    QFETCH(bool, soft);
    QFETCH(bool, masked);
    namespace PF = PolicyFixtures;

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    auto top = PF::detail::makeLayer(PF::DissolveLayerName, PF::FeatureRect, PF::DissolveColor,
                                     { { "lyid", PF::detail::layerId(PF::FeatureLayerId) } },
                                     QPsdBlend::Dissolve, quint8(opacity));
    if (soft) {
        QByteArray alpha(qsizetype(PF::FeatureRect.width()) * PF::FeatureRect.height(), char(255));
        for (qsizetype i = 0; i < alpha.size() / 2; ++i)
            alpha[i] = char(100);
        top.channels.setChannelData(QPsdChannelInfo::TransparencyMask, alpha);
    }
    QString error;
    const QString psd = PF::detail::write(tmp.path(), u"dissolve.psd"_s, { PF::detail::pixelLayer(), top },
                                          PF::detail::mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    const LvglCapture::Export e = LvglCapture::exportLvgl(psd, tmp.path() + "/export");
    QVERIFY2(e.ok, qPrintable(e.error));
    QCOMPARE(e.images.size(), 2);
    QCOMPARE(e.report.size(), 1);
    QCOMPARE(e.report.first().layerName, QString::fromLatin1(PF::DissolveLayerName));
    QCOMPARE(e.report.first().attribute, u"blend mode Dissolve"_s);

    QFile file(tmp.path() + "/export/main_screen.c");
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString c = QString::fromUtf8(file.readAll());
    static const QRegularExpression call(u"main_screen_dissolve\\(obj_\\d+, 50, 50, 100, 100, 128\\);"_s);
    static const QRegularExpression opa(u"lv_obj_set_style_opa\\(obj_\\d+, 128, 0\\);"_s);
    QCOMPARE(c.contains(call), masked);
    QCOMPARE(c.contains(u"lv_obj_set_style_bitmap_mask_src"_s), masked);
    QCOMPARE(c.contains(opa), !masked && opacity < 255);
}

QTEST_MAIN(tst_LvglGuardAdjustBlend)
#include "tst_psdexporter_lvgl_guard_adjust_blend.moc"
