// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The Slint exporter draws a diamond gradient fill of a rectangle, a rounded
// rectangle, a circle or a whole layer with one @linear-gradient per quadrant
// of the gradient's axes, and no longer reports it. Other paths, and turned
// diamonds with translucent colours, stay reported.
//
// photoshopForm() and zoo() use the Photoshop-merged Image Data of the two
// psd-zoo files with a diamond (angle 0, scale 100%, no offset). No
// Photoshop-authored file at hand has another angle, scale, offset or a reversed
// diamond: geometry() compares PsdWriter fixtures with the formula that
// photoshopForm() establishes, not with Photoshop.

#include "policyfixtures.h"
#include "renderdiff.h"
#include "slintcapture.h"

#include <QtCore/QTemporaryDir>
#include <QtCore/QtMath>
#include <QtTest/QtTest>

#include <cmath>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;
namespace PD = PolicyFixtures::detail;

class tst_PsdExporterSlintDiamond : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void photoshopForm_data();
    void photoshopForm();
    void zoo_data();
    void zoo();
    void geometry_data();
    void geometry();
    void reported_data();
    void reported();
};

namespace {

const QString diamondFill = u"diamond gradient fill"_s;

QString zooFile(const QString &name)
{
    return QStringLiteral(PSD_ZOO_DIR) + u"/fill/"_s + name;
}

void zooFiles()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("diamond") << u"gradient_diamond.psd"_s;
    QTest::newRow("perceptual") << u"gradient_interp_perceptual_diamond.psd"_s;
}

enum class Outline { Rectangle, Rounded, Circle, Triangle, WholeLayer };

struct Fixture {
    double angle = 0;
    double scale = 100;
    QPointF offset = {}; // percent of the rect
    bool reverse = false;
    Outline outline = Outline::Rectangle;
    bool stroke = false;     // 4px, inside, red
    int endOpacity = 100;    // of the last stop
    quint8 layerOpacity = 255;
    bool stripes = false;
    QSize target = QSize(PF::CanvasWidth, PF::CanvasHeight); // of the export
};

// Sets members by name: designated initializers need C++20, which MSVC enforces
template <typename T, typename Set>
T with(const Set &set)
{
    T value;
    set(value);
    return value;
}

QRect fixtureRect(const Fixture &f)
{
    switch (f.outline) {
    case Outline::WholeLayer: return QRect(0, 0, PF::CanvasWidth, PF::CanvasHeight);
    case Outline::Circle: return QRect(40, 40, 120, 120);
    default: break;
    }
    return QRect(30, 40, 140, 100);
}

constexpr double cornerRadius = 20;

QPainterPath outlinePath(const Fixture &f)
{
    const QRectF r = fixtureRect(f);
    QPainterPath path;
    switch (f.outline) {
    case Outline::Rounded: path.addRoundedRect(r, cornerRadius, cornerRadius); break;
    case Outline::Circle: path.addEllipse(r); break;
    case Outline::Triangle: path.addPolygon(QPolygonF({ r.bottomLeft(), QPointF(r.center().x(), r.top()), r.bottomRight() })); break;
    default: path.addRect(r); break;
    }
    return path;
}

// vmsk of one closed subpath of knots { preceding, anchor, leaving }
QByteArray vectorMask(const QList<std::array<QPointF, 3>> &knots)
{
    const auto record = [](quint16 type, const QByteArray &body) {
        QByteArray b = PD::u16(type) + body;
        b.append(QByteArray(26 - b.size(), '\0'));
        return b;
    };
    QByteArray out = PD::u32(3) + PD::u32(0) + record(6, {}) + record(8, PD::u16(0))
        + record(0, PD::u16(quint16(knots.size())) + PD::u16(0xffff) + PD::u16(0));
    for (const auto &knot : knots) {
        QByteArray body;
        for (const QPointF &p : knot)
            body += PD::pathNumber(p.y() / PF::CanvasHeight) + PD::pathNumber(p.x() / PF::CanvasWidth);
        out += record(1, body);
    }
    return out;
}

