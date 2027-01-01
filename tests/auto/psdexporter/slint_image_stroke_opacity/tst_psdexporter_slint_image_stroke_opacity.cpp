// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Stroked image layers in the Slint export: the layer opacity acts once on the
// image, its stroke, overlays and shadow as one group, the fill opacity fades
// the pixels only, and an inside stroke is drawn over the full-size image.
//
// The PsdWriter fixtures have a placeholder merged image. The expected colours
// are computed from Photoshop's definition of the two opacities.

#include "policyfixtures.h"
#include "slintcapture.h"

#include <QtCore/QTemporaryDir>
#include <QtCore/QThreadPool>
#include <QtTest/QtTest>

#include <vector>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;
namespace PD = PolicyFixtures::detail;

namespace {

const QColor ImageColor(200, 40, 40);
const QColor StrokeColor(20, 200, 40);
const QColor OverlayColor(40, 40, 240);
constexpr double OverlayOpacity = 0.4;
constexpr double ShadowOpacity = 0.5;
constexpr int StrokeSize = 10;
constexpr quint8 LayerOpacity = 128;
constexpr quint8 HalfFill = 102; // 40%

enum Overlay { NoOverlay, ColorOverlay, GradientOverlay };

struct Row {
    const char *name;
    QByteArray position; // "OutF", "InsF" or "CtrF"
    quint8 opacity = LayerOpacity;
    quint8 fill = 255;
    Overlay overlay = NoOverlay;
    bool shadow = false;
    bool interiorAsGroup = false;
};

QList<Row> rows()
{
    QList<Row> ret;
    const struct { const char *name; QByteArray key; } positions[] = {
        { "outside", "OutF" }, { "inside", "InsF" }, { "center", "CtrF" }
    };
    static QList<QByteArray> names; // Row::name points into these
    names.clear();
    names.reserve(64);
    for (const auto &p : positions) {
        const auto add = [&](const char *variant, Row row) {
            names.append(QByteArray(p.name) + ", " + variant);
            row.name = names.constLast().constData();
            row.position = p.key;
            ret.append(row);
        };
        Row row;
        add("plain", row);
        row.fill = HalfFill;
        add("fill", row);
        row = {};
        row.overlay = ColorOverlay;
        add("overlay", row);
        row.fill = HalfFill;
        add("overlay and fill", row);
        row.interiorAsGroup = true;
        add("overlay, interior as group", row);
        row = {};
        row.shadow = true;
        add("shadow", row);
        row.overlay = ColorOverlay;
        add("shadow and overlay", row);
        row = {};
        row.overlay = GradientOverlay;
        add("gradient overlay", row);
    }
    return ret;
}

QVariant stroke(const QByteArray &position)
{
    auto descriptor = PD::stroke(StrokeColor, StrokeSize).value<QPsdDescriptor>();
    auto data = descriptor.data();
    data.insert("Styl", PD::enumValue("FStl", position));
    descriptor.setData(data);
    return PD::var(descriptor);
}

QVariant colorOverlay()
{
    return PD::var(PD::descriptor("SoFi", {
        { "enab", true },
        { "Md  ", PD::enumValue("BlnM", "Nrml") },
        { "Opct", PD::unitFloat("#Prc", OverlayOpacity * 100) },
        { "Clr ", PD::rgb(OverlayColor) },
    }));
}

// Opaque, black at the bottom to white at the top, linear (smoothness 0)
QVariant gradientOverlay()
{
    const auto data = PD::gradientFill(PF::GradientKind::Angle).value<QPsdDescriptor>().data();
    auto grad = data.value("Grad").value<QPsdDescriptor>();
    auto stops = grad.data();
    stops.insert("Intr", 0.0);
    grad.setData(stops);
    return PD::var(PD::descriptor("GrFl", {
        { "enab", true },
        { "Md  ", PD::enumValue("BlnM", "Nrml") },
        { "Opct", PD::unitFloat("#Prc", 100.0) },
        { "Grad", PD::var(grad) },
        { "Angl", data.value("Angl") },
        { "Type", PD::enumValue("GrdT", "Lnr ") },
        { "Algn", true },
        { "Scl ", data.value("Scl ") },
        { "Ofst", data.value("Ofst") },
    }));
}

// Black, Normal, 20 px straight down, without blur
QVariant dropShadow()
{
    return PD::var(PD::descriptor("DrSh", {
        { "enab", true },
        { "Md  ", PD::enumValue("BlnM", "Nrml") },
        { "Clr ", PD::rgb(Qt::black) },
        { "Opct", PD::unitFloat("#Prc", ShadowOpacity * 100) },
        { "uglg", false },
        { "lagl", PD::unitFloat("#Ang", 90.0) },
        { "Dstn", PD::unitFloat("#Pxl", 20.0) },
        { "Ckmt", PD::unitFloat("#Pxl", 0.0) },
        { "blur", PD::unitFloat("#Pxl", 0.0) },
        { "Nose", PD::unitFloat("#Prc", 0.0) },
        { "layerConceals", true },
    }));
}

struct Exported {
    QString dir;
    QString slint;
    QStringList reports;
};

bool exportRow(const Row &row, const QString &dir, Exported *out)
{
    PD::Items fx { { "FrFX", stroke(row.position) } };
    if (row.overlay == ColorOverlay)
        fx.append({ "SoFi", colorOverlay() });
    if (row.overlay == GradientOverlay)
        fx.append({ "GrFl", gradientOverlay() });
    if (row.shadow)
        fx.append({ "DrSh", dropShadow() });
    QHash<QByteArray, QVariant> ali { { "lyid", PD::layerId(PF::FeatureLayerId) }, { "lfx2", PD::effects(fx) } };
    if (row.fill < 255)
        ali.insert("iOpa", QVariant::fromValue(row.fill));
    if (row.interiorAsGroup)
        ali.insert("infx", QVariant::fromValue(quint8(1)));
    const auto layer = PD::makeLayer("Subject", PF::FeatureRect, ImageColor, ali, QPsdBlend::Normal, row.opacity);
    const QString psd = PD::write(dir, u"fixture.psd"_s, { PD::pixelLayer(), layer }, PD::mergedImage(), nullptr);
    out->dir = dir + u"/export"_s;
    const auto result = SlintCapture::exportSlint(psd, out->dir);
    QFile file(out->dir + u"/MainWindow.slint"_s);
    if (!result.ok || !file.open(QIODevice::ReadOnly))
        return false;
    out->slint = QString::fromUtf8(file.readAll());
    for (const auto &u : result.report)
        out->reports.append(u.layerName + u": "_s + u.attribute);
    return true;
}

// source over below at alpha
QColor mix(const QColor &below, const QColor &source, double alpha)
{
    const auto channel = [alpha](int b, int s) { return qRound(b + (s - b) * alpha); };
    return QColor(channel(below.red(), source.red()), channel(below.green(), source.green()),
                  channel(below.blue(), source.blue()));
}

} // namespace

