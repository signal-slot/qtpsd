// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/qpsdadjustments.h>
#include <QtPsdGui/qpsdgradientsampler.h>

#include <cmath>

using namespace Qt::StringLiterals;
using namespace QtPsdGui;

namespace {

struct Stop { double pos; QColor color; }; // pos in 0..1

// A 'grdm' descriptor as the parser hands it to the renderer
QVariantMap gradMap(const QList<Stop> &stops, double interpolation)
{
    QVariantList list;
    for (const auto &s : stops) {
        QVariantMap m;
        m.insert(u"color"_s, s.color);
        m.insert(u"location"_s, s.pos * 4096.0);
        m.insert(u"midpoint"_s, 50);
        list.append(m);
    }
    QVariantMap d;
    d.insert(u"colorStops"_s, list);
    d.insert(u"method"_s, u"Gcls"_s);
    d.insert(u"interpolation"_s, interpolation);
    return d;
}

QList<GradientColorStop> helperStops(const QList<Stop> &stops)
{
    QList<GradientColorStop> out;
    for (const auto &s : stops)
        out.append({ s.pos, s.color, 0.5 });
    return out;
}

const QList<Stop> threeStops = {
    { 0.0, QColor(255, 0, 0) }, { 0.4, QColor(0, 255, 0) }, { 1.0, QColor(0, 0, 255) } };
const QList<Stop> fourStops = {
    { 0.0, QColor(255, 0, 0) }, { 0.2, QColor(255, 255, 0) },
    { 0.6, QColor(0, 128, 255) }, { 1.0, QColor(20, 20, 20) } };

bool near(QRgb a, const QColor &b, int tol, int *worst = nullptr)
{
    const int d = qMax(qAbs(qRed(a) - b.red()),
                       qMax(qAbs(qGreen(a) - b.green()), qAbs(qBlue(a) - b.blue())));
    if (worst)
        *worst = qMax(*worst, d);
    return d <= tol;
}

// Independent piecewise-linear interpolation of the stop colours
QColor linearAt(const QList<Stop> &stops, double t)
{
    if (t <= stops.first().pos)
        return stops.first().color;
    for (int k = 0; k + 1 < stops.size(); ++k) {
        if (t <= stops[k + 1].pos) {
            const double f = (t - stops[k].pos) / (stops[k + 1].pos - stops[k].pos);
            auto mix = [f](int a, int b) { return int(std::lround(a + f * (b - a))); };
            return QColor(mix(stops[k].color.red(), stops[k + 1].color.red()),
                          mix(stops[k].color.green(), stops[k + 1].color.green()),
                          mix(stops[k].color.blue(), stops[k + 1].color.blue()));
        }
    }
    return stops.last().color;
}

} // namespace

class tst_GradMapEase : public QObject
{
    Q_OBJECT
private slots:
    void lutMatchesHelper_data();
    void lutMatchesHelper();
    void stopsAreExact_data();
    void stopsAreExact();
    void notEasedTwice();
    void zeroSmoothnessIsLinear_data();
    void zeroSmoothnessIsLinear();
    void smoothnessChangesLut();
};

static void addCases()
{
    const QList<std::pair<const char *, double>> smooth = {
        { "0", 0.0 }, { "50", 2048.0 }, { "100", 4096.0 } };
    for (const auto &s : smooth) {
        QTest::newRow((QByteArray("3stops-") + s.first).constData()) << 3 << s.second;
        QTest::newRow((QByteArray("4stops-") + s.first).constData()) << 4 << s.second;
    }
}

void tst_GradMapEase::lutMatchesHelper_data()
{
    QTest::addColumn<int>("count");
    QTest::addColumn<double>("interpolation");
    addCases();
}