QByteArray outlineMask(const Fixture &f)
{
    const QRectF r = fixtureRect(f);
    QList<std::array<QPointF, 3>> knots;
    if (f.outline == Outline::Triangle) {
        for (const QPointF &p : { r.bottomLeft(), QPointF(r.center().x(), r.top()), r.bottomRight() })
            knots.append({ p, p, p });
        return vectorMask(knots);
    }
    constexpr double kappa = 0.5522847498;
    if (f.outline == Outline::Circle) {
        const QPointF c = r.center();
        const double a = r.width() / 2;
        for (const QPointF &d : { QPointF(0, -1), QPointF(1, 0), QPointF(0, 1), QPointF(-1, 0) }) {
            const QPointF along(-d.y() * a * kappa, d.x() * a * kappa); // clockwise
            const QPointF p = c + d * a;
            knots.append({ p - along, p, p + along });
        }
        return vectorMask(knots);
    }
    // Clockwise, a corner is a curve between two knots; Photoshop's list
    // starts with the left end of the top edge
    const double q = cornerRadius;
    const double k = q * kappa;
    const auto corner = [&](const QPointF &from, const QPointF &out, const QPointF &to, const QPointF &in) {
        knots.append({ from, from, from + out * k });
        knots.append({ to + in * k, to, to });
    };
    corner({ r.right() - q, r.top() }, { 1, 0 }, { r.right(), r.top() + q }, { 0, -1 });
    corner({ r.right(), r.bottom() - q }, { 0, 1 }, { r.right() - q, r.bottom() }, { 1, 0 });
    corner({ r.left() + q, r.bottom() }, { -1, 0 }, { r.left(), r.bottom() - q }, { 0, 1 });
    corner({ r.left(), r.top() + q }, { 0, -1 }, { r.left() + q, r.top() }, { -1, 0 });
    knots.prepend(knots.takeLast());
    return vectorMask(knots);
}

QString writeFixture(const QString &dir, const Fixture &f)
{
    const auto colorStop = [](const QColor &c, int location) {
        return PD::var(PD::descriptor("Clrt", {
            { "Clr ", PD::rgb(c) }, { "Type", PD::enumValue("Clry", "UsrS") }, { "Lctn", location }, { "Mdpn", 50 } }));
    };
    const auto opacityStop = [](int opacity, int location) {
        return PD::var(PD::descriptor("TrnS", {
            { "Opct", PD::unitFloat("#Prc", opacity) }, { "Lctn", location }, { "Mdpn", 50 } }));
    };
    auto fill = PD::gradientFill(PF::GradientKind::Diamond).value<QPsdDescriptor>();
    auto data = fill.data();
    auto order = fill.keyOrder();
    data.insert("Grad", PD::var(PD::descriptor("Grdn", {
        { "Nm  ", u"Three colours"_s },
        { "GrdF", PD::enumValue("GrdF", "CstS") },
        { "Intr", 4096.0 },
        { "Clrs", QVariantList { colorStop(QColor(200, 0, 0), 0), colorStop(QColor(255, 230, 0), 1400), colorStop(QColor(0, 40, 160), 4096) } },
        { "Trns", QVariantList { opacityStop(100, 0), opacityStop(f.endOpacity, 4096) } },
    })));
    data.insert("Angl", PD::unitFloat("#Ang", f.angle));
    data.insert("Scl ", PD::unitFloat("#Prc", f.scale));
    data.insert("Rvrs", f.reverse);
    order.append("Rvrs");
    data.insert("Ofst", PD::var(PD::descriptor("Pnt ", {
        { "Hrzn", PD::unitFloat("#Prc", f.offset.x()) }, { "Vrtc", PD::unitFloat("#Prc", f.offset.y()) } })));
    if (f.stripes) {
        data.insert("gradientsInterpolationMethod", PD::enumValue("gradientInterpolationMethodType", "GIMs"));
        order.append("gradientsInterpolationMethod");
    }
    fill.setData(data);
    fill.setKeyOrder(order);

    QHash<QByteArray, QVariant> ali { { "lyid", PD::layerId(PF::FeatureLayerId) } };
    if (f.stroke) {
        PF::StrokeShapeOptions options;
        options.strokeColor = Qt::red;
        ali.insert("vstk", PD::vectorStroke(options));
    }
    ali.insert("GdFl", PD::var(fill));
    if (f.outline == Outline::Rectangle)
        ali.insert("vmsk", PD::rectangleVectorMask(fixtureRect(f)));
    else if (f.outline != Outline::WholeLayer)
        ali.insert("vmsk", outlineMask(f));
    const auto shape = PD::makeLayer("Diamond", fixtureRect(f), QColor(), ali, QPsdBlend::Normal, f.layerOpacity);
    return PD::write(dir, u"diamond.psd"_s, { PD::pixelLayer(), shape }, PD::mergedImage(), nullptr);
}

