// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "fluttercapture.h"
#include "policyassert.h"
#include "policyfixtures.h"

#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtMath>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <cmath>
#include <tuple>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;
using namespace PF::detail;

// Flutter draws Bevel and Emboss (ebbl) of raster and shape layers at run time
// with PsdBevel (psd_bevel.dart and shaders/psd_bevel.frag) around the layer
// element (QPsdExporterFlutterPlugin::outputBevel()). This suite checks
//   - on the eight Photoshop-authored psd-zoo files bevel/*.psd: the emitted
//     parameters against the descriptor and the global light qtpsd decodes,
//     what is reported, that the assets are the layers' own pixels, and every
//     pixel of a capture against Photoshop's merged Image Data;
//   - on files written with QPsdWriter (no ground truth, never compared with
//     a Photoshop rendering): which styles, techniques, parameters and layer
//     kinds are drawn or reported, and in a capture that the bevel composes
//     with the drop shadow, the stroke, a blend mode and the colour overlay.
//
// What the psd-zoo files store differs from their names: emboss, chisel_hard,
// chisel_soft and texture are all an Inner Bevel, Smooth, 5 px; emboss_style
// is an Emboss of 8 px, pillow a Pillow Emboss of 5 px, outer an Outer Bevel
// and stroke_emboss a Stroke Emboss.

// The metric of tst_psdexporter_similarity
static double compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return 0.0;

    QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    QImage b = img2.convertToFormat(QImage::Format_ARGB32);
    if (a.isNull() || b.isNull())
        return 0.0;

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        const int rr = (r * alpha + 255 * (255 - alpha)) / 255;
        const int gg = (g * alpha + 255 * (255 - alpha)) / 255;
        const int bb = (b * alpha + 255 * (255 - alpha)) / 255;
        return {rr, gg, bb};
    };

    auto rgbToHsv = [](int r, int g, int b) -> std::tuple<double, double, double> {
        const double rf = r / 255.0;
        const double gf = g / 255.0;
        const double bf = b / 255.0;
        const double cmax = qMax(qMax(rf, gf), bf);
        const double cmin = qMin(qMin(rf, gf), bf);
        const double diff = cmax - cmin;
        double h = 0.0;
        if (diff > 0.0) {
            if (cmax == rf)
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            else if (cmax == gf)
                h = 60.0 * ((bf - rf) / diff + 2.0);
            else
                h = 60.0 * ((rf - gf) / diff + 4.0);
        }
        if (h < 0.0)
            h += 360.0;
        const double s = cmax > 0.0 ? (diff / cmax) : 0.0;
        return {h, s, cmax};
    };

    auto pixelDist = [&](QRgb p1, QRgb p2) -> double {
        const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
        const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
        const auto [h1, s1, v1] = rgbToHsv(cr1, cg1, cb1);
        const auto [h2, s2, v2] = rgbToHsv(cr2, cg2, cb2);
        double hDiff = qAbs(h1 - h2);
        if (hDiff > 180.0)
            hDiff = 360.0 - hDiff;
        hDiff /= 180.0;
        const double sDiff = qAbs(s1 - s2);
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;
    auto ramp = [](double d) -> double {
        return qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0);
    };

    const int w = a.width();
    const int h = a.height();
    QList<const QRgb *> linesA(h), linesB(h);
    for (int y = 0; y < h; ++y) {
        linesA[y] = reinterpret_cast<const QRgb *>(a.scanLine(y));
        linesB[y] = reinterpret_cast<const QRgb *>(b.scanLine(y));
    }

    double totalDiff = 0.0;
    qint64 pixelsWithContent = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const QRgb p1 = linesA[y][x];
            const QRgb p2 = linesB[y][x];
            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 && cr2 >= 250 && cg2 >= 250 && cb2 >= 250)
                continue;
            ++pixelsWithContent;
            double d = pixelDist(p1, p2);
            if (d > rampStart) {
                for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                    const int ny = y + dy;
                    if (ny < 0 || ny >= h)
                        continue;
                    for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                        const int nx = x + dx;
                        if (nx < 0 || nx >= w || (dx == 0 && dy == 0))
                            continue;
                        d = qMin(d, pixelDist(p1, linesB[ny][nx]));
                        d = qMin(d, pixelDist(linesA[ny][nx], p2));
                    }
                }
            }
            totalDiff += ramp(d);
        }
    }
    if (pixelsWithContent == 0)
        return 100.0;
    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

