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
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickView>
#include <QtQuick/QSGRendererInterface>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Raster layer masks in the QtQuick export, on the Photoshop-authored
// psd-zoo files that carry them.
//
// A layer mask is the file's own pixel data. The export keeps the masked
// layer native and expresses the mask natively:
// - a hard rectangular mask (every mask pixel opaque, default color 0, full
//   density) as a clip: true Item at the mask rect, which every scene graph
//   backend draws, the software one included;
// - any other mask as a MultiEffect whose maskSource (_rmask_N) holds the
//   mask pixels as alpha at the mask rect and the default coverage around.
// The masked layer, shape or group itself is never drawn into an image.
//
// Each file is exported, the QML must have one mask source per layer mask
// decoded by qtpsd, and the render is compared with the Photoshop-merged
// Image Data of the same file (metric of tst_psdexporter_similarity).
//
// The floors are the scores measured on Linux offscreen (software scene
// graph, where MultiEffect cannot run and is stripped before rendering as in
// tst_psdexporter_qtquick_mask_guard) minus 1.5. Every file scores 100 there
// and with an OpenGL backend (Xvfb). QTPSD_LAYER_MASKS_REPORT=1 prints
// "SCORE <file> <score>" instead of asserting.
class tst_QtQuickLayerMasks : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void layerMasks_data();
    void layerMasks();
    void multipleMasksIsClipped();

private:
    QString exportPsd(const QString &file, QTemporaryDir &out) const;
    static QString readQml(const QString &dir);
    QImage render(const QString &dir, const QSize &size) const;
    QImage imageData(const QString &file) const;
    static QList<const QPsdAbstractLayerItem *> maskedLayers(const QPsdGuiLayerTreeItemModel &model,
                                                            const QModelIndex &parent = {});
    static QList<QRect> clipRects(const QString &qml);
    static double compareImages(const QImage &img1, const QImage &img2);

    QString m_zoo;
    bool m_report = false;
    bool m_software = false;
};

void tst_QtQuickLayerMasks::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/mask/multiple_masks.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    m_report = qEnvironmentVariableIsSet("QTPSD_LAYER_MASKS_REPORT");

    // The backend is known only once a window renders
    QQuickView probe;
    probe.resize(16, 16);
    probe.show();
    QVERIFY(QTest::qWaitForWindowExposed(&probe));
    const auto *ri = probe.rendererInterface();
    m_software = !ri || ri->graphicsApi() == QSGRendererInterface::Software;
}

void tst_QtQuickLayerMasks::layerMasks_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("masks");
    QTest::addColumn<double>("minimum");

    // Every psd-zoo file with a raster layer mask that qtpsd applies (the
    // disabled ones decode no mask), with the number of masked layers.
    QTest::newRow("mask") << u"mask/mask.psd"_s << 1 << 98.5;
    QTest::newRow("density") << u"mask/density.psd"_s << 1 << 98.5;
    QTest::newRow("feather") << u"mask/feather.psd"_s << 1 << 98.5;
    QTest::newRow("mask_inverted") << u"mask/mask_inverted.psd"_s << 1 << 98.5;
    QTest::newRow("multiple_layer_masks") << u"mask/multiple_layer_masks.psd"_s << 2 << 98.5;
    QTest::newRow("multiple_masks") << u"mask/multiple_masks.psd"_s << 1 << 98.5;
}

QString tst_QtQuickLayerMasks::exportPsd(const QString &file, QTemporaryDir &out) const
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    if (!exporter || !exporter->exportTo(&model, out.path(), config))
        return {};
    return out.path();
}

QString tst_QtQuickLayerMasks::readQml(const QString &dir)
{
    QFile file(dir + "/MainWindow.ui.qml"_L1);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
}

QList<const QPsdAbstractLayerItem *> tst_QtQuickLayerMasks::maskedLayers(const QPsdGuiLayerTreeItemModel &model,
                                                                        const QModelIndex &parent)
{
    QList<const QPsdAbstractLayerItem *> result;
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex index = model.index(r, 0, parent);
        if (const auto *item = model.layerItem(index); item && !item->layerMask().isNull())
            result.append(item);
        result += maskedLayers(model, index);
    }
    return result;
}

// The rects of the clip: true Items (properties are written sorted)
QList<QRect> tst_QtQuickLayerMasks::clipRects(const QString &qml)
{
    static const QRegularExpression clipItem(
        "clip: true\\s+height: ([-\\d.]+)\\s+width: ([-\\d.]+)\\s+x: ([-\\d.]+)\\s+y: ([-\\d.]+)"_L1);
    QList<QRect> result;
    for (const auto &m : clipItem.globalMatch(qml)) {
        result.append(QRect(qRound(m.captured(3).toDouble()), qRound(m.captured(4).toDouble()),
                            qRound(m.captured(2).toDouble()), qRound(m.captured(1).toDouble())));
    }
    return result;
}

QImage tst_QtQuickLayerMasks::imageData(const QString &file) const
{
    QPsdParser parser;
    parser.load(m_zoo + "/" + file);
    QImage image = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                              parser.colorModeData(), parser.iccProfile());
    if (!image.isNull() && !parser.layerAndMaskInformation().hasMergedAlpha())
        image = image.convertToFormat(QImage::Format_RGB32);
    return image;
}

