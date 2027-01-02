// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>

#include <array>
#include <cstdio>
#include <functional>

#include "policyfixtures.h"
#include "slintcapture.h"

namespace PF = PolicyFixtures;
namespace PD = PolicyFixtures::detail;
using namespace Qt::StringLiterals;

// Gradient strokes and dashes in the Slint export.
//  - score: the psd-zoo files with a gradient stroke against their
//    Photoshop-merged Image Data;
//  - strokes: shapes written by the test, for the alignments, outlines and
//    fills that psd-zoo has no file of. They have no Photoshop picture: the test
//    checks where the stroke lies (from the shape's own geometry), that the
//    gradient runs over the stroke's outer bounds, and what is reported.
// Rendering skips without slint-viewer and xvfb-run.
class tst_SlintGradientStrokeScore : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void score_data();
    void score();
    void patternStrokeIsReported();
    void strokes_data();
    void strokes();
    void strokeEffectCastsShadow();

private:
    QString m_zoo;
    QString m_root;
};

namespace {

enum class Outline { Rectangle, Rounded, Ellipse, Triangle };
enum class Paint { None, Solid, Linear, Diamond };
enum class Place { Center, Inside, Outside };

constexpr int StrokeWidth = 10;

// The fill is green, stroke colours have no green: solid ones are red, the
// gradient runs from red on the left to blue on the right
struct Fixture {
    Outline outline = Outline::Rectangle;
    Paint fill = Paint::Solid;
    Paint stroke = Paint::None; // vstk
    Paint effect = Paint::None; // FrFX
    Place place = Place::Center;
    bool dashed = false;        // 4 widths on, 2 off
    bool roundJoin = false;
    bool gradientOverlay = false;
    bool dropShadow = false;
    quint8 fillOpacity = 255;
    int vectorWidth = StrokeWidth; // of vstk
    QStringList reports;        // all of the shape's
    // Drawn as a Path that Slint can only centre on the outline
    bool centred = false;
};

constexpr double CornerRadius = 20;
const QRect Box(50, 60, 100, 80);
const QByteArray LayerName = "Stroked";

const QColor FillColor(20, 200, 90);

double outset(const Fixture &f)
{
    const Place place = f.centred ? Place::Center : f.place;
    return place == Place::Inside ? 0 : place == Place::Outside ? StrokeWidth : StrokeWidth / 2.0;
}

QByteArray vectorMask(const Fixture &f)
{
    const QRectF r(Box);
    using Knot = std::array<QPointF, 3>; // preceding, anchor, leaving
    QList<Knot> knots;
    constexpr double kappa = 0.5522847498;
    switch (f.outline) {
    case Outline::Rectangle:
        return PD::rectangleVectorMask(Box);
    case Outline::Triangle:
        for (const QPointF &p : { QPointF(r.center().x(), r.top()), r.bottomRight(), r.bottomLeft() })
            knots.append(Knot { p, p, p });
        break;
    case Outline::Ellipse:
        for (const QPointF &d : { QPointF(0, -1), QPointF(1, 0), QPointF(0, 1), QPointF(-1, 0) }) {
            const QPointF p = r.center() + QPointF(d.x() * r.width() / 2, d.y() * r.height() / 2);
            const QPointF along(-d.y() * r.width() / 2 * kappa, d.x() * r.height() / 2 * kappa);
            knots.append(Knot { p - along, p, p + along });
        }
        break;
    case Outline::Rounded: {
        const double q = CornerRadius;
        const double k = q * kappa;
        const auto corner = [&](const QPointF &from, const QPointF &out, const QPointF &to, const QPointF &in) {
            knots.append(Knot { from, from, from + out * k });
            knots.append(Knot { to + in * k, to, to });
        };
        corner({ r.right() - q, r.top() }, { 1, 0 }, { r.right(), r.top() + q }, { 0, -1 });
        corner({ r.right(), r.bottom() - q }, { 0, 1 }, { r.right() - q, r.bottom() }, { 1, 0 });
        corner({ r.left() + q, r.bottom() }, { -1, 0 }, { r.left(), r.bottom() - q }, { 0, 1 });
        corner({ r.left(), r.top() + q }, { 0, -1 }, { r.left() + q, r.top() }, { -1, 0 });
        knots.prepend(knots.takeLast());
        break; }
    }
    const auto record = [](quint16 type, const QByteArray &body) {
        QByteArray b = PD::u16(type) + body;
        b.append(QByteArray(26 - b.size(), '\0'));
        return b;
    };
    QByteArray out = PD::u32(3) + PD::u32(0) + record(6, {}) + record(8, PD::u16(0))
        + record(0, PD::u16(quint16(knots.size())) + PD::u16(0xffff) + PD::u16(0));
    for (const auto &knot : std::as_const(knots)) {
        QByteArray body;
        for (const QPointF &p : knot)
            body += PD::pathNumber(p.y() / PF::CanvasHeight) + PD::pathNumber(p.x() / PF::CanvasWidth);
        out += record(1, body);
    }
    return out;
}

// The items of a gradient from one colour to the other
PD::Items gradientItems(const QColor &from, const QColor &to, Paint kind)
{
    const auto colorStop = [](const QColor &c, int location) {
        return PD::var(PD::descriptor("Clrt", {
            { "Clr ", PD::rgb(c) }, { "Type", PD::enumValue("Clry", "UsrS") }, { "Lctn", location }, { "Mdpn", 50 } }));
    };
    const auto opacityStop = [](int location) {
        return PD::var(PD::descriptor("TrnS", {
            { "Opct", PD::unitFloat("#Prc", 100) }, { "Lctn", location }, { "Mdpn", 50 } }));
    };
    return {
        { "Grad", PD::var(PD::descriptor("Grdn", {
              { "Nm  ", u"Two colours"_s },
              { "GrdF", PD::enumValue("GrdF", "CstS") },
              { "Intr", 4096.0 },
              { "Clrs", QVariantList { colorStop(from, 0), colorStop(to, 4096) } },
              { "Trns", QVariantList { opacityStop(0), opacityStop(4096) } },
          })) },
        { "Angl", PD::unitFloat("#Ang", 0) },
        { "Type", PD::enumValue("GrdT", kind == Paint::Diamond ? "Dmnd" : "Lnr ") },
        { "Scl ", PD::unitFloat("#Prc", 100) },
    };
}

QVariant vectorStroke(const Fixture &f)
{
    PF::StrokeShapeOptions options;
    options.strokeWidth = f.vectorWidth;
    options.dashed = f.dashed;
    options.strokeColor = Qt::red;
    QPsdDescriptor d = PD::vectorStroke(options).value<QPsdVectorStrokeData>().descriptor();
    auto data = d.data();
    data.insert("strokeStyleLineAlignment", PD::enumValue("strokeStyleLineAlignment",
        f.place == Place::Inside ? "strokeStyleAlignInside"
        : f.place == Place::Outside ? "strokeStyleAlignOutside" : "strokeStyleAlignCenter"));
    if (f.roundJoin)
        data.insert("strokeStyleLineJoinType", PD::enumValue("strokeStyleLineJoinType", "strokeStyleRoundJoin"));
    if (f.stroke != Paint::Solid)
        data.insert("strokeStyleContent", PD::var(PD::descriptor("gradientLayer", gradientItems(Qt::red, Qt::blue, f.stroke))));
    d.setData(data);
    QByteArray bytes = PD::u32(16);
    QBuffer out(&bytes);
    out.open(QIODevice::Append);
    d.write(&out);
    out.close();
    QBuffer in(&bytes);
    in.open(QIODevice::ReadOnly);
    return QVariant::fromValue(QPsdVectorStrokeData(&in, quint32(bytes.size())));
}

QString writeFixture(const QString &dir, const Fixture &f)
{
    QHash<QByteArray, QVariant> ali { { "lyid", PD::layerId(PF::FeatureLayerId) }, { "vmsk", vectorMask(f) } };
    if (f.stroke != Paint::None)
        ali.insert("vstk", vectorStroke(f));
    if (f.fill == Paint::Solid) {
        ali.insert("SoCo", PD::var(PD::descriptor("null", { { "Clr ", PD::rgb(FillColor) } })));
    } else {
        ali.insert("GdFl", PD::var(PD::descriptor("null", gradientItems(FillColor, FillColor.lighter(110), f.fill))));
    }
    PD::Items effects;
    if (f.effect != Paint::None) {
        PD::Items items = f.effect == Paint::Solid ? PD::Items { { "Clr ", PD::rgb(Qt::red) } }
                                                   : gradientItems(Qt::red, Qt::blue, f.effect);
        items.append({
            { "enab", true }, { "present", true }, { "showInDialog", true },
            { "Styl", PD::enumValue("FStl", f.place == Place::Inside ? "InsF" : f.place == Place::Outside ? "OutF" : "CtrF") },
            { "PntT", PD::enumValue("FrFl", f.effect == Paint::Solid ? "SClr" : "GrFl") },
            { "Md  ", PD::enumValue("BlnM", "Nrml") },
            { "Opct", PD::unitFloat("#Prc", 100.0) },
            { "Sz  ", PD::unitFloat("#Pxl", StrokeWidth) },
            { "overprint", false },
        });
        effects.append({ "FrFX", PD::var(PD::descriptor("FrFX", items)) });
    }
    if (f.gradientOverlay) {
        PD::Items items = gradientItems(QColor(0, 200, 0), QColor(0, 250, 0), Paint::Linear);
        items.append({
            { "enab", true }, { "present", true }, { "showInDialog", true },
            { "Md  ", PD::enumValue("BlnM", "Nrml") }, { "Opct", PD::unitFloat("#Prc", 100.0) },
            { "Rvrs", false }, { "Algn", true },
            { "Ofst", PD::var(PD::descriptor("Pnt ", {
                  { "Hrzn", PD::unitFloat("#Prc", 0) }, { "Vrtc", PD::unitFloat("#Prc", 0) } })) },
        });
        effects.append({ "GrFl", PD::var(PD::descriptor("GrFl", items)) });
    }
    if (f.dropShadow) {
        effects.append({ "DrSh", PD::var(PD::descriptor("DrSh", {
            { "enab", true }, { "present", true }, { "showInDialog", true },
            { "Md  ", PD::enumValue("BlnM", "Nrml") }, { "Clr ", PD::rgb(Qt::black) },
            { "Opct", PD::unitFloat("#Prc", 100.0) }, { "uglg", false }, { "lagl", PD::unitFloat("#Ang", 90.0) },
            { "Dstn", PD::unitFloat("#Pxl", 4.0) }, { "Ckmt", PD::unitFloat("#Pxl", 0.0) },
            { "blur", PD::unitFloat("#Pxl", 5.0) }, { "Nose", PD::unitFloat("#Prc", 0.0) },
            { "AntA", false }, { "layerConceals", true },
        })) });
    }
    if (f.fillOpacity != 255)
        ali.insert("iOpa", QVariant::fromValue<quint8>(f.fillOpacity));
    if (!effects.isEmpty())
        ali.insert("lfx2", PD::effects(effects));
    // As Photoshop, the bounds of the shape with its vector stroke and a margin
    const int margin = f.stroke == Paint::None ? 0 : int(outset(f)) + 1;
    const auto shape = PD::makeLayer(LayerName, Box.adjusted(-margin, -margin, margin, margin), QColor(), ali);
    return PD::write(dir, u"stroke.psd"_s, { PD::pixelLayer(), shape }, PD::mergedImage(), nullptr);
}

// The sums of the stroke colours are 255 with no green; below anything else is
// at least 160
bool isStroke(QRgb c)
{
    return qGreen(c) < 50;
}

} // namespace

