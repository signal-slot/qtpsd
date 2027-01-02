// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The Slint exporter draws a pattern overlay effect with Normal blending on
// rectangle, rounded rectangle and ellipse shapes and on opaque rectangular image
// layers: an Image that repeats the tile, clipped to the outline. Every other
// pattern overlay stays reported with its layer name.
//
// zoo() scores every psd-zoo file with an enabled pattern overlay against its
// Photoshop-merged Image Data. geometry() has PsdWriter fixtures for what those
// files lack (image layers, ellipses, a linked layer that was moved, a phase,
// opacities, other effects on top, scaled exports): it checks the render against
// the formula that zoo() confirms, not against Photoshop.

#include "policyfixtures.h"
#include "slintcapture.h"

#include <QtCore/QTemporaryDir>
#include <QtCore/QtMath>
#include <QtTest/QtTest>

#include <array>
#include <cmath>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;
namespace PD = PolicyFixtures::detail;

namespace {

const QString patternId = u"5f0e4c5e-0000-1111-2222-333344445555"_s;
const QString tileFile = u"pattern_5f0e4c5e_0000_1111_2222_333344445555.png"_s;
const QString overlayReport = u"Pattern: pattern overlay effect"_s;
const QColor baseColor(128, 128, 128); // the pixels or the fill below the overlay
const QRect layerRect(33, 41, 140, 90);
constexpr double cornerRadius = 20;

enum class Kind { Image, HoledImage, Rectangle, Rounded, Ellipse, Triangle };

struct Fixture {
    Kind kind = Kind::Image;
    double angle = 0;
    double scale = 100;
    QPointF phase = {};
    bool linked = true;         // "Link with Layer"
    QPointF reference = {};     // the layer's reference point (fxrp)
    int opacity = 100;          // of the overlay
    QByteArray mode = "Nrml";
    bool withTile = true;       // the pattern is in the file
    int colorOverlay = 0;       // opacity of a green colour overlay
    bool stroke = false;        // the stroke effect of an image layer: 3px, inside, red
    bool dropShadow = false;    // black, hard, 12px to the right
    bool innerShadow = false;   // black, hard, 12px from the left edge
    bool vectorStroke = false;  // of a shape
    quint8 layerOpacity = 255;
    quint8 fillOpacity = 255;
    QSize target = QSize(PF::CanvasWidth, PF::CanvasHeight); // of the export
};

template <typename Set>
Fixture with(Kind kind, const Set &set)
{
    Fixture f;
    f.kind = kind;
    set(f);
    return f;
}

bool isImage(const Fixture &f) { return f.kind == Kind::Image || f.kind == Kind::HoledImage; }

QPainterPath outlinePath(const Fixture &f)
{
    QPainterPath path;
    if (f.kind == Kind::Rounded)
        path.addRoundedRect(layerRect, cornerRadius, cornerRadius);
    else if (f.kind == Kind::Ellipse)
        path.addEllipse(layerRect);
    else
        path.addRect(layerRect);
    return path;
}

// Not square, and different in every direction
QImage patternTile()
{
    QImage tile(24, 16, QImage::Format_ARGB32);
    for (int y = 0; y < tile.height(); ++y) {
        for (int x = 0; x < tile.width(); ++x) {
            tile.setPixel(x, y, y < 8 ? (x < 8 ? qRgb(220, 40, 40) : qRgb(255, 240, 200))
                                      : (x < 16 ? qRgb(40, 40, 220) : qRgb(20, 120, 60)));
        }
    }
    return tile;
}

QByteArray outlineMask(Kind kind)
{
    using Knot = std::array<QPointF, 3>; // preceding, anchor, leaving
    const QRectF r = layerRect;
    constexpr double kappa = 0.5522847498;
    QList<Knot> knots;
    if (kind == Kind::Rectangle)
        return PD::rectangleVectorMask(layerRect);
    if (kind == Kind::Triangle) {
        for (const QPointF &p : { r.bottomLeft(), QPointF(r.center().x(), r.top()), r.bottomRight() })
            knots.append({ p, p, p });
    } else if (kind == Kind::Ellipse) {
        const double a = r.width() / 2;
        const double b = r.height() / 2;
        for (const QPointF &d : { QPointF(0, -1), QPointF(1, 0), QPointF(0, 1), QPointF(-1, 0) }) {
            const QPointF along(-d.y() * a * kappa, d.x() * b * kappa); // clockwise
            const QPointF p = r.center() + QPointF(d.x() * a, d.y() * b);
            knots.append({ p - along, p, p + along });
        }
    } else {
        const double q = cornerRadius;
        const double k = q * kappa;
        const auto corner = [&](const QPointF &from, const QPointF &leaving, const QPointF &to, const QPointF &preceding) {
            knots.append({ from, from, from + leaving * k });
            knots.append({ to + preceding * k, to, to });
        };
        corner({ r.right() - q, r.top() }, { 1, 0 }, { r.right(), r.top() + q }, { 0, -1 });
        corner({ r.right(), r.bottom() - q }, { 0, 1 }, { r.right() - q, r.bottom() }, { 1, 0 });
        corner({ r.left() + q, r.bottom() }, { -1, 0 }, { r.left(), r.bottom() - q }, { 0, 1 });
        corner({ r.left(), r.top() + q }, { 0, -1 }, { r.left() + q, r.top() }, { -1, 0 });
        knots.prepend(knots.takeLast()); // Photoshop starts with the top edge
    }

    const auto record = [](quint16 type, const QByteArray &body) {
        QByteArray b = PD::u16(type) + body;
        b.append(QByteArray(26 - b.size(), '\0'));
        return b;
    };
    QByteArray out = PD::u32(3) + PD::u32(0) + record(6, {}) + record(8, PD::u16(0))
        + record(0, PD::u16(quint16(knots.size())) + PD::u16(0xffff) + PD::u16(0));
    for (const Knot &knot : knots) {
        QByteArray body;
        for (const QPointF &p : knot)
            body += PD::pathNumber(p.y() / PF::CanvasHeight) + PD::pathNumber(p.x() / PF::CanvasWidth);
        out += record(1, body);
    }
    return out;
}

QVariant shadow(const QByteArray &key, double angle)
{
    return PD::var(PD::descriptor(key, {
        { "enab", true }, { "Md  ", PD::enumValue("BlnM", "Nrml") }, { "Clr ", PD::rgb(Qt::black) },
        { "Opct", PD::unitFloat("#Prc", 100) }, { "uglg", false }, { "lagl", PD::unitFloat("#Ang", angle) },
        { "Dstn", PD::unitFloat("#Pxl", 12) }, { "Ckmt", PD::unitFloat("#Pxl", 0) },
        { "blur", PD::unitFloat("#Pxl", 0) }, { "Nose", PD::unitFloat("#Prc", 0) },
        { "AntA", false }, { "layerConceals", true } }));
}

QString writeFixture(const QString &dir, const Fixture &f)
{
    PD::Items effects;
    if (f.dropShadow)
        effects.append({ "DrSh", shadow("DrSh", 180) });
    if (f.innerShadow)
        effects.append({ "IrSh", shadow("IrSh", 180) });
    if (f.colorOverlay > 0) {
        effects.append({ "SoFi", PD::var(PD::descriptor("SoFi", {
            { "enab", true }, { "Md  ", PD::enumValue("BlnM", "Nrml") },
            { "Opct", PD::unitFloat("#Prc", f.colorOverlay) }, { "Clr ", PD::rgb(Qt::green) } })) });
    }
    effects.append({ "patternFill", PD::var(PD::descriptor("patternFill", {
        { "enab", true }, { "Md  ", PD::enumValue("BlnM", f.mode) },
        { "Opct", PD::unitFloat("#Prc", f.opacity) },
        { "Ptrn", PD::var(PD::descriptor("Ptrn", { { "Nm  ", u"Blocks"_s }, { "Idnt", patternId } })) },
        { "Angl", PD::unitFloat("#Ang", f.angle) }, { "Scl ", PD::unitFloat("#Prc", f.scale) },
        { "Algn", f.linked },
        { "phase", PD::var(PD::descriptor("Pnt ", { { "Hrzn", f.phase.x() }, { "Vrtc", f.phase.y() } })) } })) });
    if (f.stroke) {
        effects.append({ "FrFX", PD::var(PD::descriptor("FrFX", {
            { "enab", true }, { "Styl", PD::enumValue("FStl", "InsF") }, { "PntT", PD::enumValue("FrFl", "SClr") },
            { "Md  ", PD::enumValue("BlnM", "Nrml") }, { "Opct", PD::unitFloat("#Prc", 100) },
            { "Sz  ", PD::unitFloat("#Pxl", 3) }, { "Clr ", PD::rgb(Qt::red) } })) });
    }

    QHash<QByteArray, QVariant> ali { { "lyid", PD::layerId(PF::FeatureLayerId) }, { "lfx2", PD::effects(effects) } };
    ali.insert("fxrp", QVariant::fromValue(f.reference));
    if (f.fillOpacity != 255)
        ali.insert("iOpa", QVariant::fromValue<quint8>(f.fillOpacity));
    if (!isImage(f)) {
        ali.insert("SoCo", PD::var(PD::descriptor("null", { { "Clr ", PD::rgb(baseColor) } })));
        ali.insert("vmsk", outlineMask(f.kind));
        if (f.vectorStroke) {
            PF::StrokeShapeOptions options;
            options.strokeColor = Qt::red;
            ali.insert("vstk", PD::vectorStroke(options));
        }
    }
    PD::Layer layer = PD::makeLayer("Pattern", layerRect, isImage(f) ? baseColor : QColor(), ali, QPsdBlend::Normal, f.layerOpacity);
    if (f.kind == Kind::HoledImage) {
        QByteArray alpha(layerRect.width() * layerRect.height(), char(255));
        for (int x = 60; x < 90; ++x)
            alpha[30 * layerRect.width() + x] = 0;
        layer.channels.setChannelData(QPsdChannelInfo::TransparencyMask, alpha);
    }

    const PD::Layer below = PD::pixelLayer();
    QPsdLayerInfo layerInfo;
    layerInfo.setRecords({ below.record, layer.record });
    layerInfo.setChannelImageData({ below.channels, layer.channels });
    layerInfo.setHasMergedAlpha(false);
    QPsdLayerAndMaskInformation info;
    info.setLayerInfo(layerInfo);
    if (f.withTile)
        info.setAdditionalLayerInformation({ { "Patt", QVariantHash { { patternId, patternTile() } } } });
    QPsdWriter writer;
    writer.setFileHeader(PD::header());
    writer.setColorModeData(QPsdColorModeData());
    writer.setImageResources(QPsdImageResources());
    writer.setLayerAndMaskInformation(info);
    writer.setImageData(PD::mergedImage());
    writer.setUseRawBytes(false);
    const QString path = QDir(dir).filePath(u"pattern.psd"_s);
    return writer.write(path) ? path : QString();
}

struct Exported {
    bool ok = false;
    QStringList reports; // "layer: attribute"
    QStringList images;
    QString slint;
};

Exported exportTo(const QString &psd, const QString &dir, const QSize &target)
{
    Exported e;
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = target;
    auto *exporter = QPsdExporterPlugin::plugin("Slint");
    e.ok = QDir().mkpath(dir) && exporter->exportTo(&model, dir, config);
    for (const auto &attribute : exporter->unsupportedAttributes())
        e.reports.append(attribute.layerName + u": "_s + attribute.attribute);
    e.images = QDir(dir + u"/images"_s).entryList(QDir::Files, QDir::Name);
    QFile file(dir + u"/MainWindow.slint"_s);
    if (file.open(QIODevice::ReadOnly))
        e.slint = QString::fromUtf8(file.readAll());
    return e;
}

int channelDifference(QRgb a, QRgb b)
{
    return qMax(qAbs(qRed(a) - qRed(b)), qMax(qAbs(qGreen(a) - qGreen(b)), qAbs(qBlue(a) - qBlue(b))));
}

// Mean difference of the colour channels over area, with the render moved
double meanDifference(const QImage &truth, const QImage &render, const QRect &area, const QPoint &offset)
{
    qint64 sum = 0;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        for (int x = area.left(); x <= area.right(); ++x) {
            const QRgb t = truth.pixel(x, y);
            const QRgb r = render.pixel(x + offset.x(), y + offset.y());
            sum += qAbs(qRed(t) - qRed(r)) + qAbs(qGreen(t) - qGreen(r)) + qAbs(qBlue(t) - qBlue(r));
        }
    }
    return double(sum) / (3.0 * area.width() * area.height());
}

