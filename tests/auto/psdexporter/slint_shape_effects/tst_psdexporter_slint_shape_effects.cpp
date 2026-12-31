// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The Slint exporter draws the effects of shape layers natively: on a
// Rectangle the drop shadow with its spread, the outer glow, the inner shadow,
// the edge inner glow and the Normal colour and gradient overlays, on a Path the
// overlays as its fill. What is drawn is no longer reported.
//
// zoo() compares FemtoVG renders with the Photoshop-merged Image Data of
// psd-zoo files. psd-zoo has no shape with a shadow or glow: the other tests use
// PsdWriter fixtures, whose merged image is a placeholder. They check elements
// and reports, and stacked() where flat colours of a render lie.

#include "policyfixtures.h"
#include "renderdiff.h"
#include "slintcapture.h"

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <cstdio>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;
namespace PD = PolicyFixtures::detail;

class tst_PsdExporterSlintShapeEffects : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void zoo_data();
    void zoo();
    void shadows_data();
    void shadows();
    void overlays_data();
    void overlays();
    void strokedOverlay();
    void fillBelowOverlay_data();
    void fillBelowOverlay();
    void diamondBelowOverlay();
    void undrawn_data();
    void undrawn();
    void fillOpacity();
    void figmaSpread();
    void stacked();
    void grouped();
};

