// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/qpsdblend.h>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QCborMap>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtQuick/QQuickView>
#include <QtQuick/QQuickWindow>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;

// QtQuick draws Inner Glow (IrGl) natively with two ShaderEffect passes of
// innerglow.frag.qsb, the final one as the first layer.effect of the glowing
// layer (QPsdQmlExporterPlugin::applyInnerGlow). This suite checks on the
// Photoshop-authored psd-zoo files effect/inner_glow.psd (edge source) and
// effect/inner_glow_center.psd (centre source) that
//   - Photoshop's merged Image Data shows a glow the layer pixels do not
//     have (so the export has to draw it),
//   - the exported QML carries both passes on the glowing layer with the
//     size, choke, colour, opacity, source and blend mode qtpsd decoded,
//   - the layer image is exported as the layer's own pixels (nothing baked),
//   - the glow is no longer reported as left out, and still is in NoGPU,
//   - on the software scene graph (no ShaderEffect) the layer stays visible.
// The software renderer of offscreen in-process tests cannot run the shader,
// so the score against the Photoshop composite is measured only by
// scripts/measure_exporter_similarity.sh --exporters qtquick (100 for both
// files on Xvfb + Mesa when this suite was written).

namespace {

struct Glow
{
    QString layerName;
    QRect rect;
    QImage pixels;   // the layer's decoded pixels
    QCborMap record; // QPsdAbstractLayerItem::innerGlow()
};

// The one layer of the document with an inner glow
bool findGlowLayer(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent, Glow *glow, int *count)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && !item->innerGlow().isEmpty()) {
            ++*count;
            glow->layerName = item->name();
            glow->rect = item->rect();
            glow->pixels = item->image();
            glow->record = item->innerGlow();
        }
        findGlowLayer(model, index, glow, count);
    }
    return *count == 1;
}

// Index of a blend mode in innerglow.frag (the numbering of blend.frag)
int shaderBlendIndex(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::Multiply:    return 0;
    case QPsdBlend::Screen:      return 1;
    case QPsdBlend::Overlay:     return 2;
    case QPsdBlend::LinearDodge: return 12;
    default:                     return -1;
    }
}

struct Export
{
    QString dir;
    QString qml;
    QList<QPsdExporterPlugin::UnsupportedAttribute> unsupported;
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
    result.unsupported = exporter->unsupportedAttributes();
    exporter->setProperty("effectMode", 2);
    QFile file(dir + "/MainWindow.ui.qml");
    if (file.open(QIODevice::ReadOnly))
        result.qml = QString::fromUtf8(file.readAll());
    return result;
}

bool reported(const Export &e, const QString &layer, const QString &attribute)
{
    for (const auto &u : e.unsupported) {
        if (u.layerName == layer && u.attribute == attribute)
            return true;
    }
    return false;
}

int channelDistance(QRgb a, QRgb b)
{
    return qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))), qAbs(qBlue(a) - qBlue(b)));
}

// The value of "property <type> <name>: <value>" lines in the QML
QStringList propertyValues(const QString &qml, const QString &type, const QString &name)
{
    QStringList values;
    const QRegularExpression re(u"property %1 %2: ([^\\n]+)\\n"_s.arg(type, name));
    for (auto it = re.globalMatch(qml); it.hasNext();)
        values.append(it.next().captured(1));
    return values;
}

} // namespace

class tst_QtQuickInnerGlow : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void nativeGlow_data();
    void nativeGlow();
    void noGpuReports();
    void disabledGlowNotDrawn();
    void softwareFallback();

private:
    QString m_zoo;
    QTemporaryDir m_out;
};

void tst_QtQuickInnerGlow::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/effect");
    if (!QFileInfo::exists(m_zoo + "/inner_glow_center.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    QVERIFY(m_out.isValid());
}

void tst_QtQuickInnerGlow::nativeGlow_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<bool>("center");
    QTest::newRow("inner_glow (edge)") << u"inner_glow"_s << false;
    QTest::newRow("inner_glow_center") << u"inner_glow_center"_s << true;
}

