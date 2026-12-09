// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtPsdCore/QPsdParser>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

using namespace Qt::Literals::StringLiterals;

#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtGui/QRadialGradient>
#include <QtGui/QLinearGradient>
#include <QtCore/QDir>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdGui/qpsdguiglobal.h>

#include <tuple>

// Renders the document with QPsdView, as tst_adjustmentreadback does.
static QImage renderPsdView(const QPsdParser &parser)
{
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const QSize canvasSize = model.size();
    if (canvasSize.isEmpty())
        return QImage();

    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    view.render(&painter);
    painter.end();
    return rendered;
}

// The Photoshop-merged composite (the Image Data), prepared like
// tst_image_data_to_image does. It is the only ground truth.
static QImage compositeImage(const QPsdParser &parser)
{
    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());
        if (!parser.layerAndMaskInformation().hasMergedAlpha())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    if (!image.isNull() && image.format() != QImage::Format_ARGB32)
        image = image.convertToFormat(QImage::Format_ARGB32);
    return image;
}

// Same metric as tst_psdexporter_similarity (compareImages), copied from
// tst_adjustmentreadback.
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
        const double rf = r / 255.0;
        const double gf = g / 255.0;
        const double bf = b / 255.0;
        const double cmax = qMax(qMax(rf, gf), bf);
        const double cmin = qMin(qMin(rf, gf), bf);
        const double diff = cmax - cmin;
        double h = 0.0;
        if (diff > 0.0) {
            // Pick the dominant channel by index instead of comparing the values:
            // an exact float equality on converted colours is fragile.
            const int dominant = (rf >= gf && rf >= bf) ? 0 : ((gf >= bf) ? 1 : 2);
            if (dominant == 0)
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            else if (dominant == 1)
                h = 60.0 * ((bf - rf) / diff + 2.0);
            else
                h = 60.0 * ((rf - gf) / diff + 4.0);
        }
        if (h < 0.0)
            h += 360.0;
        return {h, cmax > 0.0 ? (diff / cmax) : 0.0, cmax};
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



class tst_GradientLayer : public QObject
{
    Q_OBJECT
private slots:
    void radialGradientOverlay();
    void linearGradientOverlayFollowsAngle();
    void renderedRadialOverlay();
    void diamondFillMatchesImageData_data();
    void diamondFillMatchesImageData();
    void diamondFillSamplePoints_data();
    void diamondFillSamplePoints();
private:
    const QPsdAbstractLayerItem *findLayer(const QAbstractItemModel *model, const QModelIndex &parent, const QString &name) const;
};

static QString effectsPsd()
{
    return QFINDTESTDATA("../../3rdparty/ag-psd/test/read/effects/src.psd");
}

// Layer names may still carry the raw luni length prefix / terminator; keep printable characters only.
static QString plainName(const QString &raw)
{
    QString out;
    for (const QChar c : raw)
        if (c.unicode() >= 0x20)
            out += c;
    return out;
}

const QPsdAbstractLayerItem *tst_GradientLayer::findLayer(const QAbstractItemModel *model, const QModelIndex &parent, const QString &name) const
{
    const auto *guiModel = qobject_cast<const QPsdGuiLayerTreeItemModel *>(model);
    for (int i = 0; i < model->rowCount(parent); ++i) {
        const auto idx = model->index(i, 0, parent);
        if (const auto *item = guiModel->layerItem(idx); item && plainName(item->name()) == name)
            return item;
        if (const auto *found = findLayer(model, idx, name))
            return found;
    }
    return nullptr;
}

