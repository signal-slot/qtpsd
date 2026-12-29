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
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickView>
#include <QtQuick/QSGRendererInterface>
#include <QtTest/QtTest>

#include <cmath>
#include <tuple>

using namespace Qt::Literals::StringLiterals;

// The gradient overlay of a raster (pixel) layer in the QtQuick export.
// psd-zoo effect/gradient_overlay.psd and gradient_overlay2.psd put a
// gradient overlay on a grey pixel layer; the export used to show the
// plain grey layer (score 0.00). The overlay is now drawn natively: a
// Shape filled with the effect's gradient, masked by the layer's alpha
// through a MultiEffect whose mask source is a hidden copy of the layer
// image. Nothing is baked: the saved layer image keeps the layer's own
// pixels.
//
// Checked here against facts qtpsd decodes from the Photoshop-authored
// files (the stops of the gradient overlay effect) and against the
// Photoshop-merged Image Data. The render check needs a scene graph that
// runs MultiEffect; the software backend (headless default) drops the
// item a MultiEffect is attached to, so there only the structure is
// checked. Floors: the score measured with Xvfb + Mesa (RHI) minus about
// 2 points.

// Same metric as tests/auto/psdexporter/similarity (percent).
static double compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return 0.0;
    const QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    const QImage b = img2.convertToFormat(QImage::Format_ARGB32);

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        return {(r * alpha + 255 * (255 - alpha)) / 255,
                (g * alpha + 255 * (255 - alpha)) / 255,
                (b * alpha + 255 * (255 - alpha)) / 255};
    };
    auto rgbToHsv = [](int r, int g, int b) -> std::tuple<double, double, double> {
        const double rf = r / 255.0, gf = g / 255.0, bf = b / 255.0;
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
        return {h, cmax > 0.0 ? diff / cmax : 0.0, cmax};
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
    auto ramp = [](double d) { return qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0); };

    const int w = a.width();
    const int h = a.height();
    double totalDiff = 0.0;
    qint64 pixelsWithContent = 0;
    for (int y = 0; y < h; ++y) {
        const QRgb *lineA = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *lineB = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb p1 = lineA[x];
            const QRgb p2 = lineB[x];
            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 && cr2 >= 250 && cg2 >= 250 && cb2 >= 250)
                continue;
            ++pixelsWithContent;
            double d = pixelDist(p1, p2);
            for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                const int ny = y + dy;
                if (ny < 0 || ny >= h)
                    continue;
                for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                    const int nx = x + dx;
                    if (nx < 0 || nx >= w || (dx == 0 && dy == 0))
                        continue;
                    d = qMin(d, pixelDist(p1, b.pixel(nx, ny)));
                    d = qMin(d, pixelDist(a.pixel(nx, ny), p2));
                }
            }
            totalDiff += ramp(d);
        }
    }
    if (pixelsWithContent == 0)
        return 100.0;
    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

// The first visible pixel layer with a gradient overlay, depth first
static QModelIndex findOverlayLayer(const QPsdExporterTreeItemModel &model, const QModelIndex &parent = {})
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Image && item->isVisible()
            && item->hasGradientOverlay() && item->gradient())
            return index;
        const QModelIndex found = findOverlayLayer(model, index);
        if (found.isValid())
            return found;
    }
    return {};
}

class tst_QtQuickGradientOverlay : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void rasterOverlay_data();
    void rasterOverlay();

private:
    QString m_zoo;
    bool m_software = false;
};

void tst_QtQuickGradientOverlay::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/effect");
    if (!QFileInfo::exists(m_zoo + "/gradient_overlay.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));

    // The backend is known only once a window renders
    QQuickView probe;
    probe.resize(16, 16);
    probe.show();
    QVERIFY(QTest::qWaitForWindowExposed(&probe));
    const auto *ri = probe.rendererInterface();
    m_software = !ri || ri->graphicsApi() == QSGRendererInterface::Software;
}

void tst_QtQuickGradientOverlay::rasterOverlay_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<double>("minimum"); // percent, whole canvas, RHI only

    QTest::newRow("gradient_overlay") << u"gradient_overlay"_s << 98.0; // 100.00
    QTest::newRow("gradient_overlay2") << u"gradient_overlay2"_s << 98.0; // 100.00
}