void tst_QtQuickInnerGlow::nativeGlow()
{
    QFETCH(QString, name);
    QFETCH(bool, center);
    const QString psd = m_zoo + "/" + name + ".psd";

    // The glow as qtpsd decodes it from the Photoshop-authored file
    QPsdGuiLayerTreeItemModel guiModel;
    guiModel.load(psd);
    Glow glow;
    int count = 0;
    QVERIFY2(findGlowLayer(guiModel, {}, &glow, &count), qPrintable(u"%1 glow layers"_s.arg(count)));
    QVERIFY(!glow.pixels.isNull());
    QCOMPARE(glow.record.value("center"_L1).toBool(), center);
    const double size = glow.record.value("size"_L1).toDouble();
    const double choke = glow.record.value("choke"_L1).toDouble();
    const double opacity = glow.record.value("opacity"_L1).toDouble();
    const QColor color(glow.record.value("color"_L1).toString());
    const auto mode = QPsdBlend::from(glow.record.value("mode"_L1).toString().toLatin1());
    QVERIFY(size > 0.0);
    QVERIFY(opacity > 0.0);
    QVERIFY(color.isValid());
    qInfo().noquote() << name << "layer" << glow.layerName << "size" << size << "choke" << choke
                      << "opacity" << opacity << "color" << color.name()
                      << "mode" << glow.record.value("mode"_L1).toString();

    // Photoshop's merged composite has the glow where the layer pixels have
    // none: at the layer centre for the centre source, just inside the edge
    // for the edge source
    QPsdParser parser;
    parser.load(psd);
    const QImage truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile())
                             .convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!truth.isNull());
    const QPoint probe = center ? glow.rect.center() : QPoint(glow.rect.left() + 1, glow.rect.center().y());
    const QImage layerPixels = glow.pixels.convertToFormat(QImage::Format_ARGB32);
    const QRgb layerPixel = layerPixels.pixel(probe - glow.rect.topLeft());
    QCOMPARE(qAlpha(layerPixel), 255);
    QVERIFY2(channelDistance(truth.pixel(probe), layerPixel) > 30,
             qPrintable(u"Photoshop %1 vs layer %2"_s.arg(QColor(truth.pixel(probe)).name(),
                                                          QColor(layerPixel).name())));

    const Export e = exportQtQuick(psd, m_out.filePath(name));
    QVERIFY(e.ok);
    QVERIFY(!e.qml.isEmpty());

    // Both passes, with the decoded parameters (sizes are in item pixels;
    // the export is at the document size)
    QCOMPARE(e.qml.count(u"fragmentShader: \"innerglow.frag.qsb\""_s), 2);
    QCOMPARE(propertyValues(e.qml, u"int"_s, u"igPass"_s), QStringList({ u"1"_s, u"0"_s }));
    QCOMPARE(propertyValues(e.qml, u"real"_s, u"center"_s), QStringList(2, center ? u"1"_s : u"0"_s));
    QCOMPARE(propertyValues(e.qml, u"real"_s, u"size"_s), QStringList(2, QString::number(size)));
    QCOMPARE(propertyValues(e.qml, u"real"_s, u"choke"_s),
             QStringList(2, QString::number(center ? 0.0 : choke / 100.0)));
    QCOMPARE(propertyValues(e.qml, u"real"_s, u"glowOpacity"_s), QStringList(2, QString::number(opacity)));
    QCOMPARE(propertyValues(e.qml, u"color"_s, u"glowColor"_s), QStringList(2, u"\"%1\""_s.arg(color.name())));
    QVERIFY2(shaderBlendIndex(mode) >= 0 || mode == QPsdBlend::Normal, "blend mode not covered by this test");
    QCOMPARE(propertyValues(e.qml, u"int"_s, u"blendMode"_s),
             QStringList(2, QString::number(shaderBlendIndex(mode))));
    // The horizontal pass reads the layer texture and is rendered into a
    // float texture the final pass reads
    QVERIFY(e.qml.contains(u"format: ShaderEffectSource.RGBA32F"_s));
    QVERIFY(e.qml.contains(u"property var image: _ig_0_h_tex"_s));

    // The glow is the layer.effect of the glowing layer's own Image, which
    // keeps the layer.effect off on the software scene graph
    static const QRegularExpression layerImage(
        u"Image \\{[^{}]*layer\\.enabled: GraphicsInfo\\.api !== GraphicsInfo\\.Software\\n"
        "[^{}]*source: \"images/([^\"]+)\"[^{}]*layer\\.effect: ShaderEffect \\{"_s);
    const auto match = layerImage.match(e.qml);
    QVERIFY2(match.hasMatch(), qPrintable(e.qml));
    const QString imageFile = e.dir + "/images/" + match.captured(1);

    // Nothing baked: the image is the layer's own pixels, without the glow
    const QImage exported = QImage(imageFile).convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(exported.size(), layerPixels.size());
    QCOMPARE(exported.pixel(probe - glow.rect.topLeft()), layerPixel);
    QCOMPARE(exported, layerPixels);
    const QStringList images = QDir(e.dir + "/images").entryList(QDir::Files);
    for (const QString &file : images) {
        QVERIFY2(!file.contains("_baked"_L1), qPrintable(file));
        QVERIFY2(file != "merged.png"_L1, qPrintable(file));
    }

    // The shader is shipped with the export
    QFileInfo shader(e.dir + "/innerglow.frag.qsb");
    QVERIFY(shader.exists());
    QVERIFY(shader.size() > 1000);

    // Drawn, so not reported; both files use a linear contour, no noise or
    // jitter, the technique Softer and the range each profile reproduces,
    // so no inner glow attribute is left out
    for (const auto &u : e.unsupported)
        QVERIFY2(!u.attribute.startsWith("inner glow"_L1), qPrintable(u.layerName + ": "_L1 + u.attribute));
}

