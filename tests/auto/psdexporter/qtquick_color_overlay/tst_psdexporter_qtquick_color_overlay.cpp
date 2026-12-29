// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/qpsdblend.h>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;

// A Normal-mode Color Overlay (SoFi) replaces the colour of the layer pixels
// and keeps their alpha. QtQuick's MultiEffect.colorization multiplies the
// colour by the pixel luminance (grey 128 under #ff0080 became (128,0,64)
// where Photoshop's merged Image Data has (255,0,128)), so the export draws
// the overlay with a ShaderEffect running coloroverlay.frag.qsb as the
// layer.effect of the layer. This suite checks on the Photoshop-authored
// psd-zoo files effect/color_overlay.psd and effect/multiple_effects.psd:
//   - Photoshop's merged composite has the overlay colour on the layer pixels
//     (not a luminance tint), decoded by qtpsd,
//   - the exported QML has no MultiEffect colorization, carries the overlay
//     colour and opacity, and ships the shader,
//   - the layer image is the layer's own pixels (nothing baked).
// The score against the composite is measured by
// scripts/measure_exporter_similarity.sh --exporters qtquick: the software
// scene graph of in-process tests cannot run the shader.

namespace {

struct Overlay
{
    QString layerName;
    QRect rect;
    QImage pixels;
    QColor color;
    qreal opacity = 1.0;
};

bool findOverlay(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent, Overlay *overlay, int *count)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item) {
            for (const QVariant &effect : item->effects()) {
                if (!effect.canConvert<QPsdSofiEffect>())
                    continue;
                const auto sofi = effect.value<QPsdSofiEffect>();
                if (sofi.blendMode() != QPsdBlend::Mode::Normal)
                    continue;
                ++*count;
                overlay->layerName = item->name();
                overlay->rect = item->rect();
                overlay->pixels = item->image();
                overlay->color = QColor(sofi.nativeColor());
                overlay->opacity = sofi.opacity();
            }
        }
        findOverlay(model, index, overlay, count);
    }
    return *count == 1;
}

int channelDistance(QRgb a, QRgb b)
{
    return qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))), qAbs(qBlue(a) - qBlue(b)));
}

} // namespace

class tst_QtQuickColorOverlay : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void colorReplacement_data();
    void colorReplacement();
    void qt5EffectsKeepOverlay();

private:
    QString m_zoo;
    QTemporaryDir m_out;
};

void tst_QtQuickColorOverlay::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/effect");
    if (!QFileInfo::exists(m_zoo + "/color_overlay.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    QVERIFY(m_out.isValid());
}

void tst_QtQuickColorOverlay::colorReplacement_data()
{
    QTest::addColumn<QString>("name");
    QTest::newRow("color_overlay") << u"color_overlay"_s;
    QTest::newRow("multiple_effects") << u"multiple_effects"_s;
}

void tst_QtQuickColorOverlay::colorReplacement()
{
    QFETCH(QString, name);
    const QString psd = m_zoo + "/" + name + ".psd";

    QPsdGuiLayerTreeItemModel guiModel;
    guiModel.load(psd);
    Overlay overlay;
    int count = 0;
    QVERIFY2(findOverlay(guiModel, {}, &overlay, &count), qPrintable(u"%1 overlays"_s.arg(count)));
    QVERIFY(overlay.color.isValid());
    QVERIFY(!overlay.pixels.isNull());

    // Photoshop's composite: the overlay colour on the layer's opaque pixels,
    // at full opacity independent of the pixel luminance
    QPsdParser parser;
    parser.load(psd);
    const QImage truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile())
                             .convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!truth.isNull());
    const QImage layerPixels = overlay.pixels.convertToFormat(QImage::Format_ARGB32);
    const QPoint probe = overlay.rect.center();
    const QRgb layerPixel = layerPixels.pixel(probe - overlay.rect.topLeft());
    QCOMPARE(qAlpha(layerPixel), 255);
    if (qFuzzyCompare(overlay.opacity, 1.0)) {
        // what the shader outputs for this pixel: the colour, not colour * luminance
        QVERIFY2(channelDistance(truth.pixel(probe), overlay.color.rgb()) <= 6,
                 qPrintable(u"Photoshop %1 vs overlay %2"_s.arg(QColor(truth.pixel(probe)).name(),
                                                                overlay.color.name())));
        QVERIFY2(channelDistance(truth.pixel(probe), layerPixel) > 30,
                 "the layer pixels must differ from the overlaid composite");
    }

    // The export
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    auto *exporter = QPsdExporterPlugin::plugin("QtQuick");
    QVERIFY(exporter);
    QVERIFY(exporter->setProperty("effectMode", 2));
    const QString dir = m_out.filePath(name);
    QDir().mkpath(dir);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, dir, config));
    exporter->setProperty("effectMode", 2);
    QFile file(dir + "/MainWindow.ui.qml");
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString qml = QString::fromUtf8(file.readAll());

    QVERIFY2(!qml.contains(u"colorization"_s), "MultiEffect colorization tints by luminance");
    QCOMPARE(qml.count(u"fragmentShader: \"coloroverlay.frag.qsb\""_s), 1);
    QVERIFY2(qml.contains(u"property color overlayColor: \"%1\""_s.arg(overlay.color.name())), qPrintable(qml));
    QVERIFY2(qml.contains(u"property real overlayOpacity: %1"_s.arg(overlay.opacity)), qPrintable(qml));
    QVERIFY(QFileInfo(dir + "/coloroverlay.frag.qsb").size() > 500);

    // Nothing baked: every image is a decoded layer, none is the overlaid
    // result or the merged composite
    const QStringList images = QDir(dir + "/images").entryList(QDir::Files);
    QVERIFY(!images.isEmpty());
    for (const QString &imageName : images) {
        QVERIFY2(!imageName.contains("_baked"_L1), qPrintable(imageName));
        QVERIFY2(imageName != "merged.png"_L1, qPrintable(imageName));
    }
    QRegularExpression re(u"source: \"images/([^\"]+)\""_s);
    bool foundLayerImage = false;
    for (auto it = re.globalMatch(qml); it.hasNext();) {
        const QImage image = QImage(dir + "/images/" + it.next().captured(1)).convertToFormat(QImage::Format_ARGB32);
        if (image == layerPixels)
            foundLayerImage = true;
    }
    QVERIFY2(foundLayerImage, "the layer's own pixels are exported unmodified");
}

void tst_QtQuickColorOverlay::qt5EffectsKeepOverlay()
{
    // The Qt5Compat path (GE.ColorOverlay) is unchanged
    const QString psd = m_zoo + "/color_overlay.psd";
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    auto *exporter = QPsdExporterPlugin::plugin("QtQuick");
    QVERIFY(exporter->setProperty("effectMode", 1));
    const QString dir = m_out.filePath(u"qt5"_s);
    QDir().mkpath(dir);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const bool ok = exporter->exportTo(&model, dir, config);
    exporter->setProperty("effectMode", 2);
    QVERIFY(ok);
    QFile file(dir + "/MainWindow.ui.qml");
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString qml = QString::fromUtf8(file.readAll());
    QVERIFY(qml.contains(u"GE.ColorOverlay"_s));
    QVERIFY(!qml.contains(u"coloroverlay.frag.qsb"_s));
}

QTEST_MAIN(tst_QtQuickColorOverlay)
#include "tst_psdexporter_qtquick_color_overlay.moc"
