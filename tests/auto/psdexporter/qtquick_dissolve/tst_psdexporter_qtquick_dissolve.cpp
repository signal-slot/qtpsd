// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include <cmath>
#include <tuple>

using namespace Qt::StringLiterals;

// The Dissolve blend mode in the QtQuick export. Photoshop's Dissolve shows
// each pixel of the layer either fully opaque or not at all, chosen by a
// random threshold against the pixel's alpha times the layer opacity. The
// exporter draws it natively: a ShaderEffect running dissolve.frag.qsb is the
// layer.effect of the layer's item, with the layer opacity as its
// dissolveOpacity and a deterministic hash of the pixel position as the
// threshold. Nothing is baked: the layer image keeps its own pixels and the
// blend is not reported as left out. NoGPU (no ShaderEffect) still leaves it
// out and reports it.
//
// Photoshop's noise pattern cannot be reproduced, so the render is judged by
// statistics: the share of the layer's pixels that show the layer colour in
// the render must match the share in the Photoshop-merged Image Data of the
// Photoshop-authored psd-zoo file (decoded by qtpsd). The software scene
// graph of offscreen in-process tests runs no ShaderEffect; there the layer
// shows as a Normal layer with its own opacity and the statistics are
// skipped. Run under a GL scene graph, e.g.
//   QT_QPA_PLATFORM=xcb xvfb-run -a tst_psdexporter_qtquick_dissolve
// with Mesa OpenGL, to check them.

// Largest accepted gap between the opaque-pixel share of the render and of
// the Photoshop composite (a fraction of the layer's pixels)
static constexpr double maximumShareGap = 0.02;

// Percent. Floor of the per-pixel score against the Photoshop composite.
// Software scene graph (layer drawn Normal, half transparent): 67.79.
// GL (Mesa, xvfb): 100.00 measured (the metric's 3x3 neighbourhood finds a
// matching pixel in either noise pattern), floor at that minus 1.
static constexpr double softwareMinimumScore = 66.7;
static constexpr double glMinimumScore = 99.0;

// Same metric as tests/auto/psdexporter/similarity (percent).
static double compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull()) {
        return 0.0;
    }

    QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    QImage b = img2.convertToFormat(QImage::Format_ARGB32);
    if (a.isNull() || b.isNull()) {
        return 0.0;
    }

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
            if (cmax == rf) {
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            } else if (cmax == gf) {
                h = 60.0 * ((bf - rf) / diff + 2.0);
            } else {
                h = 60.0 * ((rf - gf) / diff + 4.0);
            }
        }
        if (h < 0.0) {
            h += 360.0;
        }

        const double s = cmax > 0.0 ? (diff / cmax) : 0.0;
        const double v = cmax;
        return {h, s, v};
    };

    // Perceptual distance between two composited pixels: HSV blend, but a
    // brightness-only gap counts on its own so a blank render over a flat
    // design cannot hide behind the weighting.
    auto pixelDist = [&](QRgb p1, QRgb p2) -> double {
        const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
        const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));

        const auto [h1, s1, v1] = rgbToHsv(cr1, cg1, cb1);
        const auto [h2, s2, v2] = rgbToHsv(cr2, cg2, cb2);

        double hDiff = qAbs(h1 - h2);
        if (hDiff > 180.0) {
            hDiff = 360.0 - hDiff;
        }
        hDiff /= 180.0;

        const double sDiff = qAbs(s1 - s2);
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

    // Distances below rampStart are invisible (anti-aliasing and hinting
    // noise); above rampFull the pixels read as entirely different colors.
    // In between, similarity degrades linearly instead of falling off a
    // hard threshold cliff, so slight tone shifts lose points gradually.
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
        const QRgb *lineA = linesA[y];
        const QRgb *lineB = linesB[y];

        for (int x = 0; x < w; ++x) {
            const QRgb p1 = lineA[x];
            const QRgb p2 = lineB[x];

            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));

            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 &&
                cr2 >= 250 && cg2 >= 250 && cb2 >= 250) {
                continue;
            }

            ++pixelsWithContent;

            double d = pixelDist(p1, p2);
            if (d > rampStart) {
                // Tolerate one-pixel misalignment (font hinting, rounding):
                // look for a better match in the 3x3 neighborhood, in both
                // directions so missing and extra content still count.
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

    if (pixelsWithContent == 0) {
        return 100.0;
    }

    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

static void collectDissolveLayers(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                                  QList<const QPsdAbstractLayerItem *> *dissolve,
                                  QList<const QPsdAbstractLayerItem *> *imageLayers)
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        if (const auto *item = model.layerItem(index)) {
            if (item->type() == QPsdAbstractLayerItem::Image)
                imageLayers->append(item);
            if (item->record().blendMode() == QPsdBlend::Dissolve)
                dissolve->append(item);
        }
        collectDissolveLayers(model, index, dissolve, imageLayers);
    }
}