namespace {

struct ZooFile
{
    const char *name;
    const char *layer;
    const char *style;
    double size;
    double radius;       // 0: not drawn
    const char *report;  // empty: nothing of the bevel is reported
    int tolerance;       // largest difference of a colour channel to Photoshop
};

const char Whole[] = "bevel and emboss effect";

// The tolerances are those of the QtQuick suite, which draws the same model
// (measured in both: 2, 2, 2, 2, 4, 7, 0, 0)
const ZooFile zooFiles[] = {
    { "emboss", "Bevel Layer", "InrB", 5, 5, "", 4 },
    { "chisel_hard", "ChiselHard", "InrB", 5, 5, "", 4 },
    { "chisel_soft", "ChiselSoft", "InrB", 5, 5, "", 4 },
    { "texture", "BevelTexture", "InrB", 5, 5, "", 4 },
    { "emboss_style", "Emboss", "Embs", 8, 4, "bevel and emboss effect emboss outer half", 6 },
    { "pillow", "Pillow", "PlEb", 5, 3, "bevel and emboss effect pillow emboss outer half", 9 },
    { "outer", "OuterBevel", "OtrB", 5, 0, Whole, 2 },
    { "stroke_emboss", "StrokeEmboss", "strokeEmboss", 5, 0, Whole, 2 },
};

struct Bevel
{
    QString layerName;
    QHash<QByteArray, QVariant> data;
    qreal angle = 0;    // of the document's global light
    qreal altitude = 0;

    double unit(const char *key) const { return data.value(key).value<QPsdUnitFloat>().value(); }
    QByteArray enumeration(const char *key) const { return data.value(key).value<QPsdEnum>().value(); }
    QString color(const char *key) const
    {
        const auto c = data.value(key).value<QPsdDescriptor>().data();
        return u"Color.fromARGB(255, %1, %2, %3)"_s.arg(qRound(c.value("Rd  ").toDouble()))
            .arg(qRound(c.value("Grn ").toDouble())).arg(qRound(c.value("Bl  ").toDouble()));
    }
};

// The layers with an enabled ebbl descriptor, and the pixels of every layer
void walk(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent, QList<Bevel> *bevels, QList<QImage> *images)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *item = model.layerItem(index)) {
            if (!item->image().isNull())
                images->append(item->image().convertToFormat(QImage::Format_ARGB32));
            const auto fx = item->record().additionalLayerInformation().value("lfx2").value<QPsdDescriptor>().data();
            const auto ebbl = fx.value("ebbl").value<QPsdDescriptor>().data();
            if (fx.value("masterFXSwitch").toBool() && ebbl.value("enab").toBool())
                bevels->append({ item->name(), ebbl, model.globalLightAngle(), model.globalLightAltitude() });
        }
        walk(model, index, bevels, images);
    }
}

QString readDart(const QString &path)
{
    QFile file(path);
    // The exporter writes with QIODevice::Text: CRLF on Windows
    return file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll()) : QString();
}

// The arguments of every PsdBevel(...) in the generated code, without its child
QStringList bevelWidgets(const QString &dart)
{
    static const QRegularExpression re(u"\\bPsdBevel\\(\\s*(.*?)\\bchild:"_s, QRegularExpression::DotMatchesEverythingOption);
    QStringList ret;
    for (auto it = re.globalMatch(dart); it.hasNext();)
        ret.append(it.next().captured(1));
    return ret;
}

QString argument(const QString &widget, const QString &name)
{
    const QRegularExpression re(u"\\b%1: ([^\\n]+),\\n"_s.arg(name));
    return re.match(widget).captured(1);
}

// What is reported of the bevel, sorted
QStringList bevelReports(const PA::ExportResult &r)
{
    QStringList ret;
    for (const auto &u : r.unsupported) {
        if (u.second.startsWith(QLatin1StringView(Whole)))
            ret.append(u.first + u": "_s + u.second);
    }
    ret.sort();
    return ret;
}

// The mode ids of psd_blend.frag; -1: Normal
int blendIndex(const QByteArray &mode)
{
    static const QList<QByteArray> modes = {
        "Mltp", "Scrn", "Ovrl", "Drkn", "Lghn", "CDdg", "CBrn", "HrdL", "SftL", "Dfrn", "Xclu",
        "linearBurn", "linearDodge", "vividLight", "linearLight", "pinLight", "hardMix",
        "blendSubtraction", "blendDivide", "darkerColor", "lighterColor",
        "H   ", "Strt", "Clr ", "Lmns",
    };
    return int(modes.indexOf(mode));
}

// ---- files written with QPsdWriter -----------------------------------------

