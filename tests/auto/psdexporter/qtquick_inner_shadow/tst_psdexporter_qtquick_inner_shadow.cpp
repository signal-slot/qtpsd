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

// QtQuick draws Inner Shadow (IrSh) natively with ShaderEffect passes of
// innershadow.frag.qsb as a layer.effect of the layer
// (QPsdQmlExporterPlugin::applyInnerShadows). This suite checks
//   - on the Photoshop-authored psd-zoo files effect/inner_shadow.psd and
//     effect/combined_3.psd: the parameters in the QML against the descriptor
//     qtpsd decodes, that nothing is baked, what is reported, and, where the
//     scene graph runs ShaderEffect, the pixels inside the layer against
//     Photoshop's merged Image Data;
//   - on files written with QPsdWriter (no ground truth, never compared with
//     a Photoshop rendering): choke, what is reported, the order of the
//     effects, and that a shadow survives in the sources of a blend shader.
// The offscreen platform has the software scene graph, which runs no
// ShaderEffect: the pixel checks need e.g. xvfb with QT_QPA_PLATFORM=xcb. A
// group is checked there too: it has to show without its shadow.

namespace {

struct Shadow
{
    QString layerName;
    QRect rect;
    QImage pixels;
    QHash<QByteArray, QVariant> data; // the IrSh descriptor
    qreal globalAngle = 0;

    double unit(const char *key) const { return data.value(key).value<QPsdUnitFloat>().value(); }
};

// The layers with an enabled IrSh descriptor
void findShadows(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent, QList<Shadow> *shadows)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *item = model.layerItem(index)) {
            const auto fx = item->record().additionalLayerInformation().value("lfx2").value<QPsdDescriptor>().data();
            const auto data = fx.value("IrSh").value<QPsdDescriptor>().data();
            if (fx.value("masterFXSwitch").toBool() && data.value("enab").toBool())
                shadows->append({ item->name(), item->rect(), item->image(), data, model.globalLightAngle() });
        }
        findShadows(model, index, shadows);
    }
}

struct Export
{
    QString dir;
    QString qml;
    QStringList reported; // "layer: attribute"
    bool ok = false;
};

// effectMode: QPsdQmlExporterPlugin::EffectMode (NoGPU 0, Qt5Effects 1,
// EffectMaker 2, the default); the shared plugin is reset to EffectMaker
Export exportQtQuick(const QString &psd, const QString &dir, int effectMode = 2)
{
    Export result;
    result.dir = dir;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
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

// The value of every "property <type> <name>: <value>" line of the shadow passes
QStringList passValues(const QString &qml, const QString &type, const QString &name)
{
    QStringList values;
    const QRegularExpression re(u"property %1 %2: ([^\\n]+)\\n"_s.arg(type, name));
    for (auto it = re.globalMatch(qml); it.hasNext();)
        values.append(it.next().captured(1));
    return values;
}

// The export as the scene graph shows it; null with `reason` when it cannot
// run the shader. With `software` the software scene graph, which shows the
// layers without their shadow, is fine too and is set to true when it ran.
QImage render(const Export &e, const QSize &size, QString *reason, bool *software = nullptr)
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
    const bool isSoftware = view.rendererInterface()->graphicsApi() == QSGRendererInterface::Software;
    if (software)
        *software = isSoftware;
    if (isSoftware && !software) {
        *reason = u"the software scene graph runs no ShaderEffect"_s;
        return {};
    }
    const QImage image = view.grabWindow().convertToFormat(QImage::Format_ARGB32);
    if (image.isNull())
        *reason = u"cannot grab the window"_s;
    return image;
}

int channelDistance(QRgb a, QRgb b)
{
    return qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))), qAbs(qBlue(a) - qBlue(b)));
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