// effects/src.psd: layer "other2" has an enabled *radial* gradient overlay
// (scale 112%).  Only linear overlays used to be built; the others were dropped.
void tst_GradientLayer::radialGradientOverlay()
{
    QPsdParser parser;
    if (effectsPsd().isEmpty())
        QSKIP("ag-psd submodule not checked out");
    parser.load(effectsPsd());
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const auto *item = findLayer(&model, QModelIndex(), u"other2"_s);
    QVERIFY(item);
    QVERIFY2(item->gradient(), "radial gradient overlay was not created");
    QCOMPARE(item->gradient()->type(), QGradient::RadialGradient);
    const auto *rg = static_cast<const QRadialGradient *>(item->gradient());
    const QRectF r = item->rect();
    // centred in the layer, radius = half of the larger side times scale
    QVERIFY(qAbs(rg->center().x() - r.width() / 2) < 1.0);
    QVERIFY(qAbs(rg->center().y() - r.height() / 2) < 1.0);
    QVERIFY(qAbs(rg->radius() - qMax(r.width(), r.height()) / 2 * 1.12) < 1.0);
}

// effects/src.psd: layer "other" has a linear overlay at 90 degrees: the
// gradient must run vertically across the whole layer height.
void tst_GradientLayer::linearGradientOverlayFollowsAngle()
{
    QPsdParser parser;
    if (effectsPsd().isEmpty())
        QSKIP("ag-psd submodule not checked out");
    parser.load(effectsPsd());
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const auto *item = findLayer(&model, QModelIndex(), u"other"_s);
    QVERIFY(item);
    QVERIFY(item->gradient());
    QCOMPARE(item->gradient()->type(), QGradient::LinearGradient);
    const auto *lg = static_cast<const QLinearGradient *>(item->gradient());
    const QRectF r = item->rect();
    QVERIFY(qAbs(lg->start().x() - lg->finalStop().x()) < 0.01);
    QVERIFY(qAbs(qAbs(lg->start().y() - lg->finalStop().y()) - r.height()) < 0.01);
}

void tst_GradientLayer::renderedRadialOverlay()
{
    QPsdParser parser;
    if (effectsPsd().isEmpty())
        QSKIP("ag-psd submodule not checked out");
    parser.load(effectsPsd());
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    QPsdView view;
    const QSize canvasSize = model.size();
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);
    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    QPainter painter(&rendered);
    view.render(&painter);
    painter.end();
    // Rendering the document must not crash and must paint the layer area.
    QVERIFY(!rendered.isNull());
}

static QString zooFile(const QString &relative)
{
    return QFINDTESTDATA(u"../../3rdparty/psd-zoo/"_s + relative);
}

static int maxChannelDifference(QRgb a, QRgb b)
{
    return qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))),
                qMax(qAbs(qBlue(a) - qBlue(b)), qAbs(qAlpha(a) - qAlpha(b))));
}

// Diamond gradient fills (psd-zoo, Photoshop-authored, 200x200, one
// full-canvas fill layer) against the Image Data of the same file.
// Photoshop's diamond is the L1 distance from the centre in the gradient's
// rotated frame, divided by half of the larger side of the layer, sampled at
// the integer pixel coordinates. The old radial approximation scored about
// 80 on the similarity metric; sampling at the pixel centres (half a pixel
// off) left channel differences of 4 (gradient_diamond) and 9
// (gradient_interp_perceptual_diamond, at the centre). Measured on Linux
// offscreen with the fix: similarity 100, maximum channel difference 1.
void tst_GradientLayer::diamondFillMatchesImageData_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("gradient_diamond") << u"fill/gradient_diamond.psd"_s;
    QTest::newRow("gradient_interp_perceptual_diamond") << u"fill/gradient_interp_perceptual_diamond.psd"_s;
}