// Image items of the scene in paint order (depth first, children in order).
static void collectImages(QQuickItem *item, QList<QQuickItem *> *images)
{
    if (QByteArray(item->metaObject()->className()).startsWith("QQuickImage"))
        images->append(item);
    for (QQuickItem *child : item->childItems())
        collectImages(child, images);
}

static double cumulativeOpacity(const QQuickItem *item)
{
    double opacity = 1.0;
    for (; item; item = item->parentItem())
        opacity *= item->opacity();
    return opacity;
}

static int colorDistance(QRgb a, QRgb b)
{
    return qAbs(qRed(a) - qRed(b)) + qAbs(qGreen(a) - qGreen(b)) + qAbs(qBlue(a) - qBlue(b));
}

// A composite pixel over white
static QRgb overWhite(QRgb p, double opacity = 1.0)
{
    const double a = qAlpha(p) / 255.0 * opacity;
    const auto mix = [a](int c) { return qRound(c * a + 255 * (1.0 - a)); };
    return qRgb(mix(qRed(p)), mix(qGreen(p)), mix(qBlue(p)));
}

struct Share {
    qint64 pixels = 0;   // layer pixels where the layer and what lies under it differ
    qint64 opaque = 0;   // of those, the pixels that show the layer colour
    double expected = 0; // sum of alpha * opacity over those pixels
    double share() const { return pixels ? double(opaque) / pixels : 0.0; }
};

// The share of the Dissolve layer's pixels that show the layer colour in a
// composite. A pixel of the layer rect with some alpha counts when the
// layer colour and the background below differ clearly; it shows the layer
// when it is nearer the layer colour than the background.
static Share opaqueShare(const QImage &composite, const QImage &layerImage, const QPoint &layerPos,
                         const QImage &below, double opacity)
{
    Share share;
    for (int y = 0; y < layerImage.height(); ++y) {
        const int cy = y + layerPos.y();
        if (cy < 0 || cy >= composite.height())
            continue;
        for (int x = 0; x < layerImage.width(); ++x) {
            const int cx = x + layerPos.x();
            if (cx < 0 || cx >= composite.width())
                continue;
            const QRgb layerPixel = layerImage.pixel(x, y);
            if (qAlpha(layerPixel) == 0)
                continue;
            const QRgb on = qRgb(qRed(layerPixel), qGreen(layerPixel), qBlue(layerPixel));
            const QRgb off = below.pixel(cx, cy);
            if (colorDistance(on, off) < 96)
                continue;
            const QRgb seen = composite.pixel(cx, cy);
            ++share.pixels;
            share.expected += qAlpha(layerPixel) / 255.0 * opacity;
            if (colorDistance(seen, on) < colorDistance(seen, off))
                ++share.opaque;
        }
    }
    return share;
}

static QPsdExporterPlugin *exporter(int effectMode)
{
    QPsdExporterPlugin *plugin = QPsdExporterPlugin::plugin("QtQuick");
    // effectMode: QPsdQmlExporterPlugin::EffectMode (NoGPU 0, Qt5Effects 1,
    // EffectMaker 2). The plugin instance is shared: always set it.
    if (plugin && !plugin->setProperty("effectMode", effectMode))
        return nullptr;
    return plugin;
}

