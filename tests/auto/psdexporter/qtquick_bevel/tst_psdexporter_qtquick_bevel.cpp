// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyfixtures.h"

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtMath>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickView>
#include <QtQuick/QQuickWindow>
#include <QtTest/QtTest>

#include <cmath>
#include <tuple>

using namespace Qt::Literals::StringLiterals;

// The QtQuick export of the Bevel and Emboss layer effect (ebbl). The
// technique Smooth of the styles Inner Bevel, Emboss and Pillow Emboss is
// drawn by two ShaderEffect passes of bevel.frag.qsb in the layer.effect of
// the layer; nothing is baked and no height map or shaded image is written.
//
// The suite checks
//   - on the eight Photoshop-authored psd-zoo files bevel/*.psd: the
//     parameters in the QML against the ebbl descriptor and the global light
//     qtpsd decodes, that the saved images are the layers' own pixels, what
//     is reported, that NoGPU reports the whole effect and, where the scene
//     graph runs ShaderEffect, every pixel against Photoshop's merged Image
//     Data decoded by qtpsd (and the score with the metric of
//     scripts/measure_exporter_similarity.sh; compareImages is the one of
//     tst_psdexporter_similarity);
//   - on files written with QPsdWriter (no ground truth, never compared with
//     Photoshop): which styles, techniques and parameters are drawn and
//     which are reported;
//   - that a bevel is still drawn (or else reported) when a blend mode puts
//     its layer into a blend wrapper: on the layer with the blend mode and on
//     a layer below one (applyBlendModes() strips the other layer effects of
//     what it wraps).
//
// What the psd-zoo files store differs from their names: emboss.psd,
// chisel_hard.psd, chisel_soft.psd and texture.psd are all an Inner Bevel,
// Smooth, 5 px; emboss_style.psd is an Emboss of 8 px, pillow.psd a Pillow
// Emboss of 5 px, outer.psd an Outer Bevel and stroke_emboss.psd a Stroke
// Emboss; all at depth 100 %, direction Up, with the global light (90
// degrees, altitude 30).
//
// The offscreen platform has the software scene graph, which runs no
// ShaderEffect: there the layer shows without its bevel (its layer.effect is
// off) and the floor is the score without the effect. The pixel checks need
// a real scene graph, e.g.
//   QT_QPA_PLATFORM=xcb xvfb-run -a tst_psdexporter_qtquick_bevel
// with Mesa OpenGL. Scores measured there (llvmpipe), before -> after the
// shader: emboss 95.93 -> 100.00, chisel_hard / chisel_soft / texture
// 97.82 -> 100.00, emboss_style 98.64 -> 100.00, pillow 99.17 -> 100.00,
// outer and stroke_emboss 100.00 (not drawn; their bevel lies outside the
// canvas or on a stroke outside it).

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

// The enabled ebbl descriptor of a layer as qtpsd decodes it from the file,
// the layer's own pixels and the document's global light
struct Bevel
{
    QString layerName;
    QHash<QByteArray, QVariant> data;
    qreal globalAngle = 0;
    qreal globalAltitude = 0;

    double unit(const char *key) const { return data.value(key).value<QPsdUnitFloat>().value(); }
    QByteArray enumeration(const char *key) const { return data.value(key).value<QPsdEnum>().value(); }
    QColor color(const char *key) const
    {
        const auto c = data.value(key).value<QPsdDescriptor>().data();
        return QColor(qRound(c.value("Rd  ").toDouble()), qRound(c.value("Grn ").toDouble()),
                      qRound(c.value("Bl  ").toDouble()));
    }
};

struct Document
{
    QList<Bevel> bevels;
    QList<QImage> layerImages; // the own pixels of every layer
    QSize size;
};

void walk(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent, Document *doc)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *item = model.layerItem(index)) {
            if (!item->image().isNull())
                doc->layerImages.append(item->image().convertToFormat(QImage::Format_ARGB32));
            const auto fx = item->record().additionalLayerInformation().value("lfx2").value<QPsdDescriptor>().data();
            const auto ebbl = fx.value("ebbl").value<QPsdDescriptor>().data();
            if (fx.value("masterFXSwitch", true).toBool() && ebbl.value("enab").toBool())
                doc->bevels.append({ item->name(), ebbl, model.globalLightAngle(), model.globalLightAltitude() });
        }
        walk(model, index, doc);
    }
}

Document decode(const QString &psd)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    Document doc;
    doc.size = model.size();
    walk(guiModel, {}, &doc);
    return doc;
}

// Exports the file with the QtQuick exporter into dir, in the given effect
// mode (the plugin's EffectMode enum value; -1 keeps the default)
bool exportQtQuick(const QString &psd, const QString &dir,
                   QList<QPsdExporterPlugin::UnsupportedAttribute> *unsupported = nullptr,
                   int effectMode = -1)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    if (!exporter)
        return false;
    const QVariant previousMode = exporter->property("effectMode");
    if (effectMode >= 0)
        exporter->setProperty("effectMode", effectMode);
    QDir().mkpath(dir);
    const bool ok = exporter->exportTo(&model, dir, config);
    if (unsupported)
        *unsupported = exporter->unsupportedAttributes();
    if (effectMode >= 0)
        exporter->setProperty("effectMode", previousMode);
    return ok;
}

QString readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
}