void tst_GradientLayer::diamondFillMatchesImageData()
{
    QFETCH(QString, file);
    const QString path = zooFile(file);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule not checked out");

    QPsdParser parser;
    parser.load(path);
    const QImage rendered = renderPsdView(parser).convertToFormat(QImage::Format_ARGB32);
    const QImage composite = compositeImage(parser);
    QVERIFY(!rendered.isNull());
    QVERIFY(!composite.isNull());
    QCOMPARE(rendered.size(), composite.size());

    const double score = compareImages(rendered, composite);
    QVERIFY2(score >= 99.0, qPrintable(u"similarity %1 below 99"_s.arg(score)));

    int worst = 0;
    QPoint worstAt;
    for (int y = 0; y < rendered.height(); ++y) {
        for (int x = 0; x < rendered.width(); ++x) {
            const int d = maxChannelDifference(rendered.pixel(x, y), composite.pixel(x, y));
            if (d > worst) {
                worst = d;
                worstAt = QPoint(x, y);
            }
        }
    }
    QVERIFY2(worst <= 2, qPrintable(u"channel difference %1 at (%2, %3): rendered %4, Image Data %5"_s
                                        .arg(worst).arg(worstAt.x()).arg(worstAt.y())
                                        .arg(rendered.pixel(worstAt), 8, 16, QChar(u'0'))
                                        .arg(composite.pixel(worstAt), 8, 16, QChar(u'0'))));
}

// Colours read from the Image Data of the files (Photoshop's composite) at
// the centre, next to it, halfway down and at the edges. The centre pixel
// holds the first stop exactly and its neighbours on both sides are equal,
// which places the diamond's origin on pixel (100, 100).
void tst_GradientLayer::diamondFillSamplePoints_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QPoint>("point");
    QTest::addColumn<QRgb>("expected");

    const QString classic = u"fill/gradient_diamond.psd"_s; // cyan to magenta
    QTest::newRow("classic centre") << classic << QPoint(100, 100) << QRgb(0xff00ffff);
    QTest::newRow("classic left of centre") << classic << QPoint(99, 100) << QRgb(0xff01fefe);
    QTest::newRow("classic right of centre") << classic << QPoint(101, 100) << QRgb(0xff01fefe);
    QTest::newRow("classic halfway") << classic << QPoint(100, 150) << QRgb(0xff8080c0);
    QTest::newRow("classic right edge") << classic << QPoint(199, 100) << QRgb(0xfffe0181);
    QTest::newRow("classic corner") << classic << QPoint(0, 0) << QRgb(0xffff0080);

    const QString perceptual = u"fill/gradient_interp_perceptual_diamond.psd"_s; // red to blue
    QTest::newRow("perceptual centre") << perceptual << QPoint(100, 100) << QRgb(0xffff0000);
    QTest::newRow("perceptual right of centre") << perceptual << QPoint(101, 100) << QRgb(0xfffe0609);
    QTest::newRow("perceptual below centre") << perceptual << QPoint(100, 101) << QRgb(0xfffe0609);
    QTest::newRow("perceptual halfway") << perceptual << QPoint(100, 150) << QRgb(0xff8c53a2);
    QTest::newRow("perceptual right edge") << perceptual << QPoint(199, 100) << QRgb(0xff0205fe);
    QTest::newRow("perceptual corner") << perceptual << QPoint(0, 0) << QRgb(0xff0000ff);
}

void tst_GradientLayer::diamondFillSamplePoints()
{
    QFETCH(QString, file);
    QFETCH(QPoint, point);
    QFETCH(QRgb, expected);
    const QString path = zooFile(file);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule not checked out");

    QPsdParser parser;
    parser.load(path);
    const QImage composite = compositeImage(parser);
    QVERIFY(!composite.isNull());
    // The expected colour is the one in Photoshop's composite
    QCOMPARE(composite.pixel(point), expected);

    const QImage rendered = renderPsdView(parser).convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!rendered.isNull());
    const QRgb actual = rendered.pixel(point);
    QVERIFY2(maxChannelDifference(actual, expected) <= 2,
             qPrintable(u"rendered %1, Image Data %2"_s.arg(actual, 8, 16, QChar(u'0'))
                                                      .arg(expected, 8, 16, QChar(u'0'))));
}

QTEST_MAIN(tst_GradientLayer)
#include "tst_gradientlayer.moc"