Q_DECLARE_METATYPE(Fixture)

void tst_SlintGradientStrokeScore::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_SlintGradientStrokeScore::score_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    QTest::addColumn<double>("meanDifference");
    // Measured with slint-viewer 1.19.1, FemtoVG. The score was 90.89, 72.79,
    // 76.09 and 59.56 without the strokes; it does not tell shades apart, the
    // mean of the largest channel difference (measured 0.25, 0.28, 0.52, 0.00) does
    QTest::newRow("shape/stroke_gradient") << u"shape/stroke_gradient.psd"_s << 99.5 << 0.5;
    QTest::newRow("shape/stroke_gradient_perceptual") << u"shape/stroke_gradient_perceptual.psd"_s << 99.5 << 0.5;
    QTest::newRow("effect/stroke_gradient_smooth") << u"effect/stroke_gradient_smooth.psd"_s << 99.5 << 0.75;
    QTest::newRow("effect/stroke_gradient_stripes") << u"effect/stroke_gradient_stripes.psd"_s << 99.5 << 0.25;
}

void tst_SlintGradientStrokeScore::score()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    QFETCH(double, meanDifference);
    const QString psd = m_zoo + u'/' + file;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    SlintCapture::Score s = SlintCapture::exportScore(psd, dir.path());
    QVERIFY2(s.exported, qPrintable(s.log));
    QVERIFY2(s.report.isEmpty(), qPrintable(s.report.join(u"; "_s)));
    // The background only
    QCOMPARE(s.imageCount, 1);

    const QString reason = SlintCapture::skipReason(m_root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const QImage truth = SlintCapture::decodeImageData(psd);
    SlintCapture::renderScore(&s, truth, dir.path(), m_root);
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    QVERIFY2(!s.software, "rendered with the software renderer");

    const QImage picture(dir.filePath(u"render.png"_s));
    QCOMPARE(picture.size(), truth.size());
    double sum = 0;
    for (int y = 0; y < truth.height(); ++y) {
        for (int x = 0; x < truth.width(); ++x) {
            const QRgb a = truth.pixel(x, y);
            const QRgb b = picture.pixel(x, y);
            sum += qMax(qAbs(qRed(a) - qRed(b)), qMax(qAbs(qGreen(a) - qGreen(b)), qAbs(qBlue(a) - qBlue(b))));
        }
    }
    const double mean = sum / (double(truth.width()) * truth.height());
    if (qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT")) {
        fprintf(stderr, "SCORE\t%s\t%.2f\tmean difference %.3f\n", qPrintable(file), s.score, mean);
        return;
    }
    QVERIFY2(s.score >= floor, qPrintable(u"%1 < floor %2"_s.arg(s.score).arg(floor)));
    QVERIFY2(mean <= meanDifference, qPrintable(u"mean difference %1 > %2"_s.arg(mean).arg(meanDifference)));
}