struct ShadowSpec
{
    double choke = 0;       // percent
    double noise = 0;       // percent
    double curve = 128;     // contour value at 128; 128 is linear
    QByteArray mode = "Nrml";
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

// A black inner shadow of full opacity, no distance, size 10
QVariant innerShadow(const ShadowSpec &s = {})
{
    return var(descriptor("IrSh", {
        { "enab", s.enabled }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", s.mode) }, { "Clr ", rgb(Qt::black) },
        { "Opct", pct(100) }, { "uglg", false }, { "lagl", unitFloat("#Ang", 120) },
        { "Dstn", px(0) }, { "Ckmt", px(s.choke) }, { "blur", px(10) },
        { "Nose", pct(s.noise) }, { "AntA", false }, { "TrnS", contour(s.curve) },
    }));
}

// A black inner glow of full opacity that is a hard band 10 px wide
QVariant innerGlow()
{
    return var(descriptor("IrGl", {
        { "enab", true }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Nrml") }, { "Clr ", rgb(Qt::black) }, { "Opct", pct(100) },
        { "GlwT", enumValue("BETE", "SfBL") }, { "Ckmt", px(100) }, { "blur", px(10) },
        { "Nose", pct(0) }, { "ShdN", pct(0) }, { "AntA", false },
        { "Inpr", pct(50) }, { "glwS", enumValue("IGSr", "SrcE") },
    }));
}

QVariant colorOverlay(const QColor &color)
{
    return var(descriptor("SoFi", {
        { "enab", true }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Nrml") }, { "Clr ", rgb(color) }, { "Opct", pct(100) },
    }));
}

QVariant satin()
{
    return var(descriptor("ChFX", {
        { "enab", true }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Nrml") }, { "Clr ", rgb(Qt::green) },
        { "Opct", pct(100) }, { "AntA", true }, { "Invr", true },
        { "lagl", unitFloat("#Ang", 19) }, { "Dstn", px(11) }, { "blur", px(14) },
    }));
}

QVariant layerEffects(const Items &items)
{
    Items all { { "Scl ", pct(100) }, { "masterFXSwitch", true } };
    return var(descriptor("null", all + items));
}

const char FeatureLayerName[] = "Shadowed";

// A white square with the effects over the common pixel layer
Layer featureLayer(const QVariant &effects, QPsdBlend::Mode mode = QPsdBlend::Normal)
{
    return makeLayer(FeatureLayerName, PF::FeatureRect, Qt::white,
                     { { "lyid", layerId(PF::FeatureLayerId) }, { "lfx2", effects } }, mode);
}

// A group with the effects around `children`
QList<Layer> featureGroup(const QVariant &effects, const QList<Layer> &children, QPsdBlend::Mode mode)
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
    const Layer group = makeLayer(FeatureLayerName, QRect(), QColor(), {
        { "lyid", layerId(21) }, { "lfx2", effects },
        { "lsct", divider(QPsdSectionDividerSetting::OpenFolder, mode) } }, mode);
    return QList<Layer> { close } + children + QList<Layer> { group };
}

} // namespace

class tst_QtQuickInnerShadow : public QObject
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
    void reports_data();
    void reports();
    void layerKinds_data();
    void layerKinds();
    void groups_data();
    void groups();
    void choke();
    void drawOrder();
    void blendSources_data();
    void blendSources();

private:
    QString zoo(const QString &name) const { return QStringLiteral(PSD_ZOO_DIR "/effect/") + name + u".psd"_s; }
    QString writeFixture(const QString &name, const QList<Layer> &layers)
    {
        return write(m_out.path(), name + u".psd"_s, QList<Layer> { pixelLayer() } + layers, mergedImage(), nullptr);
    }

    QTemporaryDir m_out;
};

void tst_QtQuickInnerShadow::initTestCase()
{
    if (!QFileInfo::exists(zoo(u"inner_shadow"_s)))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    QVERIFY(m_out.isValid());
}

void tst_QtQuickInnerShadow::photoshopFiles_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<QStringList>("omitted"); // reported although shaders run
    QTest::newRow("inner_shadow") << u"inner_shadow"_s << QStringList();
    QTest::newRow("combined_3") << u"combined_3"_s << QStringList();
}

