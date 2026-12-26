// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// LVGL's lv_grad_init_stops() accepts at most LV_GRADIENT_MAX_STOPS (8 by
// default) stops and loops forever on more. Checks the stop resampler of the
// LVGL plugin on synthetic gradients, and that the C code generated for the
// psd-zoo files whose gradients have more than 8 stops never passes more.
// Only psd-zoo files are used.

#include "lvglgradientstops.h"

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <cmath>

using namespace Qt::StringLiterals;

class tst_PsdExporterLvglGradientStops : public QObject {
    Q_OBJECT
private slots:
    void keepsShortGradients();
    void collinearStopsAreExact();
    void smoothRampStaysClose();
    void keepsHardEdges();
    void monotonicOffsets();
    void stopsFromLut();
    void generatedCode_data();
    void generatedCode();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
    QString exportFile(const QString &rel, const QDir &out) const;
};

namespace {

quint32 rgb(int r, int g, int b)
{
    return (quint32(qBound(0, r, 255)) << 16) | (quint32(qBound(0, g, 255)) << 8) | quint32(qBound(0, b, 255));
}

double fullError(const QList<LvglGradientStop> &a, const QList<LvglGradientStop> &b)
{
    return lvglGradientRampError(a, b, 0, 255);
}

void verifyShape(const QList<LvglGradientStop> &original, const QList<LvglGradientStop> &capped)
{
    QVERIFY(capped.size() <= lvglMaxGradientStops);
    QVERIFY(capped.size() >= 2);
    QCOMPARE(capped.first().offset, original.first().offset);
    QCOMPARE(capped.last().offset, original.last().offset);
    for (qsizetype i = 1; i < capped.size(); ++i)
        QVERIFY(capped.at(i - 1).offset <= capped.at(i).offset);
}

// Uniform resampling of the original ramp to n stops, as a reference
QList<LvglGradientStop> uniform(const QList<LvglGradientStop> &stops, int n)
{
    QList<LvglGradientStop> ret;
    const int from = stops.first().offset;
    const int to = stops.last().offset;
    for (int i = 0; i < n; ++i) {
        const int x = from + qRound((to - from) * i / double(n - 1));
        const auto c = lvglGradientRampAt(stops, x);
        ret.append({ x, rgb(qRound(c[0]), qRound(c[1]), qRound(c[2])), qRound(c[3]) });
    }
    return ret;
}

} // namespace

void tst_PsdExporterLvglGradientStops::keepsShortGradients()
{
    const QList<LvglGradientStop> stops = {
        { 0, 0xff0000, 255 }, { 100, 0x00ff00, 128 }, { 255, 0x0000ff, 0 },
    };
    const auto capped = lvglCapGradientStops(stops);
    QCOMPARE(capped.size(), stops.size());
    for (qsizetype i = 0; i < stops.size(); ++i) {
        QCOMPARE(capped.at(i).offset, stops.at(i).offset);
        QCOMPARE(capped.at(i).rgb, stops.at(i).rgb);
        QCOMPARE(capped.at(i).opa, stops.at(i).opa);
    }
}

void tst_PsdExporterLvglGradientStops::collinearStopsAreExact()
{
    // 8 knots of a piecewise-linear ramp, each segment subdivided by extra
    // stops lying on it: 22 stops whose ramp 8 stops reproduce exactly
    const QList<LvglGradientStop> knots = {
        { 0, rgb(0, 0, 0), 255 },     { 30, rgb(255, 0, 0), 255 },  { 60, rgb(255, 255, 0), 200 },
        { 100, rgb(0, 255, 0), 120 }, { 140, rgb(0, 255, 255), 60 }, { 180, rgb(0, 0, 255), 255 },
        { 220, rgb(255, 0, 255), 255 }, { 255, rgb(255, 255, 255), 0 },
    };
    QList<LvglGradientStop> stops;
    for (qsizetype i = 0; i + 1 < knots.size(); ++i) {
        stops.append(knots.at(i));
        const int a = knots.at(i).offset;
        const int b = knots.at(i + 1).offset;
        for (int k = 1; k <= 2; ++k) {
            // Offsets where the ramp hits whole channel values
            const int x = a + (b - a) * k / 3;
            const auto c = lvglGradientRampAt(knots, x);
            stops.append({ x, rgb(qRound(c[0]), qRound(c[1]), qRound(c[2])), qRound(c[3]) });
        }
    }
    stops.append(knots.last());
    QCOMPARE(stops.size(), 22);
    // The subdivided ramp matches the knots up to the channel rounding
    QVERIFY(fullError(knots, stops) <= 1.0);

    const auto capped = lvglCapGradientStops(stops);
    verifyShape(stops, capped);
    QCOMPARE(capped.size(), 8);
    QVERIFY2(fullError(stops, capped) <= 1.5, qPrintable(QString::number(fullError(stops, capped))));
}