void tst_SlintGradientStrokeScore::patternStrokeIsReported()
{
    const QString psd = m_zoo + u"/shape/stroke_pattern_angle.psd"_s;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto e = SlintCapture::exportSlint(psd, dir.path());
    QVERIFY2(e.ok, qPrintable(e.error));
    QVERIFY(e.report.contains(QPsdExporterPlugin::UnsupportedAttribute { u"Ellipse 1"_s, u"pattern stroke"_s }));
}

void tst_SlintGradientStrokeScore::strokes_data()
{
    QTest::addColumn<Fixture>("fixture");
    const auto row = [](const char *name, const std::function<void(Fixture &)> &set) {
        Fixture f;
        set(f);
        QTest::newRow(name) << f;
    };
    row("rectangle", [](Fixture &f) { f.stroke = Paint::Linear; });
    row("rectangle, inside, gradient fill", [](Fixture &f) { f.stroke = Paint::Linear; f.place = Place::Inside; f.fill = Paint::Linear; });
    row("rectangle, outside, round join", [](Fixture &f) { f.stroke = Paint::Linear; f.place = Place::Outside; f.roundJoin = true; });
    row("rounded", [](Fixture &f) { f.outline = Outline::Rounded; f.stroke = Paint::Linear; });
    row("rectangle, dashed", [](Fixture &f) { f.stroke = Paint::Solid; f.dashed = true; });
    row("rectangle, dashed gradient, outside", [](Fixture &f) { f.stroke = Paint::Linear; f.dashed = true; f.place = Place::Outside; });
    row("triangle", [](Fixture &f) { f.outline = Outline::Triangle; f.stroke = Paint::Linear; });
    row("triangle, gradient fill, solid stroke", [](Fixture &f) { f.outline = Outline::Triangle; f.stroke = Paint::Solid; f.fill = Paint::Linear; });
    row("triangle, dashed", [](Fixture &f) { f.outline = Outline::Triangle; f.stroke = Paint::Solid; f.dashed = true; });
    row("ellipse, inside", [](Fixture &f) { f.outline = Outline::Ellipse; f.stroke = Paint::Linear; f.place = Place::Inside; });
    row("ellipse, outside", [](Fixture &f) { f.outline = Outline::Ellipse; f.stroke = Paint::Linear; f.place = Place::Outside; });
    row("effect, rectangle", [](Fixture &f) { f.effect = Paint::Linear; });
    row("effect, ellipse, outside", [](Fixture &f) { f.outline = Outline::Ellipse; f.effect = Paint::Linear; f.place = Place::Outside; });
    row("effect, triangle", [](Fixture &f) { f.outline = Outline::Triangle; f.effect = Paint::Linear; });
    // The fill opacity fades the fill only. Slint fades whole elements: the fill
    // stays as it is, which is reported
    row("effect, fill opacity 0", [](Fixture &f) {
        f.effect = Paint::Linear; f.place = Place::Outside; f.fillOpacity = 0;
        f.reports = QStringList { u"fill opacity"_s };
    });
    row("effect, ellipse, fill opacity 128", [](Fixture &f) {
        f.outline = Outline::Ellipse; f.effect = Paint::Linear; f.fillOpacity = 128;
        f.reports = QStringList { u"fill opacity"_s };
    });
    // The Rectangle of the shape clips this fill, but not the stroke
    row("rounded, diamond fill, outside", [](Fixture &f) {
        f.outline = Outline::Rounded; f.fill = Paint::Diamond; f.stroke = Paint::Linear; f.place = Place::Outside;
    });
    row("effect, rounded, diamond fill, outside", [](Fixture &f) {
        f.outline = Outline::Rounded; f.fill = Paint::Diamond; f.effect = Paint::Linear; f.place = Place::Outside;
    });
    // What Slint has no form for
    row("dashes wider than the shape", [](Fixture &f) {
        f.stroke = Paint::Solid; f.dashed = true; f.place = Place::Inside; f.vectorWidth = Box.height() + StrokeWidth;
        f.reports = QStringList { u"stroke"_s };
    });
    row("triangle, inside", [](Fixture &f) {
        f.outline = Outline::Triangle; f.stroke = Paint::Linear; f.place = Place::Inside; f.centred = true;
        f.reports = QStringList { u"stroke alignment Inside"_s };
    });
    row("diamond", [](Fixture &f) { f.stroke = Paint::Diamond; f.reports = QStringList { u"diamond gradient stroke"_s }; });
    row("effect, diamond", [](Fixture &f) { f.effect = Paint::Diamond; f.reports = QStringList { u"stroke effect"_s }; });
    row("effect, triangle, outside", [](Fixture &f) {
        f.outline = Outline::Triangle; f.effect = Paint::Linear; f.place = Place::Outside;
        f.reports = QStringList { u"stroke effect"_s };
    });
    // The overlay hides the stroke, and spans its outer bounds
    row("below a gradient overlay", [](Fixture &f) { f.stroke = Paint::Solid; f.gradientOverlay = true; });
}