QImage tst_QtQuickLayerMasks::render(const QString &dir, const QSize &size) const
{
    const QString qmlPath = dir + "/MainWindow.ui.qml"_L1;
    // The software scene graph cannot run MultiEffect (it drops the item
    // it is attached to): render without the effects there
    if (m_software) {
        QFile file(qmlPath);
        if (!file.open(QIODevice::ReadWrite))
            return {};
        QString qml = QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
        qml.remove(QRegularExpression("layer\\.effect: MultiEffect \\{[^}]*\\}"_L1));
        qml.remove(QRegularExpression("layer\\.enabled: true"_L1));
        file.resize(0);
        file.seek(0);
        file.write(qml.toUtf8());
    }

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(qmlPath));
    if (view.status() != QQuickView::Ready)
        return {};
    view.setColor(Qt::white);
    view.resize(size);
    view.show();
    if (!QTest::qWaitForWindowExposed(&view))
        return {};
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        return {};
    QImage rendered(size, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter p(&rendered);
    p.drawImage(0, 0, grabbed);
    return rendered;
}

void tst_QtQuickLayerMasks::layerMasks()
{
    QFETCH(QString, file);
    QFETCH(int, masks);
    QFETCH(double, minimum);

    if (!QFileInfo::exists(m_zoo + "/" + file))
        QSKIP("file is not in this psd-zoo checkout");

    // The layer masks qtpsd decodes from the file
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + "/" + file);
    const auto layers = maskedLayers(model);
    QCOMPARE(layers.size(), masks);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(file, out);
    QVERIFY(!dir.isEmpty());
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());

    // One mask source per layer mask: a MultiEffect mask source or a clip
    // at the mask rect
    static const QRegularExpression rmaskId("id: (_rmask_\\d+)\n"_L1);
    int sources = 0;
    for (const auto &m : rmaskId.globalMatch(qml)) {
        QVERIFY2(qml.contains("maskSource: "_L1 + m.captured(1) + '\n'_L1), qPrintable(qml));
        ++sources;
    }
    QList<QRect> clips = clipRects(qml);
    for (const auto *layer : layers) {
        const QRect maskRect(layer->layerMaskRect().topLeft(), layer->layerMask().size());
        if (clips.removeOne(maskRect))
            ++sources;
    }
    QVERIFY2(sources == masks, qPrintable(u"%1 mask sources for %2 layer masks\n%3"_s
                                              .arg(sources).arg(masks).arg(qml)));

    // The masked layers are not drawn into images
    const QStringList images = QDir(dir + "/images"_L1).entryList(QDir::Files);
    for (const QString &image : images)
        QVERIFY2(!image.contains("_baked"_L1) && image != "merged.png"_L1, qPrintable(image));

    const QImage truth = imageData(file);
    QVERIFY(!truth.isNull());
    const QImage rendered = render(dir, truth.size());
    QVERIFY(!rendered.isNull());
    const double score = compareImages(truth, rendered);
    if (m_report) {
        qInfo().noquote() << "SCORE" << file << QString::number(score, 'f', 2)
                          << (m_software ? "software" : "rhi");
        return;
    }
    QVERIFY2(score >= minimum, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(score).arg(minimum)));
}

// mask/multiple_masks.psd: a shape layer with a vector mask (its path) and a
// hard rectangular layer mask inside it. Photoshop shows the shape only
// inside the layer mask rect. The export clips the native shape there, with
// no MultiEffect, so even the software scene graph shows what Photoshop does.
void tst_QtQuickLayerMasks::multipleMasksIsClipped()
{
    const QString file = u"mask/multiple_masks.psd"_s;
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + "/" + file);
    const auto layers = maskedLayers(model);
    QCOMPARE(layers.size(), 1);
    const auto *layer = layers.first();
    QCOMPARE(layer->type(), QPsdAbstractLayerItem::Shape);
    QCOMPARE(layer->layerMaskDefaultColor(), 0);
    QCOMPARE(layer->layerMaskDensity(), 255);
    const QRect maskRect(layer->layerMaskRect().topLeft(), layer->layerMask().size());
    QVERIFY(layer->rect().contains(maskRect));
    QVERIFY(layer->rect() != maskRect);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(file, out);
    QVERIFY(!dir.isEmpty());
    const QString qml = readQml(dir);
    QVERIFY2(!qml.contains("MultiEffect"_L1), qPrintable(qml));
    QVERIFY2(clipRects(qml) == QList<QRect>{ maskRect }, qPrintable(qml));
    // The shape stays a native Rectangle inside the clip
    QVERIFY2(qml.contains("Rectangle {"_L1), qPrintable(qml));

    // Photoshop shows the layer inside the clip rect and the background
    // (white) everywhere else in the layer rect
    const QImage truth = imageData(file).convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!truth.isNull());
    int wrong = 0;
    int checked = 0;
    const QRect layerRect = layer->rect().intersected(truth.rect());
    for (int y = layerRect.top(); y <= layerRect.bottom(); ++y) {
        for (int x = layerRect.left(); x <= layerRect.right(); ++x) {
            const QRgb t = truth.pixel(x, y);
            const bool white = qRed(t) > 200 && qGreen(t) > 200 && qBlue(t) > 200;
            ++checked;
            if (maskRect.contains(x, y) == white)
                ++wrong;
        }
    }
    QVERIFY(checked > 0);
    QVERIFY2(wrong == 0, qPrintable(u"%1 of %2 pixels disagree with the Image Data"_s.arg(wrong).arg(checked)));
}

// Same metric as tst_PsdExporterSimilarity::compareImages.
double tst_QtQuickLayerMasks::compareImages(const QImage &img1, const QImage &img2)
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

QTEST_MAIN(tst_QtQuickLayerMasks)
#include "tst_psdexporter_qtquick_layer_masks.moc"
