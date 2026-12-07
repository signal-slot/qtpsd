// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <tuple>

using namespace Qt::Literals::StringLiterals;

// Adjustment layers are painted by QPsdAdjustmentItem, which reads back what is
// already painted below it. This renders them through QPsdView::render into a
// QImage (the path tst_qpsdview uses) and checks that
//  - the result is not blank,
//  - it is close to the Photoshop-merged composite stored in the same file, and
//  - the "paint device does not support readback" warning is never printed.
// The composite is the only ground truth.
//
// The floors are the scores measured on Linux offscreen (all 100.00) minus a
// margin for antialiasing differences on other platforms. A rendering that skips
// the adjustment (as when the readback fails) scores far below them.

struct Row {
    const char *file;
    double floor;
};

static const Row kRows[] = {
    {"adjustment/exposure.psd", 95.0},
    {"adjustment/levels.psd", 95.0},
    {"adjustment/black_white.psd", 95.0},
};

static QStringList s_warnings;
static QtMessageHandler s_previousHandler = nullptr;

static void collectingHandler(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    if (msg.contains("readback"_L1, Qt::CaseInsensitive))
        s_warnings << msg;
    if (s_previousHandler)
        s_previousHandler(type, context, msg);
}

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

// The Photoshop-merged composite, prepared like tst_image_data_to_image does.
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

// Same metric as tst_psdexporter_similarity (compareImages).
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


class tst_AdjustmentReadback : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase();
    void render_data();
    void render();

private:
    QDir m_zoo;
};

void tst_AdjustmentReadback::initTestCase()
{
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/adjustment/exposure.psd");
    if (probe.isEmpty() || !QFile::exists(probe))
        QSKIP("psd-zoo submodule is not available");
    QDir root(QFileInfo(probe).absolutePath());
    QVERIFY(root.cdUp());
    m_zoo = root;
    s_previousHandler = qInstallMessageHandler(collectingHandler);
}

void tst_AdjustmentReadback::cleanupTestCase()
{
    if (s_previousHandler)
        qInstallMessageHandler(s_previousHandler);
}

void tst_AdjustmentReadback::render_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const auto &row : kRows)
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << row.floor;
}

void tst_AdjustmentReadback::render()
{
    QFETCH(QString, file);
    QFETCH(double, floor);

    const QString path = m_zoo.absoluteFilePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(path));

    QPsdParser parser;
    parser.load(path);

    s_warnings.clear();
    const QImage rendered = renderPsdView(parser);
    QVERIFY2(s_warnings.isEmpty(), qPrintable(s_warnings.join(u'\n')));
    QVERIFY(!rendered.isNull());

    // Not blank: something opaque was painted and it is not plain white. The
    // zoo files are flat colour fields, so a single colour is expected.
    const QRgb first = rendered.pixel(rendered.width() / 2, rendered.height() / 2);
    qDebug() << file << "centre pixel" << Qt::hex << first;
    QVERIFY2(qAlpha(first) != 0, "rendering is transparent in the middle");
    QVERIFY2((first & 0xffffff) != 0xffffff, "rendering is white in the middle");

    const QImage composite = compositeImage(parser);
    QVERIFY(!composite.isNull());
    QCOMPARE(rendered.size(), composite.size());
    const double score = compareImages(rendered, composite);
    qDebug() << file << "similarity" << score;
    QVERIFY2(score >= floor, qPrintable(u"%1: similarity %2 below %3"_s.arg(file).arg(score).arg(floor)));
}

QTEST_MAIN(tst_AdjustmentReadback)
#include "tst_adjustmentreadback.moc"