void tst_GradMapEase::lutMatchesHelper()
{
    QFETCH(int, count);
    QFETCH(double, interpolation);
    const auto &stops = count == 3 ? threeStops : fourStops;
    const QList<QRgb> lut = gradientMapLut(gradMap(stops, interpolation));
    QCOMPARE(lut.size(), 256);

    const double weight = gradientEaseWeight(GradientMethod::Classic, interpolation);
    const auto hs = helperStops(stops);

    // every entry (so the stop positions and all midpoints between stops)
    int worst = 0;
    for (int i = 0; i < 256; ++i) {
        const QColor e = easedClassicGradientColor(hs, i / 255.0, weight);
        QVERIFY2(near(lut[i], e, 1, &worst), qPrintable(QStringLiteral("entry %1").arg(i)));
        QCOMPARE(qAlpha(lut[i]), 255);
    }
    // explicit midpoints between neighbouring stops (t = 0.2 grid => exact LUT indices
    // for 3 stops: 0.2, 0.7; for 4 stops: 0.1, 0.4, 0.8)
    const QList<double> mids = count == 3 ? QList<double>{ 0.2, 0.7 } : QList<double>{ 0.1, 0.4, 0.8 };
    for (double t : mids) {
        const int i = int(std::lround(t * 255.0));
        QVERIFY(near(lut[i], easedClassicGradientColor(hs, i / 255.0, weight), 1));
    }
}

void tst_GradMapEase::stopsAreExact_data()
{
    QTest::addColumn<int>("count");
    QTest::addColumn<double>("interpolation");
    addCases();
}

void tst_GradMapEase::stopsAreExact()
{
    QFETCH(int, count);
    QFETCH(double, interpolation);
    const auto &stops = count == 3 ? threeStops : fourStops;
    const QList<QRgb> lut = gradientMapLut(gradMap(stops, interpolation));
    // stop positions fall on LUT indices (multiples of 0.2 => 51 steps)
    for (const auto &s : stops) {
        const int i = int(std::lround(s.pos * 255.0));
        QVERIFY2(near(lut[i], s.color, 1), qPrintable(QStringLiteral("stop at %1").arg(i)));
    }
}

void tst_GradMapEase::notEasedTwice()
{
    // The helper already eases; a second smoothstep on t must not be in the LUT.
    const double interpolation = 4096.0;
    const double weight = gradientEaseWeight(GradientMethod::Classic, interpolation);
    for (const auto *stopsPtr : { &threeStops, &fourStops }) {
        const auto &stops = *stopsPtr;
        const QList<QRgb> lut = gradientMapLut(gradMap(stops, interpolation));
        const auto hs = helperStops(stops);
        int maxDiff = 0;
        for (int i = 0; i < 256; ++i) {
            const double t = i / 255.0;
            const double t2 = t * t * (3.0 - 2.0 * t);
            const QColor twice = easedClassicGradientColor(hs, t2, weight);
            near(lut[i], twice, 255, &maxDiff);
        }
        QVERIFY2(maxDiff > 8, qPrintable(QStringLiteral("LUT looks double eased (%1)").arg(maxDiff)));
    }
}

void tst_GradMapEase::zeroSmoothnessIsLinear_data()
{
    QTest::addColumn<int>("count");
    QTest::newRow("3stops") << 3;
    QTest::newRow("4stops") << 4;
}

void tst_GradMapEase::zeroSmoothnessIsLinear()
{
    QFETCH(int, count);
    const auto &stops = count == 3 ? threeStops : fourStops;
    const QList<QRgb> lut = gradientMapLut(gradMap(stops, 0.0));
    for (int i = 0; i < 256; ++i) {
        const QColor e = linearAt(stops, i / 255.0);
        // +-1 for the expected value's rounding plus +-1 for the LUT's
        QVERIFY2(near(lut[i], e, 2), qPrintable(QStringLiteral("entry %1").arg(i)));
    }
}

void tst_GradMapEase::smoothnessChangesLut()
{
    // Guards the weight actually reaching the LUT: 100% differs from 0%
    const QList<QRgb> flat = gradientMapLut(gradMap(threeStops, 0.0));
    const QList<QRgb> eased = gradientMapLut(gradMap(threeStops, 4096.0));
    int maxDiff = 0;
    for (int i = 0; i < 256; ++i)
        near(flat[i], QColor(eased[i]), 255, &maxDiff);
    QVERIFY(maxDiff > 3);
}

QTEST_APPLESS_MAIN(tst_GradMapEase)
#include "tst_gradmapease.moc"
