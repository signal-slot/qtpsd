// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

// Placed, linked, smart-filtered, warped and gradient-overlay ag-psd files
// must render what Photoshop stored: the layer pixels of a placed or linked
// layer, the baked result of a smart filter or a mesh warp, and the gradient
// overlay effect. QPsdView used to score 0% or near 0% against these files'
// own Image Data composite, which pointed the investigation at the wrong
// place.
//
// Six of the seven files carry a single-colour placeholder composite (black
// for the extracted smart-object documents "Layer 1.psd", white for the
// smart-filter and linked-layer files), so their Image Data scores never
// reflected a blank render. For those the reference is the layer pixels
// Photoshop stored, which already contain the smart filter or warp result;
// the test checks that the placeholder premise still holds, so a composite
// that starts decoding to real content is noticed. The four files with a
// committed Photoshop rendering are compared against it, which anchors the
// whole set to ground truth. read/gradient-overlay has a real composite and
// is compared against Image Data.
//
// Two references are checked per row: the project's similarity metric over a
// grid sample of the canvas, and the alpha channel. The similarity metric
// composites over white and ignores near-white pixels, so on its own it cannot
// tell a transparent render from an opaque white one — which is exactly what
// a "QPsdView drew nothing" regression looks like on the placeholder files.

#include <QtTest/QtTest>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <tuple>

using namespace Qt::Literals::StringLiterals;

class tst_PlacedRender : public QObject
{
    Q_OBJECT
public:
    enum Reference { Photoshop, ImageData, StoredLayers };
    Q_ENUM(Reference)

private slots:
    void initTestCase();
    void render_data();
    void render();

private:
    QString m_agPsd;
    QString m_references;
};

static QImage renderPsdView(const QPsdParser &parser)
{
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const QSize canvasSize = model.size();
    if (canvasSize.isEmpty())
        return {};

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

// Keeps the whole canvas but at most 512 pixels on a side, so the metric stays
// cheap on the 3508 x 4960 gradient overlay.
static QImage sample(const QImage &image, int *stepOut)
{
    const int step = qMax(1, qMax(image.width(), image.height()) / 512);
    *stepOut = step;
    if (step == 1)
        return image;
    QImage out(image.width() / step, image.height() / step, QImage::Format_ARGB32);
    for (int y = 0; y < out.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y * step));
        for (int x = 0; x < out.width(); ++x)
            out.setPixel(x, y, line[x * step]);
    }
    return out;
}

// Same metric as tst_psdexporter_similarity::compareImages, copied from
// tst_glowshadow.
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
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + qAbs(s1 - s2) * 0.3 + vDiff * 0.4, vDiff);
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
                const QRgb *nA = reinterpret_cast<const QRgb *>(a.constScanLine(ny));
                const QRgb *nB = reinterpret_cast<const QRgb *>(b.constScanLine(ny));
                for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                    const int nx = x + dx;
                    if (nx < 0 || nx >= w || (dx == 0 && dy == 0))
                        continue;
                    d = qMin(d, pixelDist(p1, nB[nx]));
                    d = qMin(d, pixelDist(nA[nx], p2));
                }
            }
            totalDiff += ramp(d);
        }
    }
    if (pixelsWithContent == 0)
        return 100.0;
    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

// Percentage of sampled pixels whose alpha differs by more than 8.
static double alphaMismatch(const QImage &a, const QImage &b)
{
    const QImage x = a.convertToFormat(QImage::Format_ARGB32);
    const QImage y = b.convertToFormat(QImage::Format_ARGB32);
    if (x.size() != y.size())
        return 100.0;
    qint64 samples = 0;
    qint64 mismatched = 0;
    for (int yy = 0; yy < y.height(); ++yy) {
        const QRgb *xl = reinterpret_cast<const QRgb *>(x.constScanLine(yy));
        const QRgb *yl = reinterpret_cast<const QRgb *>(y.constScanLine(yy));
        for (int xx = 0; xx < y.width(); ++xx) {
            ++samples;
            if (qAbs(qAlpha(xl[xx]) - qAlpha(yl[xx])) > 8)
                ++mismatched;
        }
    }
    return samples ? 100.0 * mismatched / samples : 100.0;
}

void tst_PlacedRender::initTestCase()
{
    m_agPsd = QFINDTESTDATA("../../3rdparty/ag-psd/test/");
    m_references = QFINDTESTDATA("../../../../docs/images/psd2png/ag-psd/");
    if (m_agPsd.isEmpty())
        QSKIP("ag-psd submodule is not initialized");
}