namespace {

// Written as { distance, size, spread, opacity, range, noise, source }
struct Fx {
    double distance = 0;
    double size = 10;
    double spread = 0;    // or choke, percent
    double opacity = 50;  // percent
    double range = 100;   // of glows, percent
    double noise = 0;     // percent
    QByteArray source = "SrcE"_ba;
};

QVariant contour()
{
    const auto point = [](double v) {
        return PD::var(PD::descriptor("CrPt", { { "Hrzn", v }, { "Vrtc", v } }));
    };
    return PD::var(PD::descriptor("ShpC", {
        { "Nm  ", u"Linear"_s }, { "Crv ", QVariantList { point(0), point(255) } },
    }));
}

// A drop shadow (DrSh) or inner shadow (IrSh), the light from above
QVariant shadow(const QByteArray &key, const QColor &color, const char *mode, const Fx &o)
{
    return PD::var(PD::descriptor(key, {
        { "enab", true },
        { "Md  ", PD::enumValue("BlnM", mode) },
        { "Clr ", PD::rgb(color) },
        { "Opct", PD::unitFloat("#Prc", o.opacity) },
        { "uglg", false },
        { "lagl", PD::unitFloat("#Ang", 90.0) },
        { "Dstn", PD::unitFloat("#Pxl", o.distance) },
        { "Ckmt", PD::unitFloat("#Pxl", o.spread) },
        { "blur", PD::unitFloat("#Pxl", o.size) },
        { "Nose", PD::unitFloat("#Prc", o.noise) },
        { "AntA", false },
        { "TrnS", contour() },
        { "layerConceals", true },
    }));
}

// An outer (OrGl) or inner (IrGl) glow
QVariant glow(const QByteArray &key, const QColor &color, const char *mode, const Fx &o)
{
    return PD::var(PD::descriptor(key, {
        { "enab", true },
        { "Md  ", PD::enumValue("BlnM", mode) },
        { "Clr ", PD::rgb(color) },
        { "Opct", PD::unitFloat("#Prc", o.opacity) },
        { "GlwT", PD::enumValue("BETE", "SfBL") },
        { "Ckmt", PD::unitFloat("#Pxl", o.spread) },
        { "blur", PD::unitFloat("#Pxl", o.size) },
        { "Nose", PD::unitFloat("#Prc", o.noise) },
        { "ShdN", PD::unitFloat("#Prc", 0.0) },
        { "AntA", false },
        { "TrnS", contour() },
        { "Inpr", PD::unitFloat("#Prc", o.range) },
        { "glwS", PD::enumValue("IGSr", o.source) },
    }));
}

QVariant colorOverlay(const QColor &color, double opacity, const char *mode = "Nrml")
{
    return PD::var(PD::descriptor("SoFi", {
        { "enab", true },
        { "Md  ", PD::enumValue("BlnM", mode) },
        { "Opct", PD::unitFloat("#Prc", opacity) },
        { "Clr ", PD::rgb(color) },
    }));
}

// Black to white, left to right, without the smoothness ease
QVariant gradientOverlay(double opacity, const char *mode = "Nrml", const char *type = "Lnr ")
{
    auto data = PD::gradientFill(PF::GradientKind::Angle).value<QPsdDescriptor>().data();
    auto grad = data.value("Grad").value<QPsdDescriptor>();
    auto gradData = grad.data();
    gradData.insert("Intr", 0.0);
    grad.setData(gradData);
    PD::Items items {
        { "enab", true },
        { "Md  ", PD::enumValue("BlnM", mode) },
        { "Opct", PD::unitFloat("#Prc", opacity) },
        { "Grad", PD::var(grad) },
        { "gs99", PD::enumValue("gradientInterpolationMethodType", "Gcls") },
        { "Angl", PD::unitFloat("#Ang", 0.0) },
        { "Type", PD::enumValue("GrdT", type) },
        { "Dthr", false },
        { "Rvrs", false },
    };
    for (const char *key : { "Algn", "Scl ", "Ofst" })
        items.append({ key, data.value(key) });
    return PD::var(PD::descriptor("GrFl", items));
}

struct Knot { QPointF in, anchor, out; };

// vmsk payload of one closed subpath in document pixels
QByteArray vectorMask(const QList<Knot> &knots)
{
    const auto record = [](quint16 type, QByteArray body) {
        body.append(QByteArray(24 - body.size(), '\0'));
        return PD::u16(type) + body;
    };
    const auto point = [](const QPointF &p) {
        return PD::pathNumber(p.y() / PF::CanvasHeight) + PD::pathNumber(p.x() / PF::CanvasWidth);
    };
    QByteArray out = PD::u32(3) + PD::u32(0) + record(6, {}) + record(8, PD::u16(0))
        + record(0, PD::u16(quint16(knots.size())) + PD::u16(0xffff) + PD::u16(0));
    for (const Knot &k : knots)
        out += record(1, point(k.in) + point(k.anchor) + point(k.out));
    return out;
}

enum Outline { Rect, Circle, Triangle };

QByteArray outlineMask(Outline outline)
{
    const QRectF r(PF::FeatureRect);
    const QPointF c = r.center();
    const double a = r.width() / 2;
    const double k = a * 0.5522847498;
    switch (outline) {
    case Rect:
        break;
    case Circle:
        return vectorMask({ { c + QPointF(-k, -a), c + QPointF(0, -a), c + QPointF(k, -a) },
                            { c + QPointF(a, -k), c + QPointF(a, 0), c + QPointF(a, k) },
                            { c + QPointF(k, a), c + QPointF(0, a), c + QPointF(-k, a) },
                            { c + QPointF(-a, k), c + QPointF(-a, 0), c + QPointF(-a, -k) } });
    case Triangle: {
        QList<Knot> knots;
        for (const QPointF &p : { QPointF(c.x(), r.top()), r.bottomRight(), r.bottomLeft() })
            knots.append({ p, p, p });
        return vectorMask(knots); }
    }
    return PD::rectangleVectorMask(PF::FeatureRect);
}

// A pattern fill; the pattern itself is not in the file
QVariant patternFill()
{
    return PD::var(PD::descriptor("null", {
        { "Ptrn", PD::var(PD::descriptor("Ptrn", { { "Nm  ", u"Dots"_s },
                                                   { "Idnt", u"5f0e4c5e-0000-1111-2222-333344445555"_s } })) },
    }));
}

// A shape filled with rgb(40, 80, 200), or as more has it, at FeatureRect, 50 to 150
PD::Layer shapeLayer(const PD::Items &fx, Outline outline = Rect, const QHash<QByteArray, QVariant> &more = {})
{
    QHash<QByteArray, QVariant> info {
        { "lyid", PD::layerId(PF::FeatureLayerId) },
        { "SoCo", PD::var(PD::descriptor("null", { { "Clr ", PD::rgb(PF::EffectsShapeFillColor) } })) },
        { "vmsk", outlineMask(outline) },
        { "lfx2", PD::effects(fx) },
    };
    if (more.contains("PtFl") || more.contains("GdFl"))
        info.remove("SoCo");
    info.insert(more);
    return PD::makeLayer("Subject", PF::FeatureRect, QColor(), info);
}

struct Exported {
    QString slint;
    QStringList reports; // attributes of the layer "Subject"
};

// Exports into dir, <dir>/export
bool exportLayers(const QList<PD::Layer> &layers, const QString &dir, Exported *out)
{
    const QString psd = PD::write(dir, u"fixture.psd"_s, layers, PD::mergedImage(), nullptr);
    const auto result = SlintCapture::exportSlint(psd, dir + u"/export"_s);
    QFile file(dir + u"/export/MainWindow.slint"_s);
    if (!result.ok || !file.open(QIODevice::ReadOnly))
        return false;
    out->slint = QString::fromUtf8(file.readAll());
    out->reports.clear();
    for (const auto &u : result.report) {
        if (u.layerName == "Subject"_L1)
            out->reports.append(u.attribute);
    }
    out->reports.sort();
    return true;
}

// The output of the shape, after the Image of the pixel layer
QString shapeOutput(const QString &slint)
{
    const auto image = slint.indexOf("Image {"_L1);
    return slint.mid(slint.indexOf(u'}', image) + 1);
}

// Empty when slint-viewer accepts the file or is not installed
QString syntaxError(const QString &file)
{
    const QString viewer = SlintCapture::viewerPath();
    if (viewer.isEmpty())
        return {};
    QProcess check;
    check.start(viewer, { u"--check"_s, file });
    if (check.waitForFinished() && check.exitCode() == 0)
        return {};
    return u"slint-viewer --check: "_s + QString::fromUtf8(check.readAllStandardError());
}

// The value of a property of the first element that has it
QString value(const QString &slint, const QString &property)
{
    const QRegularExpression re(u"(?<![\\w-])%1: ([^;]+);"_s.arg(property));
    return re.match(slint).captured(1);
}

} // namespace

