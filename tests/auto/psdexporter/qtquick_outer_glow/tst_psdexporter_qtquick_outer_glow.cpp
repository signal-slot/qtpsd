// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyfixtures.h"

#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdSectionDividerSetting>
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
#include <QtQuick/QQuickView>
#include <QtQuick/QQuickWindow>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PF = PolicyFixtures;
using namespace PF::detail;
using Hint = QPsdExporterTreeItemModel::ExportHint;

// QtQuick draws Outer Glow (OrGl) natively with ShaderEffect passes of
// outerglow.frag.qsb behind the layer, blended with what lies below by
// blend.frag.qsb (QPsdQmlExporterPlugin::appendWithOuterGlow). This suite
// checks
//   - on the Photoshop-authored psd-zoo files with an outer glow: the
//     parameters in the QML against the descriptor qtpsd decodes, that nothing
//     is baked or reported, and, where the scene graph runs ShaderEffect, all
//     pixels against Photoshop's merged Image Data;
//   - on files written with QPsdWriter (no ground truth, never compared with
//     a Photoshop rendering): what is reported, and the glow against the
//     blend formula where the layer sits in groups, below adjustments, etc.
// The offscreen platform has the software scene graph, which runs no
// ShaderEffect: the pixel checks need e.g. xvfb with QT_QPA_PLATFORM=xcb.
// There the layers have to show as they are, without the glow.

namespace {

struct Glow
{
    QString layerName;
    QRect rect;
    QImage pixels;
    QHash<QByteArray, QVariant> data; // the OrGl descriptor

    double unit(const char *key) const { return data.value(key).value<QPsdUnitFloat>().value(); }
};

// The layers with an enabled OrGl descriptor
void findGlows(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent, QList<Glow> *glows)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *item = model.layerItem(index)) {
            const auto fx = item->record().additionalLayerInformation().value("lfx2").value<QPsdDescriptor>().data();
            const auto data = fx.value("OrGl").value<QPsdDescriptor>().data();
            if (fx.value("masterFXSwitch").toBool() && data.value("enab").toBool())
                glows->append({ item->name(), item->rect(), item->image(), data });
        }
        findGlows(model, index, glows);
    }
}

struct Export
{
    QString dir;
    QString qml;
    QStringList reported; // "layer: attribute"
    bool ok = false;

    // The QML of the glow passes: they come after those of a drop shadow
    QString glowQml() const { return qml.mid(qml.indexOf(u"id: _outerglow_"_s)); }
};

// effectMode: QPsdQmlExporterPlugin::EffectMode (NoGPU 0, Qt5Effects 1,
// EffectMaker 2, the default); the shared plugin is reset to EffectMaker.
// `hint` applies to the layer `hinted`
Export exportQtQuick(const QString &psd, const QString &dir, int effectMode = 2,
                     const QString &hinted = {}, const Hint &hint = {})
{
    Export result;
    result.dir = dir;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    for (int row = 0; !hinted.isEmpty() && row < model.rowCount({}); ++row) {
        const QModelIndex index = model.index(row, 0, {});
        if (model.layerItem(index)->name() == hinted)
            model.setLayerHint(index, hint);
    }
    auto *exporter = QPsdExporterPlugin::plugin("QtQuick");
    if (!exporter || !exporter->setProperty("effectMode", effectMode))
        return result;
    QDir().mkpath(dir);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    result.ok = exporter->exportTo(&model, dir, config);
    for (const auto &u : exporter->unsupportedAttributes())
        result.reported.append(u.layerName + u": "_s + u.attribute);
    exporter->setProperty("effectMode", 2);
    QFile file(dir + "/MainWindow.ui.qml");
    if (file.open(QIODevice::ReadOnly | QIODevice::Text))
        result.qml = QString::fromUtf8(file.readAll());
    return result;
}

// The distinct values of the "property <type> <name>: <value>" lines
QStringList values(const QString &qml, const QString &type, const QString &name)
{
    QStringList found;
    const QRegularExpression re(u"property %1 %2: ([^\\n]+)\\n"_s.arg(type, name));
    for (auto it = re.globalMatch(qml); it.hasNext();)
        found.append(it.next().captured(1));
    found.removeDuplicates();
    return found;
}

// The export as the scene graph shows it; null with `reason` when it cannot
// be shown. `software` is set when the software scene graph ran.
QImage render(const Export &e, const QSize &size, QString *reason, bool *software)
{
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(e.dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready) {
        *reason = u"QML cannot be loaded in this environment"_s;
        return {};
    }
    view.setColor(Qt::white);
    view.resize(size);
    view.show();
    if (!QTest::qWaitForWindowExposed(&view)) {
        *reason = u"the window is not exposed"_s;
        return {};
    }
    *software = view.rendererInterface()->graphicsApi() == QSGRendererInterface::Software;
    const QImage image = view.grabWindow().convertToFormat(QImage::Format_ARGB32);
    if (image.isNull())
        *reason = u"cannot grab the window"_s;
    return image;
}

int channelDistance(QRgb a, QRgb b)
{
    return qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))), qAbs(qBlue(a) - qBlue(b)));
}

QColor screened(const QColor &a, const QColor &b)
{
    return QColor::fromRgbF(1 - (1 - a.redF()) * (1 - b.redF()), 1 - (1 - a.greenF()) * (1 - b.greenF()),
                            1 - (1 - a.blueF()) * (1 - b.blueF()));
}

