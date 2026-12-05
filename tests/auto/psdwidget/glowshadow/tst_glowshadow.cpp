// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Outer glow keeps its colour after the blur and drop shadows fall down-right
// for a 120 degree light, checked on ag-psd read/blend-mode against the
// Photoshop rendering.

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <tuple>

using namespace Qt::Literals::StringLiterals;

class tst_GlowShadow : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void glowColor();
    void shadowSide();
    void similarity();

private:
    static QImage render(const QString &filePath);
    static double compareImages(const QImage &img1, const QImage &img2);
    QImage m_rendered;
    QImage m_reference;
};

void tst_GlowShadow::initTestCase()
{
    const QString agPsd = QFINDTESTDATA("../../3rdparty/ag-psd/test/");
    const QString refs = QFINDTESTDATA("../../../../docs/images/psd2png/ag-psd/");
    if (agPsd.isEmpty() || !QFileInfo::exists(agPsd + "read/blend-mode/src.psd"_L1))
        QSKIP("ag-psd submodule is not initialized");
    if (refs.isEmpty())
        QSKIP("docs/images/psd2png/ag-psd references are missing");
    m_reference = QImage(refs + "read/blend-mode/src.png"_L1).convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!m_reference.isNull());
    m_rendered = render(agPsd + "read/blend-mode/src.psd"_L1).convertToFormat(QImage::Format_ARGB32);
    QVERIFY(m_rendered.size() == m_reference.size());
}

QImage tst_GlowShadow::render(const QString &filePath)
{
    QPsdParser parser;
    parser.load(filePath);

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

// Same metric as tst_psdexporter_similarity::compareImages.
double tst_GlowShadow::compareImages(const QImage &img1, const QImage &img2)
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

void tst_GlowShadow::glowColor()
{
    // Photoshop has (255,255,190) in the glow halo at (80,125): the blur must
    // not turn the glow into black
    const QRgb ref = m_reference.pixel(80, 125);
    const QRgb got = m_rendered.pixel(80, 125);
    QVERIFY(qAlpha(ref) > 0);
    QVERIFY2(qAlpha(got) > 0, "no glow at (80,125)");
    QVERIFY2(qAbs(qRed(got) - qRed(ref)) < 24 && qAbs(qGreen(got) - qGreen(ref)) < 24
             && qAbs(qBlue(got) - qBlue(ref)) < 24,
             qPrintable(u"got %1 expected %2"_s.arg(got, 8, 16).arg(ref, 8, 16)));
}

void tst_GlowShadow::shadowSide()
{
    // Over the whole picture the Photoshop image and ours must agree about
    // which side the darkening falls on: compare the luminance centroid shift
    // of the pixels that differ from white
    auto centroid = [](const QImage &img) {
        double sx = 0, sy = 0, sw = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x) {
                const QRgb p = img.pixel(x, y);
                const double a = qAlpha(p) / 255.0;
                const double dark = a * (1.0 - qGray(p) / 255.0);
                sx += dark * x; sy += dark * y; sw += dark;
            }
        return QPointF(sx / qMax(sw, 1e-9), sy / qMax(sw, 1e-9));
    };
    const QPointF r = centroid(m_reference);
    const QPointF g = centroid(m_rendered);
    QVERIFY2(qAbs(r.x() - g.x()) < 6 && qAbs(r.y() - g.y()) < 6,
             qPrintable(u"centroid ref (%1,%2) got (%3,%4)"_s.arg(r.x()).arg(r.y()).arg(g.x()).arg(g.y())));
}

void tst_GlowShadow::similarity()
{
    QVERIFY2(compareImages(m_reference, m_rendered) > 95.0,
             qPrintable(QString::number(compareImages(m_reference, m_rendered))));
}

QTEST_MAIN(tst_GlowShadow)
#include "tst_glowshadow.moc"
