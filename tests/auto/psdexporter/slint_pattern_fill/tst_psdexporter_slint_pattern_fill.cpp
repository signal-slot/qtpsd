// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The Slint exporter draws the pattern fill of a rectangle, a rounded rectangle,
// a circle or a whole layer, and the pattern overlay of the first three, with an
// Image that repeats the tile of the pattern. The tile is the only image it
// writes for them. Patterns on other paths stay reported.
//
// zoo() compares with the Photoshop-merged Image Data of psd-zoo files.
// geometry() has PsdWriter fixtures for what those files lack (rounded
// rectangles, strokes, tiles that are not square, stacked overlays, a phase,
// scaled exports): it checks the exported geometry against the formula that
// zoo() confirms, not against Photoshop.

#include "policyfixtures.h"
#include "renderdiff.h"
#include "slintcapture.h"

#include <QtCore/QTemporaryDir>
#include <QtCore/QtMath>
#include <QtTest/QtTest>

#include <array>
#include <cmath>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;
namespace PD = PolicyFixtures::detail;

class tst_PsdExporterSlintPatternFill : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void zoo_data();
    void zoo();
    void geometry_data();
    void geometry();
    void fillBelowHoles_data();
    void fillBelowHoles();
    void hiddenOverlay();
    void reported_data();
    void reported();
};

