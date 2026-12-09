// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include <cmath>
#include <tuple>

// Regression test for gradient vector strokes in the QtQuick export.
// ShapePath can only stroke with a colour, and the exporter used to reduce
// a gradient stroke to its first stop colour, so the red-to-green stroke of
// psd-zoo/shape/stroke_gradient.psd came out as one flat colour. The stroke
// is now emitted as its outline filled with the gradient. The
// Photoshop-authored files are exported, rendered offscreen and compared
// with the Photoshop-merged Image Data (decoded by qtpsd): over the whole
// canvas, and at the left and right edges of the stroke, whose hues must be
// those of the Image Data at the same pixels.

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

// First shape layer whose vector stroke is painted with a gradient (a
// QGradient, or a texture for diamond gradients), depth first.
static const QPsdShapeLayerItem *findGradientStroke(const QPsdExporterTreeItemModel &model,
                                                    const QModelIndex &parent = {})
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(index));
        if (shape && shape->pen().style() != Qt::NoPen
            && (shape->pen().brush().gradient()
                || shape->pen().brush().style() == Qt::TexturePattern))
            return shape;
        if (const auto *found = findGradientStroke(model, index))
            return found;
    }
    return nullptr;
}

static double hueOf(QRgb p)
{
    return QColor::fromRgb(p).hsvHueF() * 360.0;
}

static double hueDistance(double a, double b)
{
    const double d = std::abs(a - b);
    return d > 180.0 ? 360.0 - d : d;
}

class tst_QtQuickStrokeGradient : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void gradientStroke_data();
    void gradientStroke();

private:
    QString m_zoo;
};

void tst_QtQuickStrokeGradient::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/shape");
    if (!QFileInfo::exists(m_zoo + "/stroke_gradient.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickStrokeGradient::gradientStroke_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<double>("minimum"); // percent, whole canvas

    QTest::newRow("stroke_gradient") << u"stroke_gradient"_s << 98.0;
    QTest::newRow("stroke_gradient_perceptual") << u"stroke_gradient_perceptual"_s << 98.0;
}

void tst_QtQuickStrokeGradient::gradientStroke()
{
    QFETCH(QString, name);
    QFETCH(double, minimum);

    const QString psdPath = m_zoo + "/" + name + ".psd";
    QVERIFY2(QFileInfo::exists(psdPath), qPrintable(psdPath));

    QImage truth;
    {
        QPsdParser parser;
        parser.load(psdPath);
        truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                           parser.colorModeData(), parser.iccProfile())
                    .convertToFormat(QImage::Format_ARGB32);
    }
    QVERIFY2(!truth.isNull(), "Image Data could not be decoded");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psdPath);
    QCOMPARE(model.size(), truth.size());

    // The file really has a gradient vector stroke
    const auto *shape = findGradientStroke(model);
    QVERIFY2(shape, "no shape layer with a gradient vector stroke");
    const QGradient *gradient = shape->pen().brush().gradient();
    QVERIFY(gradient);
    QVERIFY(gradient->stops().size() >= 2);
    const QColor firstStop = gradient->stops().first().second;
    const QColor lastStop = gradient->stops().last().second;

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    QVERIFY(exporter);
    const QString dir = out.filePath(name);
    QDir().mkpath(dir);
    QVERIFY(exporter->exportTo(&model, dir, config));

    // The stroke is a gradient fill in the QML, not a single stroke colour
    QFile qmlFile(dir + "/MainWindow.ui.qml");
    QVERIFY(qmlFile.open(QIODevice::ReadOnly));
    const QString qml = QString::fromUtf8(qmlFile.readAll());
    const QString first = firstStop.name(QColor::HexArgb);
    const QString last = lastStop.name(QColor::HexArgb);
    QVERIFY2(qml.contains("fillGradient"_L1), qPrintable(qml));
    QVERIFY2(qml.contains(first, Qt::CaseInsensitive) && qml.contains(last, Qt::CaseInsensitive),
             qPrintable(qml));
    QVERIFY2(!qml.contains(u"strokeColor: \"%1\""_s.arg(first), Qt::CaseInsensitive), qPrintable(qml));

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
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/" + name + ".png");

    // The left and right edges of the stroke on the middle row of the shape:
    // the centre of the stroke band, by the stroke alignment
    const auto info = shape->pathInfo();
    const QRectF pathRect = (info.type == QPsdAbstractLayerItem::PathInfo::Path
                                 ? info.path.boundingRect() : info.rect)
                                .translated(shape->rect().topLeft());
    QVERIFY(!pathRect.isEmpty());
    const qreal width = shape->pen().widthF();
    qreal inset = 0;
    if (shape->strokeAlignment() == QPsdShapeLayerItem::StrokeInside)
        inset = width / 2;
    else if (shape->strokeAlignment() == QPsdShapeLayerItem::StrokeOutside)
        inset = -width / 2;
    const int y = qFloor(pathRect.center().y());
    const QList<QPoint> edges = {
        QPoint(qFloor(pathRect.left() + inset), y),
        QPoint(qFloor(pathRect.right() - inset), y),
    };
    for (const QPoint &pt : edges) {
        QVERIFY2(truth.rect().contains(pt), qPrintable(u"%1,%2"_s.arg(pt.x()).arg(pt.y())));
        const QRgb t = truth.pixel(pt);
        const QRgb r = rendered.pixel(pt);
        const QString info = u"%1,%2 Image Data %3 rendered %4"_s.arg(pt.x()).arg(pt.y())
                                 .arg(QColor(t).name(), QColor(r).name());
        qInfo() << name << qPrintable(info);
        // The point is on the stroke: a saturated colour in the Image Data
        QVERIFY2(QColor(t).hsvSaturationF() > 0.5, qPrintable(info));
        QVERIFY2(QColor(r).hsvSaturationF() > 0.5, qPrintable(info));
        QVERIFY2(hueDistance(hueOf(t), hueOf(r)) < 30.0, qPrintable(info));
    }
    // The two edges differ in hue as in the Image Data (a gradient, not one colour)
    QVERIFY(hueDistance(hueOf(truth.pixel(edges[0])), hueOf(truth.pixel(edges[1]))) > 60.0);

    const double score = compareImages(truth, rendered);
    qInfo() << name << "score" << score;
    QVERIFY2(score >= minimum, qPrintable(QStringLiteral("%1 < %2").arg(score).arg(minimum)));
}

QTEST_MAIN(tst_QtQuickStrokeGradient)
#include "tst_psdexporter_qtquick_stroke_gradient.moc"