QColor mixed(const QColor &a, const QColor &b, double t)
{
    return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t, a.greenF() * (1 - t) + b.greenF() * t,
                            a.blueF() * (1 - t) + b.blueF() * t);
}

QVariant px(double v) { return unitFloat("#Pxl", v); }
QVariant pct(double v) { return unitFloat("#Prc", v); }

QVariant contour(double middle)
{
    const auto point = [](double x, double y) {
        return var(descriptor("CrPt", { { "Hrzn", x }, { "Vrtc", y } }));
    };
    return var(descriptor("ShpC", {
        { "Nm  ", u"Test"_s },
        { "Crv ", QVariantList { point(0, 0), point(128, middle), point(255, 255) } },
    }));
}

const QColor GlowColor(200, 40, 0);
const QColor Backdrop = PF::PixelLayerColor;

struct GlowSpec
{
    double spread = 100;    // percent
    double noise = 0;       // percent
    double curve = 128;     // contour value at 128; 128 is linear
    QByteArray mode = "Scrn";
    QByteArray technique = "SfBL";
    bool gradient = false;
    bool enabled = true;
};

// Sets members by name: designated initializers need C++20, which MSVC enforces
template <typename T, typename Set>
T with(const Set &set)
{
    T value;
    set(value);
    return value;
}

// A glow of full opacity and size 10: with the full spread a hard band that
// is 10 px wide
QVariant glowDescriptor(const GlowSpec &s = {})
{
    Items items {
        { "enab", s.enabled }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", s.mode) }, { "Opct", pct(100) },
        { "GlwT", enumValue("BETE", s.technique) }, { "Ckmt", px(s.spread) }, { "blur", px(10) },
        { "Nose", pct(s.noise) }, { "ShdN", pct(0) }, { "AntA", false },
        { "TrnS", contour(s.curve) }, { "Inpr", pct(100) },
    };
    if (s.gradient)
        items.append({ "Grad", var(descriptor("Grdn", { { "Nm  ", u"Test"_s } })) });
    else
        items.append({ "Clr ", rgb(GlowColor) });
    return var(descriptor("OrGl", items));
}

// A hard black shadow 30 px to the right
QVariant dropShadow()
{
    return var(descriptor("DrSh", {
        { "enab", true }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Nrml") }, { "Clr ", rgb(Qt::black) }, { "Opct", pct(100) },
        { "uglg", false }, { "lagl", unitFloat("#Ang", 180) }, { "Dstn", px(30) },
        { "Ckmt", px(0) }, { "blur", px(0) }, { "Nose", pct(0) }, { "AntA", false },
        { "TrnS", contour(128) }, { "layerConceals", true },
    }));
}

QVariant glowEffects(const GlowSpec &s = {})
{
    return effects({ { "OrGl", glowDescriptor(s) } });
}

const char Glowing[] = "Glowing";

// A white square with the effects
Layer glowingLayer(const QVariant &fx, QPsdBlend::Mode mode = QPsdBlend::Normal, quint8 opacity = 255)
{
    return makeLayer(Glowing, PF::FeatureRect, Qt::white,
                     { { "lyid", layerId(PF::FeatureLayerId) }, { "lfx2", fx } }, mode, opacity);
}

// With a fill opacity (iOpa)
Layer filled(Layer layer, quint8 fill)
{
    auto info = layer.record.additionalLayerInformation();
    info.insert("iOpa", QVariant::fromValue(fill));
    layer.record.setAdditionalLayerInformation(info);
    return layer;
}

// A white vector shape with the effects
Layer glowingShape(const QVariant &fx)
{
    return makeLayer(Glowing, PF::FeatureRect, QColor(), {
        { "lyid", layerId(2) }, { "lfx2", fx }, { "vmsk", rectangleVectorMask(PF::FeatureRect) },
        { "SoCo", var(descriptor("null", { { "Clr ", rgb(Qt::white) } })) } });
}

QList<Layer> group(const QByteArray &name, QHash<QByteArray, QVariant> info, const QList<Layer> &children,
                   QPsdBlend::Mode mode, quint8 opacity = 255)
{
    const auto divider = [](QPsdSectionDividerSetting::Type type, QPsdBlend::Mode key) {
        QPsdSectionDividerSetting s;
        s.setType(type);
        s.setKey(key);
        return QVariant::fromValue(s);
    };
    const Layer close = makeLayer("</Layer group>", QRect(), QColor(), {
        { "lyid", layerId(20) },
        { "lsct", divider(QPsdSectionDividerSetting::BoundingSectionDivider, QPsdBlend::Normal) } });
    info.insert("lyid", layerId(21));
    info.insert("lsct", divider(QPsdSectionDividerSetting::OpenFolder, mode));
    return QList<Layer> { close } + children + QList<Layer> { makeLayer(name, QRect(), QColor(), info, mode, opacity) };
}

QString glowReport(const char *attribute = "outer glow effect")
{
    return QLatin1StringView(Glowing) + u": "_s + QLatin1StringView(attribute);
}

const QPoint Center = PF::FeatureRect.center();
const QPoint InGlow(PF::FeatureRect.left() - 5, Center.y());   // 5 px from the edge
const QPoint BesideGlow(PF::FeatureRect.left() - 14, Center.y());

} // namespace