struct BevelOptions
{
    QByteArray style = "InrB";
    QByteArray technique = "SfBL";
    QByteArray direction = "In  ";
    double size = 5;
    double depth = 100;
    double soften = 0;
    bool useGlobalLight = true;
    double angle = 120;
    double altitude = 30;
    QByteArray highlightMode = "Scrn";
    QByteArray shadowMode = "Mltp";
    bool linearGloss = true;
    bool contour = false;
    bool texture = false;
    bool enabled = true;
    bool masterSwitch = true;
};

enum LayerKind { PixelKind, ShapeKind, TextKind };

QVariant glossCurve(bool linear)
{
    QVariantList points = { var(descriptor("CrPt", { { "Hrzn", 0.0 }, { "Vrtc", 0.0 } })) };
    if (!linear)
        points.append(var(descriptor("CrPt", { { "Hrzn", 128.0 }, { "Vrtc", 255.0 } })));
    points.append(var(descriptor("CrPt", { { "Hrzn", 255.0 }, { "Vrtc", linear ? 255.0 : 0.0 } })));
    return var(descriptor("ShpC", { { "Nm  ", linear ? u"Linear"_s : u"Cone"_s }, { "Crv ", points } }));
}

QVariant bevelEffects(const BevelOptions &o, const Items &more = {})
{
    const QVariant ebbl = var(descriptor("ebbl", {
        { "enab", o.enabled }, { "present", true }, { "showInDialog", true },
        { "hglM", enumValue("BlnM", o.highlightMode) }, { "hglC", rgb(QColor(255, 240, 200)) },
        { "hglO", unitFloat("#Prc", 60.0) },
        { "sdwM", enumValue("BlnM", o.shadowMode) }, { "sdwC", rgb(QColor(20, 30, 40)) },
        { "sdwO", unitFloat("#Prc", 40.0) },
        { "bvlT", enumValue("bvlT", o.technique) }, { "bvlS", enumValue("BESl", o.style) },
        { "uglg", o.useGlobalLight }, { "lagl", unitFloat("#Ang", o.angle) },
        { "Lald", unitFloat("#Ang", o.altitude) },
        { "srgR", unitFloat("#Prc", o.depth) }, { "blur", unitFloat("#Pxl", o.size) },
        { "bvlD", enumValue("BESs", o.direction) },
        { "TrnS", glossCurve(o.linearGloss) }, { "antialiasGloss", false },
        { "Sftn", unitFloat("#Pxl", o.soften) },
        { "useShape", o.contour }, { "useTexture", o.texture },
    }));
    Items items = { { "Scl ", unitFloat("#Prc", 100.0) }, { "masterFXSwitch", o.masterSwitch }, { "ebbl", ebbl } };
    items += more;
    return var(descriptor("null", items));
}

const char LayerName[] = "Bevelled";
const QColor LayerColor(200, 120, 40);

using Info = QHash<QByteArray, QVariant>;

Layer featureLayer(LayerKind kind, const QVariant &effects, const Info &extra = {},
                   QPsdBlend::Mode mode = QPsdBlend::Normal)
{
    Info info { { "lyid", layerId(PF::FeatureLayerId) }, { "lfx2", effects } };
    QRect rect = PF::FeatureRect;
    if (kind == ShapeKind) {
        info.insert("SoCo", var(descriptor("null", { { "Clr ", rgb(LayerColor) } })));
        info.insert("vmsk", rectangleVectorMask(PF::FeatureRect));
    } else if (kind == TextKind) {
        const QPointF origin(40, 100);
        const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
        rect = bounds.translated(origin).toAlignedRect();
        info.insert("TySh", typeTool(u"Bevel"_s, origin, bounds));
    }
    info.insert(extra);
    return makeLayer(LayerName, rect, kind == PixelKind ? LayerColor : QColor(), info, mode);
}

QVariant dropShadow()
{
    return var(descriptor("DrSh", {
        { "enab", true }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Nrml") }, { "Clr ", rgb(Qt::black) },
        { "Opct", unitFloat("#Prc", 100.0) }, { "uglg", false }, { "lagl", unitFloat("#Ang", 180.0) },
        { "Dstn", unitFloat("#Pxl", 20.0) }, { "Ckmt", unitFloat("#Pxl", 0.0) },
        { "blur", unitFloat("#Pxl", 0.0) }, { "Nose", unitFloat("#Prc", 0.0) },
        { "AntA", false }, { "TrnS", glossCurve(true) }, { "layerConceals", true },
    }));
}