// The value of "property <type> <name>: <value>" in every bevel pass
QStringList passValues(const QString &qml, const QString &type, const QString &name)
{
    QStringList values;
    const QRegularExpression re(u"property %1 %2: ([^\\n]+)\\n"_s.arg(type, name));
    for (auto it = re.globalMatch(qml); it.hasNext();)
        values.append(it.next().captured(1).trimmed());
    return values;
}

// The reported attributes of the bevel, "layer: attribute", sorted
QStringList bevelReports(const QList<QPsdExporterPlugin::UnsupportedAttribute> &list)
{
    QStringList ret;
    for (const auto &a : list) {
        if (a.attribute.contains("bevel and emboss"_L1))
            ret.append(a.layerName + ": "_L1 + a.attribute);
    }
    ret.removeDuplicates();
    ret.sort();
    return ret;
}

// The half-width bevel.frag softens the alpha by: the size of an Inner
// Bevel, the half of an Emboss or Pillow Emboss inside the layer, rounded up
int expectedRadius(const QByteArray &style, double size)
{
    if (style == "InrB")
        return qRound(size);
    if (style == "Embs" || style == "PlEb")
        return (qRound(size) + 1) / 2;
    return 0;
}

// The index of a blend mode in bevel.frag (the numbering of blend.frag)
int shaderBlendIndex(const QByteArray &mode)
{
    static const QList<QByteArray> modes = {
        "Mltp", "Scrn", "Ovrl", "Drkn", "Lghn", "CDdg", "CBrn", "HrdL", "SftL", "Dfrn", "Xclu",
        "linearBurn", "linearDodge", "vividLight", "linearLight", "pinLight", "hardMix",
        "blendSubtraction", "blendDivide", "darkerColor", "lighterColor",
        "H   ", "Strt", "Clr ", "Lmns",
    };
    return modes.indexOf(mode); // -1: Normal
}

// ---- fixtures written with QPsdWriter: no ground truth ---------------------

namespace PF = PolicyFixtures;
using namespace PolicyFixtures::detail;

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

QVariant glossCurve(bool linear)
{
    QVariantList points = { var(descriptor("CrPt", { { "Hrzn", 0.0 }, { "Vrtc", 0.0 } })) };
    if (!linear)
        points.append(var(descriptor("CrPt", { { "Hrzn", 128.0 }, { "Vrtc", 255.0 } })));
    points.append(var(descriptor("CrPt", { { "Hrzn", 255.0 }, { "Vrtc", linear ? 255.0 : 0.0 } })));
    return var(descriptor("ShpC", { { "Nm  ", linear ? u"Linear"_s : u"Cone"_s }, { "Crv ", points } }));
}

QVariant bevelEffects(const BevelOptions &o)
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
    return var(descriptor("null", items));
}

enum LayerKind { PixelKind, ShapeKind, TextKind };

const char FixtureLayerName[] = "Bevel Fixture";

QString writeFixture(const QString &dir, const QString &name, LayerKind kind, const BevelOptions &options)
{
    QHash<QByteArray, QVariant> ali = {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "lfx2", bevelEffects(options) },
    };
    QRect rect = PF::FeatureRect;
    QColor pixels(200, 120, 40);
    if (kind == ShapeKind) {
        ali.insert("SoCo", var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } })));
        ali.insert("vmsk", rectangleVectorMask(PF::FeatureRect));
        pixels = QColor();
    } else if (kind == TextKind) {
        const QPointF origin(40, 100);
        const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
        rect = bounds.translated(origin).toAlignedRect();
        ali.insert("TySh", typeTool(u"Bevel"_s, origin, bounds));
        pixels = QColor();
    }
    const Layer layer = makeLayer(FixtureLayerName, rect, pixels, ali);
    QString error;
    const QString path = write(dir, name, { pixelLayer(), layer }, mergedImage(), &error);
    if (path.isEmpty())
        qWarning() << "fixture:" << error;
    return path;
}

// A bevelled pixel layer and a blend mode. onBevelLayer: the bevelled layer
// itself is in Multiply; otherwise it is Normal and lies under a Multiply
// layer that overlaps its lower right corner.
const QRect BlendTopRect(QPoint(120, 120), QPoint(179, 179));

QString writeBlendFixture(const QString &dir, const QString &name, bool onBevelLayer, const BevelOptions &options)
{
    const Layer bevelled = makeLayer(FixtureLayerName, PF::FeatureRect, QColor(200, 120, 40),
                                     { { "lyid", layerId(PF::FeatureLayerId) }, { "lfx2", bevelEffects(options) } },
                                     onBevelLayer ? QPsdBlend::Multiply : QPsdBlend::Normal);
    QList<Layer> layers = { pixelLayer(), bevelled };
    if (!onBevelLayer) {
        layers.append(makeLayer("Multiply Above", BlendTopRect, PF::MultiplyColor,
                                { { "lyid", layerId(PF::FeatureLayerId + 1) } }, QPsdBlend::Multiply));
    }
    QString error;
    const QString path = write(dir, name, layers, mergedImage(), &error);
    if (path.isEmpty())
        qWarning() << "fixture:" << error;
    return path;
}

// The QML rendered on a white window of the given size; null when the
// environment cannot load or grab it
QImage renderQml(const QString &qmlFile, const QSize &size)
{
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(qmlFile));
    if (view.status() != QQuickView::Ready)
        return {};
    view.setColor(Qt::white);
    view.resize(size);
    view.show();
    if (!QTest::qWaitFor([&] { return view.isExposed(); }))
        return {};
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        return {};
    QImage rendered(size, QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    QPainter p(&rendered);
    p.drawImage(0, 0, grabbed);
    return rendered;
}