// Every pass has the parameters decoded from the file, nothing is baked
void tst_QtQuickInnerShadow::photoshopFiles()
{
    QFETCH(QString, name);
    QFETCH(QStringList, omitted);
    QPsdGuiLayerTreeItemModel guiModel;
    guiModel.load(zoo(name));
    QList<Shadow> shadows;
    findShadows(guiModel, {}, &shadows);
    QCOMPARE(shadows.size(), 1);
    const Shadow &s = shadows.first();
    const double size = s.unit("blur");
    const double distance = s.unit("Dstn");
    const double angle = s.data.value("uglg").toBool() ? s.globalAngle : s.unit("lagl");
    const auto rgbc = s.data.value("Clr ").value<QPsdDescriptor>().data();
    const QColor color(qRound(rgbc.value("Rd  ").toDouble()), qRound(rgbc.value("Grn ").toDouble()),
                       qRound(rgbc.value("Bl  ").toDouble()));
    qInfo() << name << "size" << size << "distance" << distance << "angle" << angle
            << "global light" << s.data.value("uglg") << "opacity" << s.unit("Opct") << color;
    QVERIFY(size > 0.0 && distance > 0.0);
    QCOMPARE(s.unit("Ckmt"), 0.0);
    QCOMPARE(s.data.value("Md  ").value<QPsdEnum>().value(), "Mltp"_ba);

    const Export e = exportQtQuick(zoo(name), m_out.filePath(name));
    QVERIFY(e.ok);

    // The layer.effect of the layer, the topmost one: an outer glow and a
    // drop shadow below it have passes of their own
    const QString shadowQml = e.qml.mid(e.qml.indexOf(u"layer.effect: "_s));
    // No choke: the horizontal pass and the final one
    QCOMPARE(e.qml.count(u"fragmentShader: \"innershadow.frag.qsb\""_s), 2);
    QCOMPARE(passValues(shadowQml, u"int"_s, u"isPass"_s), QStringList({ u"3"_s, u"2"_s }));
    QCOMPARE(passValues(shadowQml, u"real"_s, u"blur"_s), QStringList(2, QString::number(size)));
    QCOMPARE(passValues(shadowQml, u"real"_s, u"choke"_s), QStringList(2, u"0"_s));
    QCOMPARE(passValues(shadowQml, u"real"_s, u"shadowOpacity"_s),
             QStringList(2, QString::number(s.unit("Opct") / 100.0)));
    QCOMPARE(passValues(shadowQml, u"color"_s, u"shadowColor"_s), QStringList(2, u"\"%1\""_s.arg(color.name())));
    QCOMPARE(passValues(shadowQml, u"int"_s, u"blendMode"_s), QStringList(2, u"0"_s)); // Multiply
    // Away from the light, in whole pixels
    const int dx = qRound(-qCos(qDegreesToRadians(angle)) * distance);
    const int dy = qRound(qSin(qDegreesToRadians(angle)) * distance);
    QCOMPARE(passValues(shadowQml, u"vector2d"_s, u"offset"_s),
             QStringList(2, u"Qt.vector2d(%1, %2)"_s.arg(dx).arg(dy)));
    QCOMPARE(passValues(shadowQml, u"var"_s, u"image"_s), QStringList({ u"_is_0_p2_tex"_s, u"parent.source"_s }));
    QVERIFY(QFileInfo(e.dir + "/innershadow.frag.qsb").size() > 1000);

    // The effect belongs to the layer's own Image, whose file is the
    // layer's own pixels
    static const QRegularExpression layerImage(
        u"Image \\{[^{}]*layer\\.enabled: GraphicsInfo\\.api !== GraphicsInfo\\.Software\\n"
        "[^{}]*source: \"images/([^\"]+)\"[^{}]*layer\\.effect: ShaderEffect \\{\\s*fragmentShader: \"innershadow"_s);
    const auto match = layerImage.match(e.qml);
    QVERIFY2(match.hasMatch(), qPrintable(e.qml));
    QCOMPARE(QImage(e.dir + "/images/" + match.captured(1)).convertToFormat(QImage::Format_ARGB32),
             s.pixels.convertToFormat(QImage::Format_ARGB32));
    // One image file per Image element: none was made for the effect
    QCOMPARE(QDir(e.dir + "/images").entryList(QDir::Files).size(),
             e.qml.count(QRegularExpression(u"\\bImage \\{"_s)));

    QStringList expected;
    for (const QString &attribute : omitted)
        expected.append(s.layerName + u": "_s + attribute);
    QCOMPARE(e.reported, expected);
}