class tst_PsdExporterSlintImageStrokeOpacity : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void elements_data();
    void elements();
    void render();
};

void tst_PsdExporterSlintImageStrokeOpacity::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_PsdExporterSlintImageStrokeOpacity::elements_data()
{
    QTest::addColumn<int>("index");
    const auto list = rows();
    for (int i = 0; i < list.size(); ++i)
        QTest::newRow(list.at(i).name) << i;
}

// The layer opacity is written once, and the Image keeps the layer's size
void tst_PsdExporterSlintImageStrokeOpacity::elements()
{
    QFETCH(int, index);
    const Row row = rows().at(index);
    QTemporaryDir dir;
    Exported e;
    QVERIFY(exportRow(row, dir.path(), &e));
    QCOMPARE(e.reports, QStringList());

    static const QRegularExpression opacity(u"(?<![\\w-])opacity: ([^;]+);"_s);
    QList<double> written;
    for (auto it = opacity.globalMatch(e.slint); it.hasNext();)
        written.append(it.next().captured(1).toDouble());
    const double layer = row.opacity / 255.0;
    const auto isLayer = [layer](double v) { return qAbs(v - layer) < 0.001; };
    QVERIFY2(std::count_if(written.cbegin(), written.cend(), isLayer) == 1, qPrintable(e.slint));

    // An inside stroke leaves the Image at the layer's size
    QVERIFY2(!e.slint.contains(u"width: %1px"_s.arg(PF::FeatureRect.width() - 2 * StrokeSize)), qPrintable(e.slint));
}