int channelDifference(QRgb a, QRgb b)
{
    return qMax(qAbs(qRed(a) - qRed(b)), qMax(qAbs(qGreen(a) - qGreen(b)), qAbs(qBlue(a) - qBlue(b))));
}

} // namespace

Q_DECLARE_METATYPE(BevelOptions)

class tst_QtQuickBevel : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void photoshopFiles_data();
    void photoshopFiles();
    void noGpuReportsBevel_data();
    void noGpuReportsBevel();
    void pixels_data();
    void pixels();
    void fixtures_data();
    void fixtures();
    void blendModes_data();
    void blendModes();
    void blendModePixels_data();
    void blendModePixels();
    void photoshopLayerInMultiply();

private:
    void zooFiles() const;
    bool m_software = false;
    QTemporaryDir m_fixtures;
};

void tst_QtQuickBevel::initTestCase()
{
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR "/bevel/emboss.psd")))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    QVERIFY(m_fixtures.isValid());

    // The platform plugin picks the software backend when it has no GL, but
    // only once a window exists, so create one before asking.
    { QQuickWindow probe; }
    m_software = QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1;
}

// file, what Photoshop stored in it (style and size, as qtpsd decodes them),
// the bevel reports of the default export, the score floors without the
// effect (software scene graph) and with it (GL), and the largest difference
// to Photoshop of a colour channel of any pixel (GL; measured: 2, 2, 2, 2,
// 4, 7, 0, 0)
void tst_QtQuickBevel::zooFiles() const
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layerName");
    QTest::addColumn<QByteArray>("style");
    QTest::addColumn<double>("size");
    QTest::addColumn<QStringList>("reports");
    QTest::addColumn<double>("softwareFloor");
    QTest::addColumn<double>("glFloor");
    QTest::addColumn<int>("tolerance");

    const QString whole = u"bevel and emboss effect"_s;
    QTest::newRow("emboss") << u"emboss"_s << u"Bevel Layer"_s << "InrB"_ba << 5.0
                            << QStringList{} << 94.4 << 99.5 << 4;
    QTest::newRow("chisel_hard") << u"chisel_hard"_s << u"ChiselHard"_s << "InrB"_ba << 5.0
                                 << QStringList{} << 96.3 << 99.5 << 4;
    QTest::newRow("chisel_soft") << u"chisel_soft"_s << u"ChiselSoft"_s << "InrB"_ba << 5.0
                                 << QStringList{} << 96.3 << 99.5 << 4;
    QTest::newRow("texture") << u"texture"_s << u"BevelTexture"_s << "InrB"_ba << 5.0
                             << QStringList{} << 96.3 << 99.5 << 4;
    QTest::newRow("emboss_style") << u"emboss_style"_s << u"Emboss"_s << "Embs"_ba << 8.0
                                  << QStringList{ whole + u" emboss outer half"_s } << 97.1 << 99.5 << 6;
    QTest::newRow("pillow") << u"pillow"_s << u"Pillow"_s << "PlEb"_ba << 5.0
                            << QStringList{ whole + u" pillow emboss outer half"_s } << 97.6 << 99.5 << 9;
    QTest::newRow("outer") << u"outer"_s << u"OuterBevel"_s << "OtrB"_ba << 5.0
                           << QStringList{ whole } << 98.5 << 99.5 << 2;
    QTest::newRow("stroke_emboss") << u"stroke_emboss"_s << u"StrokeEmboss"_s << "strokeEmboss"_ba << 5.0
                                   << QStringList{ whole } << 98.5 << 99.5 << 2;
}

void tst_QtQuickBevel::photoshopFiles_data() { zooFiles(); }

