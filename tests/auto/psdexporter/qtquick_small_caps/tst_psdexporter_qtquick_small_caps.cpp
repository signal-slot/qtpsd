// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickWindow>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include "../../shared/textface.h"

using namespace Qt::StringLiterals;


// QtQuick Small Caps against the Photoshop composite (Image Data) of the
// Photoshop-authored psd-zoo text/small_caps.psd ("Small Caps", Roboto 36 px).
//
// Photoshop's small capitals measure 20 px tall against 26 px for the full
// capitals, a ratio of 0.77: between Qt's synthesised 70% (Font.SmallCaps)
// and the 80% Flutter synthesises, and equal to the real 'smcp' glyphs of
// Roboto, which the export selects with font.features. The composite
// therefore does not support changing the 70% fallback (it is only used for
// fonts without 'smcp'); the export of this file is within one pixel of it.
class tst_QtQuickSmallCaps : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void compositeRatio();
    void exportRatio();
    void score();

private:
    static double compareImages(const QImage &img1, const QImage &img2);
    static QImage decodeImageData(const QString &psd);
    QImage render(const QString &psd, const QSize &size, QString *faceProblem);
    static QList<int> glyphHeights(const QImage &image);

    QString m_psd;
};

void tst_QtQuickSmallCaps::initTestCase()
{
    m_psd = QStringLiteral(PSD_ZOO_DIR "/text/small_caps.psd");
    if (!QFileInfo::exists(m_psd))
        QSKIP("psd-zoo submodule is not checked out");
}

// Heights of the dark-ink glyph columns, left to right
QList<int> tst_QtQuickSmallCaps::glyphHeights(const QImage &image)
{
    const QImage img = image.convertToFormat(QImage::Format_ARGB32);
    auto dark = [&](int x, int y) {
        const QRgb c = img.pixel(x, y);
        const int a = qAlpha(c);
        return (qGray(c) * a + 255 * (255 - a)) / 255 < 128;
    };
    QList<int> heights;
    int top = -1, bottom = -1;
    for (int x = 0; x <= img.width(); ++x) {
        bool any = false;
        if (x < img.width()) {
            for (int y = 0; y < img.height(); ++y) {
                if (dark(x, y)) {
                    any = true;
                    top = top < 0 ? y : qMin(top, y);
                    bottom = qMax(bottom, y);
                }
            }
        }
        if (!any && top >= 0) {
            heights << bottom - top + 1;
            top = bottom = -1;
        }
    }
    return heights;
}

// "Small Caps": S and C full capitals, the rest small capitals
static void checkRatio(const QList<int> &h, double lo, double hi)
{
    QCOMPARE(h.size(), 9);
    const int cap = h.at(0);
    QCOMPARE(h.at(5), cap);
    const double ratio = double(h.at(1)) / cap;
    qInfo() << "cap height" << cap << "small cap height" << h.at(1) << "ratio" << ratio;
    QVERIFY2(ratio >= lo && ratio <= hi, qPrintable(QString::number(ratio)));
    for (int i : { 1, 2, 3, 4, 6, 7, 8 })
        QVERIFY2(qAbs(h.at(i) - h.at(1)) <= 1, qPrintable(QString::number(i)));
}

void tst_QtQuickSmallCaps::compositeRatio()
{
    const QImage truth = decodeImageData(m_psd);
    QVERIFY(!truth.isNull());
    const QList<int> h = glyphHeights(truth);
    // measured: 26 px capitals, 20 px small capitals
    QCOMPARE(h.value(0), 26);
    QCOMPARE(h.value(1), 20);
    checkRatio(h, 0.76, 0.78);
}

void tst_QtQuickSmallCaps::exportRatio()
{
    const QImage truth = decodeImageData(m_psd);
    QString faceProblem;
    const QImage rendered = render(m_psd, truth.size(), &faceProblem);
    if (rendered.isNull())
        QSKIP("QML cannot be rendered in this environment");
    QPSD_REQUIRE_FACES(faceProblem);
    checkRatio(glyphHeights(rendered), 0.74, 0.80);
}

void tst_QtQuickSmallCaps::score()
{
    const QImage truth = decodeImageData(m_psd);
    QString faceProblem;
    const QImage rendered = render(m_psd, truth.size(), &faceProblem);
    if (rendered.isNull())
        QSKIP("QML cannot be rendered in this environment");
    QPSD_REQUIRE_FACES(faceProblem);
    const double s = compareImages(truth, rendered);
    qInfo() << "score" << s;
    // measured 95.50 (xcb) minus 1.5
    QVERIFY2(s >= 94.0, qPrintable(QString::number(s)));
}

QImage tst_QtQuickSmallCaps::decodeImageData(const QString &psd)
{
    QPsdParser parser;
    parser.load(psd);
    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());
        if (!parser.layerAndMaskInformation().hasMergedAlpha())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    if (image.isNull() && header.width() > 0 && header.height() > 0) {
        image = QImage(QSize(header.width(), header.height()), QImage::Format_ARGB32);
        image.fill(Qt::transparent);
    }
    return image;
}

QImage tst_QtQuickSmallCaps::render(const QString &psd, const QSize &size, QString *faceProblem)
{
    QTemporaryDir out;
    if (!out.isValid())
        return {};
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = model.size();
        auto exporter = QPsdExporterPlugin::plugin("QtQuick");
        if (!exporter)
            return {};
        exporter->exportTo(&model, out.path(), config);
        *faceProblem = TextFace::qmlMismatch(out.path(), guiModel, TextFace::measuredFaces(true));
    }
    const QString qmlPath = out.filePath("MainWindow.ui.qml");
    if (!QFileInfo::exists(qmlPath))
        return {};

    if (QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1) {
        QFile file(qmlPath);
        if (!file.open(QIODevice::ReadWrite))
            return {};
        QString qml = QString::fromUtf8(file.readAll());
        qml.remove(QRegularExpression("layer\\.effect: MultiEffect \\{[^}]*\\}"));
        qml.remove(QRegularExpression("layer\\.enabled: true"));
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
    if (!QTest::qWaitFor([&] { return view.isExposed(); }, 5000))
        return {};
    QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        return {};
    QImage rendered(size, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter p(&rendered);
    p.drawImage(0, 0, grabbed);
    return rendered;
}
// Same metric as tst_PsdExporterSimilarity::compareImages.
double tst_QtQuickSmallCaps::compareImages(const QImage &img1, const QImage &img2)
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


QTEST_MAIN(tst_QtQuickSmallCaps)
#include "tst_psdexporter_qtquick_small_caps.moc"