QVariant colorOverlay(const QColor &color)
{
    return var(descriptor("SoFi", {
        { "enab", true }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Nrml") }, { "Clr ", rgb(color) }, { "Opct", unitFloat("#Prc", 100.0) },
    }));
}

} // namespace

Q_DECLARE_METATYPE(BevelOptions)

class tst_FlutterBevel : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void photoshopFiles_data();
    void photoshopFiles();
    void reports_data();
    void reports();
    void layerKinds_data();
    void layerKinds();
    void component();
    void pixels_data();
    void pixels();
    void composed_data();
    void composed();
    void profile_data();
    void profile();

private:
    QString writeFixture(const QString &name, const Layer &feature);
    void prepareCaptures();
    void capture(const QString &key, QImage *image);

    QTemporaryDir m_out;
    FlutterCapture::Batch m_batch;
};

void tst_FlutterBevel::initTestCase()
{
    QVERIFY(m_out.isValid());
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
}

QString tst_FlutterBevel::writeFixture(const QString &name, const Layer &feature)
{
    QString error;
    const QString path = write(m_out.path(), name + u".psd"_s, { pixelLayer(), feature }, mergedImage(), &error);
    if (path.isEmpty())
        qWarning().noquote() << error;
    return path;
}

void tst_FlutterBevel::photoshopFiles_data()
{
    QTest::addColumn<int>("row");
    for (int i = 0; i < int(std::size(zooFiles)); ++i)
        QTest::newRow(zooFiles[i].name) << i;
}

void tst_FlutterBevel::photoshopFiles()
{
    QFETCH(int, row);
    const ZooFile &file = zooFiles[row];
    const QString psd = QStringLiteral(PSD_ZOO_DIR "/bevel/") + QLatin1StringView(file.name) + u".psd"_s;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");

    // What Photoshop stored
    QPsdGuiLayerTreeItemModel gui;
    gui.load(psd);
    QList<Bevel> bevels;
    QList<QImage> layerImages;
    walk(gui, {}, &bevels, &layerImages);
    QCOMPARE(bevels.size(), 1);
    const Bevel &b = bevels.first();
    QCOMPARE(b.layerName, QString::fromLatin1(file.layer));
    QCOMPARE(b.enumeration("bvlS"), QByteArray(file.style));
    QCOMPARE(b.enumeration("bvlT"), "SfBL"_ba);
    QCOMPARE(b.enumeration("bvlD"), "In  "_ba);
    QCOMPARE(b.unit("blur"), file.size);
    QVERIFY(b.data.value("uglg").toBool());

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Flutter, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    QStringList expected;
    if (*file.report)
        expected.append(b.layerName + u": "_s + QLatin1StringView(file.report));
    QCOMPARE(bevelReports(r), expected);

    const bool drawn = file.radius > 0;
    QCOMPARE(QFileInfo::exists(r.dir + "/psd_bevel.dart"_L1), drawn);
    QCOMPARE(QFileInfo::exists(r.dir + "/shaders/psd_bevel.frag"_L1), drawn);
    const QString code = readDart(r.dir + "/main_window.dart"_L1);
    QCOMPARE(code.contains("import './psd_bevel.dart';"_L1), drawn);
    const QStringList widgets = bevelWidgets(code);
    QCOMPARE(widgets.size(), drawn ? 1 : 0);
    if (drawn) {
        const QString w = widgets.first();
        QCOMPARE(argument(w, u"radius"_s).toDouble(), file.radius);
        QCOMPARE(argument(w, u"depth"_s).toDouble(), b.unit("srgR") / 100);
        QCOMPARE(argument(w, u"angle"_s).toDouble(), b.angle);
        QCOMPARE(argument(w, u"altitude"_s).toDouble(), b.altitude);
        QCOMPARE(argument(w, u"highlightColor"_s), b.color("hglC"));
        QCOMPARE(argument(w, u"shadowColor"_s), b.color("sdwC"));
        QCOMPARE(argument(w, u"highlightOpacity"_s).toDouble(), b.unit("hglO") / 100);
        QCOMPARE(argument(w, u"shadowOpacity"_s).toDouble(), b.unit("sdwO") / 100);
        QCOMPARE(argument(w, u"highlightMode"_s).toInt(), blendIndex(b.enumeration("hglM")));
        QCOMPARE(argument(w, u"shadowMode"_s).toInt(), blendIndex(b.enumeration("sdwM")));
    }

    // Nothing is baked: every asset is the own pixels of a layer
    QCOMPARE(r.images.size(), layerImages.size());
    for (const QString &name : r.images) {
        const QImage saved = QImage(r.dir + u'/' + name).convertToFormat(QImage::Format_ARGB32);
        QVERIFY2(layerImages.contains(saved), qPrintable(name));
    }
}