void tst_PsdExporterSlintShapeEffects::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_PsdExporterSlintShapeEffects::zoo_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("maxDiff"); // of any colour channel
    // Comments: channel difference before the overlay was drawn exactly, then
    // measured (slint-viewer 1.19.1, FemtoVG). All score 100.00, as before.
    QTest::newRow("classic") << u"gradient_overlay_classic.psd"_s << 6; // 14 -> 3
    QTest::newRow("linear") << u"gradient_overlay_linear.psd"_s << 6; // 14 -> 3
    QTest::newRow("perceptual") << u"gradient_overlay_perceptual.psd"_s << 6; // 14 -> 3
    QTest::newRow("perceptual_radial") << u"gradient_overlay_perceptual_radial.psd"_s << 24; // 20 -> 19, at the edge of the ellipse
    QTest::newRow("smooth") << u"gradient_overlay_smooth.psd"_s << 6; // 14 -> 3
    QTest::newRow("stripes") << u"gradient_overlay_stripes.psd"_s << 6; // 14 -> 3
}

void tst_PsdExporterSlintShapeEffects::zoo()
{
    QFETCH(QString, file);
    QFETCH(int, maxDiff);

    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u"/effect/"_s + file;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto s = SlintCapture::exportScore(psd, dir.path());
    QVERIFY2(s.exported, qPrintable(s.log));
    QCOMPARE(s.report, QStringList());
    const QStringList unallowed = SlintCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(), qPrintable(unallowed.join(u", "_s)));

    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const QImage truth = SlintCapture::decodeImageData(psd);
    SlintCapture::renderScore(&s, truth, dir.path(), root);
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    const QImage render(dir.filePath(u"render.png"_s));
    const int diff = RenderDiff::maxChannelDiff(truth, render, false);
    if (qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT")) {
        fprintf(stderr, "SCORE\t%s\t%.2f\t%d\n", qPrintable(file), s.score, diff);
        return;
    }
    QVERIFY2(s.score >= 99.50, qPrintable(u"score %1 < floor 99.50"_s.arg(s.score)));
    QVERIFY2(diff <= maxDiff, qPrintable(u"channel difference %1 > %2"_s.arg(diff).arg(maxDiff)));
}

void tst_PsdExporterSlintShapeEffects::shadows_data()
{
    QTest::addColumn<QVariant>("effect");
    QTest::addColumn<QByteArray>("key");
    QTest::addColumn<QStringList>("values"); // color, offset-x, offset-y, blur, spread
    QTest::addColumn<QStringList>("reports");

    const QStringList none;
    QTest::newRow("drop shadow") << shadow("DrSh", Qt::black, "Mltp", { 10 }) << "DrSh"_ba
        << QStringList { u"#00000080"_s, u"0px"_s, u"10px"_s, u"8.52px"_s, u"0px"_s } << none;
    // 20% of the size spreads, the rest blurs: 0.852 * 8
    QTest::newRow("drop shadow spread") << shadow("DrSh", Qt::black, "Mltp", { 10, 10, 20 }) << "DrSh"_ba
        << QStringList { u"#00000080"_s, u"0px"_s, u"10px"_s, u"6.816px"_s, u"2px"_s } << none;
    QTest::newRow("drop shadow noise") << shadow("DrSh", Qt::black, "Mltp", { 0, 10, 0, 50, 100, 30 }) << "DrSh"_ba
        << QStringList { u"#00000080"_s, u"0px"_s, u"0px"_s, u"8.52px"_s, u"0px"_s }
        << QStringList { u"drop shadow effect noise"_s };
    // Screen of yellow over the pixel layer, rgb(90, 160, 230)
    QTest::newRow("outer glow") << glow("OrGl", Qt::yellow, "Scrn", {}) << "OrGl"_ba
        << QStringList { u"#ffffe680"_s, u"0px"_s, u"0px"_s, u"8.52px"_s, u"0px"_s } << none;
    // 10 * (1 - sqrt(0.25)), 0.852 * 10 * 0.25^0.65
    QTest::newRow("outer glow range") << glow("OrGl", Qt::red, "Nrml", { 0, 10, 0, 50, 25 }) << "OrGl"_ba
        << QStringList { u"#ff000080"_s, u"0px"_s, u"0px"_s, u"3.46px"_s, u"5px"_s } << none;
    QTest::newRow("inner shadow") << shadow("IrSh", Qt::black, "Mltp", { 10, 10, 20 }) << "IrSh"_ba
        << QStringList { u"#00000080"_s, u"0px"_s, u"10px"_s, u"6.816px"_s, u"2px"_s } << none;
    // Multiply of red over the fill, rgb(40, 80, 200)
    QTest::newRow("inner shadow colour") << shadow("IrSh", Qt::red, "Mltp", {}) << "IrSh"_ba
        << QStringList { u"#28000080"_s, u"0px"_s, u"0px"_s, u"8.52px"_s, u"0px"_s } << none;
    // 0.8165 * 10
    QTest::newRow("inner glow") << glow("IrGl", Qt::white, "Scrn", {}) << "IrGl"_ba
        << QStringList { u"#ffffff80"_s, u"0px"_s, u"0px"_s, u"8.165px"_s, u"0px"_s } << none;
    QTest::newRow("inner glow range") << glow("IrGl", Qt::white, "Scrn", { 0, 10, 0, 50, 25 }) << "IrGl"_ba
        << QStringList { u"#ffffff80"_s, u"0px"_s, u"0px"_s, u"3.316px"_s, u"5px"_s }
        << QStringList { u"inner glow effect range"_s };
}