void tst_PsdExporterLvglGradientStops::smoothRampStaysClose()
{
    // 16 stops sampled from smooth curves in every channel
    QList<LvglGradientStop> stops;
    for (int i = 0; i < 16; ++i) {
        const double t = i / 15.0;
        stops.append({ qRound(t * 255),
                       rgb(qRound(127.5 + 127.5 * std::sin(t * M_PI * 1.5)),
                           qRound(255 * t * t), qRound(255 * (1 - t))),
                       qRound(255 * (0.5 + 0.5 * std::cos(t * M_PI))) });
    }
    const auto capped = lvglCapGradientStops(stops);
    verifyShape(stops, capped);
    QCOMPARE(capped.size(), 8);
    const double err = fullError(stops, capped);
    const double uniformErr = fullError(stops, uniform(stops, 8));
    qDebug() << "max channel error: greedy" << err << "uniform" << uniformErr;
    // A smooth ramp is matched within a few levels, and never worse than
    // resampling it uniformly
    QVERIFY2(err <= 12.0, qPrintable(QString::number(err)));
    QVERIFY(err <= uniformErr);
}

void tst_PsdExporterLvglGradientStops::keepsHardEdges()
{
    // Two hard edges among 12 stops; the edges dominate the ramp and must
    // survive the reduction
    QList<LvglGradientStop> stops = {
        { 0, rgb(0, 0, 0), 255 },       { 20, rgb(10, 10, 10), 255 },  { 40, rgb(20, 20, 20), 255 },
        { 60, rgb(30, 30, 30), 255 },   { 80, rgb(40, 40, 40), 255 },  { 80, rgb(255, 0, 0), 255 },
        { 120, rgb(250, 0, 0), 255 },   { 160, rgb(245, 0, 0), 255 },  { 160, rgb(0, 0, 255), 0 },
        { 200, rgb(0, 0, 250), 0 },     { 230, rgb(0, 0, 245), 0 },    { 255, rgb(0, 0, 240), 0 },
    };
    const auto capped = lvglCapGradientStops(stops);
    verifyShape(stops, capped);
    QCOMPARE(capped.size(), 8);
    const double err = fullError(stops, capped);
    QVERIFY2(err <= 3.0, qPrintable(QString::number(err)));
}

void tst_PsdExporterLvglGradientStops::monotonicOffsets()
{
    // Out-of-order and out-of-range offsets come out monotonic in 0..255
    QList<LvglGradientStop> stops;
    for (int i = 0; i < 12; ++i)
        stops.append({ (i == 5) ? 10 : i * 25 - 5, rgb(i * 20, 255 - i * 20, 128), 255 });
    const auto capped = lvglCapGradientStops(stops);
    QVERIFY(capped.size() <= lvglMaxGradientStops);
    QCOMPARE(capped.first().offset, 0);
    for (qsizetype i = 1; i < capped.size(); ++i)
        QVERIFY(capped.at(i - 1).offset <= capped.at(i).offset);
    QVERIFY(capped.last().offset <= 255);
}

QString tst_PsdExporterLvglGradientStops::exportFile(const QString &rel, const QDir &out) const
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(rel));
    auto exporter = QPsdExporterPlugin::plugin("LVGL");
    if (!exporter)
        return {};
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    exporter->exportTo(&model, out.absolutePath(), config);
    QFile f(out.filePath("main_screen.c"));
    if (!f.open(QFile::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll());
}

// Stops of a sampled ramp (QPsdShapeLayerItem::FillGradient::lut): a smooth
// ramp is sampled evenly from 0 to 255, stripes become hard steps
void tst_PsdExporterLvglGradientStops::stopsFromLut()
{
    QList<quint32> lut;
    for (int i = 0; i < 1024; ++i) {
        const int v = qRound(i * 255 / 1023.0);
        lut.append(0xff000000u | quint32(v) << 16 | quint32(255 - v));
    }
    const auto smooth = lvglGradientStopsFromLut(lut, false, {}, 16);
    QCOMPARE(smooth.size(), 16);
    QCOMPARE(smooth.first().offset, 0);
    QCOMPARE(smooth.first().rgb, 0x0000ffu);
    QCOMPARE(smooth.last().offset, 255);
    QCOMPARE(smooth.last().rgb, 0xff0000u);
    QCOMPARE(smooth.last().opa, 255);

    // Two stripes: red up to 0.5, half transparent green after it
    QList<quint32> striped;
    for (int i = 0; i < 1024; ++i)
        striped.append(i < 512 ? 0xffff0000u : 0x8000ff00u);
    const auto steps = lvglGradientStopsFromLut(striped, true, { 0.0, 0.5, 1.0 });
    QCOMPARE(steps.size(), 4);
    QCOMPARE(steps.at(0).offset, 0);
    QCOMPARE(steps.at(1).offset, 128);
    QCOMPARE(steps.at(1).rgb, 0xff0000u);
    QCOMPARE(steps.at(2).offset, 128);
    QCOMPARE(steps.at(2).rgb, 0x00ff00u);
    QCOMPARE(steps.at(2).opa, 0x80);
    QCOMPARE(steps.at(3).offset, 255);
}