namespace {

const QString patternId = u"5f0e4c5e-0000-1111-2222-333344445555"_s;
const QString tileFile = u"pattern_5f0e4c5e_0000_1111_2222_333344445555.png"_s;

const QString belowId = u"5f0e4c5e-0000-1111-2222-666677778888"_s;
const QString belowFile = u"pattern_5f0e4c5e_0000_1111_2222_666677778888.png"_s;

enum class Outline { Rectangle, Rounded, Circle, Triangle, WholeLayer };

struct Fixture {
    double angle = 0;
    double scale = 100;
    QPointF phase = {};
    bool overlay = false;        // the pattern is an overlay on a grey fill, not the fill
    int overlayOpacity = 100;
    QByteArray overlayMode = "Nrml";
    int colorOverlay = 0;        // opacity of a green colour overlay on top
    Outline outline = Outline::Rectangle;
    bool stroke = false;         // 4px, inside, red
    quint8 layerOpacity = 255;
    quint8 fillOpacity = 255;
    bool withTile = true;        // the pattern is in the file
    bool holes = false;          // the tile has transparent and translucent blocks
    bool patternBelow = false;   // another, opaque pattern is the fill below an overlay
    bool withTileBelow = true;   // that one is in the file
    QColor fillColor = QColor(128, 128, 128); // below an overlay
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

constexpr double cornerRadius = 20;

QRect fixtureRect(const Fixture &f)
{
    switch (f.outline) {
    case Outline::WholeLayer: return QRect(0, 0, PF::CanvasWidth, PF::CanvasHeight);
    case Outline::Circle: return QRect(40, 40, 120, 120);
    default: break;
    }
    return QRect(33, 41, 140, 100);
}

QPainterPath outlinePath(const Fixture &f)
{
    const QRectF r = fixtureRect(f);
    QPainterPath path;
    switch (f.outline) {
    case Outline::Rounded: path.addRoundedRect(r, cornerRadius, cornerRadius); break;
    case Outline::Circle: path.addEllipse(r); break;
    default: path.addRect(r); break;
    }
    return path;
}

// Not square, and different in every direction
QImage patternTile(bool holes)
{
    QImage tile(24, 16, QImage::Format_ARGB32);
    for (int y = 0; y < tile.height(); ++y) {
        for (int x = 0; x < tile.width(); ++x) {
            tile.setPixel(x, y, y < 8 ? (x < 8 ? qRgb(220, 40, 40) : qRgb(255, 240, 200))
                                      : (x < 16 ? qRgb(40, 40, 220) : qRgb(20, 120, 60)));
            if (holes && x < 8)
                tile.setPixel(x, y, y < 8 ? qRgba(0, 0, 0, 0) : qRgba(40, 40, 220, 128));
        }
    }
    return tile;
}

// The fill below an overlay with holes
QImage belowTile()
{
    QImage tile(20, 20, QImage::Format_ARGB32);
    for (int y = 0; y < tile.height(); ++y) {
        for (int x = 0; x < tile.width(); ++x)
            tile.setPixel(x, y, x < 10 ? qRgb(250, 160, 0) : qRgb(0, 200, 200));
    }
    return tile;
}

QByteArray outlineMask(const Fixture &f)
{
    using Knot = std::array<QPointF, 3>; // preceding, anchor, leaving
    const QRectF r = fixtureRect(f);
    constexpr double kappa = 0.5522847498;
    QList<Knot> knots;
    if (f.outline == Outline::Triangle) {
        for (const QPointF &p : { r.bottomLeft(), QPointF(r.center().x(), r.top()), r.bottomRight() })
            knots.append({ p, p, p });
    } else if (f.outline == Outline::Circle) {
        const double a = r.width() / 2;
        for (const QPointF &d : { QPointF(0, -1), QPointF(1, 0), QPointF(0, 1), QPointF(-1, 0) }) {
            const QPointF along(-d.y() * a * kappa, d.x() * a * kappa); // clockwise
            const QPointF p = r.center() + d * a;
            knots.append({ p - along, p, p + along });
        }
    } else if (f.outline == Outline::Rounded) {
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
    } else {
        return PD::rectangleVectorMask(fixtureRect(f));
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

QString writeFixture(const QString &dir, const Fixture &f)
{
    PD::Items pattern {
        { "Ptrn", PD::var(PD::descriptor("Ptrn", { { "Nm  ", u"Blocks"_s }, { "Idnt", patternId } })) },
        { "Angl", PD::unitFloat("#Ang", f.angle) },
        { "Scl ", PD::unitFloat("#Prc", f.scale) },
        { "Algn", true },
        { "phase", PD::var(PD::descriptor("Pnt ", { { "Hrzn", f.phase.x() }, { "Vrtc", f.phase.y() } })) },
    };
    QHash<QByteArray, QVariant> ali { { "lyid", PD::layerId(PF::FeatureLayerId) } };
    PD::Items effects;
    if (f.colorOverlay > 0) {
        effects.append({ "SoFi", PD::var(PD::descriptor("SoFi", {
            { "enab", true }, { "Md  ", PD::enumValue("BlnM", "Nrml") },
            { "Opct", PD::unitFloat("#Prc", f.colorOverlay) }, { "Clr ", PD::rgb(Qt::green) } })) });
    }
    if (f.overlay) {
        const PD::Items head { { "enab", true }, { "Md  ", PD::enumValue("BlnM", f.overlayMode) },
                               { "Opct", PD::unitFloat("#Prc", f.overlayOpacity) } };
        effects.append({ "patternFill", PD::var(PD::descriptor("patternFill", head + pattern)) });
        if (f.patternBelow) {
            ali.insert("PtFl", PD::var(PD::descriptor("null", {
                { "Ptrn", PD::var(PD::descriptor("Ptrn", { { "Nm  ", u"Below"_s }, { "Idnt", belowId } })) },
                { "Angl", PD::unitFloat("#Ang", 0) }, { "Scl ", PD::unitFloat("#Prc", 100) } })));
        } else {
            ali.insert("SoCo", PD::var(PD::descriptor("null", { { "Clr ", PD::rgb(f.fillColor) } })));
        }
    } else {
        ali.insert("PtFl", PD::var(PD::descriptor("null", pattern)));
    }
    if (!effects.isEmpty())
        ali.insert("lfx2", PD::effects(effects));
    if (f.fillOpacity != 255)
        ali.insert("iOpa", QVariant::fromValue<quint8>(f.fillOpacity));
    if (f.stroke) {
        PF::StrokeShapeOptions options;
        options.strokeColor = Qt::red;
        ali.insert("vstk", PD::vectorStroke(options));
    }
    if (f.outline != Outline::WholeLayer)
        ali.insert("vmsk", outlineMask(f));

    const PD::Layer layers[] = { PD::pixelLayer(),
                                 PD::makeLayer("Pattern", fixtureRect(f), QColor(), ali, QPsdBlend::Normal, f.layerOpacity) };
    QPsdLayerInfo layerInfo;
    layerInfo.setRecords({ layers[0].record, layers[1].record });
    layerInfo.setChannelImageData({ layers[0].channels, layers[1].channels });
    layerInfo.setHasMergedAlpha(false);
    QPsdLayerAndMaskInformation info;
    info.setLayerInfo(layerInfo);
    QVariantHash tiles;
    if (f.withTile)
        tiles.insert(patternId, patternTile(f.holes));
    if (f.patternBelow && f.withTileBelow)
        tiles.insert(belowId, belowTile());
    if (!tiles.isEmpty())
        info.setAdditionalLayerInformation({ { "Patt", tiles } });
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
    QStringList reports;
    QStringList images;
    QString slint;
};

// The reader of the Patt block gives every tile full alpha. This model has the
// tile with its holes, as patternTile() makes it
class HolesModel : public QPsdGuiLayerTreeItemModel
{
public:
    void fromParser(const QPsdParser &parser) override
    {
        auto info = parser.layerAndMaskInformation();
        auto blocks = info.additionalLayerInformation();
        auto tiles = blocks.value("Patt").toHash();
        tiles.insert(patternId, patternTile(true));
        blocks.insert("Patt", tiles);
        info.setAdditionalLayerInformation(blocks);
        QPsdParser changed;
        changed.setFileHeader(parser.fileHeader());
        changed.setColorModeData(parser.colorModeData());
        changed.setImageResources(parser.imageResources());
        changed.setLayerAndMaskInformation(info);
        changed.setImageData(parser.imageData());
        QPsdGuiLayerTreeItemModel::fromParser(changed);
    }
};

Exported exportTo(const QString &psd, const QString &dir, const Fixture &fixture)
{
    Exported e;
    QPsdGuiLayerTreeItemModel plain;
    HolesModel withHoles;
    QPsdGuiLayerTreeItemModel &gui = fixture.holes ? withHoles : plain;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = fixture.target;
    auto *exporter = QPsdExporterPlugin::plugin("Slint");
    e.ok = QDir().mkpath(dir) && exporter->exportTo(&model, dir, config);
    for (const auto &attribute : exporter->unsupportedAttributes())
        e.reports.append(attribute.attribute);
    e.images = QDir(dir + u"/images"_s).entryList(QDir::Files, QDir::Name);
    QFile file(dir + u"/MainWindow.slint"_s);
    if (file.open(QIODevice::ReadOnly))
        e.slint = QString::fromUtf8(file.readAll());
    return e;
}

// Mean difference of the colour channels in the middle of the images, with the
// render moved by offset
double meanDifference(const QImage &truth, const QImage &render, const QPoint &offset)
{
    qint64 sum = 0;
    int count = 0;
    for (int y = 40; y < truth.height() - 40; ++y) {
        for (int x = 40; x < truth.width() - 40; ++x) {
            const QRgb t = truth.pixel(x, y);
            const QRgb r = render.pixel(x + offset.x(), y + offset.y());
            sum += qAbs(qRed(t) - qRed(r)) + qAbs(qGreen(t) - qGreen(r)) + qAbs(qBlue(t) - qBlue(r));
            count += 3;
        }
    }
    return double(sum) / count;
}

} // namespace

Q_DECLARE_METATYPE(Fixture)

void tst_PsdExporterSlintPatternFill::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_PsdExporterSlintPatternFill::zoo_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("exact"); // neither turned nor scaled
    for (const char *file : { "fill/pattern.psd", "fill/pattern_angle_0.psd" })
        QTest::newRow(file) << QString::fromLatin1(file) << true;
    for (const char *file : { "fill/pattern_angle_30.psd", "fill/pattern_angle_45_scale_50.psd",
                              "fill/pattern_angle_negative_scale_200.psd", "psb/pattern_fill.psb",
                              "shape/pattern_fill_angle.psd", "effect/pattern_overlay_angle.psd" })
        QTest::newRow(file) << QString::fromLatin1(file) << false;
}

void tst_PsdExporterSlintPatternFill::zoo()
{
    QFETCH(QString, file);
    QFETCH(bool, exact);
    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto s = SlintCapture::exportScore(psd, dir.path());
    QVERIFY2(s.exported, qPrintable(s.log));
    QCOMPARE(s.report, QStringList());

    // The background layer and the tile, as it is in the file
    const QStringList images = s.exportInfo.images;
    QCOMPARE(images.size(), 2);
    QCOMPARE(images.at(0), u"images/background.png"_s);
    QVERIFY2(images.at(1).startsWith("images/pattern_"_L1), qPrintable(images.at(1)));
    QCOMPARE(SlintCapture::unallowedImages(psd, images), QStringList());
    QPsdGuiLayerTreeItemModel gui;
    gui.load(psd);
    const auto *item = gui.layerItem(gui.index(0, 0));
    QVERIFY(item && item->type() == QPsdAbstractLayerItem::Shape);
    const QString id = item->patternFill() ? item->patternFill()->patternID()
                                           : static_cast<const QPsdShapeLayerItem *>(item)->vscgPatternId();
    const QImage tile = gui.patternImage(id);
    QVERIFY(!tile.isNull());
    QCOMPARE(QImage(dir.filePath(u"export/"_s + images.at(1))).convertToFormat(tile.format()), tile);

    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const QImage truth = SlintCapture::decodeImageData(psd);
    SlintCapture::renderScore(&s, truth, dir.path(), root);
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    const QImage render(dir.filePath(u"render.png"_s));
    const double here = meanDifference(truth, render, {});
    qInfo("%s: score %.2f, mean channel difference %.2f", qPrintable(file), s.score, here);
    QVERIFY2(s.score >= 99.5, qPrintable(QString::number(s.score)));
    if (exact)
        QCOMPARE(RenderDiff::maxChannelDiff(truth, render, false), 0);
    // The metric hardly sees a tiling that is a pixel off
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dy == 0)
                continue;
            const double moved = meanDifference(truth, render, { dx, dy });
            QVERIFY2(here < 0.85 * moved, qPrintable(u"moved by (%1, %2): %3"_s.arg(dx).arg(dy).arg(moved)));
        }
    }
}