bool hasPatternOverlay(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent = {})
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (model.layerItem(index)->patternFill() || hasPatternOverlay(model, index))
            return true;
    }
    return false;
}

} // namespace

Q_DECLARE_METATYPE(Fixture)

class tst_PsdExporterSlintPatternOverlay : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void zooFiles();
    void zoo();
    void geometry_data();
    void geometry();
    void stacking_data();
    void stacking();
    void hidden();
    void reported_data();
    void reported();
};

void tst_PsdExporterSlintPatternOverlay::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

// zoo() scores every psd-zoo file with an enabled pattern overlay
void tst_PsdExporterSlintPatternOverlay::zooFiles()
{
    const QDir zoo(QStringLiteral(PSD_ZOO_DIR));
    QDirIterator it(zoo.path(), { u"*.psd"_s, u"*.psb"_s }, QDir::Files, QDirIterator::Subdirectories);
    if (!it.hasNext())
        QSKIP("psd-zoo submodule is not checked out");
    QStringList found;
    while (it.hasNext()) {
        const QString path = it.next();
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        // The key of the effect, before the slow part
        const uchar *bytes = file.map(0, file.size());
        QVERIFY(bytes);
        if (!QByteArray::fromRawData(reinterpret_cast<const char *>(bytes), file.size()).contains("patternFill"))
            continue;
        QPsdGuiLayerTreeItemModel model;
        model.load(path);
        if (hasPatternOverlay(model))
            found.append(zoo.relativeFilePath(path));
    }
    QCOMPARE(found, QStringList { u"effect/pattern_overlay_angle.psd"_s });
}