void tst_FlutterBevel::reports_data()
{
    QTest::addColumn<BevelOptions>("options");
    QTest::addColumn<double>("radius"); // 0: not drawn
    QTest::addColumn<double>("depth");
    QTest::addColumn<QStringList>("attributes");

    const QString whole = QString::fromLatin1(Whole);
    const auto row = [](const char *name, const BevelOptions &o, double radius, double depth, const QStringList &attributes) {
        QTest::newRow(name) << o << radius << depth << attributes;
    };
    BevelOptions o;
    row("inner bevel", o, 5, 1, {});
    o = {}; o.direction = "Out ";
    row("direction down", o, 5, -1, {});
    o = {}; o.depth = 250; o.size = 8;
    row("depth 250", o, 8, 2.5, {});
    o = {}; o.useGlobalLight = false; o.angle = 45; o.altitude = 60;
    row("own light", o, 5, 1, {});
    o = {}; o.highlightMode = "linearDodge"; o.shadowMode = "linearBurn";
    row("other blend modes", o, 5, 1, {});
    o = {}; o.style = "Embs"; o.size = 9;
    row("emboss", o, 5, 1, { whole + u" emboss outer half"_s });
    o = {}; o.style = "PlEb"; o.size = 6;
    row("pillow emboss", o, 3, 1, { whole + u" pillow emboss outer half"_s });
    o = {}; o.style = "OtrB";
    row("outer bevel", o, 0, 0, { whole });
    o = {}; o.style = "strokeEmboss";
    row("stroke emboss", o, 0, 0, { whole });
    o = {}; o.technique = "PrBL";
    row("chisel hard", o, 0, 0, { whole });
    o = {}; o.technique = "Slmt";
    row("chisel soft", o, 0, 0, { whole });
    o = {}; o.size = 0;
    row("size 0", o, 0, 0, { whole });
    o = {}; o.soften = 3;
    row("soften", o, 5, 1, { whole + u" soften"_s });
    o = {}; o.linearGloss = false;
    row("gloss contour", o, 5, 1, { whole + u" gloss contour"_s });
    o = {}; o.contour = true;
    row("contour", o, 5, 1, { whole + u" contour"_s });
    o = {}; o.texture = true;
    row("texture", o, 5, 1, { whole + u" texture"_s });
    o = {}; o.highlightMode = "Dslv";
    row("highlight dissolve", o, 5, 1, { whole + u" highlight blend mode Dissolve"_s });
    o = {}; o.shadowMode = "Dslv";
    row("shadow dissolve", o, 5, 1, { whole + u" shadow blend mode Dissolve"_s });
    o = {}; o.enabled = false;
    row("disabled", o, 0, 0, {});
    o = {}; o.masterSwitch = false;
    row("effects switched off", o, 0, 0, {});
}

void tst_FlutterBevel::reports()
{
    QFETCH(BevelOptions, options);
    QFETCH(double, radius);
    QFETCH(double, depth);
    QFETCH(QStringList, attributes);

    const QString psd = writeFixture(u"reports"_s, featureLayer(PixelKind, bevelEffects(options)));
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Flutter, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    for (QString &a : attributes)
        a.prepend(QLatin1StringView(LayerName) + u": "_s);
    QCOMPARE(bevelReports(r), attributes);
    QCOMPARE(r.images.size(), 2); // the two layer rasters and nothing else

    const QStringList widgets = bevelWidgets(readDart(r.dir + "/main_window.dart"_L1));
    QCOMPARE(widgets.size(), radius > 0 ? 1 : 0);
    if (widgets.isEmpty())
        return;
    const QString w = widgets.first();
    QCOMPARE(argument(w, u"radius"_s).toDouble(), radius);
    QCOMPARE(argument(w, u"depth"_s).toDouble(), depth);
    // The fixtures store no global light: Photoshop's default, 120 and 30
    QCOMPARE(argument(w, u"angle"_s).toDouble(), options.useGlobalLight ? 120.0 : options.angle);
    QCOMPARE(argument(w, u"altitude"_s).toDouble(), options.useGlobalLight ? 30.0 : options.altitude);
    QCOMPARE(argument(w, u"highlightColor"_s), u"Color.fromARGB(255, 255, 240, 200)"_s);
    QCOMPARE(argument(w, u"shadowColor"_s), u"Color.fromARGB(255, 20, 30, 40)"_s);
    QCOMPARE(argument(w, u"highlightOpacity"_s).toDouble(), 0.6);
    QCOMPARE(argument(w, u"shadowOpacity"_s).toDouble(), 0.4);
    QCOMPARE(argument(w, u"highlightMode"_s).toInt(), blendIndex(options.highlightMode));
    QCOMPARE(argument(w, u"shadowMode"_s).toInt(), blendIndex(options.shadowMode));
}