// All rows in one function: they are exported one by one and rendered in parallel
void tst_PsdExporterSlintImageStrokeOpacity::render()
{
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));

    const QList<Row> list = rows();
    QTemporaryDir tmp;
    std::vector<Exported> exported(list.size());
    for (qsizetype i = 0; i < list.size(); ++i)
        QVERIFY(exportRow(list.at(i), tmp.filePath(QString::number(i)), &exported[i]));
    const QSize size(PF::CanvasWidth, PF::CanvasHeight);
    std::vector<SlintCapture::Render> renders(list.size());
    QThreadPool pool;
    pool.setMaxThreadCount(4);
    for (qsizetype i = 0; i < list.size(); ++i) {
        pool.start([&, i] {
            renders[i] = SlintCapture::render(exported[i].dir, exported[i].dir + u"/render.png"_s, root, size);
        });
    }
    pool.waitForDone();

    QStringList failures;
    for (qsizetype i = 0; i < list.size(); ++i) {
        const Row &row = list.at(i);
        const QImage image(exported[i].dir + u"/render.png"_s);
        if (!renders[i].ok || image.isNull()) {
            failures.append(QLatin1StringView(row.name) + u": not rendered\n"_s + renders[i].log.right(500));
            continue;
        }
        const double opacity = row.opacity / 255.0;
        const double fill = row.fill / 255.0;
        const QColor below = PF::PixelLayerColor;
        // The colour of the layer's content at row y, over the background
        const auto content = [&](int y) {
            // Fill fades the pixels, or the whole when the interior is a group
            QColor c = row.interiorAsGroup ? ImageColor : mix(below, ImageColor, fill);
            if (row.overlay == ColorOverlay)
                c = mix(c, OverlayColor, OverlayOpacity);
            if (row.overlay == GradientOverlay) {
                // Over the whole layer, 50 to 150: a shrunk image ends it at 60
                const int grey = qRound(255 * (150 - (y + 0.5)) / 100);
                c = QColor(grey, grey, grey);
            }
            return mix(below, c, opacity * (row.interiorAsGroup ? fill : 1.0));
        };
        // x of a pixel inside the stroke, and the first content row below it
        const int strokeX = row.position == "OutF" ? 45 : row.position == "InsF" ? 55 : 47;
        const int inner = row.position == "InsF" ? 60 : row.position == "CtrF" ? 55 : 50;
        const auto check = [&](const char *what, const QPoint &p, const QColor &expected) {
            const QColor got = image.pixelColor(p);
            const int diff = qMax(qAbs(got.red() - expected.red()),
                                  qMax(qAbs(got.green() - expected.green()), qAbs(got.blue() - expected.blue())));
            if (diff > 3) {
                failures.append(u"%1: %2 at %3,%4 is %5, expected %6"_s.arg(QLatin1StringView(row.name),
                                QLatin1StringView(what)).arg(p.x()).arg(p.y()).arg(got.name(), expected.name()));
            }
        };
        check("stroke", QPoint(strokeX, 100), mix(below, StrokeColor, opacity));
        check("image", QPoint(100, 100), content(100));
        check("image next to the stroke", QPoint(100, inner + 1), content(inner + 1));
        check("background", QPoint(20, 100), below);
        // 20 px below the layer, past every stroke
        check("below the layer", QPoint(100, 163),
              row.shadow ? mix(below, Qt::black, ShadowOpacity * opacity) : below);
    }
    QVERIFY2(failures.isEmpty(), qPrintable(failures.join(u'\n')));
}

QTEST_MAIN(tst_PsdExporterSlintImageStrokeOpacity)
#include "tst_psdexporter_slint_image_stroke_opacity.moc"