class tst_QtQuickDissolve : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void dissolve();
    void noGpuReports();

private:
    QString m_psd;
    QTemporaryDir m_out;
};

void tst_QtQuickDissolve::initTestCase()
{
    m_psd = QStringLiteral(PSD_ZOO_DIR "/blend_mode/dissolve.psd");
    if (!QFileInfo::exists(m_psd))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    QVERIFY(m_out.isValid());
}

void tst_QtQuickDissolve::dissolve()
{
    QImage truth;
    {
        QPsdParser parser;
        parser.load(m_psd);
        truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                           parser.colorModeData(), parser.iccProfile());
    }
    QVERIFY2(!truth.isNull(), "Image Data could not be decoded");
    truth = truth.convertToFormat(QImage::Format_ARGB32);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_psd);
    QCOMPARE(model.size(), truth.size());

    // Facts decoded from the Photoshop-authored file: one raster layer in
    // Dissolve mode at reduced opacity above a Normal raster layer
    QList<const QPsdAbstractLayerItem *> dissolveLayers;
    QList<const QPsdAbstractLayerItem *> imageLayers;
    collectDissolveLayers(model, {}, &dissolveLayers, &imageLayers);
    QCOMPARE(dissolveLayers.size(), 1);
    QCOMPARE(imageLayers.size(), 2);
    const QPsdAbstractLayerItem *layer = dissolveLayers.first();
    QCOMPARE(layer->type(), QPsdAbstractLayerItem::Image);
    QVERIFY(layer->effects().isEmpty() && layer->dropShadow().isEmpty());
    const double effectiveOpacity = layer->opacity() * layer->fillOpacity();
    QVERIFY2(effectiveOpacity > 0.05 && effectiveOpacity < 0.95,
             qPrintable(QString::number(effectiveOpacity)));
    const QPsdAbstractLayerItem *bottom = imageLayers.first() == layer ? imageLayers.last() : imageLayers.first();
    QCOMPARE(bottom->record().blendMode(), QPsdBlend::Normal);

    const QImage layerImage = layer->image().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!layerImage.isNull());
    QCOMPARE(layerImage.size(), layer->rect().size());

    // What lies under the Dissolve layer: the bottom layer over white
    QImage below(truth.size(), QImage::Format_ARGB32);
    below.fill(Qt::white);
    {
        const QImage bottomImage = bottom->image().convertToFormat(QImage::Format_ARGB32);
        const double bottomOpacity = bottom->opacity() * bottom->fillOpacity();
        for (int y = 0; y < bottomImage.height(); ++y) {
            for (int x = 0; x < bottomImage.width(); ++x) {
                const QPoint p = QPoint(x, y) + bottom->rect().topLeft();
                if (below.rect().contains(p))
                    below.setPixel(p, overWhite(bottomImage.pixel(x, y), bottomOpacity));
            }
        }
    }

    // In the Photoshop composite every layer pixel shows either the layer
    // colour or what is below, in the share the alpha and opacity give
    const Share truthShare = opaqueShare(truth, layerImage, layer->rect().topLeft(), below, effectiveOpacity);
    QVERIFY2(truthShare.pixels > 1000, qPrintable(QString::number(truthShare.pixels)));
    qInfo() << "Photoshop opaque share" << truthShare.share() << "of" << truthShare.pixels
            << "pixels; alpha * opacity" << truthShare.expected / truthShare.pixels;
    QVERIFY2(qAbs(truthShare.share() - truthShare.expected / truthShare.pixels) < maximumShareGap,
             qPrintable(QString::number(truthShare.share())));

    // Export
    auto *plugin = exporter(2 /* EffectMaker */);
    QVERIFY(plugin);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath(u"dissolve"_s);
    QDir().mkpath(dir);
    QVERIFY(plugin->exportTo(&model, dir, config));

    QFile qmlFile(dir + "/MainWindow.ui.qml");
    QVERIFY(qmlFile.open(QIODevice::ReadOnly));
    const QString qml = QString::fromUtf8(qmlFile.readAll());

    // The Dissolve shader is the layer.effect of the layer, with the layer's
    // opacity; the item itself carries no opacity on a GPU scene graph
    const QRegularExpression effect(
        u"layer\\.effect: ShaderEffect \\{[^{}]*fragmentShader: \"dissolve\\.frag\\.qsb\"\\n"
        "[^{}]*property real dissolveOpacity: ([0-9.]+)\\n"_s);
    const auto effects = qml.count(effect);
    QCOMPARE(effects, 1);
    const double shaderOpacity = effect.match(qml).captured(1).toDouble();
    QVERIFY2(qAbs(shaderOpacity - effectiveOpacity) < 0.001, qPrintable(qml));
    QVERIFY2(qml.contains(u"opacity: GraphicsInfo.api === GraphicsInfo.Software ? %1 : 1"_s
                              .arg(shaderOpacity)), qPrintable(qml));
    QVERIFY2(qml.contains("layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software"_L1), qPrintable(qml));
    // No blend shader or blend property stands in for it
    QVERIFY2(!qml.contains("blendMode"_L1), qPrintable(qml));
    QVERIFY2(!qml.contains("\"dissolve\""_L1), qPrintable(qml));
    // The shader is shipped with the export
    QVERIFY(QFileInfo(dir + "/dissolve.frag.qsb").size() > 0);

    // Nothing about Dissolve is reported
    for (const auto &u : plugin->unsupportedAttributes())
        QVERIFY2(!u.attribute.contains("Dissolve"_L1), qPrintable(u.layerName + ": "_L1 + u.attribute));
    QFile report(QDir(dir).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    if (report.open(QIODevice::ReadOnly))
        QVERIFY(!QString::fromUtf8(report.readAll()).contains("Dissolve"_L1));

    // Nothing is baked: one image per raster layer, the layer's own pixels
    const QStringList pngs = QDir(dir + "/images").entryList({ u"*.png"_s }, QDir::Files);
    QCOMPARE(pngs.size(), imageLayers.size());
    for (const QString &png : pngs)
        QVERIFY2(!png.endsWith("_dissolve.png"_L1), qPrintable(png));

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    QVERIFY(view.rootObject());
    view.setColor(Qt::white);
    view.resize(truth.size());
    view.show();
    QTRY_VERIFY(view.isExposed());
    const bool software = view.rendererInterface()->graphicsApi() == QSGRendererInterface::Software;

    // The layers are emitted bottom to top; the dissolve layer is the top one
    QList<QQuickItem *> images;
    collectImages(view.rootObject(), &images);
    QCOMPARE(images.size(), imageLayers.size());
    QQuickItem *dissolveItem = images.last();
    QCOMPARE(QRectF(dissolveItem->x(), dissolveItem->y(), dissolveItem->width(), dissolveItem->height()),
             QRectF(layer->rect()));
    // The opacity is in the shader; the software scene graph, which runs no
    // shader, draws the layer with its opacity instead
    QVERIFY2(qAbs(cumulativeOpacity(dissolveItem) - (software ? effectiveOpacity : 1.0)) < 0.01,
             qPrintable(QString::number(cumulativeOpacity(dissolveItem))));

    // The image is the layer's own pixels: nothing dropped, no threshold
    const QUrl source = dissolveItem->property("source").toUrl();
    const QString sourcePath = source.isLocalFile() ? source.toLocalFile()
                                                    : QDir(dir).filePath(source.toString());
    const QImage exported = QImage(sourcePath).convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(!exported.isNull(), qPrintable(sourcePath));
    QCOMPARE(exported.size(), layerImage.size());
    for (int y = 0; y < exported.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(exported.constScanLine(y));
        const QRgb *layerLine = reinterpret_cast<const QRgb *>(layerImage.constScanLine(y));
        for (int x = 0; x < exported.width(); ++x) {
            QVERIFY2(qAbs(qAlpha(line[x]) - qAlpha(layerLine[x])) <= 1,
                     qPrintable(QStringLiteral("alpha at %1,%2").arg(x).arg(y)));
            if (qAlpha(line[x]) == 0)
                continue;
            QVERIFY2(qAbs(qRed(line[x]) - qRed(layerLine[x])) <= 1
                         && qAbs(qGreen(line[x]) - qGreen(layerLine[x])) <= 1
                         && qAbs(qBlue(line[x]) - qBlue(layerLine[x])) <= 1,
                     qPrintable(QStringLiteral("color at %1,%2").arg(x).arg(y)));
        }
    }

    // Rendered export against the Photoshop-merged Image Data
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
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/dissolve.png");

    const double score = compareImages(truth, rendered);
    qInfo() << "dissolve score" << score << (software ? "(software)" : "(GL)");
    const double minimum = software ? softwareMinimumScore : glMinimumScore;
    QVERIFY2(score >= minimum, qPrintable(QStringLiteral("%1 < %2").arg(score).arg(minimum)));

    if (software)
        QSKIP("The software scene graph runs no ShaderEffect: the opaque-pixel share is "
              "checked under GL (QT_QPA_PLATFORM=xcb xvfb-run, Mesa)");

    // The share of layer pixels drawn fully opaque matches Photoshop's
    const Share renderShare = opaqueShare(rendered, layerImage, layer->rect().topLeft(), below, effectiveOpacity);
    qInfo() << "render opaque share" << renderShare.share() << "of" << renderShare.pixels << "pixels";
    QCOMPARE(renderShare.pixels, truthShare.pixels);
    QVERIFY2(qAbs(renderShare.share() - truthShare.share()) < maximumShareGap,
             qPrintable(u"%1 vs Photoshop %2"_s.arg(renderShare.share()).arg(truthShare.share())));
    // ... and every pixel is either the layer colour or what is below
    qint64 mixed = 0;
    for (int y = 0; y < layerImage.height(); ++y) {
        for (int x = 0; x < layerImage.width(); ++x) {
            const QRgb l = layerImage.pixel(x, y);
            if (qAlpha(l) != 255)
                continue;
            const QPoint c = QPoint(x, y) + layer->rect().topLeft();
            if (!rendered.rect().contains(c))
                continue;
            const QRgb seen = rendered.pixel(c);
            const QRgb on = qRgb(qRed(l), qGreen(l), qBlue(l));
            if (colorDistance(seen, on) > 6 && colorDistance(seen, below.pixel(c)) > 6)
                ++mixed;
        }
    }
    QVERIFY2(mixed == 0, qPrintable(QString::number(mixed)));
}