void tst_QtQuickInnerGlow::noGpuReports()
{
    // NoGPU has no ShaderEffect: the glow is left out and reported
    for (const QString name : { u"inner_glow"_s, u"inner_glow_center"_s }) {
        const QString psd = m_zoo + "/" + name + ".psd";
        QPsdGuiLayerTreeItemModel guiModel;
        guiModel.load(psd);
        Glow glow;
        int count = 0;
        QVERIFY(findGlowLayer(guiModel, {}, &glow, &count));
        const Export e = exportQtQuick(psd, m_out.filePath(name + "_nogpu"_L1), 0);
        QVERIFY(e.ok);
        QVERIFY(!e.qml.contains(u"innerglow.frag.qsb"_s));
        QVERIFY(!QFileInfo::exists(e.dir + "/innerglow.frag.qsb"));
        QVERIFY2(reported(e, glow.layerName, u"inner glow effect"_s), qPrintable(name));
    }
}

void tst_QtQuickInnerGlow::disabledGlowNotDrawn()
{
    // drop_shadow.psd carries a disabled IrGl descriptor: no glow is drawn
    const QString psd = m_zoo + "/drop_shadow.psd";
    QPsdGuiLayerTreeItemModel guiModel;
    guiModel.load(psd);
    Glow glow;
    int count = 0;
    findGlowLayer(guiModel, {}, &glow, &count);
    QCOMPARE(count, 0);
    // after an export that drew one, so the shader flag is reset
    QVERIFY(exportQtQuick(m_zoo + "/inner_glow.psd", m_out.filePath(u"before_disabled"_s)).ok);
    const Export e = exportQtQuick(psd, m_out.filePath(u"drop_shadow"_s));
    QVERIFY(e.ok);
    QVERIFY(!e.qml.contains(u"innerglow.frag.qsb"_s));
    QVERIFY(!QFileInfo::exists(e.dir + "/innerglow.frag.qsb"));
}

void tst_QtQuickInnerGlow::softwareFallback()
{
    const QString psd = m_zoo + "/inner_glow_center.psd";
    QPsdGuiLayerTreeItemModel guiModel;
    guiModel.load(psd);
    Glow glow;
    int count = 0;
    QVERIFY(findGlowLayer(guiModel, {}, &glow, &count));
    const Export e = exportQtQuick(psd, m_out.filePath(u"software"_s));
    QVERIFY(e.ok);

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(e.dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    view.setColor(Qt::white);
    view.show();
    QTRY_VERIFY(view.isExposed());
    if (view.rendererInterface()->graphicsApi() != QSGRendererInterface::Software)
        QSKIP("Not the software scene graph: the glow shader runs (scored by measure_exporter_similarity.sh)");
    const QImage grabbed = view.grabWindow().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!grabbed.isNull());
    // The layer.effect is off: the layer shows as is instead of going blank
    const QPoint probe = glow.rect.center();
    const QRgb layerPixel = glow.pixels.convertToFormat(QImage::Format_ARGB32).pixel(probe - glow.rect.topLeft());
    QVERIFY2(channelDistance(grabbed.pixel(probe), layerPixel) <= 2,
             qPrintable(u"rendered %1, layer %2"_s.arg(QColor(grabbed.pixel(probe)).name(),
                                                       QColor(layerPixel).name())));
}

QTEST_MAIN(tst_QtQuickInnerGlow)
#include "tst_psdexporter_qtquick_inner_glow.moc"