void tst_FlutterBevel::layerKinds_data()
{
    QTest::addColumn<int>("kind");
    QTest::addColumn<Info>("extra");
    QTest::addColumn<bool>("drawn");
    const Info unshaped { { "tsly", QVariant::fromValue(quint8(0)) } };
    QTest::newRow("shape") << int(ShapeKind) << Info() << true;
    QTest::newRow("text") << int(TextKind) << Info() << false;
    // The effect is not shaped by the layer's alpha
    QTest::newRow("transparency does not shape it") << int(PixelKind) << unshaped << false;
}

// Drawn or reported as a whole, and the layer keeps its element
void tst_FlutterBevel::layerKinds()
{
    QFETCH(int, kind);
    QFETCH(Info, extra);
    QFETCH(bool, drawn);
    const QString psd = writeFixture(u"kind"_s, featureLayer(LayerKind(kind), bevelEffects({}), extra));
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Flutter, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(bevelWidgets(readDart(r.dir + "/main_window.dart"_L1)).size(), drawn ? 1 : 0);
    QCOMPARE(bevelReports(r), drawn ? QStringList()
                                    : QStringList { QLatin1StringView(LayerName) + u": "_s + QLatin1StringView(Whole) });
    QCOMPARE(r.images.size(), kind == PixelKind ? 2 : 1);
    QVERIFY(r.code.contains(kind == TextKind ? "Text"_L1 : kind == ShapeKind ? "Container("_L1 : "Image.asset("_L1));
}

// A layer exported as a component is a file of its own, with the bevel in it
void tst_FlutterBevel::component()
{
    const QString psd = QStringLiteral(PSD_ZOO_DIR "/bevel/emboss.psd");
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    bool found = false;
    for (int row = 0; row < model.rowCount({}); ++row) {
        const QModelIndex index = model.index(row, 0, {});
        if (model.layerItem(index)->name() != "Bevel Layer"_L1)
            continue;
        QPsdExporterTreeItemModel::ExportHint hint;
        hint.type = QPsdExporterTreeItemModel::ExportHint::Component;
        hint.componentName = u"BevelBox"_s;
        model.setLayerHint(index, hint);
        found = true;
    }
    QVERIFY(found);
    QTemporaryDir out;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, out.path(), config));
    const QString code = readDart(out.filePath(u"bevel_box.dart"_s));
    QCOMPARE(bevelWidgets(code).size(), 1);
    QVERIFY(code.contains("import './psd_bevel.dart';"_L1));
    QVERIFY(QFileInfo::exists(out.filePath(u"psd_bevel.dart"_s)));
    QVERIFY(QFileInfo::exists(out.filePath(u"shaders/psd_bevel.frag"_s)));
}

// ---- captures ---------------------------------------------------------------

struct ComposedRow
{
    const char *name;
    LayerKind kind;
    Items more;         // effects beside the bevel
    QPsdBlend::Mode mode;
    QColor middle;      // of the layer, away from the bevel
};

// The bevel of a light at the top: a white highlight along the upper edge, a
// black shadow along the lower one, both in Normal mode
static BevelOptions composedBevel()
{
    BevelOptions o;
    o.useGlobalLight = false;
    o.angle = 90;
    o.highlightMode = "Nrml";
    o.shadowMode = "Nrml";
    return o;
}

static const int profileSizes[] = { 1, 2, 40 };

static QList<ComposedRow> composedRows()
{
    const auto multiplied = [](const QColor &a, const QColor &b) {
        return QColor(qRound(a.red() * b.red() / 255.0), qRound(a.green() * b.green() / 255.0),
                      qRound(a.blue() * b.blue() / 255.0));
    };
    return {
        { "pixel layer", PixelKind, {}, QPsdBlend::Normal, LayerColor },
        { "shape", ShapeKind, {}, QPsdBlend::Normal, LayerColor },
        // Under the bevelled layer, 20 px to the right
        { "pixel layer with shadow", PixelKind, { { "DrSh", dropShadow() } }, QPsdBlend::Normal, LayerColor },
        { "shape with shadow", ShapeKind, { { "DrSh", dropShadow() } }, QPsdBlend::Normal, LayerColor },
        // The bevel is above the overlay
        { "colour overlay", PixelKind, { { "SoFi", colorOverlay(QColor(0, 160, 80)) } }, QPsdBlend::Normal, QColor(0, 160, 80) },
        // Inside the saveLayer of the blend
        { "multiply", PixelKind, {}, QPsdBlend::Multiply, multiplied(LayerColor, PF::PixelLayerColor) },
    };
}