QPsdShapeLayerItem::FillGradient fillGradient(const QString &psd)
{
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    for (int i = 0; i < model.rowCount(); ++i) {
        const auto *item = model.layerItem(model.index(i, 0));
        if (item && item->type() == QPsdAbstractLayerItem::Shape)
            return static_cast<const QPsdShapeLayerItem *>(item)->fillGradient();
    }
    return {};
}

QString readSlint(const QString &dir)
{
    QFile file(dir + u"/export/MainWindow.slint"_s);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

} // namespace

Q_DECLARE_METATYPE(Fixture)

void tst_PsdExporterSlintDiamond::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_PsdExporterSlintDiamond::photoshopForm_data()
{
    zooFiles();
}

// Photoshop's diamond depends on |x| + |y| from pixel (100, 100) only, and
// ends at a distance of half the longer side
void tst_PsdExporterSlintDiamond::photoshopForm()
{
    QFETCH(QString, file);
    if (!QFileInfo::exists(zooFile(file)))
        QSKIP("psd-zoo submodule is not checked out");
    const QImage truth = SlintCapture::decodeImageData(zooFile(file));
    QCOMPARE(truth.size(), QSize(200, 200));
    for (int y = 0; y < 200; ++y) {
        for (int x = 0; x < 200; ++x) {
            const int distance = qAbs(x - 100) + qAbs(y - 100);
            QCOMPARE(truth.pixel(x, y), truth.pixel(100 - qMin(distance, 100), 100));
        }
    }
}

void tst_PsdExporterSlintDiamond::zoo_data()
{
    zooFiles();
}

void tst_PsdExporterSlintDiamond::zoo()
{
    QFETCH(QString, file);
    const QString psd = zooFile(file);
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
    QCOMPARE(readSlint(dir.path()).count("@linear-gradient("_L1), 4);

    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const QImage truth = SlintCapture::decodeImageData(psd);
    SlintCapture::renderScore(&s, truth, dir.path(), root);
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    const int diff = RenderDiff::maxChannelDiff(truth, QImage(dir.filePath(u"render.png"_s)), false);
    qInfo("%s: score %.2f, channel difference %d", qPrintable(file), s.score, diff);
    QVERIFY2(s.score >= 99.5, qPrintable(QString::number(s.score)));
    QVERIFY2(diff <= 6, qPrintable(QString::number(diff)));
}