void tst_QtQuickInnerShadow::noGpuReports()
{
    QFETCH(QString, name);
    QPsdGuiLayerTreeItemModel guiModel;
    guiModel.load(zoo(name));
    QList<Shadow> shadows;
    findShadows(guiModel, {}, &shadows);
    QCOMPARE(shadows.size(), 1);
    const Export e = exportQtQuick(zoo(name), m_out.filePath(name + u"_nogpu"_s), 0);
    QVERIFY(e.ok);
    QVERIFY(!e.qml.contains(u"innershadow"_s));
    QVERIFY(!QFileInfo::exists(e.dir + "/innershadow.frag.qsb"));
    QVERIFY2(e.reported.contains(shadows.first().layerName + u": inner shadow effect"_s),
             qPrintable(e.reported.join(u", "_s)));
}

// The layer with its shadow is what Photoshop composited
void tst_QtQuickInnerShadow::composite()
{
    QFETCH(QString, name);
    QPsdGuiLayerTreeItemModel guiModel;
    guiModel.load(zoo(name));
    QList<Shadow> shadows;
    findShadows(guiModel, {}, &shadows);
    QCOMPARE(shadows.size(), 1);
    const Shadow &s = shadows.first();

    QPsdParser parser;
    parser.load(zoo(name));
    const QImage truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile())
                             .convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!truth.isNull());
    const QImage own = s.pixels.convertToFormat(QImage::Format_ARGB32);

    // Only the pixels the layer covers fully: an outer effect shows in the others
    int shadowed = 0;
    QList<QPoint> covered;
    for (int y = 0; y < own.height(); ++y) {
        for (int x = 0; x < own.width(); ++x) {
            const QPoint p = s.rect.topLeft() + QPoint(x, y);
            if (qAlpha(own.pixel(x, y)) != 255 || !truth.rect().contains(p))
                continue;
            covered.append(p);
            shadowed += channelDistance(own.pixel(x, y), truth.pixel(p)) > 10;
        }
    }
    QVERIFY2(shadowed > 100, "Photoshop's composite shows no inner shadow");

    const Export e = exportQtQuick(zoo(name), m_out.filePath(name + u"_composite"_s));
    QVERIFY(e.ok);
    QString reason;
    const QImage rendered = render(e, truth.size(), &reason);
    if (rendered.isNull())
        QSKIP(qPrintable(reason));
    int worst = 0;
    for (const QPoint &p : std::as_const(covered))
        worst = qMax(worst, channelDistance(rendered.pixel(p), truth.pixel(p)));
    qInfo() << name << covered.size() << "pixels, largest difference" << worst << "levels";
    QVERIFY2(worst <= 3, qPrintable(u"differs by %1 levels"_s.arg(worst)));
}

void tst_QtQuickInnerShadow::reports_data()
{
    QTest::addColumn<QVariant>("effect");
    QTest::addColumn<QString>("attribute"); // empty: nothing is reported
    QTest::addColumn<bool>("drawn");
    QTest::newRow("plain") << innerShadow() << QString() << true;
    QTest::newRow("disabled") << innerShadow(with<ShadowSpec>([](auto &s) { s.enabled = false; })) << QString() << false;
    QTest::newRow("choke") << innerShadow(with<ShadowSpec>([](auto &s) { s.choke = 50; })) << QString() << true;
    QTest::newRow("noise") << innerShadow(with<ShadowSpec>([](auto &s) { s.noise = 20; })) << u"inner shadow noise"_s << true;
    QTest::newRow("contour") << innerShadow(with<ShadowSpec>([](auto &s) { s.curve = 20; })) << u"inner shadow contour"_s << true;
    QTest::newRow("Dissolve") << innerShadow(with<ShadowSpec>([](auto &s) { s.mode = "Dslv"; })) << u"inner shadow blend mode Dissolve"_s << true;
}