void tst_SlintGradientStrokeScore::strokes()
{
    QFETCH(Fixture, fixture);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString psd = writeFixture(dir.path(), fixture);
    QVERIFY(!psd.isEmpty());
    const QString out = dir.filePath(u"export"_s);
    const auto e = SlintCapture::exportSlint(psd, out);
    QVERIFY2(e.ok, qPrintable(e.error));
    QStringList reports;
    for (const auto &u : e.report)
        reports.append(u.attribute);
    QCOMPARE(reports, fixture.reports);
    QCOMPARE(e.images.size(), 1); // the pixel layer

    const QString reason = SlintCapture::skipReason(m_root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const QString png = dir.filePath(u"render.png"_s);
    const auto r = SlintCapture::render(out, png, m_root, e.size);
    QVERIFY2(r.ok, qPrintable(r.log.right(2000)));
    const QImage picture(png);
    const auto at = [&](double x, double y) { return picture.pixel(int(std::floor(x)), int(std::floor(y))); };
    const auto text = [](QRgb c) { return QColor(c).name(); };
    const QPointF c = QRectF(Box).center();

    const Paint paint = fixture.stroke != Paint::None ? fixture.stroke : fixture.effect;
    const double reach = outset(fixture);
    const bool drawn = paint != Paint::Diamond && !fixture.reports.contains(u"stroke effect"_s)
        && !fixture.reports.contains(u"stroke"_s);
    if (!drawn || fixture.gradientOverlay) {
        for (int y = 0; y < picture.height(); ++y) {
            for (int x = 0; x < picture.width(); ++x)
                QVERIFY2(!isStroke(picture.pixel(x, y)), "a stroke is drawn");
        }
        if (fixture.gradientOverlay)
            QVERIFY(qBlue(at(Box.left() - reach + 2, c.y())) < 50);
        return;
    }

    // Across the bottom edge, which all outlines have around the middle, and
    // whose left end and lowest point the dashes leave free
    const double bottom = Box.top() + Box.height();
    const auto isGap = [&](double x) {
        if (!fixture.dashed)
            return false;
        return !isStroke(at(x, bottom + reach - StrokeWidth / 2.0));
    };
    double middle = c.x();
    while (isGap(middle) && middle < c.x() + 3 * StrokeWidth)
        middle += 1;
    middle += fixture.dashed ? 2 : 0;
    QVERIFY(isStroke(at(middle, bottom + reach - 2)));
    QVERIFY(isStroke(at(middle, bottom + reach - StrokeWidth + 2)));
    QVERIFY2(!isStroke(at(middle, bottom + reach + 2)), "the stroke reaches too far out");
    QVERIFY2(!isStroke(at(middle, bottom + reach - StrokeWidth - 2)), "the stroke reaches too far in");
    // The fill is there
    QVERIFY2(qGreen(at(c.x(), c.y() + 15)) >= 190 && qBlue(at(c.x(), c.y() + 15)) < 130, qPrintable(text(at(c.x(), c.y() + 15))));

    // Every stroke pixel has the colour of its place between the outer bounds.
    // Those of a triangle are the bounds of the path plus the stroke width
    if (paint == Paint::Linear) {
        const double from = Box.left() - reach;
        const double length = Box.width() + 2 * reach;
        int checked = 0;
        for (int y = 0; y < picture.height(); ++y) {
            for (int x = 0; x < picture.width(); ++x) {
                const QRgb p = picture.pixel(x, y);
                if (qGreen(p) > 2)
                    continue;
                // The smoothness of the gradient eases by at most 0.05
                const double t = qBound(0.0, (x + 0.5 - from) / length, 1.0);
                QVERIFY2(std::abs(qBlue(p) / 255.0 - t) < 0.065,
                         qPrintable(u"%1 at %2, %3 for %4"_s.arg(text(p)).arg(x).arg(y).arg(t)));
                ++checked;
            }
        }
        QVERIFY(checked > 1000);
    }

    // The corner: sharp for a mitre, round for a round join and an effect
    if (fixture.outline == Outline::Rectangle && !fixture.dashed) {
        const QRgb corner = at(Box.left() - reach + 0.5, Box.top() - reach + 0.5);
        const bool sharp = reach == 0 || (fixture.effect == Paint::None && !fixture.roundJoin);
        QCOMPARE(isStroke(corner), sharp);
    }

    // The apex: a mitre reaches further up, a bevel not as far
    if (fixture.outline == Outline::Triangle && fixture.effect != Paint::None) {
        QVERIFY(isStroke(at(c.x(), Box.top() - reach + 1)));
        QVERIFY(!isStroke(at(c.x(), Box.top() - reach - 2)));
    }

    if (fixture.dashed) {
        // From the first corner, 4 widths on and 2 off
        const bool triangle = fixture.outline == Outline::Triangle;
        if (triangle)
            return; // starts on a slanted edge
        const double y = Box.top() - reach + StrokeWidth / 2.0;
        const double start = Box.left() - reach + StrokeWidth / 2.0;
        const auto on = [&](double widths) { return isStroke(at(start + widths * StrokeWidth, y)); };
        QVERIFY(on(0.2) && on(3.8) && on(6.2) && on(9.8));
        QVERIFY(!on(4.2) && !on(5.8));
    }
}

// The outline that casts the drop shadow includes an outer stroke effect
void tst_SlintGradientStrokeScore::strokeEffectCastsShadow()
{
    const auto spread = [](Paint effect) {
        Fixture f;
        f.effect = effect;
        f.place = Place::Outside;
        f.dropShadow = true;
        QTemporaryDir dir;
        const QString psd = writeFixture(dir.path(), f);
        const auto e = SlintCapture::exportSlint(psd, dir.filePath(u"export"_s));
        QFile file(dir.filePath(u"export/MainWindow.slint"_s));
        if (!e.ok || !e.report.isEmpty() || !file.open(QIODevice::ReadOnly))
            return -1.0;
        static const QRegularExpression re(u"drop-shadow-spread: ([0-9.]+)px"_s);
        const auto m = re.match(QString::fromUtf8(file.readAll()));
        return m.hasMatch() ? m.captured(1).toDouble() : -1.0;
    };
    const double without = spread(Paint::None);
    QVERIFY(without >= 0);
    QCOMPARE(spread(Paint::Linear), without + StrokeWidth);
}

QTEST_MAIN(tst_SlintGradientStrokeScore)
#include "tst_psdexporter_slint_gradient_stroke_score.moc"