// Size, spread, range and offset as properties, on a rectangle and on a circle,
// which is a Rectangle with a border-radius
void tst_PsdExporterSlintShapeEffects::shadows()
{
    QFETCH(QVariant, effect);
    QFETCH(QByteArray, key);
    QFETCH(QStringList, values);
    QFETCH(QStringList, reports);

    for (const Outline outline : { Rect, Circle }) {
        QTemporaryDir dir;
        Exported e;
        QVERIFY(exportLayers({ PD::pixelLayer(), shapeLayer({ { key, effect } }, outline) }, dir.path(), &e));
        QCOMPARE(e.reports, reports);
        const QString shape = shapeOutput(e.slint);
        const bool inner = key.startsWith("Ir");
        const QString prefix = inner ? u"inner-shadow-"_s : u"drop-shadow-"_s;
        QStringList actual;
        for (const char *name : { "color", "offset-x", "offset-y", "blur", "spread" })
            actual.append(value(shape, prefix + QLatin1StringView(name)));
        QCOMPARE(actual, values);
        // An inner effect is a Rectangle on top of the shape, with its corners
        QCOMPARE(shape.count("Rectangle {"_L1), inner ? 2 : 1);
        QCOMPARE(shape.count("border-radius: 50px;"_L1), outline == Rect ? 0 : inner ? 2 : 1);
        QCOMPARE(value(shape, u"background"_s), u"#2850c8"_s);
        QCOMPARE(syntaxError(dir.filePath(u"export/MainWindow.slint"_s)), QString());
    }
}

void tst_PsdExporterSlintShapeEffects::overlays_data()
{
    QTest::addColumn<PD::Items>("fx");
    QTest::addColumn<Outline>("outline");
    QTest::addColumn<QString>("brush");
    QTest::addColumn<QStringList>("reports");

    const QStringList none;
    const QString full = u"@linear-gradient(90.000deg, #000000 0%, #ffffff 100%)"_s;
    // Half of black to white over rgb(40, 80, 200)
    const QString mixed = u"@linear-gradient(90.000deg, #142864 0%, #94a8e4 100%)"_s;
    for (const Outline outline : { Rect, Circle, Triangle }) {
        const auto row = [&](const char *name) -> QTestData & {
            return QTest::addRow("%s, %s", name, outline == Rect ? "rectangle" : outline == Circle ? "circle" : "path");
        };
        row("colour") << PD::Items { { "SoFi", colorOverlay(Qt::green, 100) } } << outline << u"#00ff00"_s << none;
        row("half colour") << PD::Items { { "SoFi", colorOverlay(Qt::red, 50) } } << outline << u"#942864"_s << none;
        row("gradient") << PD::Items { { "GrFl", gradientOverlay(100) } } << outline << full << none;
        row("half gradient") << PD::Items { { "GrFl", gradientOverlay(50) } } << outline << mixed << none;
        // The colour lies above the gradient
        row("colour and gradient") << PD::Items { { "GrFl", gradientOverlay(100) }, { "SoFi", colorOverlay(Qt::red, 50) } }
            << outline << u"@linear-gradient(90.000deg, #800000 0%, #ff7f7f 100%)"_s << none;
        // What is not drawn leaves the fill as it is
        row("diamond") << PD::Items { { "GrFl", gradientOverlay(100, "Nrml", "Dmnd") } } << outline << u"#2850c8"_s
            << QStringList { u"gradient overlay effect"_s };
        row("Multiply colour") << PD::Items { { "SoFi", colorOverlay(Qt::red, 100, "Mltp") } } << outline << u"#2850c8"_s
            << QStringList { u"color overlay effect"_s };
        row("Multiply gradient") << PD::Items { { "GrFl", gradientOverlay(100, "Mltp") } } << outline << u"#2850c8"_s
            << QStringList { u"gradient overlay effect"_s };
    }
}

