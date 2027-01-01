// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtCore/QDir>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <cstdio>

#include "renderdiff.h"
#include "slintcapture.h"

using namespace Qt::StringLiterals;

// Scored guard of the Slint export of the psd-zoo adjustment/ and blend_mode/
// files, modelled on lvgl_guard_adjust_blend. Per row:
//  - the export succeeds;
//  - images/ holds only allowed images (nothing is baked);
//  - the slint-viewer FemtoVG render (scripts/slint2png.sh under xvfb-run)
//    scores at least the floor against the Photoshop-merged Image Data;
//  - the largest channel difference in the flat areas of the Image Data
//    (RenderDiff::maxChannelDiff with ignoreEdges) is at most the recorded one
//    plus 2: the score alone hides colour errors;
//  - each blend mode or adjustment layer that is not drawn is reported. A
//    report may go away once the render scores 99.5 or more with a difference
//    of 5 or less, so that native drawing does not break the row.
// Only the parts that need the render skip when a capture tool is missing.
// Every row prints a SCORE line. QTPSD_SLINT_REPORT=1 does not assert the
// floor, the difference and the reports.
class tst_SlintGuardAdjustBlend : public QObject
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

namespace {

struct Row {
    const char *file;
    double floor;              // measured score minus 0.5, not below 0
    int maxDiff;               // measured largest channel difference
    const char *omitted = "";  // "layer: attribute" reports of what is not drawn, split by "; "
};

// Each comment is the baseline record (Linux, slint-viewer 1.19.1 FemtoVG, the
// worse values of two runs, both equal): score, largest channel difference,
// image files written and attributes reported. A floor of 0 makes the score
// part smoke-only: the blend mode or adjustment is not drawn.
// The baseline reported Clarity and Dehaze as clrd and Grain as grnA.
const Row rows[] = {
    // measured 9.80, difference 50, images 2, reported: Black & White 1: adjustment layer Black & White
    { "adjustment/black_white.psd", 9.30, 50, "Black & White 1: adjustment layer Black & White" },
    // measured 49.02, difference 49, images 2, reported: Brightness/Contrast 1: adjustment layer Brightness/Contrast
    { "adjustment/brightness.psd", 48.52, 49, "Brightness/Contrast 1: adjustment layer Brightness/Contrast" },
    // measured 0.00, difference 105, images 2, reported: Brightness/Contrast 1: adjustment layer Brightness/Contrast
    { "adjustment/brightness_legacy.psd", 0.00, 105, "Brightness/Contrast 1: adjustment layer Brightness/Contrast" },
    // measured 100.00, difference 1, images 1, reported: Clarity and dehaze 1: adjustment layer clrd
    { "adjustment/clarity_clipped.psd", 99.50, 1, "Clarity and dehaze 1: adjustment layer Clarity and Dehaze" },
    // measured 100.00, difference 1, images 1, reported: Clarity and dehaze 1: adjustment layer clrd
    { "adjustment/clarity_dehaze.psd", 99.50, 1, "Clarity and dehaze 1: adjustment layer Clarity and Dehaze" },
    // measured 97.57, difference 15, images 1, reported: Clarity and dehaze 1: adjustment layer clrd
    { "adjustment/clarity_dehaze_both.psd", 97.07, 15, "Clarity and dehaze 1: adjustment layer Clarity and Dehaze" },
    // measured 40.34, difference 157, images 1, reported: Clarity and dehaze 1: adjustment layer clrd
    { "adjustment/clarity_dehaze_max.psd", 39.84, 157, "Clarity and dehaze 1: adjustment layer Clarity and Dehaze" },
    // measured 33.95, difference 0, images 1, reported: Clarity and dehaze 1: adjustment layer clrd; Grain 1: adjustment layer grnA; Invert 1: adjustment layer Invert
    { "adjustment/clarity_grain_stacked.psd", 33.45, 0, "Clarity and dehaze 1: adjustment layer Clarity and Dehaze; Grain 1: adjustment layer Grain; Invert 1: adjustment layer Invert" },
    // measured 100.00, difference 2, images 1, reported: Clarity and dehaze 1: adjustment layer clrd
    { "adjustment/clarity_negative.psd", 99.50, 2, "Clarity and dehaze 1: adjustment layer Clarity and Dehaze" },
    // measured 100.00, difference 3, images 1, reported: Clarity and dehaze 1: adjustment layer clrd
    { "adjustment/clarity_positive.psd", 99.50, 3, "Clarity and dehaze 1: adjustment layer Clarity and Dehaze" },
    // measured 84.58, difference 56, images 3, reported: Brightness/Contrast 1: adjustment layer Brightness/Contrast
    { "adjustment/clipped.psd", 84.08, 56, "Brightness/Contrast 1: adjustment layer Brightness/Contrast" },
    // measured 100.00, difference 0, images 2, reported: Color Balance 1: adjustment layer Color Balance
    { "adjustment/color_balance.psd", 99.50, 0, "Color Balance 1: adjustment layer Color Balance" },
    // measured 100.00, difference 1, images 1, reported: Color Lookup 1: adjustment layer Color Lookup
    { "adjustment/color_lookup.psd", 99.50, 1, "Color Lookup 1: adjustment layer Color Lookup" },
    // measured 100.00, difference 0, images 2, reported: Curves 1: adjustment layer Curves
    { "adjustment/curves.psd", 99.50, 0, "Curves 1: adjustment layer Curves" },
    // measured 90.02, difference 26, images 2, reported: Curves 1: adjustment layer Curves
    { "adjustment/curves_perchannel.psd", 89.52, 26, "Curves 1: adjustment layer Curves" },
    // measured 99.55, difference 36, images 1, reported: Clarity and dehaze 1: adjustment layer clrd
    { "adjustment/dehaze_negative.psd", 99.05, 36, "Clarity and dehaze 1: adjustment layer Clarity and Dehaze" },
    // measured 90.63, difference 40, images 1, reported: Clarity and dehaze 1: adjustment layer clrd
    { "adjustment/dehaze_positive.psd", 90.13, 40, "Clarity and dehaze 1: adjustment layer Clarity and Dehaze" },
    // measured 100.00, difference 0, images 2, reported: Brightness/Contrast 1: adjustment layer Brightness/Contrast (hidden layer: report not required)
    { "adjustment/disabled.psd", 99.50, 0 },
    // measured 0.00, difference 77, images 2, reported: Exposure 1: adjustment layer Exposure
    { "adjustment/exposure.psd", 0.00, 77, "Exposure 1: adjustment layer Exposure" },
    // measured 86.45, difference 28, images 2, reported: Gradient Map 1: adjustment layer Gradient Map
    { "adjustment/gradient_map.psd", 85.95, 28, "Gradient Map 1: adjustment layer Gradient Map" },
    // measured 40.21, difference 45, images 2, reported: Gradient Map 1: adjustment layer Gradient Map
    { "adjustment/gradient_map_custom.psd", 39.71, 45, "Gradient Map 1: adjustment layer Gradient Map" },
    // measured 0.11, difference 254, images 1, reported: Gradient Map 1: adjustment layer Gradient Map
    { "adjustment/gradient_map_perceptual.psd", 0.00, 254, "Gradient Map 1: adjustment layer Gradient Map" },
    // measured 100.00, difference 0, images 1, reported: Grain 1: adjustment layer grnA
    { "adjustment/grain.psd", 99.50, 0, "Grain 1: adjustment layer Grain" },
    // measured 100.00, difference 0, images 1, reported: Grain 1: adjustment layer grnA
    { "adjustment/grain_blend_overlay.psd", 99.50, 0, "Grain 1: adjustment layer Grain" },
    // measured 99.98, difference 1, images 1, reported: Grain 1: adjustment layer grnA
    { "adjustment/grain_clipped.psd", 99.48, 1, "Grain 1: adjustment layer Grain" },
    // measured 99.93, difference 0, images 1, reported: Grain 1: adjustment layer grnA
    { "adjustment/grain_coarse.psd", 99.43, 0, "Grain 1: adjustment layer Grain" },
    // measured 99.99, difference 0, images 1, reported: Grain 1: adjustment layer grnA
    { "adjustment/grain_fine.psd", 99.49, 0, "Grain 1: adjustment layer Grain" },
    // measured 100.00, difference 1, images 1, reported: Grain 1: adjustment layer grnA (hidden layer: report not required)
    { "adjustment/grain_hidden.psd", 99.50, 1 },
    // measured 99.61, difference 0, images 1, reported: Grain 1: adjustment layer grnA
    { "adjustment/grain_max.psd", 99.11, 0, "Grain 1: adjustment layer Grain" },
    // measured 99.67, difference 0, images 1, reported: Grain 1: adjustment layer grnA
    { "adjustment/grain_smooth_large.psd", 99.17, 0, "Grain 1: adjustment layer Grain" },
    // measured 100.00, difference 0, images 2, reported: Hue/Saturation 1: adjustment layer Hue/Saturation
    { "adjustment/hue_saturation.psd", 99.50, 0, "Hue/Saturation 1: adjustment layer Hue/Saturation" },
    // measured 0.00, difference 155, images 2, reported: Invert 1: adjustment layer Invert
    { "adjustment/invert.psd", 0.00, 155, "Invert 1: adjustment layer Invert" },
    // measured 100.00, difference 0, images 2, reported: Levels 1: adjustment layer Levels
    { "adjustment/levels.psd", 99.50, 0, "Levels 1: adjustment layer Levels" },
    // measured 38.32, difference 55, images 2, reported: Levels 1: adjustment layer Levels
    { "adjustment/levels_perchannel.psd", 37.82, 55, "Levels 1: adjustment layer Levels" },
    // measured 100.00, difference 13, images 2, reported: Photo Filter 1: adjustment layer Photo Filter
    { "adjustment/photo_filter.psd", 99.50, 13, "Photo Filter 1: adjustment layer Photo Filter" },
    // measured 38.32, difference 55, images 2, reported: Posterize 1: adjustment layer Posterize
    { "adjustment/posterize.psd", 37.82, 55, "Posterize 1: adjustment layer Posterize" },
    // measured 100.00, difference 0, images 2, reported: Selective Color 1: adjustment layer Selective Color
    { "adjustment/selective_color.psd", 99.50, 0, "Selective Color 1: adjustment layer Selective Color" },
    // measured 100.00, difference 0, images 2, reported: Selective Color 1: adjustment layer Selective Color
    { "adjustment/selective_perchannel.psd", 99.50, 0, "Selective Color 1: adjustment layer Selective Color" },
    // measured 0.00, difference 127, images 2, reported: Threshold 1: adjustment layer Threshold
    { "adjustment/threshold.psd", 0.00, 127, "Threshold 1: adjustment layer Threshold" },
    // measured 100.00, difference 37, images 2, reported: Color and vibrance 1: adjustment layer Vibrance
    { "adjustment/vibrance.psd", 99.50, 37, "Color and vibrance 1: adjustment layer Vibrance" },
    // measured 69.47, difference 80, images 2, reported: Brightness/Contrast 1: adjustment layer Brightness/Contrast
    { "adjustment/with_mask.psd", 68.97, 80, "Brightness/Contrast 1: adjustment layer Brightness/Contrast" },
    // measured 100.00, difference 1, images 2, reported: nothing
    { "blend_mode/blend_interior_effects.psd", 99.50, 1 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/color.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/colorburn.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/colordodge.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/darken.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 3, reported: nothing
    { "blend_mode/darkercolor.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/difference.psd", 99.50, 0 },
    // measured 68.33, difference 128, images 2, reported: Dissolve Layer: blend mode Dissolve
    { "blend_mode/dissolve.psd", 67.83, 128, "Dissolve Layer: blend mode Dissolve" },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/divide.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/exclusion.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/hardlight.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/hardmix.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/hue.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/lighten.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 3, reported: nothing
    { "blend_mode/lightercolor.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/linearburn.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/lineardodge.psd", 99.50, 0 },
    // measured 100.00, difference 1, images 2, reported: nothing
    { "blend_mode/linearlight.psd", 99.50, 1 },
    // measured 100.00, difference 1, images 2, reported: nothing
    { "blend_mode/luminosity.psd", 99.50, 1 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/multiply.psd", 99.50, 0 },
    // measured 100.00, difference 1, images 3, reported: nothing
    { "blend_mode/opacity_fill_blend_combined.psd", 99.50, 1 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/overlay.psd", 99.50, 0 },
    // measured 100.00, difference 1, images 2, reported: nothing
    { "blend_mode/pinlight.psd", 99.50, 1 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/saturation.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/screen.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/softlight.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/subtract.psd", 99.50, 0 },
    // measured 100.00, difference 0, images 2, reported: nothing
    { "blend_mode/vividlight.psd", 99.50, 0 },
};

} // namespace

void tst_SlintGuardAdjustBlend::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/blend_mode/multiply.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
    m_report = qEnvironmentVariableIntValue("QTPSD_SLINT_REPORT") != 0;
}

// The table covers every file of adjustment/ and blend_mode/
void tst_SlintGuardAdjustBlend::coverage()
{
    QStringList onDisk;
    for (const QString &dir : { u"adjustment"_s, u"blend_mode"_s }) {
        const QStringList files = QDir(m_zoo + "/" + dir).entryList({ "*.psd", "*.psb" }, QDir::Files, QDir::Name);
        QVERIFY2(!files.isEmpty(), qPrintable(u"no files in "_s + dir));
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

void tst_SlintGuardAdjustBlend::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    QTest::addColumn<int>("maxDiff");
    QTest::addColumn<QString>("omitted");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor << r.maxDiff
                              << QString::fromUtf8(r.omitted);
}

void tst_SlintGuardAdjustBlend::guard()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    QFETCH(int, maxDiff);
    QFETCH(QString, omitted);

    const QString psd = m_zoo + "/" + file;
    QVERIFY2(QFileInfo::exists(psd), qPrintable(psd));

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    SlintCapture::Score s = SlintCapture::exportScore(psd, tmp.path());
    QVERIFY2(s.exported, qPrintable(s.log));

    const QStringList unallowed = SlintCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer (image layer, linked image, pattern, LUT/weight, merged, export hint): "_s
                        + unallowed.join(u", "_s)));

    QStringList missing;
    for (const QString &line : omitted.split(u"; "_s, Qt::SkipEmptyParts)) {
        if (!s.report.contains(line))
            missing.append(line);
    }

    int diff = -1;
    const QString skip = SlintCapture::skipReason(m_root);
    if (skip.isEmpty()) {
        const QImage truth = SlintCapture::decodeImageData(psd);
        SlintCapture::renderScore(&s, truth, tmp.path(), m_root);
        QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
        diff = RenderDiff::maxChannelDiff(truth, QImage(tmp.path() + u"/render.png"_s), true);
    }

    // stderr, not qInfo(): Qt Test drops messages after 2000, which the PSD
    // parser's warnings alone exceed
    fprintf(stderr, "SCORE %s %s maxdiff %d omissions %d images %d | %s\n", qPrintable(file),
            s.rendered ? qPrintable(QString::number(s.score, 'f', 2)) : "-", diff,
            int(s.report.size()), s.imageCount, qPrintable(s.report.join(u"; "_s)));

    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));
    if (m_report)
        return;
    QVERIFY2(s.score >= floor, qPrintable(u"%1: score %2 < floor %3"_s.arg(file).arg(s.score).arg(floor)));
    QVERIFY2(diff <= maxDiff + 2,
             qPrintable(u"%1: channel difference %2 > %3 + 2"_s.arg(file).arg(diff).arg(maxDiff)));
    const bool drawn = s.score >= 99.5 && diff <= 5;
    QVERIFY2(missing.isEmpty() || drawn,
             qPrintable(u"%1: not drawn (score %2, difference %3) and not reported: %4"_s
                                .arg(file).arg(s.score).arg(diff).arg(missing.join(u"; "_s))));
}

QTEST_MAIN(tst_SlintGuardAdjustBlend)
#include "tst_psdexporter_slint_guard_adjust_blend.moc"