class tst_QtQuickOuterGlow : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void photoshopFiles_data();
    void photoshopFiles();
    void noGpuReports_data() { photoshopFiles_data(); }
    void noGpuReports();
    void composite_data() { photoshopFiles_data(); }
    void composite();
    void glowIsVisible();
    void reports_data();
    void reports();
    void clippedLayer();
    void hints();
    void touchAreaFillOpacity_data();
    void touchAreaFillOpacity();
    void fillFadedImage_data();
    void fillFadedImage();
    void shadowedShapeFillOpacity_data();
    void shadowedShapeFillOpacity();
    void scenes_data();
    void scenes();
    void soft();
    void rotatedText_data();
    void rotatedText();

private:
    QString zoo(const QString &name) const { return QStringLiteral(PSD_ZOO_DIR "/effect/") + name + u".psd"_s; }
    QString writeFixture(const QString &name, const QList<Layer> &layers)
    {
        return write(m_out.path(), name + u".psd"_s, QList<Layer> { pixelLayer() } + layers, mergedImage(), nullptr);
    }
    static QImage truth(const QString &psd)
    {
        QPsdParser parser;
        parser.load(psd);
        return QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                          parser.colorModeData(), parser.iccProfile())
            .convertToFormat(QImage::Format_ARGB32);
    }

    QTemporaryDir m_out;
};

void tst_QtQuickOuterGlow::initTestCase()
{
    if (!QFileInfo::exists(zoo(u"outer_glow"_s)))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    QVERIFY(m_out.isValid());
}

void tst_QtQuickOuterGlow::photoshopFiles_data()
{
    QTest::addColumn<QString>("name");
    QTest::newRow("outer_glow") << u"outer_glow"_s;
    QTest::newRow("outer_glow_spread") << u"outer_glow_spread"_s;
    QTest::newRow("combined_3") << u"combined_3"_s;
}

// Every pass has the parameters decoded from the file, nothing is baked and
// nothing is reported
void tst_QtQuickOuterGlow::photoshopFiles()
{
    QFETCH(QString, name);
    QPsdGuiLayerTreeItemModel guiModel;
    guiModel.load(zoo(name));
    QList<Glow> glows;
    findGlows(guiModel, {}, &glows);
    QCOMPARE(glows.size(), 1);
    const Glow &g = glows.first();
    const double size = g.unit("blur");
    const double spread = g.unit("Ckmt") / 100.0;
    const auto rgbc = g.data.value("Clr ").value<QPsdDescriptor>().data();
    const QColor color(qRound(rgbc.value("Rd  ").toDouble()), qRound(rgbc.value("Grn ").toDouble()),
                       qRound(rgbc.value("Bl  ").toDouble()));
    const QByteArray mode = g.data.value("Md  ").value<QPsdEnum>().value();
    qInfo() << name << "size" << size << "spread" << spread << "opacity" << g.unit("Opct")
            << "range" << g.unit("Inpr") << mode << color;
    QVERIFY(size > 0.0);
    QCOMPARE(mode, "Scrn"_ba);

    const Export e = exportQtQuick(zoo(name), m_out.filePath(name));
    QVERIFY(e.ok);
    QCOMPARE(e.reported, QStringList());

    const QString glow = e.glowQml();
    QCOMPARE(values(glow, u"int"_s, u"ogPass"_s),
             spread > 0 ? QStringList({ u"0"_s, u"1"_s, u"2"_s, u"3"_s }) : QStringList({ u"2"_s, u"3"_s }));
    const auto number = [](double v) { return QStringList(QString::number(v)); };
    QCOMPARE(values(glow, u"real"_s, u"spread"_s), number(size * spread));
    // (the same name is a uniform of innershadow.frag further down)
    QCOMPARE(values(glow, u"real"_s, u"blur"_s).first(), QString::number(size * (1.0 - spread)));
    QCOMPARE(values(glow, u"real"_s, u"range"_s), number(g.unit("Inpr") / 100.0));
    QCOMPARE(values(glow, u"real"_s, u"effectOpacity"_s), number(g.unit("Opct") / 100.0));
    QCOMPARE(values(glow, u"color"_s, u"effectColor"_s), QStringList(u"\"%1\""_s.arg(color.name())));
    // Screen, by the blend shader
    static const QRegularExpression blend(
        u"ShaderEffect \\{\\s*anchors\\.fill: parent\\s*fragmentShader: \"blend\\.frag\\.qsb\"\\s*"
        "property int blendMode: 1\\n\\s*property var background: _glow_bg_0\\n\\s*property var source: _glow_fg_0\\n"_s);
    QVERIFY2(e.qml.contains(blend), qPrintable(e.qml));
    QVERIFY(QFileInfo(e.dir + "/outerglow.frag.qsb").size() > 1000);
    QVERIFY(QFileInfo(e.dir + "/blend.frag.qsb").size() > 1000);

    // The layer's own Image and file; one image file per Image element
    static const QRegularExpression layerImage(u"Image \\{\\s*id: _og_0_layer\\n[^{}]*source: \"images/([^\"]+)\""_s);
    const auto match = layerImage.match(e.qml);
    QVERIFY2(match.hasMatch(), qPrintable(e.qml));
    QCOMPARE(QImage(e.dir + "/images/" + match.captured(1)).convertToFormat(QImage::Format_ARGB32),
             g.pixels.convertToFormat(QImage::Format_ARGB32));
    QCOMPARE(QDir(e.dir + "/images").entryList(QDir::Files).size(),
             e.qml.count(QRegularExpression(u"\\bImage \\{"_s)));
}

