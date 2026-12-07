// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/qpsdgradientsampler.h>

#include <cmath>
#include <limits>

using namespace QtPsdGui;

namespace {

GradientSpec twoStops(const QColor &a, const QColor &b, GradientMethod m,
                      double midpoint = 0.5)
{
    GradientSpec s;
    s.colorStops = { { 0.0, a, midpoint }, { 1.0, b, 0.5 } };
    s.method = m;
    return s;
}

double lin(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
double unlin(double c) { return c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(c, 1 / 2.4) - 0.055; }

// Published Oklab formulas (Björn Ottosson), written independently of the implementation.
struct Lab { double L, a, b; };
Lab toOklab(double r, double g, double b)
{
    r = lin(r); g = lin(g); b = lin(b);
    const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    const double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    const double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    return { 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
             1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
             0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s };
}
void fromOklab(const Lab &c, double out[3])
{
    const double l_ = c.L + 0.3963377774 * c.a + 0.2158037573 * c.b;
    const double m_ = c.L - 0.1055613458 * c.a - 0.0638541728 * c.b;
    const double s_ = c.L - 0.0894841775 * c.a - 1.2914855480 * c.b;
    const double l = l_ * l_ * l_, m = m_ * m_ * m_, s = s_ * s_ * s_;
    out[0] = unlin(std::clamp(4.0767416621 * l - 3.3077115913 * m + 0.2307590544 * s, 0.0, 1.0));
    out[1] = unlin(std::clamp(-1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s, 0.0, 1.0));
    out[2] = unlin(std::clamp(-0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s, 0.0, 1.0));
}

} // namespace

class tst_GradientSampler : public QObject
{
    Q_OBJECT
private slots:
    void endpoints();
    void classicMidpoint();
    void linearLightMidpoint();
    void oklabMidpoint_data();
    void oklabMidpoint();
    void midpointShifts();
    void transparency();
    void reverse();
    void easeWeight();
    void easedTwoStopClosedForm();
    void easedThreeStopContinuity();
    void easeSmoothnessZeroIsLinear();
    void easedLut();
    void unknownMethodIsClassic();
    void descriptorMap();
    void gradientStops();
    void descriptorColorClasses();
    void nonFiniteStops();
    void nonFiniteValues_data();
    void nonFiniteValues();
};

void tst_GradientSampler::endpoints()
{
    for (auto m : { GradientMethod::Classic, GradientMethod::Linear,
                    GradientMethod::Perceptual, GradientMethod::Smooth }) {
        const auto lut = sampleGradientLut(twoStops(QColor(10, 200, 30), QColor(250, 20, 130), m), 4096);
        QCOMPARE(lut.size(), 4096);
        QCOMPARE(lut.first(), qRgba(10, 200, 30, 255));
        QCOMPARE(lut.last(), qRgba(250, 20, 130, 255));
    }
}

void tst_GradientSampler::classicMidpoint()
{
    const auto lut = sampleGradientLut(twoStops(Qt::black, Qt::white, GradientMethod::Classic), 257);
    QCOMPARE(lut.at(128), qRgba(128, 128, 128, 255)); // round(127.5)
    const auto lut2 = sampleGradientLut(twoStops(QColor(10, 100, 200), QColor(50, 40, 0), GradientMethod::Classic), 3);
    QCOMPARE(lut2.at(1), qRgba(30, 70, 100, 255));
}

void tst_GradientSampler::linearLightMidpoint()
{
    const auto lut = sampleGradientLut(twoStops(Qt::black, Qt::white, GradientMethod::Linear), 3);
    const int expected = qRound(unlin(0.5) * 255.0);
    QCOMPARE(expected, 188);
    QCOMPARE(qRed(lut.at(1)), 188);
    QCOMPARE(qGreen(lut.at(1)), 188);
    QCOMPARE(qBlue(lut.at(1)), 188);
}

void tst_GradientSampler::oklabMidpoint_data()
{
    QTest::addColumn<int>("method");
    QTest::newRow("perceptual") << int(GradientMethod::Perceptual);
    QTest::newRow("smooth") << int(GradientMethod::Smooth);
}

void tst_GradientSampler::oklabMidpoint()
{
    QFETCH(int, method);
    const auto lut = sampleGradientLut(twoStops(Qt::red, Qt::blue, GradientMethod(method)), 3);
    const Lab a = toOklab(1, 0, 0), b = toOklab(0, 0, 1);
    double rgb[3];
    fromOklab({ (a.L + b.L) / 2, (a.a + b.a) / 2, (a.b + b.b) / 2 }, rgb);
    QVERIFY(std::abs(qRed(lut.at(1)) - qRound(rgb[0] * 255)) <= 1);
    QVERIFY(std::abs(qGreen(lut.at(1)) - qRound(rgb[1] * 255)) <= 1);
    QVERIFY(std::abs(qBlue(lut.at(1)) - qRound(rgb[2] * 255)) <= 1);
    // differs clearly from the gamma-sRGB average (128, 0, 128)
    QVERIFY(std::abs(qRed(lut.at(1)) - 128) > 10);
}

void tst_GradientSampler::midpointShifts()
{
    // midpoint at 25%: the 50% mix sits at t = 0.25
    const auto lut = sampleGradientLut(twoStops(Qt::black, Qt::white, GradientMethod::Classic, 0.25), 5);
    QCOMPARE(lut.at(1), qRgba(128, 128, 128, 255));
    QCOMPARE(lut.at(0), qRgba(0, 0, 0, 255));
    QCOMPARE(lut.at(4), qRgba(255, 255, 255, 255));
    QVERIFY(qRed(lut.at(2)) > 128);
}

void tst_GradientSampler::transparency()
{
    GradientSpec s = twoStops(Qt::white, Qt::white, GradientMethod::Classic);
    s.alphaStops = { { 0.0, 0.0, 0.5 }, { 1.0, 1.0, 0.5 } };
    const auto lut = sampleGradientLut(s, 3);
    QCOMPARE(qAlpha(lut.at(0)), 0);
    QCOMPARE(qAlpha(lut.at(1)), 128);
    QCOMPARE(qAlpha(lut.at(2)), 255);
    const auto pm = sampleGradientLut(s, 3, true);
    QCOMPARE(pm.at(1), qPremultiply(lut.at(1)));
}

void tst_GradientSampler::reverse()
{
    GradientSpec s = twoStops(QColor(255, 0, 0), QColor(0, 0, 255), GradientMethod::Perceptual);
    const auto fwd = sampleGradientLut(s, 64);
    s.reverse = true;
    const auto rev = sampleGradientLut(s, 64);
    for (int i = 0; i < 64; ++i)
        QCOMPARE(rev.at(i), fwd.at(63 - i));
}

// Photoshop's smoothness weight: (Smooth ? 0.2 : 0.5) * Intr / 4096
void tst_GradientSampler::easeWeight()
{
    QCOMPARE(gradientEaseWeight(GradientMethod::Classic, 4096), 0.5);
    QCOMPARE(gradientEaseWeight(GradientMethod::Classic, 2048), 0.25);
    QCOMPARE(gradientEaseWeight(GradientMethod::Classic, 0), 0.0);
    QCOMPARE(gradientEaseWeight(GradientMethod::Smooth, 4096), 0.2);
    QCOMPARE(gradientEaseWeight(GradientMethod::Classic, 100000), 0.5);
    QCOMPARE(gradientEaseWeight(GradientMethod::Classic, -5), 0.0);
    QCOMPARE(gradientEaseWeight(GradientMethod::Classic, std::nan("")), 0.0);
}

// Two stops: lerp + 2 * weight * 0.5 * s * (1 - s) * (2s - 1) per channel,
// i.e. s + 0.5 * s * (1 - s) * (2s - 1) at full smoothness
void tst_GradientSampler::easedTwoStopClosedForm()
{
    const QColor c0(10, 200, 30), c1(250, 20, 130);
    const QList<GradientColorStop> stops { { 0.2, c0, 0.5 }, { 0.8, c1, 0.5 } };
    for (const double weight : { 0.5, 0.25, 0.2 }) {
        for (int i = 0; i <= 20; ++i) {
            const double t = i / 20.0;
            const double s = std::clamp((t - 0.2) / 0.6, 0.0, 1.0);
            const double f = s + 2 * weight * 0.5 * s * (1 - s) * (2 * s - 1);
            const QColor c = easedClassicGradientColor(stops, t, weight);
            QVERIFY(c.isValid());
            const double expected[3] = { c0.redF() + f * (c1.redF() - c0.redF()),
                                         c0.greenF() + f * (c1.greenF() - c0.greenF()),
                                         c0.blueF() + f * (c1.blueF() - c0.blueF()) };
            const double actual[3] = { c.redF(), c.greenF(), c.blueF() };
            for (int k = 0; k < 3; ++k)
                QVERIFY2(std::abs(actual[k] - expected[k]) < 1e-4,
                         qPrintable(u"w=%1 t=%2 channel %3: %4 vs %5"_s
                                    .arg(weight).arg(t).arg(k).arg(actual[k]).arg(expected[k])));
        }
    }
    // Black to white at full smoothness: 10% -> 0.064, 50% -> 0.5, 90% -> 0.936
    const QList<GradientColorStop> bw { { 0.0, Qt::black, 0.5 }, { 1.0, Qt::white, 0.5 } };
    QVERIFY(std::abs(easedClassicGradientColor(bw, 0.1, 0.5).redF() - 0.064) < 1e-4);
    QVERIFY(std::abs(easedClassicGradientColor(bw, 0.5, 0.5).redF() - 0.5) < 1e-4);
    QVERIFY(std::abs(easedClassicGradientColor(bw, 0.9, 0.5).redF() - 0.936) < 1e-4);
    QVERIFY(!easedClassicGradientColor({}, 0.5, 0.5).isValid());
}

// Three stops: the spline passes through every stop, is continuous across
// the inner stop and, with evenly spaced stops, has the same slope on both
// sides of it; the inner tangent is (P2 - P0) / 2
void tst_GradientSampler::easedThreeStopContinuity()
{
    const double p[3] = { 0.1, 0.9, 0.3 }; // red channel of the stops
    const QList<GradientColorStop> stops {
        { 0.0, QColor::fromRgbF(p[0], 0, 0), 0.5 },
        { 0.5, QColor::fromRgbF(p[1], 0, 0), 0.5 },
        { 1.0, QColor::fromRgbF(p[2], 0, 0), 0.5 } };
    const double w = 0.5;
    auto red = [&](double t) { return easedClassicGradientColor(stops, t, w).redF(); };

    for (int i = 0; i < 3; ++i)
        QVERIFY(std::abs(red(stops[i].position) - p[i]) < 1e-4);

    const double eps = 1e-4;
    QVERIFY(std::abs(red(0.5 - eps) - red(0.5 + eps)) < 1e-3);
    const double h = 0.002;
    const double left = (red(0.5) - red(0.5 - h)) / h;
    const double right = (red(0.5 + h) - red(0.5)) / h;
    QVERIFY2(std::abs(left - right) < 0.05, qPrintable(u"slopes %1 / %2"_s.arg(left).arg(right)));
    // The slope at the inner stop is the tangent (P2 - P0) / 2 per segment
    // (segment width 0.5 in t)
    QVERIFY(std::abs((left + right) / 2 - (p[2] - p[0]) / 2 / 0.5) < 0.05);

    // Hermite value inside the first segment, written out independently
    const double s = 0.3;
    const double m0 = (p[1] - p[0]) / 2, m1 = (p[2] - p[0]) / 2;
    const double hermite = (2 * s * s * s - 3 * s * s + 1) * p[0] + (s * s * s - 2 * s * s + s) * m0
            + (-2 * s * s * s + 3 * s * s) * p[1] + (s * s * s - s * s) * m1;
    QVERIFY(std::abs(red(0.5 * s) - hermite) < 1e-4);
    // Second segment ends with the end tangent (P2 - P1) / 2
    const double m2 = (p[2] - p[1]) / 2;
    const double hermite2 = (2 * s * s * s - 3 * s * s + 1) * p[1] + (s * s * s - 2 * s * s + s) * m1
            + (-2 * s * s * s + 3 * s * s) * p[2] + (s * s * s - s * s) * m2;
    QVERIFY(std::abs(red(0.5 + 0.5 * s) - std::clamp(hermite2, 0.0, 1.0)) < 1e-4);
}

// Smoothness 0 gives the plain linear mix
void tst_GradientSampler::easeSmoothnessZeroIsLinear()
{
    const QList<GradientColorStop> stops {
        { 0.0, QColor(0, 255, 40), 0.5 }, { 0.3, QColor(200, 10, 90), 0.5 }, { 1.0, QColor(30, 60, 250), 0.5 } };
    const double w = gradientEaseWeight(GradientMethod::Classic, 0);
    for (int i = 0; i <= 50; ++i) {
        const double t = i / 50.0;
        const int seg = t <= 0.3 ? 0 : 1;
        const double t0 = stops[seg].position, t1 = stops[seg + 1].position;
        const double s = (t - t0) / (t1 - t0);
        const QColor a = stops[seg].color, b = stops[seg + 1].color;
        const QColor c = easedClassicGradientColor(stops, t, w);
        QVERIFY(std::abs(c.redF() - (a.redF() + s * (b.redF() - a.redF()))) < 1e-4);
        QVERIFY(std::abs(c.greenF() - (a.greenF() + s * (b.greenF() - a.greenF()))) < 1e-4);
        QVERIFY(std::abs(c.blueF() - (a.blueF() + s * (b.blueF() - a.blueF()))) < 1e-4);
    }
    // And the LUT of a Classic spec with weight 0 is the unchanged linear one
    GradientSpec spec;
    spec.colorStops = stops;
    const auto linear = sampleGradientLut(spec, 64);
    spec.easeWeight = w;
    QCOMPARE(sampleGradientLut(spec, 64), linear);
}

// sampleGradientLut() eases Classic specs by easeWeight, other methods not
void tst_GradientSampler::easedLut()
{
    GradientSpec spec = twoStops(Qt::black, Qt::white, GradientMethod::Classic);
    spec.easeWeight = 0.5;
    const auto lut = sampleGradientLut(spec, 11);
    for (int i = 0; i <= 10; ++i) {
        const double s = i / 10.0;
        const int expected = qRound(255.0 * (s + 0.5 * s * (1 - s) * (2 * s - 1)));
        QVERIFY(std::abs(qRed(lut.at(i)) - expected) <= 1);
    }
    QCOMPARE(qRed(lut.at(1)), 16); // 0.064 * 255
    spec.reverse = true;
    QCOMPARE(qRed(sampleGradientLut(spec, 11).at(9)), 16);

    GradientSpec perceptual = twoStops(Qt::red, Qt::blue, GradientMethod::Perceptual);
    const auto plain = sampleGradientLut(perceptual, 32);
    perceptual.easeWeight = 0.5;
    QCOMPARE(sampleGradientLut(perceptual, 32), plain);
}

void tst_GradientSampler::unknownMethodIsClassic()
{
    QCOMPARE(gradientMethodFromString(u"zzzz"_s), GradientMethod::Classic);
    QCOMPARE(gradientMethodFromString(u"Smoo"_s), GradientMethod::Smooth);
    QCOMPARE(gradientMethodFromString(u"Lnr "_s), GradientMethod::Linear);
    QCOMPARE(gradientMethodFromString(u"Strp"_s), GradientMethod::Stripes);
    QCOMPARE(gradientMethodFromString(u"GIMs"_s), GradientMethod::Stripes);
    const auto a = sampleGradientLut(twoStops(Qt::black, Qt::white, GradientMethod::Classic), 16);
    GradientSpec s = twoStops(Qt::black, Qt::white, gradientMethodFromString(u"zzzz"_s));
    QCOMPARE(sampleGradientLut(s, 16), a);
}

void tst_GradientSampler::descriptorMap()
{
    auto color = [](int r, int g, int b) {
        return QVariantMap{ { u"Rd  "_s, r }, { u"Grn "_s, g }, { u"Bl  "_s, b } };
    };
    QVariantMap c0{ { u"Lctn"_s, 0 }, { u"Mdpn"_s, 50 }, { u"Clr "_s, color(0, 0, 0) } };
    QVariantMap c1{ { u"Lctn"_s, 4096 }, { u"Mdpn"_s, 50 }, { u"Clr "_s, color(255, 255, 255) } };
    QVariantMap t0{ { u"Lctn"_s, 0 }, { u"Mdpn"_s, 50 }, { u"Opct"_s, 100.0 } };
    QVariantMap t1{ { u"Lctn"_s, 4096 }, { u"Mdpn"_s, 50 }, { u"Opct"_s, 0.0 } };
    QVariantMap grad{ { u"Clrs"_s, QVariantList{ c0, c1 } }, { u"Trns"_s, QVariantList{ t0, t1 } } };
    const auto lut = sampleGradientLut(QVariant(grad), 3);
    QCOMPARE(lut.at(0), qRgba(0, 0, 0, 255));
    QCOMPARE(lut.at(2), qRgba(255, 255, 255, 0));
    QCOMPARE(qAlpha(lut.at(1)), 128);
    QCOMPARE(qRed(lut.at(1)), 128);
}

void tst_GradientSampler::descriptorColorClasses()
{
    // Lab and grayscale stop colours must not come out black
    QVariantMap lab{ { u"Lmnc"_s, 100.0 }, { u"A   "_s, 0.0 }, { u"B   "_s, 0.0 } };
    QVariantMap gry{ { u"Gry "_s, 0.0 } };
    QVariantMap c0{ { u"Lctn"_s, 0 }, { u"Mdpn"_s, 50 }, { u"Clr "_s, lab } };
    QVariantMap c1{ { u"Lctn"_s, 4096 }, { u"Mdpn"_s, 50 }, { u"Clr "_s, gry } };
    QVariantMap grad{ { u"Clrs"_s, QVariantList{ c0, c1 } } };
    const auto lut = sampleGradientLut(QVariant(grad), 2);
    QCOMPARE(lut.at(0), qRgba(255, 255, 255, 255));
    QCOMPARE(lut.at(1), qRgba(255, 255, 255, 255));
}

void tst_GradientSampler::gradientStops()
{
    const auto lut = sampleGradientLut(twoStops(Qt::black, Qt::white, GradientMethod::Classic), 256);
    const auto stops = gradientStopsFromLut(lut, 5);
    QCOMPARE(stops.size(), 5);
    QCOMPARE(stops.first().first, 0.0);
    QCOMPARE(stops.last().first, 1.0);
    QCOMPARE(stops.first().second, QColor(Qt::black));
    QCOMPARE(stops.last().second, QColor(Qt::white));
}

void tst_GradientSampler::nonFiniteStops()
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    // A non-finite midpoint falls back to 0.5 (plain comparisons let NaN
    // through, which put NaN into the LUT and made qRound() UB): the LUT must
    // be identical to the same gradient with the default midpoint
    const auto ref = sampleGradientLut(twoStops(Qt::black, Qt::white, GradientMethod::Classic), 9);
    QCOMPARE(sampleGradientLut(twoStops(Qt::black, Qt::white, GradientMethod::Classic, nan), 9), ref);
    QCOMPARE(sampleGradientLut(twoStops(Qt::black, Qt::white, GradientMethod::Classic, inf), 9), ref);