// The overlays are the background or fill of the shape's one element
void tst_PsdExporterSlintShapeEffects::overlays()
{
    QFETCH(PD::Items, fx);
    QFETCH(Outline, outline);
    QFETCH(QString, brush);
    QFETCH(QStringList, reports);

    QTemporaryDir dir;
    Exported e;
    QVERIFY(exportLayers({ PD::pixelLayer(), shapeLayer(fx, outline) }, dir.path(), &e));
    QCOMPARE(e.reports, reports);
    const QString shape = shapeOutput(e.slint);
    QCOMPARE(shape.count("Path {"_L1), outline == Triangle ? 1 : 0);
    QCOMPARE(shape.count("Rectangle {"_L1), outline == Triangle ? 0 : 1);
    QCOMPARE(value(shape, outline == Triangle ? u"fill"_s : u"background"_s), brush);
    QCOMPARE(syntaxError(dir.filePath(u"export/MainWindow.slint"_s)), QString());
}

// An overlay covers the vector stroke too
void tst_PsdExporterSlintShapeEffects::strokedOverlay()
{
    PF::StrokeShapeOptions options;
    options.vectorStroke = true;
    const QHash<QByteArray, QVariant> stroke { { "vstk", PD::vectorStroke(options) } };
    QTemporaryDir dir;
    Exported e;
    // Half of green over the red stroke and over rgb(40, 80, 200)
    QVERIFY(exportLayers({ PD::pixelLayer(), shapeLayer({ { "SoFi", colorOverlay(Qt::green, 50) } }, Rect, stroke) },
                         dir.path(), &e));
    QCOMPARE(e.reports, QStringList());
    QCOMPARE(value(shapeOutput(e.slint), u"border-color"_s), u"#7f8000"_s);
    QCOMPARE(value(shapeOutput(e.slint), u"background"_s), u"#14a864"_s);
}

void tst_PsdExporterSlintShapeEffects::fillBelowOverlay_data()
{
    QTest::addColumn<QByteArray>("fillKey");
    QTest::addColumn<QVariant>("fill");
    QTest::addColumn<PD::Items>("fx");
    QTest::addColumn<Outline>("outline");
    QTest::addColumn<QStringList>("more"); // info blocks: iOpa, infx, vstk
    QTest::addColumn<QStringList>("reports");

    const QString color = u"color overlay effect"_s;
    const QString gradient = u"gradient overlay effect"_s;
    const QString fillOpacity = u"fill opacity"_s;
    const QStringList none;
    const struct { const char *name; QByteArray key; QVariant value; QString report; } fills[] = {
        { "pattern", "PtFl"_ba, patternFill(), u"pattern fill"_s },
        { "diamond", "GdFl"_ba, PD::gradientFill(PF::GradientKind::Diamond), u"diamond gradient fill"_s },
    };
    for (const auto &f : fills) {
        for (const Outline outline : { Rect, Circle, Triangle }) {
            const bool isPath = outline == Triangle;
            // A rectangle draws its diamond
            const QStringList missing = f.key == "GdFl" && !isPath ? none : QStringList { f.report };
            // reports without those of the fill
            const auto row = [&](const char *name, const PD::Items &fx, const QStringList &reports,
                                 bool fillHidden = false, const QStringList &more = {}) {
                QStringList all = reports + (fillHidden ? none : missing);
                all.sort();
                QTest::addRow("%s, %s, %s", f.name, isPath ? "path" : outline == Rect ? "rectangle" : "circle", name)
                    << f.key << f.value << fx << outline << more << all;
            };
            row("no overlay", {}, none);
            row("translucent gradient", { { "GrFl", gradientOverlay(50) } }, isPath ? QStringList { gradient } : none);
            row("translucent colour", { { "SoFi", colorOverlay(Qt::red, 50) } }, isPath ? QStringList { color } : none);
            row("Multiply gradient", { { "GrFl", gradientOverlay(100, "Mltp") } }, { gradient });
            row("Multiply colour", { { "SoFi", colorOverlay(Qt::red, 100, "Mltp") } }, { color });
            row("diamond overlay", { { "GrFl", gradientOverlay(100, "Nrml", "Dmnd") } }, { gradient });
            row("opaque gradient", { { "GrFl", gradientOverlay(100) } }, none, true);
            row("opaque colour", { { "SoFi", colorOverlay(Qt::red, 100) } }, none, true);
            row("Multiply gradient, opaque colour",
                { { "GrFl", gradientOverlay(100, "Mltp") }, { "SoFi", colorOverlay(Qt::red, 100) } }, none, true);
            // "Blend Interior Effects as Group" with a fill opacity: no overlay is drawn
            row("grouped with the fill opacity", { { "GrFl", gradientOverlay(100) } },
                { gradient }, false, { u"iOpa"_s, u"infx"_s });
            row("fill opacity, translucent gradient", { { "GrFl", gradientOverlay(50) } },
                isPath ? QStringList { gradient } : QStringList { fillOpacity }, false, { u"iOpa"_s });
            row("fill opacity, opaque gradient", { { "GrFl", gradientOverlay(100) } }, none, true, { u"iOpa"_s });
        }
    }
}

