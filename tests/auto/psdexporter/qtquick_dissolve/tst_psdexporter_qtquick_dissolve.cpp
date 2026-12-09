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

// Percent; set from the measured score after the bake
static constexpr double minimumScore = 95.0;

// Regression test for the Dissolve blend mode in the QtQuick export.
// Photoshop's Dissolve shows each pixel of the layer either fully or not at
// all, with a random threshold against the pixel's effective alpha (layer
// opacity and fill included). Qt Quick has no such blend, so the exporter
// bakes the dissolved pixels into the layer image and emits the layer with
// Normal blending at full opacity. Photoshop's random pattern cannot be
// matched pixel for pixel; the test checks the baked image is binary, that
// its opaque fraction matches the effective alpha decoded by qtpsd from the
// Photoshop-authored psd-zoo file, that its colors are the layer's, and that
// the rendered export is close to the Photoshop-merged Image Data.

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
                                  QList<const QPsdAbstractLayerItem *> *dissolve, int *imageLayers)
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        if (const auto *item = model.layerItem(index)) {
            if (item->type() == QPsdAbstractLayerItem::Image)
                ++*imageLayers;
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

class tst_QtQuickDissolve : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void dissolve();

private:
    QString m_psd;
};

void tst_QtQuickDissolve::initTestCase()
{
    m_psd = QStringLiteral(PSD_ZOO_DIR "/blend_mode/dissolve.psd");
    if (!QFileInfo::exists(m_psd))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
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

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_psd);
    QCOMPARE(model.size(), truth.size());

    // Facts decoded from the Photoshop-authored file: one raster layer in
    // Dissolve mode above a background, at reduced opacity.
    QList<const QPsdAbstractLayerItem *> dissolveLayers;
    int imageLayers = 0;
    collectDissolveLayers(model, {}, &dissolveLayers, &imageLayers);
    QCOMPARE(dissolveLayers.size(), 1);
    QCOMPARE(imageLayers, 2);
    const QPsdAbstractLayerItem *layer = dissolveLayers.first();
    QCOMPARE(layer->type(), QPsdAbstractLayerItem::Image);
    const double effectiveOpacity = layer->opacity() * layer->fillOpacity();
    QVERIFY2(effectiveOpacity > 0.05 && effectiveOpacity < 0.95,
             qPrintable(QString::number(effectiveOpacity)));

    // Expected opaque fraction: the mean effective alpha of the layer
    const QImage layerImage = layer->image().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!layerImage.isNull());
    QCOMPARE(layerImage.size(), layer->rect().size());
    double alphaSum = 0.0;
    for (int y = 0; y < layerImage.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(layerImage.constScanLine(y));
        for (int x = 0; x < layerImage.width(); ++x)
            alphaSum += qAlpha(line[x]) / 255.0;
    }
    const qint64 layerPixels = qint64(layerImage.width()) * layerImage.height();
    const double expectedFraction = alphaSum * effectiveOpacity / layerPixels;

    // Export
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    QVERIFY(exporter);
    const QString dir = out.filePath("dissolve");
    QDir().mkpath(dir);
    QVERIFY(exporter->exportTo(&model, dir, config));

    // No Dissolve-dependent blending is left in the QML: no blend shader,
    // no blend mode property
    QFile qmlFile(dir + "/MainWindow.ui.qml");
    QVERIFY(qmlFile.open(QIODevice::ReadOnly));
    const QString qml = QString::fromUtf8(qmlFile.readAll());
    QVERIFY2(!qml.contains("blendMode"_L1), qPrintable(qml));
    QVERIFY2(!qml.contains("ShaderEffect"_L1), qPrintable(qml));
    QVERIFY2(!qml.contains("\"dissolve\""_L1), qPrintable(qml));

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    QVERIFY(view.rootObject());

    // The layers are emitted bottom to top; the dissolve layer is the top one
    QList<QQuickItem *> images;
    collectImages(view.rootObject(), &images);
    QCOMPARE(images.size(), imageLayers);
    QQuickItem *dissolveItem = images.last();
    QCOMPARE(QRectF(dissolveItem->x(), dissolveItem->y(), dissolveItem->width(), dissolveItem->height()),
             QRectF(layer->rect()));
    // Opacity and fill are folded into the threshold
    QCOMPARE(cumulativeOpacity(dissolveItem), 1.0);

    const QUrl source = dissolveItem->property("source").toUrl();
    const QString sourcePath = source.isLocalFile() ? source.toLocalFile()
                                                    : QDir(dir).filePath(source.toString());
    const QImage baked = QImage(sourcePath).convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(!baked.isNull(), qPrintable(sourcePath));
    QCOMPARE(baked.size(), layerImage.size());

    // Only fully shown or fully dropped pixels, in the layer's own colors,
    // and only where the layer has content
    qint64 opaque = 0;
    for (int y = 0; y < baked.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(baked.constScanLine(y));
        const QRgb *layerLine = reinterpret_cast<const QRgb *>(layerImage.constScanLine(y));
        for (int x = 0; x < baked.width(); ++x) {
            const int a = qAlpha(line[x]);
            QVERIFY2(a == 0 || a == 255,
                     qPrintable(QStringLiteral("alpha %1 at %2,%3").arg(a).arg(x).arg(y)));
            if (a == 0)
                continue;
            ++opaque;
            QVERIFY(qAlpha(layerLine[x]) > 0);
            QVERIFY2(qAbs(qRed(line[x]) - qRed(layerLine[x])) <= 1
                         && qAbs(qGreen(line[x]) - qGreen(layerLine[x])) <= 1
                         && qAbs(qBlue(line[x]) - qBlue(layerLine[x])) <= 1,
                     qPrintable(QStringLiteral("color at %1,%2").arg(x).arg(y)));
        }
    }
    const double fraction = double(opaque) / layerPixels;
    qInfo() << "effective opacity" << effectiveOpacity << "expected opaque fraction" << expectedFraction
            << "baked" << fraction;
    QVERIFY2(qAbs(fraction - expectedFraction) <= 0.02,
             qPrintable(QStringLiteral("%1 vs %2").arg(fraction).arg(expectedFraction)));

    // Rendered export against the Photoshop-merged Image Data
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
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/dissolve.png");

    const double score = compareImages(truth, rendered);
    qInfo() << "dissolve score" << score;
    // Before the bake: 68.33 in measure_exporter_similarity.sh (the layer was
    // drawn half transparent); after: 99.99
    QVERIFY2(score >= minimumScore, qPrintable(QStringLiteral("%1 < %2").arg(score).arg(minimumScore)));
}

QTEST_MAIN(tst_QtQuickDissolve)
#include "tst_psdexporter_qtquick_dissolve.moc"
