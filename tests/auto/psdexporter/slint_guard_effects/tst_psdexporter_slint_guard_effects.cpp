// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtCore/QDir>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <cstdio>

#include "slintcapture.h"

using namespace Qt::StringLiterals;

// Scored guard of the Slint export of the psd-zoo effect/ and bevel/ files.
// Per file:
//  - the export succeeds;
//  - the files under images/ are only allowed ones (image layers, linked
//    images, pattern fills, LUT/weight images, the merged image of a PSD
//    without layers, export hints): no image of a shape, text or effect;
//  - the slint-viewer FemtoVG render (scripts/slint2png.sh under xvfb-run)
//    scores at least the row's floor against the Photoshop-merged Image Data.
// Only the score part skips when a capture tool is missing.
// Floors are the measured score minus 0.5 (not below 0).
// QTPSD_SLINT_REPORT=1 prints every score instead of asserting the floor.
class tst_SlintGuardEffects : public QObject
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

namespace {
struct Row {
    const char *file;
    double floor;
};

// Each row comment is the baseline record: the measured score (Linux,
// slint-viewer 1.19.1 FemtoVG, the lower of two runs), the image files written
// and the attributes reported. A floor of 0 makes the row smoke-only: the
// left-out overlay is all the layer shows.
const Row rows[] = {
    { "bevel/chisel_hard.psd", 97.32 }, // measured 97.82, 2 image files, reported: ChiselHard: bevel and emboss effect
    { "bevel/chisel_soft.psd", 97.32 }, // measured 97.82, 2 image files, reported: ChiselSoft: bevel and emboss effect
    { "bevel/emboss.psd", 95.43 }, // measured 95.93, 2 image files, reported: Bevel Layer: bevel and emboss effect
    { "bevel/emboss_style.psd", 98.14 }, // measured 98.64, 2 image files, reported: Emboss: bevel and emboss effect
    { "bevel/outer.psd", 99.50 }, // measured 100.00, 2 image files, reported: OuterBevel: bevel and emboss effect
    { "bevel/pillow.psd", 98.67 }, // measured 99.17, 2 image files, reported: Pillow: bevel and emboss effect
    { "bevel/stroke_emboss.psd", 99.50 }, // measured 100.00, 2 image files, reported: StrokeEmboss: bevel and emboss effect
    { "bevel/texture.psd", 97.32 }, // measured 97.82, 2 image files, reported: BevelTexture: bevel and emboss effect
    { "effect/color_overlay.psd", 0.00 }, // measured 0.00, 2 image files, reported: Color Overlay Layer: color overlay effect
    { "effect/color_overlay_blendmode.psd", 54.94 }, // measured 55.44, 2 image files, reported: ColorOverlayBlend: color overlay effect
    { "effect/combined_3.psd", 93.61 }, // measured 94.11, 2 image files, reported: Multi Effects: drop shadow effect; Multi Effects: inner shadow effect; Multi Effects: outer glow effect
    { "effect/disabled.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "effect/drop_shadow.psd", 94.26 }, // measured 94.76, 2 image files, reported: Drop Shadow Layer: drop shadow effect
    { "effect/drop_shadow_knockout.psd", 91.12 }, // measured 91.62, 2 image files, reported: KnockoutShadow: drop shadow effect
    { "effect/drop_shadow_noise.psd", 99.50 }, // measured 100.00, 2 image files, reported: Noise: drop shadow effect
    { "effect/drop_shadow_spread.psd", 99.50 }, // measured 100.00, 2 image files, reported: Spread: drop shadow effect
    { "effect/global_light.psd", 99.50 }, // measured 100.00, 2 image files, reported: GlobalLight: drop shadow effect
    { "effect/gradient_overlay.psd", 0.00 }, // measured 0.00, 2 image files, reported: Gradient Overlay Target: gradient overlay effect
    { "effect/gradient_overlay2.psd", 0.00 }, // measured 0.00, 2 image files, reported: GradOverlay: gradient overlay effect
    { "effect/gradient_overlay_classic.psd", 99.50 }, // measured 100.00, 1 image file, reported: Rectangle 1: gradient overlay effect
    { "effect/gradient_overlay_linear.psd", 99.50 }, // measured 100.00, 1 image file, reported: Rectangle 1: gradient overlay effect
    { "effect/gradient_overlay_perceptual.psd", 99.50 }, // measured 100.00, 1 image file, reported: Rectangle 1: gradient overlay effect
    { "effect/gradient_overlay_perceptual_radial.psd", 99.50 }, // measured 100.00, 1 image file, reported: Ellipse 1: gradient overlay effect
    { "effect/gradient_overlay_smooth.psd", 99.50 }, // measured 100.00, 1 image file, reported: Rectangle 1: gradient overlay effect
    { "effect/gradient_overlay_stripes.psd", 99.50 }, // measured 100.00, 1 image file, reported: Rectangle 1: gradient overlay effect
    { "effect/inner_glow.psd", 92.90 }, // measured 93.40, 2 image files, reported: Inner Glow Layer: inner glow effect
    { "effect/inner_glow_center.psd", 14.80 }, // measured 15.30, 2 image files, reported: Inner Glow Center: inner glow effect
    { "effect/inner_shadow.psd", 94.23 }, // measured 94.73, 2 image files, reported: Inner Shadow Layer: inner shadow effect
    { "effect/knockout_deep.psd", 99.50 }, // measured 100.00, 3 image files, reported: nothing
    { "effect/knockout_shallow.psd", 99.50 }, // measured 100.00, 3 image files, reported: nothing
    { "effect/multiple_effects.psd", 21.12 }, // measured 21.62, 2 image files, reported: MultiEffect: drop shadow effect; MultiEffect: color overlay effect
    { "effect/multiple_styled_layers.psd", 96.37 }, // measured 96.87, 4 image files, reported: Styled 1: drop shadow effect; Styled 2: drop shadow effect; Styled 3: drop shadow effect
    { "effect/outer_glow.psd", 99.50 }, // measured 100.00, 2 image files, reported: Outer Glow Layer: outer glow effect
    { "effect/outer_glow_spread.psd", 99.50 }, // measured 100.00, 2 image files, reported: GlowSpread: outer glow effect
    { "effect/pattern_overlay_angle.psd", 0.86 }, // measured 1.36, 1 image file, reported: Rectangle 1: pattern overlay effect
    { "effect/satin.psd", 12.36 }, // measured 12.86, 2 image files, reported: Satin: satin effect
    { "effect/scaled.psd", 94.26 }, // measured 94.76, 2 image files, reported: ScaledFX: drop shadow effect
    { "effect/stroke_center.psd", 98.45 }, // measured 98.95, 2 image files, reported: nothing
    { "effect/stroke_effect.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "effect/stroke_gradient.psd", 99.50 }, // measured 100.00, 2 image files, reported: GradStroke: gradient stroke effect
    { "effect/stroke_gradient_smooth.psd", 75.59 }, // measured 76.09, 1 image file, reported: Ellipse 1: stroke effect
    { "effect/stroke_gradient_stripes.psd", 59.06 }, // measured 59.56, 1 image file, reported: Rectangle 1: stroke effect
    { "effect/stroke_inside.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "effect/stroke_outside.psd", 99.50 }, // measured 100.00, 2 image files, reported: nothing
    { "effect/stroke_pattern_angle.psd", 90.78 }, // measured 91.28, 1 image file, reported: Ellipse 1: stroke effect
};
}

void tst_SlintGuardEffects::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/effect/drop_shadow.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_SlintGuardEffects::coverage()
{
    QSet<QString> have;
    for (const Row &r : rows)
        have.insert(QString::fromLatin1(r.file));
    QStringList missing;
    for (const QString &dir : { u"effect"_s, u"bevel"_s }) {
        const auto files = QDir(m_zoo + u"/"_s + dir).entryList({ u"*.psd"_s, u"*.psb"_s }, QDir::Files, QDir::Name);
        QVERIFY2(!files.isEmpty(), qPrintable(u"no files in "_s + dir));
        for (const QString &f : files) {
            if (!have.contains(dir + u"/"_s + f))
                missing << dir + u"/"_s + f;
        }
    }
    QVERIFY2(missing.isEmpty(), qPrintable(u"files without a row: "_s + missing.join(u", "_s)));
}

void tst_SlintGuardEffects::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_SlintGuardEffects::guard()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    const QString psd = m_zoo + u"/"_s + file;
    QVERIFY(QFileInfo::exists(psd));

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    SlintCapture::Score s = SlintCapture::exportScore(psd, tmp.path());
    QVERIFY2(s.exported, qPrintable(s.log));

    const QStringList unallowed = SlintCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer (image layer, linked image, pattern, LUT/weight, merged, export hint): "_s
                        + unallowed.join(u", "_s)));

    const QString reason = SlintCapture::skipReason(m_root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(u"score: "_s + reason));
    SlintCapture::renderScore(&s, SlintCapture::decodeImageData(psd), tmp.path(), m_root);
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    // The floors are FemtoVG scores; the software fallback draws less
    QVERIFY2(!s.software, "rendered with the software renderer");
    // stderr, not qInfo: QtTest stops printing messages after its warning limit
    if (qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT")) {
        fprintf(stderr, "SCORE\t%s\t%.2f\t%d\t%s\t%s\n", qPrintable(file), s.score, s.imageCount,
                qPrintable(s.exportInfo.images.join(u","_s)), qPrintable(s.report.join(u"; "_s)));
        return;
    }
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < floor %3"_s.arg(file).arg(s.score).arg(floor)));
}

QTEST_MAIN(tst_SlintGuardEffects)
#include "tst_psdexporter_slint_guard_effects.moc"
