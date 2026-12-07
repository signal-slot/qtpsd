// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/qpsdadjustments.h>

#include <array>
#include <cmath>

using namespace Qt::StringLiterals;
using namespace QtPsdGui;

namespace {

struct Stop { double pos; QColor color; }; // pos in 0..1
using V3 = std::array<double, 3>;

// A 'grdm' descriptor as the parser hands it to the renderer. Smoothness is 0
// so that only the colour interpolation method is under test.
QVariantMap gradMap(const QList<Stop> &stops, const QString &method)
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
    d.insert(u"method"_s, method);
    d.insert(u"interpolation"_s, 0.0);
    return d;
}

// Maths written independently of the renderer (Ottosson's OKLAB, IEC 61966-2-1 sRGB)
double toLin(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
double toSrgb(double c)
{
    c = std::clamp(c, 0.0, 1.0);
    return c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
}

V3 rgbToOklab(const QColor &q)
{
    const double r = toLin(q.red() / 255.0), g = toLin(q.green() / 255.0), b = toLin(q.blue() / 255.0);
    const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    const double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    const double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    return { 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
             1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
             0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s };
}

V3 oklabToRgb255(const V3 &c)
{
    const double l = std::pow(c[0] + 0.3963377774 * c[1] + 0.2158037573 * c[2], 3);
    const double m = std::pow(c[0] - 0.1055613458 * c[1] - 0.0638541728 * c[2], 3);
    const double s = std::pow(c[0] - 0.0894841775 * c[1] - 1.2914855480 * c[2], 3);
    return { 255.0 * toSrgb(4.0767416621 * l - 3.3077115913 * m + 0.2307590544 * s),
             255.0 * toSrgb(-1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s),
             255.0 * toSrgb(-0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s) };
}

enum Space { Oklab, LinearLight };

// Expected colour at t (0..1) for the stop list, interpolated per segment
V3 expectedAt(const QList<Stop> &stops, double t, Space space)
{
    int k = 0;
    while (k + 2 < stops.size() && t > stops[k + 1].pos)
        ++k;
    const double f = std::clamp((t - stops[k].pos) / (stops[k + 1].pos - stops[k].pos), 0.0, 1.0);
    const QColor &a = stops[k].color, &b = stops[k + 1].color;
    if (space == Oklab) {
        const V3 la = rgbToOklab(a), lb = rgbToOklab(b);
        return oklabToRgb255({ la[0] + f * (lb[0] - la[0]), la[1] + f * (lb[1] - la[1]),
                               la[2] + f * (lb[2] - la[2]) });
    }
    auto ch = [f](int x, int y) {
        const double lx = toLin(x / 255.0), ly = toLin(y / 255.0);
        return 255.0 * toSrgb(lx + f * (ly - lx));
    };
    return { ch(a.red(), b.red()), ch(a.green(), b.green()), ch(a.blue(), b.blue()) };
}

int worstDiff(QRgb px, const V3 &e)
{
    return int(std::ceil(std::max({ std::abs(qRed(px) - e[0]), std::abs(qGreen(px) - e[1]),
                                    std::abs(qBlue(px) - e[2]) })));
}

QString name(const QString &method, const char *shape)
{
    return u"%1 %2"_s.arg(method, QLatin1StringView(shape));
}

const QList<Stop> bw = { { 0.0, QColor(0, 0, 0) }, { 1.0, QColor(255, 255, 255) } };
const QList<Stop> twoColors = { { 0.0, QColor(255, 0, 0) }, { 1.0, QColor(0, 0, 255) } };
// Stop positions land on LUT indices 0, 102 (0.4 * 255) and 255
const QList<Stop> threeColors = {
    { 0.0, QColor(255, 0, 0) }, { 0.4, QColor(0, 255, 0) }, { 1.0, QColor(0, 0, 255) } };
const QList<Stop> threeGray = {
    { 0.0, QColor(10, 10, 10) }, { 0.4, QColor(200, 200, 200) }, { 1.0, QColor(250, 250, 250) } };

} // namespace

class tst_GradMapMethods : public QObject
{
    Q_OBJECT
private slots:
    void endpoints_data();
    void endpoints();
    void linearMidpointIsLinearLight();
    void oklabMidpoint_data();
    void oklabMidpoint();
    void matchesAnalytic_data();
    void matchesAnalytic();
    void monotonic_data();
    void monotonic();
    void methodsDiffer();
};

static void addMethods()
{
    QTest::addColumn<QString>("method");
    QTest::newRow("Lnr ") << u"Lnr "_s;
    QTest::newRow("Perc") << u"Perc"_s;
    QTest::newRow("Smoo") << u"Smoo"_s;
}

static Space spaceOf(const QString &method) { return method == "Lnr "_L1 ? LinearLight : Oklab; }

void tst_GradMapMethods::endpoints_data() { addMethods(); }

void tst_GradMapMethods::endpoints()
{
    QFETCH(QString, method);
    for (const auto *stops : { &bw, &twoColors, &threeColors }) {
        const QList<QRgb> lut = gradientMapLut(gradMap(*stops, method));
        QCOMPARE(lut.size(), 256);
        for (const auto &s : *stops) {
            const int i = int(std::lround(s.pos * 255.0));
            QVERIFY2(worstDiff(lut[i], { double(s.color.red()), double(s.color.green()),
                                         double(s.color.blue()) }) <= 1,
                     qPrintable(u"stop at %1: %2"_s.arg(i).arg(QColor(lut[i]).name())));
            QCOMPARE(qAlpha(lut[i]), 255);
        }
    }
}