void tst_PsdExporterSlintPatternOverlay::zoo()
{
    const QString psd = QStringLiteral(PSD_ZOO_DIR "/effect/pattern_overlay_angle.psd");
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    QTemporaryDir dir;
    auto s = SlintCapture::exportScore(psd, dir.path());
    QVERIFY2(s.exported, qPrintable(s.log));
    QCOMPARE(s.report, QStringList());
    QCOMPARE(s.imageCount, 2); // the background layer and the tile
    QCOMPARE(SlintCapture::unallowedImages(psd, s.exportInfo.images), QStringList());

    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const QImage truth = SlintCapture::decodeImageData(psd);
    SlintCapture::renderScore(&s, truth, dir.path(), root);
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    const QImage render(dir.filePath(u"render.png"_s));
    // The shape is (30, 30) to (170, 170)
    const QRect inside(40, 40, 120, 120);
    const double here = meanDifference(truth, render, inside, {});
    // Measured 99.96 and 15.29: Photoshop's turned tiles have hard edges, those
    // of Slint are smooth
    qInfo("score %.2f, mean channel difference %.2f", s.score, here);
    QVERIFY2(s.score >= 99.5, qPrintable(QString::number(s.score)));
    QVERIFY2(here <= 16.5, qPrintable(QString::number(here)));

    // Aligned to the pixel: every other place within a tile (16 pixels) is worse
    double next = 255;
    QPoint nextAt;
    for (int dy = -8; dy <= 8; ++dy) {
        for (int dx = -8; dx <= 8; ++dx) {
            const double moved = meanDifference(truth, render, inside, { dx, dy });
            if ((dx || dy) && moved < next) {
                next = moved;
                nextAt = { dx, dy };
            }
        }
    }
    qInfo("next best: %.2f, moved by (%d, %d)", next, nextAt.x(), nextAt.y());
    QVERIFY2(here < 0.85 * next, qPrintable(QString::number(next)));
}