void tst_QtQuickGradientOverlay::rasterOverlay()
{
    QFETCH(QString, name);
    QFETCH(double, minimum);

    const QString psdPath = m_zoo + "/" + name + ".psd";
    QVERIFY2(QFileInfo::exists(psdPath), qPrintable(psdPath));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psdPath);

    // The file really has a pixel layer with a gradient overlay
    const QModelIndex layerIndex = findOverlayLayer(model);
    QVERIFY2(layerIndex.isValid(), "no pixel layer with a gradient overlay");
    const auto *layer = model.layerItem(layerIndex);
    const QGradientStops stops = layer->gradient()->stops();
    QVERIFY(stops.size() >= 2);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    QVERIFY(exporter);
    QVERIFY(exporter->exportTo(&model, out.path(), config));

    QFile qmlFile(out.filePath(u"MainWindow.ui.qml"_s));
    QVERIFY(qmlFile.open(QIODevice::ReadOnly));
    const QString qml = QString::fromUtf8(qmlFile.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));

    // A hidden copy of the layer image is the mask source of a MultiEffect
    static const QRegularExpression maskImage(
        "Image \\{\\s+id: (_gomask_\\d+)\\s+anchors\\.fill: parent\\s+source: \"(images/[^\"]+)\"\\s+visible: false"_L1);
    const auto m = maskImage.match(qml);
    QVERIFY2(m.hasMatch(), qPrintable(qml));
    const QString maskId = m.captured(1);
    const QString source = m.captured(2);
    QVERIFY2(qml.count(u"source: \"%1\""_s.arg(source)) == 2, qPrintable(qml)); // layer + mask
    static const QRegularExpression effect(
        "layer\\.effect: MultiEffect \\{([^}]*)\\}"_L1);
    bool masked = false;
    for (const auto &e : effect.globalMatch(qml)) {
        const QString body = e.captured(1);
        if (body.contains(u"maskSource: %1\n"_s.arg(maskId))) {
            masked = body.contains("maskEnabled: true"_L1);
            break;
        }
    }
    QVERIFY2(masked, qPrintable(qml));

    // The overlay's gradient with the stops qtpsd decodes from the effect
    QVERIFY2(qml.contains("fillGradient: "_L1), qPrintable(qml));
    for (const auto &stop : stops) {
        const QString color = stop.second.name(QColor::HexArgb);
        QVERIFY2(qml.contains(u"color: \"%1\""_s.arg(color)), qPrintable(color + '\n'_L1 + qml));
    }
    // The effect's opacity
    if (layer->gradientOpacity() < 1.0)
        QVERIFY2(qml.contains(u"opacity: %1\n"_s.arg(layer->gradientOpacity())), qPrintable(qml));

    // Not baked: the saved layer image is the layer's own pixels
    const QImage saved = QImage(out.filePath(source)).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QImage own = layer->image().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QVERIFY(!saved.isNull());
    QCOMPARE(saved.size(), own.size());
    QVERIFY2(saved == own, "the saved layer image is not the layer's own pixels");

    if (m_software) {
        qInfo() << name << "software scene graph: MultiEffect is not rendered, render check skipped";
        return;
    }

    QImage truth;
    {
        QPsdParser parser;
        parser.load(psdPath);
        truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                           parser.colorModeData(), parser.iccProfile())
                    .convertToFormat(QImage::Format_ARGB32);
    }
    QVERIFY2(!truth.isNull(), "Image Data could not be decoded");

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(out.filePath(u"MainWindow.ui.qml"_s)));
    QVERIFY2(view.status() == QQuickView::Ready, qPrintable(qml));
    view.setColor(Qt::white);
    view.resize(truth.size());
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    const QImage grabbed = view.grabWindow();
    QVERIFY(!grabbed.isNull());
    QImage rendered(truth.size(), QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    {
        QPainter p(&rendered);
        p.drawImage(0, 0, grabbed);
    }
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP"))
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/" + name + ".png");

    const double score = compareImages(truth, rendered);
    qInfo() << name << "score" << score;
    QVERIFY2(score >= minimum, qPrintable(u"%1 < %2"_s.arg(score).arg(minimum)));
}

QTEST_MAIN(tst_QtQuickGradientOverlay)
#include "tst_psdexporter_qtquick_gradient_overlay.moc"