void tst_GradMapMethods::linearMidpointIsLinearLight()
{
    const QList<QRgb> lut = gradientMapLut(gradMap(bw, u"Lnr "_s));
    // Linear light 0.5 is sRGB 188.2; index 127/128 straddle t = 0.5
    const int expected = int(std::lround(255.0 * toSrgb(0.5)));
    QCOMPARE(expected, 188);
    for (int i : { 127, 128 }) {
        const double t = i / 255.0;
        QVERIFY2(std::abs(qGray(lut[i]) - 255.0 * toSrgb(t)) <= 1.5,
                 qPrintable(u"index %1 = %2"_s.arg(i).arg(qGray(lut[i]))));
        QCOMPARE(qRed(lut[i]), qGreen(lut[i]));
        QCOMPARE(qGreen(lut[i]), qBlue(lut[i]));
    }
    // The interpolation is not done in sRGB (which would give 127/128)
    QVERIFY(qRed(lut[127]) > 180);
}

void tst_GradMapMethods::oklabMidpoint_data() { addMethods(); }

void tst_GradMapMethods::oklabMidpoint()
{
    QFETCH(QString, method);
    if (method == "Lnr "_L1)
        QSKIP("Linear light, not OKLAB");
    // Exactly t = 0.5 is not a LUT index; check the neighbours against the
    // OKLAB value computed at their own t.
    for (const auto *stops : { &bw, &twoColors }) {
        const QList<QRgb> lut = gradientMapLut(gradMap(*stops, method));
        for (int i : { 127, 128 }) {
            const V3 e = expectedAt(*stops, i / 255.0, Oklab);
            QVERIFY2(worstDiff(lut[i], e) <= 2, qPrintable(u"index %1 %2"_s.arg(i).arg(QColor(lut[i]).name())));
        }
    }
    // Black to white at t = 0.5 is the OKLAB average: L = 0.5, a = b = 0
    const V3 mid = oklabToRgb255({ 0.5, 0.0, 0.0 });
    QVERIFY(std::abs(mid[0] - 255.0 * toSrgb(0.125)) < 0.05); // L^3 = 0.125 linear
    const QList<QRgb> lut = gradientMapLut(gradMap(bw, method));
    QVERIFY(std::abs(qRed(lut[127]) - mid[0]) <= 3 && std::abs(qRed(lut[128]) - mid[0]) <= 3);
}

void tst_GradMapMethods::matchesAnalytic_data()
{
    QTest::addColumn<QString>("method");
    QTest::addColumn<int>("shape");
    for (const char *m : { "Lnr ", "Perc", "Smoo" }) {
        QTest::newRow(qPrintable(name(QString::fromLatin1(m), "bw"))) << QString::fromLatin1(m) << 0;
        QTest::newRow(qPrintable(name(QString::fromLatin1(m), "2 colours"))) << QString::fromLatin1(m) << 1;
        QTest::newRow(qPrintable(name(QString::fromLatin1(m), "3 colours"))) << QString::fromLatin1(m) << 2;
        QTest::newRow(qPrintable(name(QString::fromLatin1(m), "3 grays"))) << QString::fromLatin1(m) << 3;
    }
}

void tst_GradMapMethods::matchesAnalytic()
{
    QFETCH(QString, method);
    QFETCH(int, shape);
    const QList<Stop> &stops = shape == 0 ? bw : shape == 1 ? twoColors : shape == 2 ? threeColors : threeGray;
    const QList<QRgb> lut = gradientMapLut(gradMap(stops, method));
    int worst = 0;
    for (int i = 0; i < 256; ++i)
        worst = std::max(worst, worstDiff(lut[i], expectedAt(stops, i / 255.0, spaceOf(method))));
    // 4096-entry intermediate LUT plus rounding
    QVERIFY2(worst <= 2, qPrintable(u"worst deviation %1"_s.arg(worst)));
}

void tst_GradMapMethods::monotonic_data() { addMethods(); }

void tst_GradMapMethods::monotonic()
{
    QFETCH(QString, method);
    for (const auto *stops : { &bw, &threeGray }) {
        const QList<QRgb> lut = gradientMapLut(gradMap(*stops, method));
        for (int i = 1; i < 256; ++i) {
            QVERIFY2(qRed(lut[i]) >= qRed(lut[i - 1]) && qGreen(lut[i]) >= qGreen(lut[i - 1])
                         && qBlue(lut[i]) >= qBlue(lut[i - 1]),
                     qPrintable(u"decreases at %1"_s.arg(i)));
        }
    }
}

void tst_GradMapMethods::methodsDiffer()
{
    // Black to white: linear light is brighter at the middle than OKLAB,
    // which in turn is darker than the sRGB mix of Classic.
    const int lin = qRed(gradientMapLut(gradMap(bw, u"Lnr "_s))[127]);
    const int perc = qRed(gradientMapLut(gradMap(bw, u"Perc"_s))[127]);
    const int classic = qRed(gradientMapLut(gradMap(bw, u"Gcls"_s))[127]);
    QVERIFY(lin > classic);
    QVERIFY(classic > perc);
}

QTEST_APPLESS_MAIN(tst_GradMapMethods)
#include "tst_gradmapmethods.moc"