void tst_PsdExporterSlintPatternOverlay::geometry_data()
{
    QTest::addColumn<Fixture>("fixture");
    const QPointF corner = layerRect.topLeft();
    const std::pair<const char *, Kind> kinds[] = {
        { "image", Kind::Image }, { "rectangle", Kind::Rectangle }, { "rounded", Kind::Rounded }, { "ellipse", Kind::Ellipse },
    };
    for (const auto &[name, kind] : kinds) {
        const auto row = [&, name = name, kind = kind](const char *what, const auto &set) {
            QTest::addRow("%s, %s", name, what) << with(kind, set);
        };
        row("turned, scaled, phase", [](Fixture &f) { f.angle = 30; f.scale = 150; f.phase = { 5, -9 }; });
        // The reference point of a layer that was moved
        row("linked, moved", [&](Fixture &f) { f.angle = 30; f.reference = corner; });
        row("not linked, moved", [&](Fixture &f) { f.linked = false; f.reference = corner; });
        row("opacity, layer opacity", [](Fixture &f) { f.opacity = 50; f.layerOpacity = 128; });
        row("colour overlay", [](Fixture &f) { f.colorOverlay = 50; });
        row("fill opacity", [](Fixture &f) { f.fillOpacity = 128; });
        row("half size", [](Fixture &f) { f.angle = 30; f.scale = 200; f.target = { 100, 100 }; });
    }
    QTest::newRow("image, opacity, fill opacity") << with(Kind::Image, [](Fixture &f) { f.opacity = 50; f.fillOpacity = 128; });
    QTest::newRow("image, opacity, colour overlay, fill opacity")
        << with(Kind::Image, [](Fixture &f) { f.opacity = 50; f.colorOverlay = 50; f.fillOpacity = 128; f.layerOpacity = 128; });
    QTest::newRow("ellipse, stretched") << with(Kind::Ellipse, [](Fixture &f) { f.angle = 30; f.target = { 300, 200 }; });
}