void tst_PsdExporterSlintPatternFill::geometry_data()
{
    QTest::addColumn<Fixture>("fixture");
    QTest::newRow("fill") << Fixture {};
    QTest::newRow("fill, angle 30") << with<Fixture>([](auto &f) { f.angle = 30; });
    QTest::newRow("fill, angle 90") << with<Fixture>([](auto &f) { f.angle = 90; });
    QTest::newRow("fill, scale 200") << with<Fixture>([](auto &f) { f.scale = 200; });
    QTest::newRow("fill, phase") << with<Fixture>([](auto &f) { f.angle = 30; f.scale = 150; f.phase = { 5, -9 }; });
    QTest::newRow("fill, rounded") << with<Fixture>([](auto &f) { f.angle = -45; f.outline = Outline::Rounded; });
    QTest::newRow("fill, circle") << with<Fixture>([](auto &f) { f.outline = Outline::Circle; });
    QTest::newRow("fill, stroke") << with<Fixture>([](auto &f) { f.stroke = true; });
    QTest::newRow("fill, rounded, stroke") << with<Fixture>([](auto &f) { f.angle = 20; f.outline = Outline::Rounded; f.stroke = true; });
    QTest::newRow("fill, whole layer, opacity") << with<Fixture>([](auto &f) { f.angle = 30; f.outline = Outline::WholeLayer; f.layerOpacity = 128; });
    QTest::newRow("fill, colour overlay") << with<Fixture>([](auto &f) { f.colorOverlay = 50; });
    QTest::newRow("fill, half size") << with<Fixture>([](auto &f) { f.angle = 30; f.scale = 200; f.target = QSize(100, 100); });
    QTest::newRow("fill, stretched") << with<Fixture>([](auto &f) { f.target = QSize(300, 200); });
    QTest::newRow("fill, stretched, angle 30") << with<Fixture>([](auto &f) { f.angle = 30; f.target = QSize(300, 200); });
    QTest::newRow("overlay") << with<Fixture>([](auto &f) { f.angle = 30; f.overlay = true; });
    QTest::newRow("overlay, opacity") << with<Fixture>([](auto &f) { f.overlay = true; f.overlayOpacity = 50; });
    QTest::newRow("overlay, circle") << with<Fixture>([](auto &f) { f.angle = 30; f.overlay = true; f.outline = Outline::Circle; });
    QTest::newRow("overlay, stroke") << with<Fixture>([](auto &f) { f.overlay = true; f.stroke = true; });
    QTest::newRow("overlay, colour overlay") << with<Fixture>([](auto &f) { f.overlay = true; f.colorOverlay = 50; });
    // The fill shows through the holes of the tile
    QTest::newRow("overlay with holes") << with<Fixture>([](auto &f) { f.overlay = true; f.holes = true; });
    QTest::newRow("overlay with holes, pattern fill")
        << with<Fixture>([](auto &f) { f.overlay = true; f.holes = true; f.patternBelow = true; });
    QTest::newRow("overlay with holes, pattern fill, circle")
        << with<Fixture>([](auto &f) { f.overlay = true; f.holes = true; f.patternBelow = true; f.outline = Outline::Circle; });
    QTest::newRow("overlay, opacity, pattern fill")
        << with<Fixture>([](auto &f) { f.overlay = true; f.overlayOpacity = 50; f.patternBelow = true; });
    QTest::newRow("overlay, fill opacity") << with<Fixture>([](auto &f) { f.overlay = true; f.fillOpacity = 128; });
}