void tst_QtQuickOuterGlow::noGpuReports()
{
    QFETCH(QString, name);
    QPsdGuiLayerTreeItemModel guiModel;
    guiModel.load(zoo(name));
    QList<Glow> glows;
    findGlows(guiModel, {}, &glows);
    QCOMPARE(glows.size(), 1);
    const Export e = exportQtQuick(zoo(name), m_out.filePath(name + u"_nogpu"_s), 0);
    QVERIFY(e.ok);
    QVERIFY(!e.qml.contains(u"outerglow"_s) && !e.qml.contains(u"blend.frag"_s));
    QVERIFY(!QFileInfo::exists(e.dir + "/outerglow.frag.qsb"));
    QCOMPARE(e.reported.count(glows.first().layerName + u": outer glow effect"_s), 1);
}

// The whole document is what Photoshop composited
void tst_QtQuickOuterGlow::composite()
{
    QFETCH(QString, name);
    const QImage expected = truth(zoo(name));
    QVERIFY(!expected.isNull());
    const Export e = exportQtQuick(zoo(name), m_out.filePath(name + u"_composite"_s));
    QVERIFY(e.ok);
    QString reason;
    bool software = false;
    const QImage rendered = render(e, expected.size(), &reason, &software);
    if (rendered.isNull())
        QSKIP(qPrintable(reason));
    if (software && name == "combined_3"_L1)
        QSKIP("the software scene graph runs no ShaderEffect");
    // (the glow of the other two is invisible: Screen over white. The
    // software scene graph, which has no glow, shows the same)
    int worst = 0;
    for (int y = 0; y < expected.height(); ++y) {
        for (int x = 0; x < expected.width(); ++x)
            worst = qMax(worst, channelDistance(rendered.pixel(x, y), expected.pixel(x, y)));
    }
    qInfo() << name << "largest difference" << worst << "levels";
    QVERIFY2(worst <= 4, qPrintable(u"differs by %1 levels"_s.arg(worst)));
}

// combined_3 shows its glow over the drop shadow: without the glow the
// rendering is far from the composite there, so composite() does measure it
void tst_QtQuickOuterGlow::glowIsVisible()
{
    const QString psd = zoo(u"combined_3"_s);
    const QImage expected = truth(psd);
    Export e = exportQtQuick(psd, m_out.filePath(u"without_glow"_s));
    QVERIFY(e.ok);
    const QString opacity = u"property real effectOpacity: 0.6"_s;
    QVERIFY(e.glowQml().contains(opacity));
    QFile file(e.dir + "/MainWindow.ui.qml");
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QString(e.qml).replace(opacity, u"property real effectOpacity: 0"_s).toUtf8());
    file.close();
    QString reason;
    bool software = false;
    const QImage rendered = render(e, expected.size(), &reason, &software);
    if (rendered.isNull() || software)
        QSKIP("the shader does not run here");
    int off = 0;
    for (int y = 0; y < expected.height(); ++y) {
        for (int x = 0; x < expected.width(); ++x)
            off += channelDistance(rendered.pixel(x, y), expected.pixel(x, y)) > 20;
    }
    QVERIFY2(off > 500, qPrintable(QString::number(off)));
}

void tst_QtQuickOuterGlow::reports_data()
{
    QTest::addColumn<QVariant>("effect");
    QTest::addColumn<QString>("attribute"); // empty: nothing is reported
    QTest::addColumn<bool>("drawn");
    QTest::newRow("plain") << glowDescriptor() << QString() << true;
    QTest::newRow("disabled") << glowDescriptor(with<GlowSpec>([](auto &s) { s.enabled = false; })) << QString() << false;
    QTest::newRow("noise") << glowDescriptor(with<GlowSpec>([](auto &s) { s.noise = 20; })) << u"outer glow noise"_s << true;
    QTest::newRow("contour") << glowDescriptor(with<GlowSpec>([](auto &s) { s.curve = 20; })) << u"outer glow contour"_s << true;
    QTest::newRow("Precise") << glowDescriptor(with<GlowSpec>([](auto &s) { s.technique = "PrBL"; })) << u"outer glow technique Precise"_s << true;
    QTest::newRow("Dissolve") << glowDescriptor(with<GlowSpec>([](auto &s) { s.mode = "Dslv"; })) << u"outer glow effect"_s << false;
    QTest::newRow("gradient") << glowDescriptor(with<GlowSpec>([](auto &s) { s.gradient = true; })) << u"outer glow effect"_s << false;
}

// What the shader does not draw is reported by name, the rest is drawn
void tst_QtQuickOuterGlow::reports()
{
    QFETCH(QVariant, effect);
    QFETCH(QString, attribute);
    QFETCH(bool, drawn);
    const QString name = u"report_"_s + QString::fromLatin1(QTest::currentDataTag());
    const QString psd = writeFixture(name, { glowingLayer(effects({ { "OrGl", effect } })) });
    QVERIFY(!psd.isEmpty());
    for (int effectMode : { 1, 2 }) {
        const Export e = exportQtQuick(psd, m_out.filePath(name + QString::number(effectMode)), effectMode);
        QVERIFY(e.ok);
        QCOMPARE(e.qml.contains(u"outerglow.frag.qsb"_s), drawn);
        QCOMPARE(QFileInfo::exists(e.dir + "/outerglow.frag.qsb"), drawn);
        QCOMPARE(e.reported, attribute.isEmpty() ? QStringList()
                                                 : QStringList(glowReport(attribute.toLatin1().constData())));
    }
}