void tst_PsdExporterLvglGradientStops::generatedCode_data()
{
    QTest::addColumn<QString>("psd");
    // psd-zoo files whose exported gradients had more than 8 stops before
    // the cap (found by exporting all files of the similarity report)
    QTest::newRow("adjustment/clarity_clipped.psd") << u"adjustment/clarity_clipped.psd"_s;
    QTest::newRow("adjustment/clarity_dehaze.psd") << u"adjustment/clarity_dehaze.psd"_s;
    QTest::newRow("adjustment/clarity_dehaze_both.psd") << u"adjustment/clarity_dehaze_both.psd"_s;
    QTest::newRow("adjustment/clarity_dehaze_max.psd") << u"adjustment/clarity_dehaze_max.psd"_s;
    QTest::newRow("adjustment/clarity_grain_stacked.psd") << u"adjustment/clarity_grain_stacked.psd"_s;
    QTest::newRow("adjustment/clarity_negative.psd") << u"adjustment/clarity_negative.psd"_s;
    QTest::newRow("adjustment/clarity_positive.psd") << u"adjustment/clarity_positive.psd"_s;
    QTest::newRow("adjustment/color_lookup.psd") << u"adjustment/color_lookup.psd"_s;
    QTest::newRow("adjustment/dehaze_negative.psd") << u"adjustment/dehaze_negative.psd"_s;
    QTest::newRow("adjustment/dehaze_positive.psd") << u"adjustment/dehaze_positive.psd"_s;
    QTest::newRow("adjustment/gradient_map_perceptual.psd") << u"adjustment/gradient_map_perceptual.psd"_s;
    QTest::newRow("adjustment/grain.psd") << u"adjustment/grain.psd"_s;
    QTest::newRow("adjustment/grain_blend_overlay.psd") << u"adjustment/grain_blend_overlay.psd"_s;
    QTest::newRow("adjustment/grain_clipped.psd") << u"adjustment/grain_clipped.psd"_s;
    QTest::newRow("adjustment/grain_coarse.psd") << u"adjustment/grain_coarse.psd"_s;
    QTest::newRow("adjustment/grain_fine.psd") << u"adjustment/grain_fine.psd"_s;
    QTest::newRow("adjustment/grain_hidden.psd") << u"adjustment/grain_hidden.psd"_s;
    QTest::newRow("adjustment/grain_max.psd") << u"adjustment/grain_max.psd"_s;
    QTest::newRow("adjustment/grain_smooth_large.psd") << u"adjustment/grain_smooth_large.psd"_s;
    QTest::newRow("document/artboard_with_text_and_adjustment.psd") << u"document/artboard_with_text_and_adjustment.psd"_s;
    QTest::newRow("fill/gradient_angle.psd") << u"fill/gradient_angle.psd"_s;
    QTest::newRow("fill/gradient_dither.psd") << u"fill/gradient_dither.psd"_s;
    QTest::newRow("fill/gradient_interp_all_stacked.psd") << u"fill/gradient_interp_all_stacked.psd"_s;
    QTest::newRow("fill/gradient_interp_classic.psd") << u"fill/gradient_interp_classic.psd"_s;
    QTest::newRow("fill/gradient_interp_classic_midpoint.psd") << u"fill/gradient_interp_classic_midpoint.psd"_s;
    QTest::newRow("fill/gradient_interp_linear.psd") << u"fill/gradient_interp_linear.psd"_s;
    QTest::newRow("fill/gradient_interp_linear_reverse_dither.psd") << u"fill/gradient_interp_linear_reverse_dither.psd"_s;
    QTest::newRow("fill/gradient_interp_perceptual.psd") << u"fill/gradient_interp_perceptual.psd"_s;
    QTest::newRow("fill/gradient_interp_perceptual_angle.psd") << u"fill/gradient_interp_perceptual_angle.psd"_s;
    QTest::newRow("fill/gradient_interp_perceptual_radial.psd") << u"fill/gradient_interp_perceptual_radial.psd"_s;
    QTest::newRow("fill/gradient_interp_perceptual_reflected.psd") << u"fill/gradient_interp_perceptual_reflected.psd"_s;
    QTest::newRow("fill/gradient_interp_perceptual_scale_offset.psd") << u"fill/gradient_interp_perceptual_scale_offset.psd"_s;
    QTest::newRow("fill/gradient_interp_smooth.psd") << u"fill/gradient_interp_smooth.psd"_s;
    QTest::newRow("fill/gradient_interp_smooth_transparency.psd") << u"fill/gradient_interp_smooth_transparency.psd"_s;
    // fill/gradient_interp_stripes_five.psd: its five stripes are solid
    // lv_obj children now (no gradient); lvgl_guard_fills_shapes scores it
    QTest::newRow("fill/gradient_linear.psd") << u"fill/gradient_linear.psd"_s;
    QTest::newRow("fill/gradient_opacity_stops.psd") << u"fill/gradient_opacity_stops.psd"_s;
    QTest::newRow("fill/gradient_radial.psd") << u"fill/gradient_radial.psd"_s;
    QTest::newRow("fill/gradient_reflected.psd") << u"fill/gradient_reflected.psd"_s;
    QTest::newRow("fill/gradient_three_stops.psd") << u"fill/gradient_three_stops.psd"_s;
    QTest::newRow("psb/clarity_and_grain.psb") << u"psb/clarity_and_grain.psb"_s;
    QTest::newRow("psb/gradient_and_adjustment.psb") << u"psb/gradient_and_adjustment.psb"_s;
    QTest::newRow("shape/gradient_fill.psd") << u"shape/gradient_fill.psd"_s;
    QTest::newRow("shape/gradient_fill_perceptual.psd") << u"shape/gradient_fill_perceptual.psd"_s;
}