void tst_PsdExporterSlintPatternFill::geometry()
{
    QFETCH(Fixture, fixture);
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    QTemporaryDir dir;
    const QString psd = writeFixture(dir.path(), fixture);
    QVERIFY(!psd.isEmpty());
    const Exported e = exportTo(psd, dir.filePath(u"export"_s), fixture);
    QVERIFY(e.ok);
    QCOMPARE(e.reports, QStringList());
    QCOMPARE(e.images.size(), fixture.patternBelow ? 3 : 2); // the pixel layer and the tiles
    QVERIFY2(e.images.contains(tileFile), qPrintable(e.images.join(u' ')));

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
    const QRectF bounds = path.boundingRect();
    const QImage tile = patternTile(fixture.holes);
    const QImage below = belowTile();
    const double angle = qDegreesToRadians(fixture.angle);
    // The tile's colour at a point of the export
    const auto tileAt = [&](double x, double y) {
        x /= scaleX;
        y /= scaleY;
        const double u = (x * std::cos(angle) - y * std::sin(angle) - fixture.phase.x()) / fixture.scale * 100;
        const double v = (x * std::sin(angle) + y * std::cos(angle) - fixture.phase.y()) / fixture.scale * 100;
        const auto wrap = [](double value, int size) {
            return qBound(0, int(std::floor(value - std::floor(value / size) * size)), size - 1);
        };
        return tile.pixel(wrap(u, tile.width()), wrap(v, tile.height()));
    };
    const auto mix = [](QRgb under, QRgb over, double alpha) {
        const auto channel = [alpha](int a, int b) { return int(std::lround(a + (b - a) * alpha)); };
        return qRgb(channel(qRed(under), qRed(over)), channel(qGreen(under), qGreen(over)),
                    channel(qBlue(under), qBlue(over)));
    };
    int worst = 0;
    int compared = 0; // of the pattern
    QString where;
    for (int y = 0; y < render.height(); ++y) {
        for (int x = 0; x < render.width(); ++x) {
            const QRectF around(x - 1, y - 1, 3, 3);
            const bool inside = path.contains(around);
            if (!inside && fixture.outline != Outline::WholeLayer && path.intersects(around))
                continue; // the edge of the shape
            QRgb expected = PF::PixelLayerColor.rgb();
            if (!inside && fixture.outline != Outline::WholeLayer) {
                if (scaleX != scaleY)
                    continue; // the pixel layer's Image keeps its aspect ratio
            } else {
                const QRgb color = tileAt(x + 0.5, y + 0.5);
                bool edge = false; // between the blocks of the tile
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx)
                        edge = edge || tileAt(x + 0.5 + dx * 1.1, y + 0.5 + dy * 1.1) != color;
                }
                if (edge)
                    continue;
                QRgb top = color;
                if (fixture.stroke) {
                    // An overlay covers the stroke, a fill does not
                    QPainterPathStroker stroker;
                    stroker.setWidth(11);
                    if (!fixture.overlay && stroker.createStroke(path).intersects(around))
                        continue;
                }
                if (fixture.overlay) {
                    QRgb under = fixture.fillColor.rgb();
                    if (fixture.patternBelow) {
                        under = below.pixel(x % below.width(), y % below.height());
                        if (x % 10 == 0 || x % 10 == 9)
                            continue; // between its stripes
                    }
                    top = mix(under, top, fixture.overlayOpacity / 100.0 * qAlpha(color) / 255.0);
                }
                top = mix(top, qRgb(0, 255, 0), fixture.colorOverlay / 100.0);
                expected = mix(expected, top, fixture.layerOpacity / 255.0);
                ++compared;
            }
            const QRgb p = render.pixel(x, y);
            const int d = qMax(qAbs(qRed(p) - qRed(expected)), qMax(qAbs(qGreen(p) - qGreen(expected)), qAbs(qBlue(p) - qBlue(expected))));
            if (d > worst) {
                worst = d;
                where = u"(%1, %2): %3, expected %4"_s.arg(x).arg(y).arg(QColor(p).name(), QColor(expected).name());
            }
        }
    }
    qInfo("channel difference %d over %d pattern pixels, at %s", worst, compared, qPrintable(where));
    QVERIFY(compared > bounds.width() * bounds.height() / 5);
    QVERIFY2(worst <= 3, qPrintable(where + u'\n' + e.slint));
    if (fixture.stroke && !fixture.overlay) {
        // The border lies on the pattern
        QCOMPARE(QColor(render.pixel(100, int(bounds.top()) + 1)), QColor(Qt::red));
        QCOMPARE(QColor(render.pixel(100, int(bounds.bottom()) - 2)), QColor(Qt::red));
    }
}