// The glow of a clipped layer would have to be clipped to the base as well
void tst_QtQuickOuterGlow::clippedLayer()
{
    const Layer base = makeLayer("Base", PF::FeatureRect, Qt::white, { { "lyid", layerId(30) } });
    Layer clipped = glowingLayer(glowEffects());
    clipped.record.setClipping(QPsdLayerRecord::NonBase);
    const Export e = exportQtQuick(writeFixture(u"clipped"_s, { base, clipped }), m_out.filePath(u"clipped"_s));
    QVERIFY(e.ok);
    QVERIFY(!e.qml.contains(u"outerglow"_s));
    QCOMPARE(e.reported, QStringList(glowReport()));
}

// The glow lies outside a component's file; a touch area keeps it
void tst_QtQuickOuterGlow::hints()
{
    const QString psd = writeFixture(u"hints"_s, { glowingLayer(glowEffects()) });
    Hint component;
    component.type = Hint::Component;
    component.componentName = u"Glower"_s;
    component.baseElement = Hint::Container;
    const Export c = exportQtQuick(psd, m_out.filePath(u"component"_s), 2, QLatin1StringView(Glowing), component);
    QVERIFY(c.ok);
    QCOMPARE(c.reported.count(glowReport()), 1);

    Hint touch;
    touch.type = Hint::Embed;
    touch.id = u"touch"_s;
    touch.baseElement = Hint::TouchArea;
    const Export t = exportQtQuick(psd, m_out.filePath(u"touch"_s), 2, QLatin1StringView(Glowing), touch);
    QVERIFY(t.ok);
    QCOMPARE(t.reported, QStringList());
    QVERIFY(t.qml.contains(u"property alias touch: touch\n"_s));
    QString reason;
    bool software = false;
    const QImage rendered = render(t, QSize(PF::CanvasWidth, PF::CanvasHeight), &reason, &software);
    if (rendered.isNull())
        QSKIP(qPrintable(reason));
    QCOMPARE(QColor(rendered.pixel(Center)), QColor(Qt::white));
    if (!software)
        QVERIFY(channelDistance(rendered.pixel(InGlow), screened(Backdrop, GlowColor).rgb()) <= 2);
}

void tst_QtQuickOuterGlow::touchAreaFillOpacity_data()
{
    QTest::addColumn<int>("fill");
    QTest::newRow("fill 0") << 0;
    QTest::newRow("fill 128") << 128;
}

// The element in a touch area fades once, its glow not at all
void tst_QtQuickOuterGlow::touchAreaFillOpacity()
{
    QFETCH(int, fill);
    const QString name = u"touchfill%1"_s.arg(fill);
    const QString psd = writeFixture(name, { filled(glowingLayer(glowEffects()), fill) });
    Hint touch;
    touch.type = Hint::Embed;
    touch.id = u"touch"_s;
    touch.baseElement = Hint::TouchArea;
    const Export e = exportQtQuick(psd, m_out.filePath(name), 2, QLatin1StringView(Glowing), touch);
    QVERIFY(e.ok);
    QCOMPARE(e.reported, QStringList());
    QString reason;
    bool software = false;
    const QImage rendered = render(e, QSize(PF::CanvasWidth, PF::CanvasHeight), &reason, &software);
    if (rendered.isNull())
        QSKIP(qPrintable(reason));
    QVERIFY(channelDistance(rendered.pixel(Center), mixed(Backdrop, Qt::white, fill / 255.0).rgb()) <= 2);
    if (!software)
        QVERIFY(channelDistance(rendered.pixel(InGlow), screened(Backdrop, GlowColor).rgb()) <= 2);
}