void tst_PsdExporterSlintPatternOverlay::geometry()
{
    QFETCH(Fixture, fixture);
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    QTemporaryDir dir;
    const QString psd = writeFixture(dir.path(), fixture);
    QVERIFY(!psd.isEmpty());
    const Exported e = exportTo(psd, dir.filePath(u"export"_s), fixture.target);
    QVERIFY(e.ok);
    QCOMPARE(e.reports, QStringList());
    QCOMPARE(e.images.size(), isImage(fixture) ? 3 : 2); // the image layers and the tile
    QVERIFY2(e.images.contains(tileFile), qPrintable(e.images.join(u' ')));
    QCOMPARE(QImage(dir.filePath(u"export/images/"_s + tileFile)).convertToFormat(QImage::Format_ARGB32), patternTile());

    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const QString png = dir.filePath(u"render.png"_s);
    const auto r = SlintCapture::render(dir.filePath(u"export"_s), png, root, fixture.target);
    QVERIFY2(r.ok, qPrintable(r.log.right(2000)));
    const QImage render(png);
    QCOMPARE(render.size(), fixture.target);

    const double scaleX = double(fixture.target.width()) / PF::CanvasWidth;
    const double scaleY = double(fixture.target.height()) / PF::CanvasHeight;
    const QPainterPath path = QTransform::fromScale(scaleX, scaleY).map(outlinePath(fixture));
    const QImage tile = patternTile();
    const double angle = qDegreesToRadians(fixture.angle);
    const QPointF origin = fixture.linked ? fixture.reference : QPointF();
    // The tile's colour at a point of the export
    const auto tileAt = [&](double x, double y) {
        x = x / scaleX - origin.x();
        y = y / scaleY - origin.y();
        const double u = (x * std::cos(angle) - y * std::sin(angle) - fixture.phase.x()) / fixture.scale * 100;
        const double v = (x * std::sin(angle) + y * std::cos(angle) - fixture.phase.y()) / fixture.scale * 100;
        const auto wrap = [](double value, int size) {
            return qBound(0, int(std::floor(value - std::floor(value / size) * size)), size - 1);
        };
        return tile.pixel(wrap(u, tile.width()), wrap(v, tile.height()));
    };
    const auto mix = [](QRgb under, QRgb over, double alpha) {
        const auto channel = [alpha](int a, int b) { return int(std::lround(a + (b - a) * alpha)); };
        return qRgb(channel(qRed(under), qRed(over)), channel(qGreen(under), qGreen(over)), channel(qBlue(under), qBlue(over)));
    };
    int worst = 0;
    int compared = 0; // of the pattern
    QString where;
    for (int y = 0; y < render.height(); ++y) {
        for (int x = 0; x < render.width(); ++x) {
            const QRectF around(x - 1, y - 1, 3, 3);
            const bool inside = path.contains(around);
            if (!inside && path.intersects(around))
                continue; // the edge of the layer
            QRgb expected = PF::PixelLayerColor.rgb();
            if (inside) {
                const QRgb color = tileAt(x + 0.5, y + 0.5);
                bool edge = false; // between the blocks of the tile
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx)
                        edge = edge || tileAt(x + 0.5 + dx * 1.6, y + 0.5 + dy * 1.6) != color;
                }
                if (edge)
                    continue;
                // The fill opacity fades the pixels, not the overlays
                QRgb top = mix(expected, baseColor.rgb(), fixture.fillOpacity / 255.0);
                top = mix(top, color, fixture.opacity / 100.0);
                top = mix(top, qRgb(0, 255, 0), fixture.colorOverlay / 100.0);
                expected = mix(expected, top, fixture.layerOpacity / 255.0);
                ++compared;
            } else if (scaleX != scaleY) {
                continue; // the pixel layer's Image keeps its aspect ratio
            }
            const int d = channelDifference(render.pixel(x, y), expected);
            if (d > worst) {
                worst = d;
                where = u"(%1, %2): %3, expected %4"_s.arg(x).arg(y).arg(QColor(render.pixel(x, y)).name(), QColor(expected).name());
            }
        }
    }
    qInfo("channel difference %d over %d pattern pixels, at %s", worst, compared, qPrintable(where));
    const QRectF bounds = path.boundingRect();
    QVERIFY(compared > bounds.width() * bounds.height() / 8);
    QVERIFY2(worst <= 3, qPrintable(where + u'\n' + e.slint));
}