void tst_FlutterBevel::prepareCaptures()
{
    if (m_batch.isPrepared())
        return;
    const auto add = [this](const QString &key, const QString &psd) {
        m_batch.add(key, [this, key, psd]() -> QString {
            QPsdGuiLayerTreeItemModel gui;
            QPsdExporterTreeItemModel model;
            model.setSourceModel(&gui);
            model.load(psd);
            QPsdExporterPlugin::ExportConfig config;
            config.targetSize = model.size();
            const QString dir = m_out.filePath(u"capture_"_s + QString(key).replace(u' ', u'_'));
            QDir().mkpath(dir);
            if (psd.isEmpty() || !QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, dir, config))
                return {};
            return dir + "/main_window.dart"_L1;
        });
    };
    for (const auto &file : zooFiles) {
        const QString psd = QStringLiteral(PSD_ZOO_DIR "/bevel/") + QLatin1StringView(file.name) + u".psd"_s;
        if (QFileInfo::exists(psd))
            add(QString::fromLatin1(file.name), psd);
    }
    for (const auto &row : composedRows()) {
        const QString key = QString::fromLatin1(row.name);
        add(key, writeFixture(u"composed_"_s + QString(key).replace(u' ', u'_'),
                              featureLayer(row.kind, bevelEffects(composedBevel(), row.more), {}, row.mode)));
    }
    for (const int size : profileSizes) {
        BevelOptions o = composedBevel();
        o.size = size;
        const QString key = u"size %1"_s.arg(size);
        add(key, writeFixture(QString(key).replace(u' ', u'_'), featureLayer(PixelKind, bevelEffects(o))));
    }
    m_batch.prepare(QStringLiteral(PROJECT_ROOT));
}

void tst_FlutterBevel::capture(const QString &key, QImage *image)
{
    if (FlutterCapture::flutterExecutable().isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)");
    prepareCaptures();
    const FlutterCapture::Result c = m_batch.result(key);
    QVERIFY(c.exported);
    if (c.timedOut)
        QFAIL(qPrintable(c.log));
    if (!c.ok)
        QSKIP(qPrintable("Flutter capture failed: " + c.log.right(2000)));
    *image = QImage(c.png).convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!image->isNull());
}

void tst_FlutterBevel::pixels_data() { photoshopFiles_data(); }

// Every pixel is Photoshop's within a few levels
void tst_FlutterBevel::pixels()
{
    QFETCH(int, row);
    const ZooFile &file = zooFiles[row];
    const QString psd = QStringLiteral(PSD_ZOO_DIR "/bevel/") + QLatin1StringView(file.name) + u".psd"_s;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    QImage rendered;
    capture(QString::fromLatin1(file.name), &rendered);
    if (rendered.isNull())
        return; // skipped or failed

    QPsdParser parser;
    parser.load(psd);
    const QImage truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile())
        .convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(rendered.size(), truth.size());

    int worst = 0;
    QPoint where;
    for (int y = 0; y < truth.height(); ++y) {
        for (int x = 0; x < truth.width(); ++x) {
            const QRgb a = truth.pixel(x, y);
            const QRgb b = rendered.pixel(x, y);
            const int d = qMax(qAbs(qRed(a) - qRed(b)), qMax(qAbs(qGreen(a) - qGreen(b)), qAbs(qBlue(a) - qBlue(b))));
            if (d > worst) {
                worst = d;
                where = QPoint(x, y);
            }
        }
    }
    const double score = compareImages(truth, rendered);
    qInfo().noquote() << "SCORE" << file.name << QString::number(score, 'f', 2) << "MAXDIFF" << worst;
    QVERIFY2(worst <= file.tolerance,
             qPrintable(u"pixel %1,%2 is %3, Photoshop has %4"_s.arg(where.x()).arg(where.y())
                            .arg(QColor(rendered.pixel(where)).name(), QColor(truth.pixel(where)).name())));
    QVERIFY2(score >= 99.9, qPrintable(QString::number(score)));
}