// The QML runs the two bevel passes with the parameters decoded from the
// file, and no image is written for the effect
void tst_QtQuickBevel::photoshopFiles()
{
    QFETCH(QString, file);
    QFETCH(QString, layerName);
    QFETCH(QByteArray, style);
    QFETCH(double, size);
    QFETCH(QStringList, reports);

    const QString psd = QStringLiteral(PSD_ZOO_DIR "/bevel/") + file + ".psd"_L1;
    const Document doc = decode(psd);
    QCOMPARE(doc.bevels.size(), 1);
    const Bevel &bevel = doc.bevels.first();
    // What Photoshop stored
    QCOMPARE(bevel.layerName, layerName);
    QCOMPARE(bevel.enumeration("bvlS"), style);
    QCOMPARE(bevel.enumeration("bvlT"), "SfBL"_ba);
    QCOMPARE(bevel.enumeration("bvlD"), "In  "_ba);
    QCOMPARE(bevel.unit("blur"), size);
    QCOMPARE(bevel.unit("srgR"), 100.0);
    QCOMPARE(bevel.unit("Sftn"), 0.0);
    QVERIFY(bevel.data.value("uglg").toBool());
    QVERIFY(!bevel.data.value("useShape").toBool());
    QVERIFY(!bevel.data.value("useTexture").toBool());
    QCOMPARE(bevel.globalAngle, 90.0);
    QCOMPARE(bevel.globalAltitude, 30.0);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = out.filePath(file);
    QList<QPsdExporterPlugin::UnsupportedAttribute> unsupported;
    QVERIFY(exportQtQuick(psd, dir, &unsupported));
    const QString qml = readFile(dir + "/MainWindow.ui.qml");
    QVERIFY(!qml.isEmpty());

    QStringList expectedReports;
    for (const QString &r : reports)
        expectedReports.append(layerName + ": "_L1 + r);
    QCOMPARE(bevelReports(unsupported), expectedReports);

    const int radius = expectedRadius(style, size);
    if (radius == 0) {
        // Not drawn: no shader, the whole effect is reported
        QVERIFY(!qml.contains(u"bevel.frag.qsb"_s));
        QVERIFY(!QFileInfo::exists(dir + "/bevel.frag.qsb"));
    } else {
        // The shader is shipped with the export; the layer.effect is the
        // final pass and holds the row pass and its float texture
        QVERIFY(QFileInfo::exists(dir + "/bevel.frag.qsb"));
        QCOMPARE(qml.count(u"fragmentShader: \"bevel.frag.qsb\""_s), 2);
        QCOMPARE(qml.count(u"layer.effect: ShaderEffect {"_s), 1);
        QCOMPARE(passValues(qml, u"int"_s, u"bevelPass"_s), (QStringList { u"1"_s, u"0"_s }));
        QCOMPARE(qml.count(u"format: ShaderEffectSource.RGBA32F"_s), 1);
        // Off on the software scene graph, which runs no ShaderEffect
        QCOMPARE(qml.count(u"layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software"_s), 1);

        // The uniforms of both passes, from the decoded descriptor
        const double depth = bevel.unit("srgR") / 100.0;
        const auto both = [&](const QString &type, const QString &name) {
            const QStringList values = passValues(qml, type, name);
            return values.size() == 2 && values.at(0) == values.at(1) ? values.first() : QString();
        };
        QCOMPARE(both(u"real"_s, u"radius"_s).toDouble(), double(radius));
        QCOMPARE(both(u"real"_s, u"slope"_s).toDouble(), radius * depth);
        QCOMPARE(both(u"real"_s, u"highlightOpacity"_s).toDouble(), bevel.unit("hglO") / 100.0);
        QCOMPARE(both(u"real"_s, u"shadowOpacity"_s).toDouble(), bevel.unit("sdwO") / 100.0);
        QCOMPARE(both(u"color"_s, u"highlightColor"_s), u"\"%1\""_s.arg(bevel.color("hglC").name()));
        QCOMPARE(both(u"color"_s, u"shadowColor"_s), u"\"%1\""_s.arg(bevel.color("sdwC").name()));
        QCOMPARE(both(u"int"_s, u"highlightMode"_s).toInt(), shaderBlendIndex(bevel.enumeration("hglM")));
        QCOMPARE(both(u"int"_s, u"shadowMode"_s).toInt(), shaderBlendIndex(bevel.enumeration("sdwM")));
        QCOMPARE(bevel.enumeration("hglM"), "Scrn"_ba);
        QCOMPARE(bevel.enumeration("sdwM"), "Mltp"_ba);
        // The light: the document's global angle and altitude (uglg)
        const double a = qDegreesToRadians(bevel.globalAngle);
        const double alt = qDegreesToRadians(bevel.globalAltitude);
        const QRegularExpression vec(u"^Qt\\.vector3d\\(([-0-9.]+), ([-0-9.]+), ([-0-9.]+)\\)$"_s);
        const auto m = vec.match(both(u"vector3d"_s, u"light"_s));
        QVERIFY2(m.hasMatch(), qPrintable(qml));
        QVERIFY(qAbs(m.captured(1).toDouble() - qCos(alt) * qCos(a)) < 1e-5);
        QVERIFY(qAbs(m.captured(2).toDouble() + qCos(alt) * qSin(a)) < 1e-5);
        QVERIFY(qAbs(m.captured(3).toDouble() - qSin(alt)) < 1e-5);
        // The decoded parameters, for readers of the QML
        QCOMPARE(passValues(qml, u"string"_s, u"bevelStyle"_s), QStringList { u"\"%1\""_s.arg(QString::fromLatin1(style)) });
        QCOMPARE(passValues(qml, u"real"_s, u"bevelSize"_s), QStringList { QString::number(size) });
        QCOMPARE(passValues(qml, u"real"_s, u"bevelDepth"_s), QStringList { u"100"_s });
        QCOMPARE(passValues(qml, u"real"_s, u"bevelAngle"_s), QStringList { QString::number(bevel.globalAngle) });
        QCOMPARE(passValues(qml, u"real"_s, u"bevelAltitude"_s), QStringList { QString::number(bevel.globalAltitude) });
        QCOMPARE(passValues(qml, u"bool"_s, u"bevelDown"_s), QStringList { u"false"_s });
    }

    // Nothing is baked: every image of the export is the own pixels of a
    // layer, used by one Image; no height map, no shaded image, no composite
    const QStringList images = QDir(dir + "/images").entryList(QDir::Files);
    for (const QString &name : images) {
        const QImage saved = QImage(dir + "/images/" + name).convertToFormat(QImage::Format_ARGB32);
        QVERIFY2(!saved.isNull(), qPrintable(name));
        QVERIFY2(doc.layerImages.contains(saved), qPrintable(name + u" is not the image of a layer"_s));
    }
    QCOMPARE(images.size(), doc.layerImages.size());
    QCOMPARE(qml.count(QRegularExpression(u"\\bImage \\{"_s)), images.size());
    QVERIFY(!QFileInfo::exists(dir + "/images/merged.png"));
}

void tst_QtQuickBevel::noGpuReportsBevel_data() { zooFiles(); }