// What an overlay whose tile has holes leaves visible of the fill is not hidden:
// it is drawn, and reported where it is not drawn as it is
void tst_PsdExporterSlintPatternFill::fillBelowHoles_data()
{
    QTest::addColumn<Fixture>("fixture");
    QTest::addColumn<QStringList>("reports");
    QTest::addColumn<QStringList>("tiles");
    const auto row = [](const char *name, bool holes, bool patternBelow, bool withTileBelow, quint8 fillOpacity,
                        const QStringList &reports, const QStringList &tiles) {
        Fixture f;
        f.overlay = true;
        f.holes = holes;
        f.patternBelow = patternBelow;
        f.withTileBelow = withTileBelow;
        f.fillOpacity = fillOpacity;
        QTest::newRow(name) << f << reports << tiles;
    };
    const QString fill = u"pattern fill"_s;
    const QString opacity = u"fill opacity"_s;
    row("pattern", true, true, true, 255, {}, { tileFile, belowFile });
    row("pattern, fill opacity", true, true, true, 128, { opacity }, { tileFile, belowFile });
    row("pattern not in the file", true, true, false, 255, { fill }, { tileFile });
    row("solid, fill opacity", true, false, true, 128, { opacity }, { tileFile });
    // Without holes nothing of the fill is missing
    row("no holes, pattern, fill opacity", false, true, true, 128, {}, { tileFile });
    row("no holes, pattern not in the file", false, true, false, 255, {}, { tileFile });
}