void tst_FlutterBevel::composed_data()
{
    QTest::addColumn<int>("row");
    const auto rows = composedRows();
    for (int i = 0; i < rows.size(); ++i)
        QTest::newRow(rows.at(i).name) << i;
}

// The bevel shades the layer along its edges and leaves its middle, the
// backdrop and the shadow alone. (No ground truth: this shows that the effect
// runs together with the others.)
void tst_FlutterBevel::composed()
{
    QFETCH(int, row);
    const ComposedRow c = composedRows().at(row);
    QImage image;
    capture(QString::fromLatin1(c.name), &image);
    if (image.isNull())
        return; // skipped or failed
    QCOMPARE(image.size(), QSize(PF::CanvasWidth, PF::CanvasHeight));

    const auto near = [&](QPoint at, const QColor &want) {
        const QColor got = image.pixelColor(at);
        const int d = qMax(qMax(qAbs(got.red() - want.red()), qAbs(got.green() - want.green())),
                           qAbs(got.blue() - want.blue()));
        if (d > 3)
            qWarning().noquote() << u"at %1,%2: %3, expected %4"_s.arg(at.x()).arg(at.y()).arg(got.name(), want.name());
        return d <= 3;
    };
    const auto lightness = [&](int x, int y) { return qGray(image.pixel(x, y)); };
    // The layer covers 50 - 149 in both directions
    QVERIFY(near({ 100, 100 }, c.middle));
    QVERIFY(near({ 40, 100 }, PF::PixelLayerColor));
    QVERIFY2(lightness(100, 51) > lightness(100, 100) + 10, qPrintable(QString::number(lightness(100, 51))));
    QVERIFY2(lightness(100, 148) < lightness(100, 100) - 10, qPrintable(QString::number(lightness(100, 148))));
    // Nothing beyond the radius, and nothing of a vertical slope in the
    // middle of the left edge with the light above
    QVERIFY(near({ 100, 57 }, c.middle));
    // Beside the layer: its shadow, or the backdrop
    const bool shadow = !c.more.isEmpty() && c.more.first().first == "DrSh";
    QVERIFY(near({ 160, 100 }, shadow ? QColor(Qt::black) : PF::PixelLayerColor));
}

void tst_FlutterBevel::profile_data()
{
    QTest::addColumn<int>("size");
    for (const int size : profileSizes)
        QTest::addRow("size %d", size) << size;
}

// The model on document pixels, whatever the device pixel ratio (3 in a
// capture): down the middle column of the layer the alpha is a step along y
// only, so the shade is computed here in one dimension
void tst_FlutterBevel::profile()
{
    QFETCH(int, size);
    QImage image;
    capture(u"size %1"_s.arg(size), &image);
    if (image.isNull())
        return; // skipped or failed

    const int height = PF::FeatureRect.height();
    const auto tent = [size](int j) { return double(qMax(0, size - qAbs(j))); };
    const double lightY = -qCos(qDegreesToRadians(30.0));
    const double lightZ = qSin(qDegreesToRadians(30.0));
    for (int y = 0; y < height; ++y) {
        double g = 0; // size * the central difference of the softened alpha
        for (int j = -size; j <= size; ++j) {
            if (y + j >= 0 && y + j < height)
                g += (tent(j - 1) - tent(j + 1)) / 2;
        }
        g *= double(size) / (size * size);
        const double shade = (-g * lightY + lightZ) / std::sqrt(g * g + 1);
        const double highlight = qBound(0.0, (shade - lightZ) / (1 - lightZ), 1.0) * 0.6;
        const double shadow = qBound(0.0, (lightZ - shade) / lightZ, 1.0) * 0.4;
        const auto channel = [&](int layer, int shadowColor, int highlightColor) {
            const double c = layer + (shadowColor - layer) * shadow;
            return c + (highlightColor - c) * highlight;
        };
        const QColor got = image.pixelColor(100, PF::FeatureRect.top() + y);
        const double d = qMax(qMax(qAbs(got.red() - channel(LayerColor.red(), 20, 255)),
                                   qAbs(got.green() - channel(LayerColor.green(), 30, 240))),
                              qAbs(got.blue() - channel(LayerColor.blue(), 40, 200)));
        QVERIFY2(d <= 1.5, qPrintable(u"row %1: %2, difference %3"_s.arg(y).arg(got.name()).arg(d)));
    }
}

QTEST_MAIN(tst_FlutterBevel)
#include "tst_psdexporter_flutter_bevel.moc"