// NoGPU (and Qt for MCUs) run no shaders: the bevel is left out and the
// whole effect is reported
void tst_QtQuickBevel::noGpuReportsBevel()
{
    QFETCH(QString, file);
    QFETCH(QString, layerName);
    const QString psd = QStringLiteral(PSD_ZOO_DIR "/bevel/") + file + ".psd"_L1;
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = out.filePath(file);
    QList<QPsdExporterPlugin::UnsupportedAttribute> unsupported;
    QVERIFY(exportQtQuick(psd, dir, &unsupported, 0 /* NoGPU */));
    const QString qml = readFile(dir + "/MainWindow.ui.qml");
    QVERIFY(!qml.isEmpty());
    QVERIFY(!qml.contains(u"bevel.frag.qsb"_s));
    QVERIFY(!qml.contains(u"ShaderEffect"_s));
    QVERIFY(!QFileInfo::exists(dir + "/bevel.frag.qsb"));
    QCOMPARE(bevelReports(unsupported), QStringList { layerName + u": bevel and emboss effect"_s });
}

void tst_QtQuickBevel::pixels_data() { zooFiles(); }

// The render against Photoshop's merged composite
void tst_QtQuickBevel::pixels()
{
    QFETCH(QString, file);
    QFETCH(double, softwareFloor);
    QFETCH(double, glFloor);
    QFETCH(int, tolerance);
    const QString psd = QStringLiteral(PSD_ZOO_DIR "/bevel/") + file + ".psd"_L1;

    // Photoshop's merged composite, decoded by qtpsd
    QPsdParser parser;
    parser.load(psd);
    const auto imageData = parser.imageData();
    QVERIFY(imageData.width() > 0 && imageData.height() > 0);
    const QImage truth = QtPsdGui::imageDataToImage(imageData, parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile())
        .convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!truth.isNull());

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = out.filePath(file);
    QVERIFY(exportQtQuick(psd, dir));

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    view.setColor(Qt::white);
    view.resize(truth.size());
    view.show();
    QTRY_VERIFY(view.isExposed());
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        QSKIP("Cannot grab the QML window in this environment");
    QImage rendered(truth.size(), QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    {
        QPainter p(&rendered);
        p.drawImage(0, 0, grabbed);
    }
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP"))
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + u"/bevel_%1.png"_s.arg(file));

    const double score = compareImages(truth, rendered);
    const double minimum = m_software ? softwareFloor : glFloor;
    qInfo().noquote() << "SCORE" << (m_software ? "software" : "gl") << file << QString::number(score, 'f', 2);
    QVERIFY2(score >= minimum,
             qPrintable(u"%1: %2% is below the floor %3%"_s.arg(file).arg(score, 0, 'f', 2).arg(minimum, 0, 'f', 2)));

    if (m_software)
        return; // no ShaderEffect: the layer is drawn without its bevel

    // Every pixel is Photoshop's within a few levels: the highlight along
    // the lit edges, the shadow along the others and their corners
    int worst = 0;
    QPoint where;
    for (int y = 0; y < truth.height(); ++y) {
        for (int x = 0; x < truth.width(); ++x) {
            const QRgb want = truth.pixel(x, y);
            const QRgb got = rendered.pixel(x, y);
            const int d = qMax(qAbs(qRed(want) - qRed(got)),
                               qMax(qAbs(qGreen(want) - qGreen(got)), qAbs(qBlue(want) - qBlue(got))));
            if (d > worst) {
                worst = d;
                where = QPoint(x, y);
            }
        }
    }
    qInfo().noquote() << "MAXDIFF" << file << worst;
    QVERIFY2(worst <= tolerance,
             qPrintable(u"%1: pixel %2,%3 is %4, Photoshop has %5 (difference %6 > %7)"_s
                            .arg(file).arg(where.x()).arg(where.y())
                            .arg(QColor(rendered.pixel(where)).name(), QColor(truth.pixel(where)).name())
                            .arg(worst).arg(tolerance)));
}