void tst_PsdExporterSlintPatternFill::fillBelowHoles()
{
    QFETCH(Fixture, fixture);
    QFETCH(QStringList, reports);
    QFETCH(QStringList, tiles);
    QTemporaryDir dir;
    const Exported e = exportTo(writeFixture(dir.path(), fixture), dir.filePath(u"export"_s), fixture);
    QVERIFY(e.ok);
    QCOMPARE(e.reports, reports);
    QCOMPARE(e.images.filter(u"pattern_"_s), tiles);
}

// Below an opaque colour overlay nothing of the pattern is missing
void tst_PsdExporterSlintPatternFill::hiddenOverlay()
{
    for (const bool overlay : { false, true }) {
        QTemporaryDir dir;
        Fixture fixture;
        fixture.overlay = overlay;
        fixture.colorOverlay = 100;
        const Exported e = exportTo(writeFixture(dir.path(), fixture), dir.filePath(u"export"_s), fixture);
        QVERIFY(e.ok);
        QCOMPARE(e.reports, QStringList());
        QCOMPARE(e.images.size(), 1); // the pixel layer
        QVERIFY2(e.slint.contains("background: #00ff00;"_L1), qPrintable(e.slint));
    }
}

void tst_PsdExporterSlintPatternFill::reported_data()
{
    QTest::addColumn<Fixture>("fixture");
    QTest::addColumn<QString>("report");
    const QString fill = u"pattern fill"_s;
    const QString overlay = u"pattern overlay effect"_s;
    QTest::newRow("fill of a path") << with<Fixture>([](auto &f) { f.outline = Outline::Triangle; }) << fill;
    QTest::newRow("fill, pattern not in the file") << with<Fixture>([](auto &f) { f.withTile = false; }) << fill;
    QTest::newRow("overlay on a path") << with<Fixture>([](auto &f) { f.overlay = true; f.outline = Outline::Triangle; }) << overlay;
    QTest::newRow("overlay, pattern not in the file") << with<Fixture>([](auto &f) { f.overlay = true; f.withTile = false; }) << overlay;
    QTest::newRow("overlay, Multiply") << with<Fixture>([](auto &f) { f.overlay = true; f.overlayMode = "Mltp"; }) << overlay;
}

// What stays undrawn: the element is kept without the pattern, and no tile is
// written
void tst_PsdExporterSlintPatternFill::reported()
{
    QFETCH(Fixture, fixture);
    QFETCH(QString, report);
    QTemporaryDir dir;
    const Exported e = exportTo(writeFixture(dir.path(), fixture), dir.filePath(u"export"_s), fixture);
    QVERIFY(e.ok);
    QCOMPARE(e.reports, QStringList { report });
    QCOMPARE(e.images.size(), 1); // the pixel layer
    QVERIFY2(!e.slint.contains("tiling"_L1), qPrintable(e.slint));
    QVERIFY2(e.slint.contains(fixture.outline == Outline::Triangle ? "Path {"_L1 : "Rectangle {"_L1), qPrintable(e.slint));
    if (fixture.overlay)
        QVERIFY2(e.slint.contains(fixture.fillColor.name()), qPrintable(e.slint));
}

QTEST_MAIN(tst_PsdExporterSlintPatternFill)
#include "tst_psdexporter_slint_pattern_fill.moc"