// A fill that Slint cannot draw is reported, whatever overlay lies on it, unless
// a drawn one hides it
void tst_PsdExporterSlintShapeEffects::fillBelowOverlay()
{
    QFETCH(QByteArray, fillKey);
    QFETCH(QVariant, fill);
    QFETCH(PD::Items, fx);
    QFETCH(Outline, outline);
    QFETCH(QStringList, more);
    QFETCH(QStringList, reports);

    QHash<QByteArray, QVariant> info { { fillKey, fill } };
    if (more.contains("iOpa"_L1))
        info.insert("iOpa", QVariant::fromValue<quint8>(128));
    if (more.contains("infx"_L1))
        info.insert("infx", QVariant::fromValue<quint8>(1));
    QTemporaryDir dir;
    Exported e;
    QVERIFY(exportLayers({ PD::pixelLayer(), shapeLayer(fx, outline, info) }, dir.path(), &e));
    QCOMPARE(e.reports, reports);
    // The element stays, and no other fill takes the place of the missing one
    const QString shape = shapeOutput(e.slint);
    QVERIFY(shape.contains(outline == Triangle ? "Path {"_L1 : "Rectangle {"_L1));
    QVERIFY(!shape.contains("#2850c8"_L1));
    QCOMPARE(syntaxError(dir.filePath(u"export/MainWindow.slint"_s)), QString());
}

// The four gradients of a diamond fill, below an overlay that lets it through
// and above none; an opaque overlay takes their place
void tst_PsdExporterSlintShapeEffects::diamondBelowOverlay()
{
    const QHash<QByteArray, QVariant> diamond { { "GdFl", PD::gradientFill(PF::GradientKind::Diamond) } };
    const auto gradients = [](const QString &shape) { return shape.count("@linear-gradient("_L1); };
    QTemporaryDir dir;
    Exported e;
    QVERIFY(exportLayers({ PD::pixelLayer(), shapeLayer({ { "SoFi", colorOverlay(Qt::green, 50) } }, Rect, diamond) },
                         dir.path(), &e));
    QString shape = shapeOutput(e.slint);
    QCOMPARE(gradients(shape), 4);
    QVERIFY(shape.indexOf("background: #00ff0080;"_L1) > shape.lastIndexOf("@linear-gradient("_L1));

    QVERIFY(exportLayers({ PD::pixelLayer(), shapeLayer({ { "GrFl", gradientOverlay(100, "Mltp") } }, Rect, diamond) },
                         dir.path(), &e));
    QCOMPARE(gradients(shapeOutput(e.slint)), 4);

    QVERIFY(exportLayers({ PD::pixelLayer(), shapeLayer({ { "SoFi", colorOverlay(Qt::green, 100) } }, Rect, diamond) },
                         dir.path(), &e));
    shape = shapeOutput(e.slint);
    QCOMPARE(gradients(shape), 0);
    QCOMPARE(value(shape, u"background"_s), u"#00ff00"_s);

    // The overlay follows the transparency of the fill, which has no form here:
    // the diamond is drawn, the overlay reported
    auto fill = diamond.value("GdFl").value<QPsdDescriptor>();
    auto fillData = fill.data();
    auto grad = fillData.value("Grad").value<QPsdDescriptor>();
    auto gradData = grad.data();
    auto stops = gradData.value("Trns").toList();
    auto stop = stops.last().value<QPsdDescriptor>();
    auto stopData = stop.data();
    stopData.insert("Opct", PD::unitFloat("#Prc", 0.0));
    stop.setData(stopData);
    stops.last() = PD::var(stop);
    gradData.insert("Trns", stops);
    grad.setData(gradData);
    fillData.insert("Grad", PD::var(grad));
    fillData.insert("Angl", PD::unitFloat("#Ang", 0.0));
    fill.setData(fillData);
    QVERIFY(exportLayers({ PD::pixelLayer(), shapeLayer({ { "SoFi", colorOverlay(Qt::green, 100) } }, Rect,
                                                        { { "GdFl", PD::var(fill) } }) }, dir.path(), &e));
    QCOMPARE(e.reports, QStringList { u"color overlay effect"_s });
    QCOMPARE(gradients(shapeOutput(e.slint)), 4);

    // Half of green over the diamond, black in the middle to white outside,
    // within a circle: the corners show the layer below
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    QVERIFY(exportLayers({ PD::pixelLayer(), shapeLayer({ { "SoFi", colorOverlay(Qt::green, 50) } }, Circle, diamond) },
                         dir.path(), &e));
    const QString png = dir.filePath(u"render.png"_s);
    const auto r = SlintCapture::render(dir.filePath(u"export"_s), png, root, QSize(PF::CanvasWidth, PF::CanvasHeight));
    QVERIFY2(r.ok, qPrintable(r.log.right(2000)));
    const QImage image(png);
    const auto close = [&image](int x, int y, const QColor &expected) {
        const QColor c = image.pixelColor(x, y);
        return qAbs(c.red() - expected.red()) <= 6 && qAbs(c.green() - expected.green()) <= 6
            && qAbs(c.blue() - expected.blue()) <= 6;
    };
    QVERIFY(close(100, 100, QColor(0, 128, 0)));
    QVERIFY(close(68, 68, QColor(127, 255, 127)));
    QVERIFY(close(53, 53, PF::PixelLayerColor));
}