void tst_PsdExporterSlintPatternOverlay::stacking_data()
{
    QTest::addColumn<Fixture>("fixture");
    QTest::addColumn<QPoint>("at");
    QTest::addColumn<QColor>("color"); // not valid: the pattern
    const QPoint left(layerRect.left() + 1, 86);
    const QPoint outside(layerRect.right() + 6, 86);
    const auto stroke = [](Fixture &f) { f.stroke = true; };
    const auto inner = [](Fixture &f) { f.innerShadow = true; };
    const auto drop = [](Fixture &f) { f.dropShadow = true; };
    QTest::newRow("image, stroke") << with(Kind::Image, stroke) << left << QColor(Qt::red);
    QTest::newRow("image, inside the stroke") << with(Kind::Image, stroke) << QPoint(100, 86) << QColor();
    QTest::newRow("image, inner shadow") << with(Kind::Image, inner) << left << QColor(Qt::black);
    QTest::newRow("image, drop shadow") << with(Kind::Image, drop) << outside << QColor(Qt::black);
    QTest::newRow("image, above the drop shadow") << with(Kind::Image, drop) << QPoint(100, 86) << QColor();
    QTest::newRow("rectangle, inner shadow") << with(Kind::Rectangle, inner) << left << QColor(Qt::black);
}