void tst_PlacedRender::render_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<Reference>("reference");

    // Photoshop renders of the extracted smart-object documents and of the
    // smart-filter sources; both are a flat picture of the stored pixels,
    // which is what QPsdView has to reproduce.
    QTest::newRow("read/mesh-transform/Layer 1.psd") << u"read/mesh-transform/Layer 1.psd"_s << Photoshop;
    QTest::newRow("read/placed-transform/Layer 1.psd") << u"read/placed-transform/Layer 1.psd"_s << Photoshop;
    QTest::newRow("read-write/smart-filters/src.psd") << u"read-write/smart-filters/src.psd"_s << Photoshop;
    QTest::newRow("read-write/smart-filters/expected.psd") << u"read-write/smart-filters/expected.psd"_s << Photoshop;
    // A real composite: the gradient overlay effect has to come out right.
    QTest::newRow("read/gradient-overlay/src.psd") << u"read/gradient-overlay/src.psd"_s << ImageData;
    // Placeholder composites: no Photoshop rendering is committed for these,
    // so the reference is the layer pixels Photoshop stored.
    QTest::newRow("read/linked-layers/src.psd") << u"read/linked-layers/src.psd"_s << StoredLayers;
    QTest::newRow("read/smart-filter/src.psd") << u"read/smart-filter/src.psd"_s << StoredLayers;
}

void tst_PlacedRender::render()
{
    QFETCH(QString, file);
    QFETCH(Reference, reference);

    const QString path = QDir(m_agPsd).filePath(file);
    QVERIFY2(QFileInfo::exists(path), qPrintable(path));

    QPsdParser parser;
    parser.load(path);
    const auto header = parser.fileHeader();
    const QSize canvas(header.width(), header.height());
    QVERIFY2(!canvas.isEmpty(), qPrintable(file));

    const QImage composite = QtPsdGui::imageDataToImage(parser.imageData(), header,
                                                        parser.colorModeData(),
                                                        parser.iccProfile());
    QCOMPARE(composite.size(), canvas);

    QImage expected;
    switch (reference) {
    case Photoshop: {
        QVERIFY2(!m_references.isEmpty(), "docs/images/psd2png/ag-psd references are missing");
        QString ref = m_references + file;
        ref.chop(4);
        ref += u".png"_s;
        if (!QFileInfo::exists(ref)) {
            // The documentation generator turns the space in "Layer 1.psd"
            // into a dash: docs/images/psd2png/ag-psd/read/mesh-transform/Layer-1.png
            QString base = QFileInfo(file).completeBaseName();
            base.replace(' ', '-');
            ref = m_references + QFileInfo(file).path() + '/' + base + u".png"_s;
        }
        expected = QImage(ref);
        QVERIFY2(!expected.isNull(), qPrintable(u"no Photoshop reference at %1"_s.arg(ref)));
        break; }
    case ImageData:
        // The premise: this file's composite is a real picture, so a blank or
        // placeholder composite here means the row has to be re-examined.
        QVERIFY2(!QtPsdGui::isBlankImage(composite),
                 "Image Data is a blank placeholder; compare against the layer pixels instead");
        expected = composite.convertToFormat(QImage::Format_ARGB32);
        break;
    case StoredLayers:
        // The premise: this file's composite is a single-colour placeholder,
        // so its Image Data score says nothing about the render.
        QVERIFY2(QtPsdGui::isBlankImage(composite),
                 "Image Data is no longer a blank placeholder; compare against it instead");
        expected = QtPsdGui::layersToImage(parser).convertToFormat(QImage::Format_ARGB32);
        QCOMPARE(expected.size(), canvas);
        QVERIFY2(!QtPsdGui::isBlankImage(expected), "the stored layers carry no content either");
        break;
    }
    QCOMPARE(expected.size(), canvas);

    const QImage rendered = renderPsdView(parser);
    QCOMPARE(rendered.size(), canvas);

    int step = 1;
    const QImage expectedSampled = sample(expected, &step);
    const QImage renderedSampled = sample(rendered, &step);
    QCOMPARE(renderedSampled.size(), expectedSampled.size());

    const double similarity = compareImages(expectedSampled, renderedSampled);
    const double alpha = alphaMismatch(rendered, expected);
    // The Image Data score, reported so a reviewer can see how far the
    // placeholder composite is from the render.
    const double imageDataSimilarity = compareImages(
                sample(composite.convertToFormat(QImage::Format_ARGB32), &step), renderedSampled);
    qInfo().noquote() << u"%1  similarity %2%  alpha mismatch %3%  ImageData_vs_QPsdView %4%"_s
                             .arg(file, QString::number(similarity, 'f', 2),
                                  QString::number(alpha, 'f', 2),
                                  QString::number(imageDataSimilarity, 'f', 2));

    QVERIFY2(similarity >= 95.0,
             qPrintable(u"only %1% of the sampled pixels match the reference"_s.arg(similarity)));
    QVERIFY2(alpha <= 2.0,
             qPrintable(u"%1% of the pixels have a different alpha than the reference"_s.arg(alpha)));
}

QTEST_MAIN(tst_PlacedRender)
#include "tst_placedrender.moc"