void tst_PsdExporterSlintDiamond::geometry_data()
{
    QTest::addColumn<Fixture>("fixture");
    QTest::newRow("plain") << Fixture {};
    QTest::newRow("quarter turn") << with<Fixture>([](auto &f) { f.angle = 90; });
    QTest::newRow("angle 30") << with<Fixture>([](auto &f) { f.angle = 30; });
    QTest::newRow("angle -45") << with<Fixture>([](auto &f) { f.angle = -45; });
    QTest::newRow("scale 50") << with<Fixture>([](auto &f) { f.scale = 50; });
    QTest::newRow("scale 150, angle 20") << with<Fixture>([](auto &f) { f.angle = 20; f.scale = 150; });
    QTest::newRow("offset") << with<Fixture>([](auto &f) { f.offset = { 25.3, -30 }; });
    QTest::newRow("offset outside, angle 70") << with<Fixture>([](auto &f) { f.angle = 70; f.offset = { -60, 70 }; });
    QTest::newRow("reverse") << with<Fixture>([](auto &f) { f.reverse = true; });
    QTest::newRow("stripes") << with<Fixture>([](auto &f) { f.stripes = true; });
    QTest::newRow("translucent") << with<Fixture>([](auto &f) { f.endOpacity = 20; });
    QTest::newRow("rounded") << with<Fixture>([](auto &f) { f.outline = Outline::Rounded; });
    QTest::newRow("circle, angle 30") << with<Fixture>([](auto &f) { f.angle = 30; f.outline = Outline::Circle; });
    QTest::newRow("stroke") << with<Fixture>([](auto &f) { f.stroke = true; });
    QTest::newRow("rounded, stroke, angle 30") << with<Fixture>([](auto &f) { f.angle = 30; f.outline = Outline::Rounded; f.stroke = true; });
    QTest::newRow("whole layer, opacity") << with<Fixture>([](auto &f) { f.outline = Outline::WholeLayer; f.layerOpacity = 128; });
    QTest::newRow("half size") << with<Fixture>([](auto &f) { f.offset = { 3, 4 }; f.target = QSize(100, 100); });
    QTest::newRow("stretched") << with<Fixture>([](auto &f) { f.target = QSize(300, 200); });
    QTest::newRow("stretched, angle 30") << with<Fixture>([](auto &f) { f.angle = 30; f.target = QSize(300, 200); });
}