// What the shader does not draw is reported by name, the rest is drawn
void tst_QtQuickInnerShadow::reports()
{
    QFETCH(QVariant, effect);
    QFETCH(QString, attribute);
    QFETCH(bool, drawn);
    const QString name = u"report_"_s + QString::fromLatin1(QTest::currentDataTag());
    const QString psd = writeFixture(name, { featureLayer(layerEffects({ { "IrSh", effect } })) });
    QVERIFY(!psd.isEmpty());
    const Export e = exportQtQuick(psd, m_out.filePath(name));
    QVERIFY(e.ok);
    QCOMPARE(e.qml.contains(u"innershadow.frag.qsb"_s), drawn);
    QCOMPARE(QFileInfo::exists(e.dir + "/innershadow.frag.qsb"), drawn);
    QCOMPARE(e.reported, attribute.isEmpty() ? QStringList()
                                             : QStringList(QLatin1StringView(FeatureLayerName) + u": "_s + attribute));
}

void tst_QtQuickInnerShadow::layerKinds_data()
{
    QTest::addColumn<bool>("text");
    QTest::newRow("shape") << false;
    QTest::newRow("text") << true;
}

// Shape and text layers carry the effect as an image layer does
void tst_QtQuickInnerShadow::layerKinds()
{
    QFETCH(bool, text);
    QHash<QByteArray, QVariant> info {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "lfx2", layerEffects({ { "IrSh", innerShadow() } }) },
    };
    QRect rect = PF::FeatureRect;
    if (text) {
        const QPointF origin(40, 100);
        const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
        rect = bounds.translated(origin).toAlignedRect();
        info.insert("TySh", typeTool(QString::fromLatin1(PF::TextContent), origin, bounds));
    } else {
        info.insert("SoCo", var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } })));
        info.insert("vmsk", rectangleVectorMask(PF::FeatureRect));
    }
    const QString name = text ? u"kind_text"_s : u"kind_shape"_s;
    const QString psd = writeFixture(name, { makeLayer(FeatureLayerName, rect, QColor(), info) });
    QVERIFY(!psd.isEmpty());
    const Export e = exportQtQuick(psd, m_out.filePath(name));
    QVERIFY(e.ok);
    const QRegularExpression element(u"\\b%1 \\{[^{}]*layer\\.effect: ShaderEffect \\{\\s*fragmentShader: \"innershadow"_s
                                         .arg(text ? u"Text"_s : u"Rectangle"_s));
    QVERIFY2(e.qml.contains(element), qPrintable(e.qml));
    QVERIFY2(e.reported.isEmpty(), qPrintable(e.reported.join(u", "_s)));
    const Export noGpu = exportQtQuick(psd, m_out.filePath(name + u"_nogpu"_s), 0);
    QVERIFY(noGpu.ok);
    QCOMPARE(noGpu.reported, QStringList(QLatin1StringView(FeatureLayerName) + u": inner shadow effect"_s));
}

void tst_QtQuickInnerShadow::groups_data()
{
    QTest::addColumn<QPsdBlend::Mode>("mode");         // of the group
    QTest::addColumn<QPsdBlend::Mode>("childMode");
    QTest::addColumn<bool>("glow"); // an inner glow, which has the same guard
    for (const bool glow : { false, true }) {
        const QByteArray effect = glow ? "glow, " : "shadow, ";
        QTest::newRow(effect + "normal") << QPsdBlend::Normal << QPsdBlend::Normal << glow;
        QTest::newRow(effect + "pass through") << QPsdBlend::PassThrough << QPsdBlend::Normal << glow;
        QTest::newRow(effect + "blended group") << QPsdBlend::Multiply << QPsdBlend::Normal << glow;
        QTest::newRow(effect + "blended child") << QPsdBlend::Normal << QPsdBlend::Multiply << glow;
    }
}