// Files written with QPsdWriter: which bevels are drawn and what is reported.
// radius 0: not drawn, the whole effect is reported.
void tst_QtQuickBevel::fixtures_data()
{
    QTest::addColumn<int>("kind");
    QTest::addColumn<BevelOptions>("options");
    QTest::addColumn<double>("radius");
    QTest::addColumn<double>("slope");
    QTest::addColumn<QStringList>("reports");

    const QString whole = u"bevel and emboss effect"_s;
    const auto row = [&](const char *name, LayerKind kind, const BevelOptions &o, double radius, double slope,
                         const QStringList &reports) {
        QTest::newRow(name) << int(kind) << o << radius << slope << reports;
    };
    BevelOptions o;
    row("inner bevel", PixelKind, o, 5, 5, {});
    row("inner bevel on a shape", ShapeKind, o, 5, 5, {});
    row("inner bevel on text", TextKind, o, 0, 0, { whole });

    o = {}; o.direction = "Out ";
    row("direction down", PixelKind, o, 5, -5, {});
    o = {}; o.depth = 250; o.size = 8;
    row("depth 250", PixelKind, o, 8, 20, {});
    o = {}; o.useGlobalLight = false; o.angle = 45; o.altitude = 60;
    row("own light", PixelKind, o, 5, 5, {});

    o = {}; o.style = "Embs"; o.size = 9;
    row("emboss", PixelKind, o, 5, 5, { whole + u" emboss outer half"_s });
    o = {}; o.style = "PlEb"; o.size = 6;
    row("pillow emboss", PixelKind, o, 3, 3, { whole + u" pillow emboss outer half"_s });
    o = {}; o.style = "OtrB";
    row("outer bevel", PixelKind, o, 0, 0, { whole });
    o = {}; o.style = "strokeEmboss";
    row("stroke emboss", PixelKind, o, 0, 0, { whole });

    o = {}; o.technique = "PrBL";
    row("chisel hard", PixelKind, o, 0, 0, { whole });
    o = {}; o.technique = "Slmt";
    row("chisel soft", PixelKind, o, 0, 0, { whole });
    o = {}; o.size = 0;
    row("size 0", PixelKind, o, 0, 0, { whole });

    o = {}; o.soften = 3;
    row("soften", PixelKind, o, 5, 5, { whole + u" soften"_s });
    o = {}; o.linearGloss = false;
    row("gloss contour", PixelKind, o, 5, 5, { whole + u" gloss contour"_s });
    o = {}; o.contour = true;
    row("contour", PixelKind, o, 5, 5, { whole + u" contour"_s });
    o = {}; o.texture = true;
    row("texture", PixelKind, o, 5, 5, { whole + u" texture"_s });
    o = {}; o.highlightMode = "Dslv";
    row("highlight dissolve", PixelKind, o, 5, 5, { whole + u" highlight blend mode Dissolve"_s });
    o = {}; o.shadowMode = "Dslv";
    row("shadow dissolve", PixelKind, o, 5, 5, { whole + u" shadow blend mode Dissolve"_s });
    o = {}; o.highlightMode = "linearDodge"; o.shadowMode = "linearBurn";
    row("other blend modes", PixelKind, o, 5, 5, {});
    o = {}; o.soften = 2; o.texture = true; o.contour = true; o.style = "Embs"; o.size = 10;
    row("several", PixelKind, o, 5, 5, { whole + u" contour"_s, whole + u" emboss outer half"_s,
                                         whole + u" soften"_s, whole + u" texture"_s });

    o = {}; o.enabled = false;
    row("disabled", PixelKind, o, -1, 0, {});
    o = {}; o.masterSwitch = false;
    row("effects switched off", PixelKind, o, -1, 0, {});
}

void tst_QtQuickBevel::fixtures()
{
    QFETCH(int, kind);
    QFETCH(BevelOptions, options);
    QFETCH(double, radius);
    QFETCH(double, slope);
    QFETCH(QStringList, reports);

    const QString name = QString::fromLatin1(QTest::currentDataTag()).replace(u' ', u'_');
    const QString psd = writeFixture(m_fixtures.path(), name + ".psd"_L1, LayerKind(kind), options);
    QVERIFY(!psd.isEmpty());
    const QString dir = m_fixtures.filePath(name);
    QList<QPsdExporterPlugin::UnsupportedAttribute> unsupported;
    QVERIFY(exportQtQuick(psd, dir, &unsupported));
    const QString qml = readFile(dir + "/MainWindow.ui.qml");
    QVERIFY(!qml.isEmpty());

    QStringList expectedReports;
    for (const QString &r : reports)
        expectedReports.append(QLatin1String(FixtureLayerName) + ": "_L1 + r);
    QCOMPARE(bevelReports(unsupported), expectedReports);

    // The effect never writes an image: the pixel layers' own, nothing else
    const QStringList images = QDir(dir + "/images").entryList(QDir::Files);
    QCOMPARE(images.size(), kind == PixelKind ? 2 : 1);

    if (radius <= 0) {
        QVERIFY2(!qml.contains(u"bevel.frag.qsb"_s), qPrintable(qml));
        QVERIFY(!QFileInfo::exists(dir + "/bevel.frag.qsb"));
        return;
    }
    QVERIFY(QFileInfo::exists(dir + "/bevel.frag.qsb"));
    QCOMPARE(qml.count(u"fragmentShader: \"bevel.frag.qsb\""_s), 2);
    for (const QString &v : passValues(qml, u"real"_s, u"radius"_s))
        QCOMPARE(v.toDouble(), radius);
    for (const QString &v : passValues(qml, u"real"_s, u"slope"_s))
        QCOMPARE(v.toDouble(), slope);
    // The light of the effect, or the document's (the fixtures store none:
    // Photoshop's default, 120 degrees at altitude 30)
    const double angle = options.useGlobalLight ? 120.0 : options.angle;
    const double altitude = options.useGlobalLight ? 30.0 : options.altitude;
    const double a = qDegreesToRadians(angle);
    const double alt = qDegreesToRadians(altitude);
    const QStringList lights = passValues(qml, u"vector3d"_s, u"light"_s);
    QCOMPARE(lights.size(), 2);
    const QRegularExpression vec(u"^Qt\\.vector3d\\(([-0-9.]+), ([-0-9.]+), ([-0-9.]+)\\)$"_s);
    for (const QString &light : lights) {
        const auto m = vec.match(light);
        QVERIFY2(m.hasMatch(), qPrintable(light));
        QVERIFY(qAbs(m.captured(1).toDouble() - qCos(alt) * qCos(a)) < 1e-5);
        QVERIFY(qAbs(m.captured(2).toDouble() + qCos(alt) * qSin(a)) < 1e-5);
        QVERIFY(qAbs(m.captured(3).toDouble() - qSin(alt)) < 1e-5);
    }
    // A Dissolve colour is blended as Normal (-1) and reported
    const auto index = [](const QByteArray &mode) { return mode == "Dslv" ? -1 : shaderBlendIndex(mode); };
    for (const QString &v : passValues(qml, u"int"_s, u"highlightMode"_s))
        QCOMPARE(v.toInt(), index(options.highlightMode));
    for (const QString &v : passValues(qml, u"int"_s, u"shadowMode"_s))
        QCOMPARE(v.toInt(), index(options.shadowMode));
    for (const QString &v : passValues(qml, u"real"_s, u"highlightOpacity"_s))
        QCOMPARE(v.toDouble(), 0.6);
    for (const QString &v : passValues(qml, u"real"_s, u"shadowOpacity"_s))
        QCOMPARE(v.toDouble(), 0.4);
    for (const QString &v : passValues(qml, u"color"_s, u"highlightColor"_s))
        QCOMPARE(v, u"\"#fff0c8\""_s);
    for (const QString &v : passValues(qml, u"color"_s, u"shadowColor"_s))
        QCOMPARE(v, u"\"#141e28\""_s);
    QCOMPARE(passValues(qml, u"bool"_s, u"bevelDown"_s),
             QStringList { options.direction == "Out " ? u"true"_s : u"false"_s });

    // The export loads
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    QCOMPARE(view.status(), QQuickView::Ready);
}