void tst_PsdExporterSlintDiamond::geometry()
{
    QFETCH(Fixture, fixture);
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    QTemporaryDir dir;
    const QString psd = writeFixture(dir.path(), fixture);
    const auto fill = fillGradient(psd);
    QCOMPARE(fill.type, "Dmnd"_ba);
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = fixture.target;
    auto *exporter = QPsdExporterPlugin::plugin("Slint");
    QVERIFY(QDir(dir.path()).mkpath(u"export"_s));
    QVERIFY(exporter->exportTo(&model, dir.filePath(u"export"_s), config));
    QStringList reports;
    for (const auto &attribute : exporter->unsupportedAttributes())
        reports.append(attribute.attribute);
    QCOMPARE(reports, QStringList());
    QCOMPARE(QDir(dir.filePath(u"export/images"_s)).entryList(QDir::Files).size(), 1); // the pixel layer
    const QString slint = readSlint(dir.path());
    QVERIFY2(slint.contains("@linear-gradient("_L1), qPrintable(slint));

    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const QString png = dir.filePath(u"render.png"_s);
    const auto r = SlintCapture::render(dir.filePath(u"export"_s), png, root, fixture.target);
    QVERIFY2(r.ok, qPrintable(r.log.right(2000)));
    const QImage render(png);

    // The formula of Photoshop's diamond, from the fixture's own values
    const QRectF rect = fixtureRect(fixture);
    const double angle = qDegreesToRadians(fixture.angle);
    const double extent = qMax(rect.width(), rect.height()) / 2 * fixture.scale / 100;
    const QPointF center = rect.center() + QPointF(fixture.offset.x() * rect.width(), fixture.offset.y() * rect.height()) / 100;
    // The export pixel (x, y) shows the document point ((x, y) + 0.5) / scale - 0.5
    const double scaleX = double(fixture.target.width()) / PF::CanvasWidth;
    const double scaleY = double(fixture.target.height()) / PF::CanvasHeight;
    const QPainterPath path = QTransform::fromScale(scaleX, scaleY).map(outlinePath(fixture));
    const auto mix = [](int a, int b, double f) { return int(std::lround(a + (b - a) * f)); };
    int worst = 0;
    int compared = 0;
    QString where;
    for (int y = 0; y < render.height(); ++y) {
        for (int x = 0; x < render.width(); ++x) {
            const QRectF around(x - 1, y - 1, 3, 3);
            const bool inside = path.contains(around);
            if (!inside && fixture.outline != Outline::WholeLayer && path.intersects(around))
                continue; // the edge of the shape
            if (!inside && scaleX != scaleY)
                continue; // the pixel layer's Image keeps its aspect ratio
            if (inside && fixture.stroke) {
                QPainterPathStroker stroker;
                stroker.setWidth(10);
                if (stroker.createStroke(path).intersects(around))
                    continue;
            }
            QRgb expected = PF::PixelLayerColor.rgb();
            if (inside || fixture.outline == Outline::WholeLayer) {
                const double dx = (x + 0.5) / scaleX - 0.5 - center.x();
                const double dy = (y + 0.5) / scaleY - 0.5 - center.y();
                const double t = (std::abs(dx * std::cos(angle) - dy * std::sin(angle))
                                  + std::abs(dx * std::sin(angle) + dy * std::cos(angle))) / extent;
                const auto last = fill.lut.size() - 1;
                if (fill.stripes) {
                    // Not on a hard edge
                    bool onBreak = false;
                    for (qreal b : fill.breaks)
                        onBreak = onBreak || std::abs(t - b) * extent < 1.01;
                    if (onBreak)
                        continue;
                }
                const QRgb c = fill.lut.at(qRound64(qMin(t, 1.0) * last));
                const double alpha = qAlpha(c) / 255.0 * fixture.layerOpacity / 255.0;
                expected = qRgb(mix(qRed(expected), qRed(c), alpha), mix(qGreen(expected), qGreen(c), alpha),
                                mix(qBlue(expected), qBlue(c), alpha));
            }
            const QRgb p = render.pixel(x, y);
            const int d = qMax(qAbs(qRed(p) - qRed(expected)), qMax(qAbs(qGreen(p) - qGreen(expected)), qAbs(qBlue(p) - qBlue(expected))));
            ++compared;
            if (d > worst) {
                worst = d;
                where = u"(%1, %2): %3, expected %4"_s.arg(x).arg(y).arg(QColor(p).name(), QColor(expected).name());
            }
        }
    }
    qInfo("channel difference %d over %d pixels, at %s", worst, compared, qPrintable(where));
    QVERIFY(compared > render.width() * render.height() / 4);
    QVERIFY2(worst <= 8, qPrintable(where + u'\n' + slint));
    if (fixture.stroke) {
        // The border lies on the quadrants
        QCOMPARE(QColor(render.pixel(100, int(rect.top()) + 1)), QColor(Qt::red));
        QCOMPARE(QColor(render.pixel(100, int(rect.bottom()) - 2)), QColor(Qt::red));
    }
}

void tst_PsdExporterSlintDiamond::reported_data()
{
    QTest::addColumn<Fixture>("fixture");
    QTest::newRow("path") << with<Fixture>([](auto &f) { f.outline = Outline::Triangle; });
    QTest::newRow("translucent, angle 30") << with<Fixture>([](auto &f) { f.angle = 30; f.endOpacity = 20; });
}

// What stays undrawn: the element is kept without the fill
void tst_PsdExporterSlintDiamond::reported()
{
    QFETCH(Fixture, fixture);
    QTemporaryDir dir;
    const auto s = SlintCapture::exportScore(writeFixture(dir.path(), fixture), dir.path());
    QVERIFY2(s.exported, qPrintable(s.log));
    QCOMPARE(s.report, QStringList { u"Diamond: "_s + diamondFill });
    QCOMPARE(s.imageCount, 1);
    const QString slint = readSlint(dir.path());
    QVERIFY2(!slint.contains("gradient("_L1), qPrintable(slint));
    QVERIFY2(slint.contains(fixture.outline == Outline::Triangle ? "Path {"_L1 : "Rectangle {"_L1), qPrintable(slint));
}

QTEST_MAIN(tst_PsdExporterSlintDiamond)
#include "tst_psdexporter_slint_diamond.moc"