// A group carries the effect of its content on its own Item. The software
// scene graph cannot run the layer.effect: it has to be off there, or the
// whole group is blank
void tst_QtQuickInnerShadow::groups()
{
    QFETCH(QPsdBlend::Mode, mode);
    QFETCH(QPsdBlend::Mode, childMode);
    QFETCH(bool, glow);
    const QList<Layer> children {
        makeLayer("Backdrop", PF::FeatureRect, Qt::white, { { "lyid", layerId(22) } }),
        makeLayer("Child", PF::FeatureRect, Qt::red, { { "lyid", layerId(23) } }, childMode),
    };
    const QString name = u"group_"_s + QString::fromLatin1(QTest::currentDataTag()).remove(u',').replace(u' ', u'_');
    const QVariant fx = layerEffects(glow ? Items { { "IrGl", innerGlow() } }
                                          : Items { { "IrSh", innerShadow(with<ShadowSpec>([](auto &s) { s.choke = 100; })) } });
    const QString psd = writeFixture(name, featureGroup(fx, children, mode));
    QVERIFY(!psd.isEmpty());
    const Export e = exportQtQuick(psd, m_out.filePath(name));
    QVERIFY(e.ok);
    QVERIFY2(e.reported.isEmpty(), qPrintable(e.reported.join(u", "_s)));

    // The element with the layer.effect is the one with the guard
    const QString shader = glow ? u"\"innerglow.frag.qsb\""_s : u"\"innershadow.frag.qsb\""_s;
    const QStringList lines = e.qml.split(u'\n');
    int effects = 0;
    for (int i = 0; i + 1 < lines.size(); ++i) {
        if (!lines.at(i).contains(u"layer.effect: ShaderEffect {"_s)
            || !lines.at(i + 1).contains(shader))
            continue;
        ++effects;
        const auto depth = [](const QString &line) { return line.size() - line.trimmed().size(); };
        const auto level = depth(lines.at(i));
        QString enabled;
        for (int j = i - 1; j >= 0 && depth(lines.at(j)) >= level; --j) {
            if (depth(lines.at(j)) == level && lines.at(j).trimmed().startsWith(u"layer.enabled: "_s))
                enabled = lines.at(j).trimmed();
        }
        QVERIFY2(enabled == u"layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software"_s, qPrintable(e.qml));
    }
    QCOMPARE(effects, 1);

    QString reason;
    bool software = false;
    const QImage rendered = render(e, QSize(PF::CanvasWidth, PF::CanvasHeight), &reason, &software);
    if (rendered.isNull())
        QSKIP(qPrintable(reason));
    // (neither blend shader runs on the software scene graph)
    if (software && (mode == QPsdBlend::Multiply || childMode == QPsdBlend::Multiply))
        QSKIP("the software scene graph runs no blend shader");
    // Red, or red times the pixel layer when the group is blended
    const QColor center(rendered.pixel(PF::FeatureRect.center()));
    QVERIFY2(center.red() >= PF::PixelLayerColor.red() - 1 && center.green() <= 1 && center.blue() <= 1,
             qPrintable(center.name()));
    if (software)
        return;
    const QColor edge(rendered.pixel(PF::FeatureRect.left() + 2, PF::FeatureRect.center().y()));
    QVERIFY2(channelDistance(edge.rgb(), qRgb(0, 0, 0)) <= 1, qPrintable(edge.name()));
}

// A choke of 100 % turns the whole size into a hard band along the edge
void tst_QtQuickInnerShadow::choke()
{
    const QString psd = writeFixture(u"choke"_s, { featureLayer(layerEffects({ { "IrSh", innerShadow(with<ShadowSpec>([](auto &s) { s.choke = 100; })) } })) });
    QVERIFY(!psd.isEmpty());
    const Export e = exportQtQuick(psd, m_out.filePath(u"choke"_s));
    QVERIFY(e.ok);
    QCOMPARE(passValues(e.qml, u"int"_s, u"isPass"_s), QStringList({ u"3"_s, u"0"_s, u"1"_s, u"2"_s }));
    QCOMPARE(passValues(e.qml, u"real"_s, u"choke"_s), QStringList(4, u"10"_s));
    QCOMPARE(passValues(e.qml, u"real"_s, u"blur"_s), QStringList(4, u"0"_s));

    QString reason;
    const QImage rendered = render(e, QSize(PF::CanvasWidth, PF::CanvasHeight), &reason);
    if (rendered.isNull())
        QSKIP(qPrintable(reason));
    const QRect r = PF::FeatureRect;
    const QPoint c = r.center();
    for (int i : { 0, 5, 8, 11, 20 }) {
        const int expected = i < 10 ? 0 : 255;
        for (const QPoint &p : { QPoint(r.left() + i, c.y()), QPoint(r.right() - i, c.y()),
                                 QPoint(c.x(), r.top() + i), QPoint(c.x(), r.bottom() - i) })
            QVERIFY2(qAbs(qGreen(rendered.pixel(p)) - expected) <= 1,
                     qPrintable(u"%1 px from the edge: %2"_s.arg(i).arg(QColor(rendered.pixel(p)).name())));
    }
}