// Without ShaderEffect (NoGPU) the blend is still left out and reported
void tst_QtQuickDissolve::noGpuReports()
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_psd);
    QList<const QPsdAbstractLayerItem *> dissolveLayers;
    QList<const QPsdAbstractLayerItem *> imageLayers;
    collectDissolveLayers(model, {}, &dissolveLayers, &imageLayers);
    QCOMPARE(dissolveLayers.size(), 1);

    auto *plugin = exporter(0 /* NoGPU */);
    QVERIFY(plugin);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath(u"nogpu"_s);
    QDir().mkpath(dir);
    const bool exported = plugin->exportTo(&model, dir, config);
    const auto reported = plugin->unsupportedAttributes();
    exporter(2);
    QVERIFY(exported);

    QFile qmlFile(dir + "/MainWindow.ui.qml");
    QVERIFY(qmlFile.open(QIODevice::ReadOnly));
    const QString qml = QString::fromUtf8(qmlFile.readAll());
    QVERIFY2(!qml.contains("dissolve.frag.qsb"_L1), qPrintable(qml));
    QVERIFY(!QFileInfo::exists(dir + "/dissolve.frag.qsb"));
    using Unsupported = QPsdExporterPlugin::UnsupportedAttribute;
    QVERIFY(reported.contains(Unsupported{dissolveLayers.first()->name(), u"blend mode Dissolve"_s}));
}

QTEST_MAIN(tst_QtQuickDissolve)
#include "tst_psdexporter_qtquick_dissolve.moc"