    GradientSpec alphaNaN = twoStops(Qt::white, Qt::white, GradientMethod::Classic);
    alphaNaN.alphaStops = { { 0.0, 0.0, nan }, { 1.0, 1.0, inf } };
    GradientSpec alphaRef = alphaNaN;
    for (auto &a : alphaRef.alphaStops)
        a.midpoint = 0.5;
    QCOMPARE(sampleGradientLut(alphaNaN, 9), sampleGradientLut(alphaRef, 9));
    const auto alphaLut = sampleGradientLut(alphaNaN, 9);
    QCOMPARE(qAlpha(alphaLut.at(0)), 0);
    QCOMPARE(qAlpha(alphaLut.at(4)), 128);
    QCOMPARE(qAlpha(alphaLut.at(8)), 255);

    // Descriptor stops with non-finite Lctn or Mdpn are skipped entirely;
    // the remaining stops sample as a plain black -> white ramp
    auto gray = [](int v) {
        return QVariantMap{ { u"Rd  "_s, v }, { u"Grn "_s, v }, { u"Bl  "_s, v } };
    };
    QVariantList clrs{
        QVariantMap{ { u"Lctn"_s, 0 }, { u"Mdpn"_s, 50 }, { u"Clr "_s, gray(0) } },
        QVariantMap{ { u"Lctn"_s, 2048 }, { u"Mdpn"_s, nan }, { u"Clr "_s, gray(128) } },
        QVariantMap{ { u"Lctn"_s, inf }, { u"Mdpn"_s, 50 }, { u"Clr "_s, gray(200) } },
        QVariantMap{ { u"Lctn"_s, 4096 }, { u"Mdpn"_s, 50 }, { u"Clr "_s, gray(255) } },
    };
    QVariantList trns{
        QVariantMap{ { u"Lctn"_s, 0 }, { u"Mdpn"_s, 50 }, { u"Opct"_s, 100.0 } },
        QVariantMap{ { u"Lctn"_s, 1024 }, { u"Mdpn"_s, nan }, { u"Opct"_s, 50.0 } },
        QVariantMap{ { u"Lctn"_s, 2048 }, { u"Mdpn"_s, inf }, { u"Opct"_s, 50.0 } },
        QVariantMap{ { u"Lctn"_s, 4096 }, { u"Mdpn"_s, 50 }, { u"Opct"_s, 0.0 } },
    };
    QVariantMap grad{ { u"Clrs"_s, clrs }, { u"Trns"_s, trns } };
    const GradientSpec spec = gradientSpecFromDescriptor(QVariant(grad));
    QCOMPARE(spec.colorStops.size(), 2);
    QCOMPARE(spec.colorStops.at(0).position, 0.0);
    QCOMPARE(spec.colorStops.at(1).position, 1.0);
    QCOMPARE(spec.alphaStops.size(), 2);
    QCOMPARE(spec.alphaStops.at(0).position, 0.0);
    QCOMPARE(spec.alphaStops.at(1).position, 1.0);