// The effects that Photoshop puts above the pattern overlay
void tst_PsdExporterSlintPatternOverlay::stacking()
{
    QFETCH(Fixture, fixture);
    QFETCH(QPoint, at);
    QFETCH(QColor, color);
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    QTemporaryDir dir;
    const Exported e = exportTo(writeFixture(dir.path(), fixture), dir.filePath(u"export"_s), fixture.target);
    QVERIFY(e.ok);
    QCOMPARE(e.reports, QStringList());
    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const QString png = dir.filePath(u"render.png"_s);
    const auto r = SlintCapture::render(dir.filePath(u"export"_s), png, root, fixture.target);
    QVERIFY2(r.ok, qPrintable(r.log.right(2000)));
    const QImage tile = patternTile();
    const QRgb expected = color.isValid() ? color.rgb() : tile.pixel(at.x() % tile.width(), at.y() % tile.height());
    const QRgb pixel = QImage(png).pixel(at);
    QVERIFY2(channelDifference(pixel, expected) <= 3,
             qPrintable(QColor(pixel).name() + u", expected "_s + QColor(expected).name() + u'\n' + e.slint));
}

// Below an opaque colour overlay nothing of the pattern is missing
void tst_PsdExporterSlintPatternOverlay::hidden()
{
    for (const Kind kind : { Kind::Image, Kind::HoledImage, Kind::Rectangle, Kind::Ellipse, Kind::Triangle }) {
        QTemporaryDir dir;
        const Fixture fixture = with(kind, [](Fixture &f) { f.colorOverlay = 100; });
        const Exported e = exportTo(writeFixture(dir.path(), fixture), dir.filePath(u"export"_s), fixture.target);
        QVERIFY(e.ok);
        QCOMPARE(e.reports, QStringList());
        QVERIFY2(!e.images.contains(tileFile), qPrintable(e.images.join(u' ')));
        QVERIFY2(e.slint.contains("#00ff00"_L1), qPrintable(e.slint));
    }
}

void tst_PsdExporterSlintPatternOverlay::reported_data()
{
    QTest::addColumn<Fixture>("fixture");
    const auto plain = [](Fixture &) {};
    const auto multiply = [](Fixture &f) { f.mode = "Mltp"; };
    const auto missing = [](Fixture &f) { f.withTile = false; };
    QTest::newRow("image with holes") << with(Kind::HoledImage, plain);
    QTest::newRow("image, Multiply") << with(Kind::Image, multiply);
    QTest::newRow("image, pattern not in the file") << with(Kind::Image, missing);
    QTest::newRow("rectangle, Multiply") << with(Kind::Rectangle, multiply);
    QTest::newRow("ellipse, Multiply") << with(Kind::Ellipse, multiply);
    QTest::newRow("ellipse, pattern not in the file") << with(Kind::Ellipse, missing);
    QTest::newRow("ellipse, stroke") << with(Kind::Ellipse, [](Fixture &f) { f.vectorStroke = true; });
    QTest::newRow("triangle") << with(Kind::Triangle, plain);
}

// What stays undrawn: the element is kept without the overlay, no tile is
// written, and the layer is named
void tst_PsdExporterSlintPatternOverlay::reported()
{
    QFETCH(Fixture, fixture);
    QTemporaryDir dir;
    const Exported e = exportTo(writeFixture(dir.path(), fixture), dir.filePath(u"export"_s), fixture.target);
    QVERIFY(e.ok);
    QVERIFY2(e.reports.contains(overlayReport), qPrintable(e.reports.join(u'\n')));
    QCOMPARE(e.images.size(), isImage(fixture) ? 2 : 1); // the image layers
    QVERIFY2(!e.slint.contains("tiling"_L1), qPrintable(e.slint));
    if (!isImage(fixture))
        QVERIFY2(e.slint.contains(baseColor.name()), qPrintable(e.slint));
}

QTEST_MAIN(tst_PsdExporterSlintPatternOverlay)
#include "tst_psdexporter_slint_pattern_overlay.moc"