void tst_PsdExporterSlintShapeEffects::undrawn_data()
{
    QTest::addColumn<QVariant>("effect");
    QTest::addColumn<QByteArray>("key");
    QTest::addColumn<Outline>("outline");
    QTest::addColumn<bool>("clipped");
    QTest::addColumn<QString>("report");

    const QVariant dropShadow = shadow("DrSh", Qt::black, "Mltp", {});
    QTest::newRow("drop shadow, path") << dropShadow << "DrSh"_ba << Triangle << false << u"drop shadow effect"_s;
    QTest::newRow("outer glow, path") << glow("OrGl", Qt::white, "Scrn", {}) << "OrGl"_ba << Triangle << false << u"outer glow effect"_s;
    QTest::newRow("inner shadow, path") << shadow("IrSh", Qt::black, "Mltp", {}) << "IrSh"_ba << Triangle << false << u"inner shadow effect"_s;
    QTest::newRow("inner glow, path") << glow("IrGl", Qt::white, "Scrn", {}) << "IrGl"_ba << Triangle << false << u"inner glow effect"_s;
    QTest::newRow("inner glow, centre") << glow("IrGl", Qt::white, "Scrn", { 0, 10, 0, 50, 100, 0, "SrcC"_ba }) << "IrGl"_ba << Rect << false << u"inner glow effect"_s;
    QTest::newRow("drop shadow, clipped") << dropShadow << "DrSh"_ba << Rect << true << u"drop shadow effect"_s;
    // Not Multiply, Screen or Normal
    QTest::newRow("drop shadow, Overlay") << shadow("DrSh", Qt::red, "Ovrl", {}) << "DrSh"_ba << Rect << false << u"drop shadow effect"_s;
}

void tst_PsdExporterSlintShapeEffects::undrawn()
{
    QFETCH(QVariant, effect);
    QFETCH(QByteArray, key);
    QFETCH(Outline, outline);
    QFETCH(bool, clipped);
    QFETCH(QString, report);

    auto layer = shapeLayer({ { key, effect } }, outline);
    if (clipped)
        layer.record.setClipping(QPsdLayerRecord::NonBase);
    QTemporaryDir dir;
    Exported e;
    QVERIFY(exportLayers({ PD::pixelLayer(), layer }, dir.path(), &e));
    e.reports.removeAll(u"clipping mask"_s);
    QCOMPARE(e.reports, QStringList { report });
    QVERIFY(!e.slint.contains("shadow-"_L1));
    QCOMPARE(value(shapeOutput(e.slint), outline == Triangle ? u"fill"_s : u"background"_s), u"#2850c8"_s);
}

// The fill opacity does not fade the effects: it is left out and reported,
// unless an opaque overlay hides the fill
void tst_PsdExporterSlintShapeEffects::fillOpacity()
{
    const QHash<QByteArray, QVariant> half { { "iOpa", QVariant::fromValue<quint8>(128) } };
    QTemporaryDir dir;
    Exported e;
    QVERIFY(exportLayers({ PD::pixelLayer(), shapeLayer({ { "OrGl", glow("OrGl", Qt::white, "Scrn", {}) } }, Rect, half) },
                         dir.path(), &e));
    QCOMPARE(e.reports, QStringList { u"fill opacity"_s });
    QVERIFY(!shapeOutput(e.slint).contains("opacity:"_L1));
    QVERIFY(e.slint.contains("drop-shadow-color"_L1));

    QVERIFY(exportLayers({ PD::pixelLayer(), shapeLayer({ { "GrFl", gradientOverlay(100) } }, Rect, half) }, dir.path(), &e));
    QCOMPARE(e.reports, QStringList());
    QVERIFY(!shapeOutput(e.slint).contains("opacity:"_L1));
}