    const auto lut = sampleGradientLut(spec, 9);
    QCOMPARE(lut.at(0), qRgba(0, 0, 0, 255));
    QCOMPARE(lut.at(4), qRgba(128, 128, 128, 128));
    QCOMPARE(lut.at(8), qRgba(255, 255, 255, 0));
}

void tst_GradientSampler::nonFiniteValues_data()
{
    QTest::addColumn<int>("what");
    QTest::newRow("nan-color-position") << 0;
    QTest::newRow("inf-color-position") << 1;
    QTest::newRow("nan-opacity") << 2;
    QTest::newRow("inf-opacity") << 3;
    QTest::newRow("nan-alpha-position") << 4;
    QTest::newRow("nan-color-component") << 5;
    QTest::newRow("inf-color-component") << 6;
    QTest::newRow("no-valid-color-stop") << 7;
    QTest::newRow("no-valid-alpha-stop") << 8;
}

void tst_GradientSampler::nonFiniteValues()
{
    QFETCH(int, what);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    auto gray = [](double v) {
        return QVariantMap{ { u"Rd  "_s, v }, { u"Grn "_s, v }, { u"Bl  "_s, v } };
    };
    auto cstop = [&](double loc, const QVariantMap &c) {
        return QVariantMap{ { u"Lctn"_s, loc }, { u"Mdpn"_s, 50 }, { u"Clr "_s, c } };
    };
    auto tstop = [](double loc, double o) {
        return QVariantMap{ { u"Lctn"_s, loc }, { u"Mdpn"_s, 50 }, { u"Opct"_s, o } };
    };
    QVariantList clrs{ cstop(0, gray(0)), cstop(4096, gray(255)) };
    QVariantList trns{ tstop(0, 100), tstop(4096, 100) };

    // Hand-built specs reach the sampler without the descriptor filter
    GradientSpec direct = twoStops(Qt::black, Qt::white, GradientMethod::Classic);
    direct.alphaStops = { { 0.0, 1.0, 0.5 }, { 1.0, 1.0, 0.5 } };
    bool useDirect = false;

    switch (what) {
    case 0: clrs.insert(1, cstop(nan, gray(100))); break;
    case 1: clrs.insert(1, cstop(inf, gray(100))); break;
    case 2: trns.insert(1, tstop(2048, nan)); break;
    case 3: trns.insert(1, tstop(2048, inf)); break;
    case 4: trns.insert(1, tstop(nan, 10)); break;
    case 5: clrs[1] = cstop(4096, gray(nan)); break;
    case 6: clrs[1] = cstop(4096, gray(inf)); break;
    case 7: clrs = { cstop(nan, gray(0)), cstop(inf, gray(0)) }; break;
    case 8: trns = { tstop(nan, 10), tstop(inf, 10) }; break;
    }
    if (what == 2 || what == 3) {
        useDirect = true;
        direct.alphaStops[1].opacity = what == 2 ? nan : inf;
    }
    if (what == 0 || what == 1 || what == 4) {
        useDirect = true;
        direct.colorStops[1].position = what == 1 ? inf : nan;
        direct.alphaStops[1].position = what == 4 ? nan : 1.0;
    }

    QList<GradientSpec> specs { gradientSpecFromDescriptor(QVariant(QVariantMap{
        { u"Clrs"_s, clrs }, { u"Trns"_s, trns } })) };
    if (useDirect)
        specs.append(direct);
    for (const auto &spec : specs) {
        for (auto method : { GradientMethod::Classic, GradientMethod::Linear,
                             GradientMethod::Smooth, GradientMethod::Stripes }) {
            GradientSpec s = spec;
            s.method = method;
            const auto lut = sampleGradientLut(s, 17);
            QCOMPARE(lut.size(), 17);
            const auto stops = QtPsdGui::gradientStops(s, 8);
            for (const auto &st : stops)
                QVERIFY(std::isfinite(st.first) && st.second.isValid());
            if (what == 7) {
                // No valid colour stop: a fully transparent LUT, no stops
                QVERIFY(s.colorStops.isEmpty());
                for (QRgb c : lut)
                    QCOMPARE(c, qRgba(0, 0, 0, 0));
            }
            if (what == 8)
                QVERIFY(s.alphaStops.isEmpty());
        }
    }
}

QTEST_APPLESS_MAIN(tst_GradientSampler)
#include "tst_gradientsampler.moc"