void tst_QtQuickOuterGlow::fillFadedImage_data()
{
    QTest::addColumn<int>("fill");
    QTest::addColumn<QByteArray>("key");
    QTest::addColumn<QVariant>("effect");
    const QVariant overlay = var(descriptor("SoFi", {
        { "enab", true }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Nrml") }, { "Opct", pct(100) }, { "Clr ", rgb(Qt::red) } }));
    for (const int fill : { 0, 128 }) {
        const QByteArray suffix = " fill " + QByteArray::number(fill);
        QTest::newRow(("drop shadow" + suffix).constData()) << fill << "DrSh"_ba << dropShadow();
        QTest::newRow(("stroke" + suffix).constData()) << fill << "FrFX"_ba << stroke(Qt::red, 4.0);
        QTest::newRow(("color overlay" + suffix).constData()) << fill << "SoFi"_ba << overlay;
    }
}

// The picture of an image layer with these effects has the fill opacity in
// its alpha, so the glow is left out and reported. The rest is exported as
// for the layer without a glow: its drop shadow does not move or change.
void tst_QtQuickOuterGlow::fillFadedImage()
{
    QFETCH(int, fill);
    QFETCH(QByteArray, key);
    QFETCH(QVariant, effect);
    const QString name = u"faded_%1%2"_s.arg(QLatin1StringView(key)).arg(fill);
    const auto exported = [&](const QString &suffix, const QVariant &fx, quint8 fillOpacity) {
        return exportQtQuick(writeFixture(name + suffix, { filled(glowingLayer(fx), fillOpacity) }),
                             m_out.filePath(name + suffix));
    };
    const QVariant both = effects({ { "OrGl", glowDescriptor() }, { key, effect } });
    const Export plain = exported(u"_plain"_s, effects({ { key, effect } }), fill);
    const Export e = exported(u"_glow"_s, both, fill);
    QVERIFY(plain.ok && e.ok);
    QCOMPARE(e.qml, plain.qml);
    QCOMPARE(e.reported.count(glowReport()), 1);
    QCOMPARE(e.reported.size(), plain.reported.size() + 1);
    // At the full fill opacity the glow is drawn
    const Export full = exported(u"_full"_s, both, 255);
    QVERIFY(full.ok);
    QVERIFY(full.qml.contains(u"outerglow.frag.qsb"_s));
    QCOMPARE(full.reported.count(glowReport()), 0);
}

void tst_QtQuickOuterGlow::shadowedShapeFillOpacity_data()
{
    touchAreaFillOpacity_data();
}

// A shape has no picture: its glow and its drop shadow ignore the fill opacity
void tst_QtQuickOuterGlow::shadowedShapeFillOpacity()
{
    QFETCH(int, fill);
    const QString name = u"shadowedshape%1"_s.arg(fill);
    const Export e = exportQtQuick(writeFixture(name, { filled(glowingShape(effects({
        { "OrGl", glowDescriptor() }, { "DrSh", dropShadow() } })), fill) }), m_out.filePath(name));
    QVERIFY(e.ok);
    QCOMPARE(e.reported, QStringList());
    QString reason;
    bool software = false;
    const QImage rendered = render(e, QSize(PF::CanvasWidth, PF::CanvasHeight), &reason, &software);
    if (rendered.isNull() || software)
        QSKIP("the shader does not run here");
    QVERIFY(channelDistance(rendered.pixel(InGlow), screened(Backdrop, GlowColor).rgb()) <= 2);
    QVERIFY(channelDistance(rendered.pixel(PF::FeatureRect.right() + 20, Center.y()), qRgb(0, 0, 0)) <= 2);
}

using Scene = QList<Layer>;
Q_DECLARE_METATYPE(Scene)

void tst_QtQuickOuterGlow::scenes_data()
{
    QTest::addColumn<Scene>("layers");
    QTest::addColumn<QColor>("inGlow");  // 5 px outside the glowing square
    QTest::addColumn<QColor>("beside");  // 14 px outside of it
    QTest::addColumn<QColor>("center");
    QTest::addColumn<QStringList>("reported");
    QTest::addColumn<bool>("software"); // the software scene graph shows the same but the glow

    const QColor white(Qt::white);
    const QColor screen = screened(Backdrop, GlowColor);
    const auto multiply = [](const QColor &a, const QColor &b) {
        return QColor::fromRgbF(a.redF() * b.redF(), a.greenF() * b.greenF(), a.blueF() * b.blueF());
    };
    const QStringList none;

    QTest::newRow("Screen") << Scene { glowingLayer(glowEffects()) } << screen << Backdrop << white << none << true;
    QTest::newRow("Normal") << Scene { glowingLayer(glowEffects(with<GlowSpec>([](auto &s) { s.mode = "Nrml"; }))) }
                            << GlowColor << Backdrop << white << none << true;
    QTest::newRow("Multiply") << Scene { glowingLayer(glowEffects(with<GlowSpec>([](auto &s) { s.mode = "Mltp"; }))) }
                              << multiply(Backdrop, GlowColor) << Backdrop << white << none << true;
    // The layer fades with its glow, which does not show through the layer
    const double half = 128 / 255.0;
    QTest::newRow("opacity") << Scene { glowingLayer(glowEffects(), QPsdBlend::Normal, 128) }
                             << mixed(Backdrop, screen, half) << Backdrop << mixed(Backdrop, white, half)
                             << none << true;
    QTest::newRow("blended layer") << Scene { glowingLayer(glowEffects(), QPsdBlend::Multiply) }
                                   << screen << Backdrop << Backdrop << none << false;

    // The fill opacity fades the layer's pixels, not the glow, and the glow
    // stays knocked out where the layer covers it
    const Layer content = makeLayer("Child", PF::FeatureRect, Qt::white, { { "lyid", layerId(32) } });
    for (const int fill : { 0, 128 }) {
        const auto row = [fill](const char *kind) {
            return QByteArray(kind) + " fill " + QByteArray::number(fill);
        };
        const QColor faded = mixed(Backdrop, white, fill / 255.0);
        QTest::newRow(row("image").constData())
            << Scene { filled(glowingLayer(glowEffects()), fill) } << screen << Backdrop << faded << none << true;
        QTest::newRow(row("Normal glow").constData())
            << Scene { filled(glowingLayer(glowEffects(with<GlowSpec>([](auto &s) { s.mode = "Nrml"; }))), fill) }
            << GlowColor << Backdrop << faded << none << true;
        QTest::newRow(row("opacity and").constData())
            << Scene { filled(glowingLayer(glowEffects(), QPsdBlend::Normal, 128), fill) }
            << mixed(Backdrop, screen, half) << Backdrop << mixed(Backdrop, faded, half) << none << true;
        QTest::newRow(row("shape").constData())
            << Scene { filled(glowingShape(glowEffects()), fill) } << screen << Backdrop << faded << none << true;
        QTest::newRow(row("group").constData())
            << group(Glowing, { { "lfx2", glowEffects() }, { "iOpa", QVariant::fromValue(quint8(fill)) } },
                     { content }, QPsdBlend::Normal)
            << screen << Backdrop << faded << none << true;
    }

    // A vector shape, and an image layer with a vector mask
    QTest::newRow("shape") << Scene { glowingShape(glowEffects()) }
                           << screen << Backdrop << white << none << true;
    QTest::newRow("vector mask") << Scene { makeLayer(Glowing, QRect(10, 50, 140, 100), Qt::white, {
        { "lyid", layerId(2) }, { "lfx2", glowEffects() }, { "vmsk", rectangleVectorMask(PF::FeatureRect) } }) }
                                 << screen << Backdrop << white << none << false;

    // What lies below a glow keeps its own layer effects
    const Layer shadowed = makeLayer("Shadowed", QRect(5, 90, 26, 20).translated(-24, 0), Qt::red,
                                     { { "lyid", layerId(31) }, { "lfx2", effects({ { "DrSh", dropShadow() } }) } });
    QTest::newRow("shadow below") << Scene { shadowed, glowingLayer(glowEffects()) }
                                  << screen << QColor(Qt::black) << white << none << false;

    // Groups: a glow blends with what lies below a pass-through group, and
    // only with the content of an isolated one
    const Scene inside { glowingLayer(glowEffects()) };
    QTest::newRow("pass through") << group("Group", {}, inside, QPsdBlend::PassThrough)
                                  << screen << Backdrop << white << none << true;
    QTest::newRow("isolated") << group("Group", {}, inside, QPsdBlend::Normal)
                              << GlowColor << Backdrop << white << none << true;
    // The Item of a faded pass-through group has no backdrop
    QTest::newRow("faded pass through") << group("Group", {}, inside, QPsdBlend::PassThrough, 128)
                                        << Backdrop << Backdrop << mixed(Backdrop, white, half)
                                        << QStringList(glowReport()) << true;
    QTest::newRow("Normal glow, faded pass through")
        << group("Group", {}, { glowingLayer(glowEffects(with<GlowSpec>([](auto &s) { s.mode = "Nrml"; }))) }, QPsdBlend::PassThrough, 128)
        << mixed(Backdrop, GlowColor, half) << Backdrop << mixed(Backdrop, white, half) << none << true;
    // The glow of a group follows its content
    const Layer child = makeLayer("Child", PF::FeatureRect, Qt::white, { { "lyid", layerId(32) } });
    for (const auto mode : { QPsdBlend::Normal, QPsdBlend::PassThrough }) {
        QTest::newRow(mode == QPsdBlend::Normal ? "glowing group" : "glowing pass-through group")
            << group(Glowing, { { "lfx2", glowEffects() } }, { child }, mode)
            << screen << Backdrop << white << none << true;
    }
    // ... unless the group has no Item, for its layers to blend with the backdrop
    const Layer blended = makeLayer("Child", PF::FeatureRect, Qt::white, { { "lyid", layerId(32) } }, QPsdBlend::Multiply);
    QTest::newRow("glowing pass-through group with a blended layer")
        << group(Glowing, { { "lfx2", glowEffects() } }, { blended }, QPsdBlend::PassThrough)
        << Backdrop << Backdrop << Backdrop << QStringList(glowReport()) << false;

    // An adjustment (Invert) applies to the blended glow
    const auto inverted = [](const QColor &c) { return QColor(255 - c.red(), 255 - c.green(), 255 - c.blue()); };
    Layer invert = makeLayer("Invert", QRect(), QColor(), { { "lyid", layerId(33) }, { "nvrt", QByteArray() } });
    invert.record.setFlags(0x18);
    QTest::newRow("below an adjustment") << Scene { glowingLayer(glowEffects()), invert }
                                         << inverted(screen) << inverted(Backdrop) << QColor(Qt::black)
                                         << none << false;
}

void tst_QtQuickOuterGlow::scenes()
{
    QFETCH(Scene, layers);
    QFETCH(QColor, inGlow);
    QFETCH(QColor, beside);
    QFETCH(QColor, center);
    QFETCH(QStringList, reported);
    const QString name = u"scene_"_s + QString::fromLatin1(QTest::currentDataTag()).remove(u',').replace(u' ', u'_');
    const QString psd = writeFixture(name, layers);
    QVERIFY(!psd.isEmpty());
    const Export e = exportQtQuick(psd, m_out.filePath(name));
    QVERIFY(e.ok);
    QCOMPARE(e.reported, reported);

    QString reason;
    bool software = false;
    const QImage rendered = render(e, QSize(PF::CanvasWidth, PF::CanvasHeight), &reason, &software);
    if (rendered.isNull())
        QSKIP(qPrintable(reason));
    if (software) {
        QFETCH(bool, software);
        if (!software)
            QSKIP("needs ShaderEffect");
        inGlow = beside;
    }
    const struct { QPoint at; QColor expected; } points[] = {
        { InGlow, inGlow }, { BesideGlow, beside }, { Center, center },
    };
    for (const auto &p : points) {
        QVERIFY2(channelDistance(rendered.pixel(p.at), p.expected.rgb()) <= 2,
                 qPrintable(u"(%1, %2) is %3, not %4\n%5"_s.arg(p.at.x()).arg(p.at.y())
                                .arg(QColor(rendered.pixel(p.at)).name(), p.expected.name(), e.qml)));
    }
}

// Without a spread the glow falls off over the size, alike on all sides. The
// layer's own drop shadow lies below the glow and keeps its place.
void tst_QtQuickOuterGlow::soft()
{
    const QString psd = writeFixture(u"soft"_s, { glowingLayer(effects({
        { "OrGl", glowDescriptor(with<GlowSpec>([](auto &s) { s.spread = 0; })) }, { "DrSh", dropShadow() } })) });
    const Export e = exportQtQuick(psd, m_out.filePath(u"soft"_s));
    QVERIFY(e.ok);
    QCOMPARE(e.reported, QStringList());
    QVERIFY(!e.qml.contains(u"MultiEffect {"_s)); // no second shadow
    QString reason;
    bool software = false;
    const QImage rendered = render(e, QSize(PF::CanvasWidth, PF::CanvasHeight), &reason, &software);
    if (rendered.isNull() || software)
        QSKIP("the shader does not run here");
    const QRect r = PF::FeatureRect;
    int last = 256;
    for (int i = 1; i <= 12; ++i) {
        const int left = qRed(rendered.pixel(r.left() - i, Center.y()));
        QVERIFY2(left < last || i > 10, qPrintable(u"%1 px: %2"_s.arg(i).arg(left)));
        last = left;
        QVERIFY(qAbs(left - qRed(rendered.pixel(Center.x(), r.top() - i))) <= 1);
        QVERIFY(qAbs(left - qRed(rendered.pixel(Center.x(), r.bottom() + i))) <= 1);
    }
    QCOMPARE(last, Backdrop.red());
    // To the right the shadow is below the glow
    const QColor right(rendered.pixel(r.right() + 1, Center.y()));
    QVERIFY2(right.red() > 60 && right.red() < GlowColor.red() && right.blue() <= 1, qPrintable(right.name()));
    QVERIFY(channelDistance(rendered.pixel(r.right() + 20, Center.y()), qRgb(0, 0, 0)) <= 1);
    QVERIFY(channelDistance(rendered.pixel(r.right() + 32, Center.y()), Backdrop.rgb()) <= 1);
}

void tst_QtQuickOuterGlow::rotatedText_data()
{
    QTest::addColumn<int>("fill");
    QTest::newRow("fill 255") << 255;
    QTest::newRow("fill 128") << 128;
    QTest::newRow("fill 0") << 0;
}

// The glow follows rotated text, out of its unrotated box, whatever the fill
// opacity of the text
void tst_QtQuickOuterGlow::rotatedText()
{
    QFETCH(int, fill);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    auto tysh = typeTool(QString::fromLatin1(PF::TextContent), QPointF(), bounds).value<QPsdTypeToolObjectSetting>();
    const double c = qCos(qDegreesToRadians(60.0));
    const double s = qSin(qDegreesToRadians(60.0));
    tysh.setTransform({ c, s, -s, c, 90.0, 60.0 }); // reads downwards
    const QRect rect(84, 55, 70, 90);
    const Layer text = makeLayer(Glowing, rect, QColor(), {
        { "lyid", layerId(2) }, { "lfx2", glowEffects(with<GlowSpec>([](auto &s) { s.mode = "Nrml"; })) },
        { "TySh", QVariant::fromValue(tysh) } });
    // The ink is looked up at the full fill opacity
    QImage opaque;
    QImage rendered;
    for (const auto &[image, opacity] : { std::pair(&opaque, 255), std::pair(&rendered, fill) }) {
        const QString name = u"rotated%1_%2"_s.arg(fill).arg(opacity);
        const Export e = exportQtQuick(writeFixture(name, { filled(text, opacity) }), m_out.filePath(name));
        QVERIFY(e.ok);
        QCOMPARE(e.reported, QStringList());
        QString reason;
        bool software = false;
        *image = render(e, QSize(PF::CanvasWidth, PF::CanvasHeight), &reason, &software);
        if (image->isNull() || software)
            QSKIP("the shader does not run here");
    }
    const auto extent = [](const QImage &image, const std::function<bool(QRgb)> &match) {
        QRect box;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (match(image.pixel(x, y)))
                    box |= QRect(x, y, 1, 1);
            }
        }
        return box;
    };
    const QRect ink = extent(opaque, [](QRgb p) { return channelDistance(p, qRgb(20, 60, 220)) <= 40; });
    const QRect glow = extent(rendered, [](QRgb p) { return channelDistance(p, GlowColor.rgb()) <= 2; });
    qInfo() << "ink" << ink << "glow" << glow;
    if (ink.isEmpty())
        QSKIP("no font to draw the text with");
    QVERIFY(ink.height() > ink.width());
    const QRect expected = ink.adjusted(-10, -10, 10, 10);
    for (int d : { glow.left() - expected.left(), glow.top() - expected.top(),
                   glow.right() - expected.right(), glow.bottom() - expected.bottom() })
        QVERIFY2(qAbs(d) <= 2, qPrintable(QString::number(d)));
}

QTEST_MAIN(tst_QtQuickOuterGlow)
#include "tst_psdexporter_qtquick_outer_glow.moc"