// A blend mode puts the layer that has it, and the layers below it, into the
// wrappers of applyBlendModes(), which drop the other layer effects of what
// they wrap. The bevel is drawn there as well; where it is not (NoGPU), it
// is reported.
void tst_QtQuickBevel::blendModes_data()
{
    QTest::addColumn<bool>("onBevelLayer");
    QTest::addColumn<int>("effectMode");
    for (const bool onBevelLayer : { true, false }) {
        const QByteArray what = onBevelLayer ? "bevel on a multiply layer"_ba : "bevel under a multiply layer"_ba;
        QTest::newRow((what + ", NoGPU").constData()) << onBevelLayer << 0;
        QTest::newRow((what + ", Qt5Effects").constData()) << onBevelLayer << 1;
        QTest::newRow((what + ", EffectMaker").constData()) << onBevelLayer << 2;
    }
}

void tst_QtQuickBevel::blendModes()
{
    QFETCH(bool, onBevelLayer);
    QFETCH(int, effectMode);

    const QString name = u"blend_%1_%2"_s.arg(onBevelLayer).arg(effectMode);
    const QString psd = writeBlendFixture(m_fixtures.path(), name + ".psd"_L1, onBevelLayer, {});
    QVERIFY(!psd.isEmpty());
    const QString dir = m_fixtures.filePath(name);
    QList<QPsdExporterPlugin::UnsupportedAttribute> unsupported;
    QVERIFY(exportQtQuick(psd, dir, &unsupported, effectMode));
    const QString qml = readFile(dir + "/MainWindow.ui.qml");
    QVERIFY(!qml.isEmpty());

    const bool drawn = qml.contains(QRegularExpression(u"layer\\.effect: ShaderEffect \\{\\s+fragmentShader: \"bevel\\.frag\\.qsb\""_s));
    const QStringList reports = bevelReports(unsupported);
    const QString whole = QLatin1String(FixtureLayerName) + u": bevel and emboss effect"_s;
    // Drawn or reported, never neither (and not both)
    QVERIFY2(drawn != reports.contains(whole), qPrintable(qml));

    if (effectMode == 0) {
        QVERIFY2(!drawn, qPrintable(qml));
        QCOMPARE(reports, QStringList { whole });
        QVERIFY(!QFileInfo::exists(dir + "/bevel.frag.qsb"));
        return;
    }
    // The layer is in a blend wrapper, with its bevel
    QVERIFY2(qml.contains(u"id: _blend_bg_0"_s) && qml.contains(u"id: _blend_fg_0"_s), qPrintable(qml));
    QVERIFY2(qml.contains(effectMode == 1 ? u"GE.Blend {"_s : u"fragmentShader: \"blend.frag.qsb\""_s),
             qPrintable(qml));
    QVERIFY2(drawn, qPrintable(qml));
    QCOMPARE(reports, QStringList {});
    QVERIFY(QFileInfo::exists(dir + "/bevel.frag.qsb"));
    QCOMPARE(qml.count(u"fragmentShader: \"bevel.frag.qsb\""_s), 2);
    QCOMPARE(passValues(qml, u"int"_s, u"bevelPass"_s), (QStringList { u"1"_s, u"0"_s }));
    // The layer.effect needs its layer: on, outside the software scene graph
    const qsizetype effectAt = qml.indexOf(u"layer.effect: ShaderEffect {"_s);
    const qsizetype imageAt = qml.lastIndexOf(u"Image {"_s, effectAt);
    QVERIFY(imageAt >= 0);
    QVERIFY2(qml.mid(imageAt, effectAt - imageAt)
                 .contains(u"layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software\n"_s),
             qPrintable(qml));
    // The bevelled layer sits in the wrapper the case is about
    const qsizetype fgAt = qml.indexOf(u"id: _blend_fg_0"_s);
    QVERIFY(onBevelLayer ? effectAt > fgAt : effectAt < fgAt);
}

void tst_QtQuickBevel::blendModePixels_data()
{
    QTest::addColumn<bool>("onBevelLayer");
    QTest::newRow("bevel on a multiply layer") << true;
    QTest::newRow("bevel under a multiply layer") << false;
}