// A shadow without an effect descriptor, as the Figma importer sets it: the
// spread is a length
void tst_PsdExporterSlintShapeEffects::figmaSpread()
{
    QTemporaryDir dir;
    const QString psd = PD::write(dir.path(), u"fixture.psd"_s,
                                  { PD::pixelLayer(), PD::makeLayer("Subject", PF::FeatureRect, QColor(), {
                                      { "lyid", PD::layerId(PF::FeatureLayerId) },
                                      { "SoCo", PD::var(PD::descriptor("null", { { "Clr ", PD::rgb(Qt::blue) } })) },
                                      { "vmsk", outlineMask(Rect) } }) },
                                  PD::mergedImage(), nullptr);
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    const QModelIndex index = model.index(0, 0, {});
    QCOMPARE(model.layerName(index), u"Subject"_s);
    const_cast<QPsdAbstractLayerItem *>(model.layerItem(index))->setDropShadow({
        { u"color"_s, u"#000000"_s }, { u"opacity"_s, 0.5 }, { u"angle"_s, 0.0 },
        { u"distance"_s, 4.0 }, { u"spread"_s, 3.0 }, { u"size"_s, 6.0 },
    });
    auto *exporter = QPsdExporterPlugin::plugin("Slint");
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, dir.filePath(u"export"_s), config));
    QCOMPARE(exporter->unsupportedAttributes().size(), 0);
    QFile file(dir.filePath(u"export/MainWindow.slint"_s));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString slint = QString::fromUtf8(file.readAll());
    QCOMPARE(value(slint, u"drop-shadow-spread"_s), u"3px"_s);
    QCOMPARE(value(slint, u"drop-shadow-blur"_s), u"6px"_s);
}

// Every effect at once, unblurred, so that flat colours show the geometry
void tst_PsdExporterSlintShapeEffects::stacked()
{
    QTemporaryDir dir;
    Exported e;
    const PD::Items fx {
        { "DrSh", shadow("DrSh", Qt::black, "Nrml", { 30, 0, 0, 100 }) },
        { "OrGl", glow("OrGl", Qt::yellow, "Nrml", { 0, 10, 100, 100 }) },
        { "SoFi", colorOverlay(Qt::green, 100) },
        { "IrGl", glow("IrGl", Qt::white, "Nrml", { 0, 20, 100, 100 }) },
        { "IrSh", shadow("IrSh", Qt::red, "Nrml", { 10, 0, 0, 100 }) },
    };
    QVERIFY(exportLayers({ PD::pixelLayer(), shapeLayer(fx) }, dir.path(), &e));
    QCOMPARE(e.reports, QStringList { u"inner glow effect choke"_s });

    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const QString png = dir.filePath(u"render.png"_s);
    const auto r = SlintCapture::render(dir.filePath(u"export"_s), png, root, QSize(PF::CanvasWidth, PF::CanvasHeight));
    QVERIFY2(r.ok, qPrintable(r.log.right(2000)));
    const QImage image(png);
    const auto at = [&image](int x, int y) { return image.pixelColor(x, y).name(); };
    // Down the middle: the layer below, glow, inner shadow, inner glow, overlay
    QCOMPARE(at(100, 35), PF::PixelLayerColor.name());
    QCOMPARE(at(100, 45), u"#ffff00"_s);
    QCOMPARE(at(100, 55), u"#ff0000"_s);
    QCOMPARE(at(100, 65), u"#ffffff"_s);
    QCOMPARE(at(100, 100), u"#00ff00"_s);
    QCOMPARE(at(100, 140), u"#ffffff"_s);
    // The glow covers the drop shadow, which goes on below it
    QCOMPARE(at(100, 155), u"#ffff00"_s);
    QCOMPARE(at(100, 170), u"#000000"_s);
    QCOMPARE(at(45, 170), PF::PixelLayerColor.name());
}

// Two outer effects need a Rectangle around the shape, which takes its place
// and its opacity
void tst_PsdExporterSlintShapeEffects::grouped()
{
    auto layer = shapeLayer({ { "DrSh", shadow("DrSh", Qt::black, "Mltp", {}) },
                              { "OrGl", glow("OrGl", Qt::white, "Scrn", {}) },
                              { "IrSh", shadow("IrSh", Qt::black, "Mltp", {}) } });
    layer.record.setOpacity(51);
    QTemporaryDir dir;
    Exported e;
    QVERIFY(exportLayers({ PD::pixelLayer(), layer }, dir.path(), &e));
    QCOMPARE(e.reports, QStringList());
    const QString shape = shapeOutput(e.slint);
    QCOMPARE(value(shape, u"opacity"_s), u"0.2"_s);
    QCOMPARE(shape.count("opacity:"_L1), 1);
    QCOMPARE(value(shape, u"x"_s), u"50px"_s);
    QCOMPARE(value(shape, u"y"_s), u"50px"_s);
    QCOMPARE(value(shape, u"width"_s), u"100px"_s);
    // The drop shadow, the shape with the glow, the inner shadow
    QCOMPARE(shape.count("Rectangle {"_L1), 4);
    QCOMPARE(shape.count(" width: parent.width;"_L1), 3);
    const auto black = shape.indexOf("drop-shadow-color: #00000080"_L1);
    const auto white = shape.indexOf("drop-shadow-color: #ffffff80"_L1);
    QVERIFY(black > 0 && white > black && shape.indexOf("inner-shadow-color"_L1) > white);
    QCOMPARE(syntaxError(dir.filePath(u"export/MainWindow.slint"_s)), QString());
}

QTEST_MAIN(tst_PsdExporterSlintShapeEffects)
#include "tst_psdexporter_slint_shape_effects.moc"