// The shadow lies above the colour overlay and satin of the layer
void tst_QtQuickInnerShadow::drawOrder()
{
    const QString psd = writeFixture(u"order"_s, { featureLayer(layerEffects({
        { "IrSh", innerShadow(with<ShadowSpec>([](auto &s) { s.choke = 100; })) }, { "SoFi", colorOverlay(Qt::red) }, { "ChFX", satin() } })) });
    QVERIFY(!psd.isEmpty());
    const Export e = exportQtQuick(psd, m_out.filePath(u"order"_s));
    QVERIFY(e.ok);
    // A layer.effect nested in another one is applied after it
    const auto overlayAt = e.qml.indexOf(u"coloroverlay.frag.qsb"_s);
    const auto satinAt = e.qml.indexOf(u"satin.frag.qsb"_s);
    const auto shadowAt = e.qml.indexOf(u"innershadow.frag.qsb"_s);
    QVERIFY(overlayAt >= 0 && satinAt > overlayAt && shadowAt > satinAt);

    QString reason;
    const QImage rendered = render(e, QSize(PF::CanvasWidth, PF::CanvasHeight), &reason);
    if (rendered.isNull())
        QSKIP(qPrintable(reason));
    const QPoint edge(PF::FeatureRect.left() + 2, PF::FeatureRect.center().y());
    QVERIFY2(channelDistance(rendered.pixel(edge), qRgb(0, 0, 0)) <= 1,
             qPrintable(QColor(rendered.pixel(edge)).name()));
    QVERIFY(qGreen(rendered.pixel(PF::FeatureRect.center())) > 200); // the satin
}

void tst_QtQuickInnerShadow::blendSources_data()
{
    QTest::addColumn<bool>("blended"); // the shadowed layer is the blended one
    QTest::newRow("below a blended layer") << false;
    QTest::newRow("on the blended layer") << true;
}

// The blend shader's sources are stripped of layer effects; an inner shadow
// is not reported, so it has to stay
void tst_QtQuickInnerShadow::blendSources()
{
    QFETCH(bool, blended);
    const QVariant effects = layerEffects({ { "IrSh", innerShadow(with<ShadowSpec>([](auto &s) { s.choke = 100; })) } });
    QList<Layer> layers { featureLayer(effects, blended ? QPsdBlend::Multiply : QPsdBlend::Normal) };
    if (!blended) // white: Multiply shows what is below
        layers.append(makeLayer(PF::MultiplyLayerName, PF::FeatureRect, Qt::white,
                                { { "lyid", layerId(3) } }, QPsdBlend::Multiply));
    const QString name = blended ? u"blend_self"_s : u"blend_above"_s;
    const QString psd = writeFixture(name, layers);
    QVERIFY(!psd.isEmpty());
    const Export e = exportQtQuick(psd, m_out.filePath(name));
    QVERIFY(e.ok);
    QVERIFY(e.qml.contains(u"blend.frag.qsb"_s));
    QVERIFY(e.qml.contains(u"innershadow.frag.qsb"_s));
    QVERIFY2(e.reported.isEmpty(), qPrintable(e.reported.join(u", "_s)));

    QString reason;
    const QImage rendered = render(e, QSize(PF::CanvasWidth, PF::CanvasHeight), &reason);
    if (rendered.isNull())
        QSKIP(qPrintable(reason));
    const QPoint edge(PF::FeatureRect.left() + 2, PF::FeatureRect.center().y());
    QVERIFY2(channelDistance(rendered.pixel(edge), qRgb(0, 0, 0)) <= 1,
             qPrintable(QColor(rendered.pixel(edge)).name()));
    const QRgb inside = blended ? PF::PixelLayerColor.rgb() : qRgb(255, 255, 255);
    QVERIFY2(channelDistance(rendered.pixel(PF::FeatureRect.center()), inside) <= 2,
             qPrintable(QColor(rendered.pixel(PF::FeatureRect.center())).name()));
}

QTEST_MAIN(tst_QtQuickInnerShadow)
#include "tst_psdexporter_qtquick_inner_shadow.moc"