void tst_PsdExporterLvglGradientStops::generatedCode()
{
    QFETCH(QString, psd);
    if (zoo(psd).isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QTemporaryDir tmp;
    const QString code = exportFile(psd, QDir(tmp.path()));
    QVERIFY(!code.isEmpty());

    const auto arrayLength = [&](const QString &name, QList<int> *values) -> int {
        const QRegularExpression re(u"\\b"_s + QRegularExpression::escape(name) + u"\\[\\] = \\{([^}]*)\\};"_s);
        const auto m = re.match(code);
        if (!m.hasMatch())
            return -1;
        if (values) {
            for (const auto &v : m.captured(1).split(u',', Qt::SkipEmptyParts)) {
                if (!v.trimmed().isEmpty())
                    values->append(v.trimmed().toInt());
            }
        }
        // Elements end with a comma; LV_COLOR_MAKE(...) has inner commas
        return int(m.captured(1).count(u"LV_COLOR_MAKE"_s) > 0 ? m.captured(1).count(u"LV_COLOR_MAKE"_s)
                                                               : m.captured(1).count(u','));
    };

    static const QRegularExpression initRe(
        u"lv_grad_init_stops\\(&grad_(\\w+), stops_\\1_colors, stops_\\1_opa, stops_\\1_fracs, (\\d+)\\);"_s);
    int gradients = 0;
    for (auto it = initRe.globalMatch(code); it.hasNext();) {
        const auto m = it.next();
        const QString n = m.captured(1);
        const int count = m.captured(2).toInt();
        ++gradients;
        QVERIFY2(count >= 2 && count <= 8, qPrintable(u"%1: %2 stops"_s.arg(n).arg(count)));
        QCOMPARE(arrayLength(u"stops_%1_colors"_s.arg(n), nullptr), count);
        QCOMPARE(arrayLength(u"stops_%1_opa"_s.arg(n), nullptr), count);
        QList<int> fracs;
        QCOMPARE(arrayLength(u"stops_%1_fracs"_s.arg(n), &fracs), count);
        QCOMPARE(fracs.size(), count);
        for (int i = 1; i < fracs.size(); ++i)
            QVERIFY2(fracs.at(i - 1) <= fracs.at(i), qPrintable(n));
        QVERIFY(fracs.first() >= 0 && fracs.last() <= 255);
    }
    // Every call has the expected form
    QCOMPARE(code.count(u"lv_grad_init_stops("_s), gradients);
    QVERIFY2(gradients > 0, qPrintable(psd));
}

QTEST_MAIN(tst_PsdExporterLvglGradientStops)
#include "tst_psdexporter_lvgl_gradient_stops.moc"