// Inside the blend wrapper the bevel shades the layer: the render differs
// from the one of the same file with the bevel switched off, along the edges
// of the layer and nowhere else. (No ground truth: the files are written
// with QPsdWriter; this only shows that the effect runs.)
void tst_QtQuickBevel::blendModePixels()
{
    QFETCH(bool, onBevelLayer);
    if (m_software)
        QSKIP("The software scene graph runs no ShaderEffect");

    QImage renders[2];
    for (int i = 0; i < 2; ++i) {
        BevelOptions options;
        options.enabled = i == 0;
        const QString name = u"blendpixels_%1_%2"_s.arg(onBevelLayer).arg(i);
        const QString psd = writeBlendFixture(m_fixtures.path(), name + ".psd"_L1, onBevelLayer, options);
        QVERIFY(!psd.isEmpty());
        const QString dir = m_fixtures.filePath(name);
        QVERIFY(exportQtQuick(psd, dir));
        QCOMPARE(readFile(dir + "/MainWindow.ui.qml").contains(u"bevel.frag.qsb"_s), i == 0);
        renders[i] = renderQml(dir + "/MainWindow.ui.qml", QSize(PF::CanvasWidth, PF::CanvasHeight));
        if (renders[i].isNull())
            QSKIP("Cannot render the QML in this environment");
    }

    const BevelOptions options;
    const QRect flat = PF::FeatureRect.adjusted(options.size + 1, options.size + 1, -options.size - 1, -options.size - 1);
    int shaded = 0;
    for (int y = 0; y < PF::CanvasHeight; ++y) {
        for (int x = 0; x < PF::CanvasWidth; ++x) {
            const int d = channelDifference(renders[0].pixel(x, y), renders[1].pixel(x, y));
            const QPoint p(x, y);
            if (PF::FeatureRect.contains(p) && !flat.contains(p)) {
                if (d > 8)
                    ++shaded;
            } else {
                QVERIFY2(d <= 1, qPrintable(u"pixel %1,%2 outside the bevel differs by %3"_s.arg(x).arg(y).arg(d)));
            }
        }
    }
    // The band of the bevel is 4 * 6 * 94 pixels; the light (120 degrees)
    // shades all four edges
    qInfo().noquote() << "SHADED" << QTest::currentDataTag() << shaded;
    QVERIFY2(shaded > 1000, qPrintable(u"only %1 pixels of the bevel are shaded"_s.arg(shaded)));
}

// psd-zoo bevel/emboss.psd with the blend mode key of "Bevel Layer" changed
// to Multiply (the layer lies on a white background layer). The changed file
// has no composite of Photoshop's, so it is not compared with one: the
// export of it must draw the bevel in the blend wrapper, and the bevelled
// layer must render as it does in the export of the file as Photoshop wrote
// it, which pixels() compares with Photoshop.
void tst_QtQuickBevel::photoshopLayerInMultiply()
{
    const QString original = QStringLiteral(PSD_ZOO_DIR "/bevel/emboss.psd");
    QFile in(original);
    QVERIFY(in.open(QIODevice::ReadOnly));
    QByteArray bytes = in.readAll();
    // The blend mode signature and key of the layer records: the background
    // layer first, then "Bevel Layer"
    const qsizetype background = bytes.indexOf("8BIMnorm");
    QVERIFY(background > 0);
    const qsizetype bevelLayer = bytes.indexOf("8BIMnorm", background + 8);
    QVERIFY(bevelLayer > 0);
    bytes.replace(bevelLayer, 8, "8BIMmul ");
    const QString psd = m_fixtures.filePath(u"emboss_multiply.psd"_s);
    {
        QFile out(psd);
        QVERIFY(out.open(QIODevice::WriteOnly));
        QCOMPARE(out.write(bytes), bytes.size());
    }

    const QString dir = m_fixtures.filePath(u"emboss_multiply"_s);
    QList<QPsdExporterPlugin::UnsupportedAttribute> unsupported;
    QVERIFY(exportQtQuick(psd, dir, &unsupported));
    const QString qml = readFile(dir + "/MainWindow.ui.qml");
    QVERIFY2(qml.contains(u"fragmentShader: \"blend.frag.qsb\""_s), qPrintable(qml));
    QVERIFY2(qml.contains(u"property int blendMode: 0\n"_s), qPrintable(qml)); // Multiply
    QCOMPARE(qml.count(u"fragmentShader: \"bevel.frag.qsb\""_s), 2);
    QCOMPARE(bevelReports(unsupported), QStringList {});

    if (m_software)
        return; // no ShaderEffect: neither the blend nor the bevel is run
    const QString plainDir = m_fixtures.filePath(u"emboss_plain"_s);
    QVERIFY(exportQtQuick(original, plainDir));
    const QSize size = decode(original).size;
    const QImage blended = renderQml(dir + "/MainWindow.ui.qml", size);
    const QImage plain = renderQml(plainDir + "/MainWindow.ui.qml", size);
    if (blended.isNull() || plain.isNull())
        QSKIP("Cannot render the QML in this environment");
    int worst = 0;
    for (int y = 0; y < size.height(); ++y) {
        for (int x = 0; x < size.width(); ++x)
            worst = qMax(worst, channelDifference(blended.pixel(x, y), plain.pixel(x, y)));
    }
    QVERIFY2(worst <= 1, qPrintable(u"the Multiply layer differs from the Normal one by %1"_s.arg(worst)));
}

QTEST_MAIN(tst_QtQuickBevel)
#include "tst_psdexporter_qtquick_bevel.moc"
