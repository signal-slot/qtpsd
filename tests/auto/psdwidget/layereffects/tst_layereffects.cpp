// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Regression test for layer effects (drop shadow, inner shadow, outer/inner
// glow, bevel, satin, color overlay) as rendered by QPsdView. The ag-psd
// effects documents are rendered headless and compared with the Photoshop
// renderings committed under docs/images/psd2png/ag-psd using the same
// perceptual metric as tst_psdexporter_similarity::compareImages.
// The stroke effect on shape layers is checked against the Photoshop-merged
// composite stored in psd-zoo files.

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <tuple>

using namespace Qt::Literals::StringLiterals;

class tst_LayerEffects : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void similarity_data();
    void similarity();
    void effectRegions_data();
    void effectRegions();
    void groupEffects();
    void shapeStrokeEffect_data();
    void shapeStrokeEffect();
    void bevelStyle_data();
    void bevelStyle();

private:
    void requireAgPsd();
    static QImage render(const QString &filePath);
    static double compareImages(const QImage &img1, const QImage &img2);

    QString m_agPsd;
    QString m_references;
    QString m_psdZoo;
};

void tst_LayerEffects::initTestCase()
{
    m_agPsd = QFINDTESTDATA("../../3rdparty/ag-psd/test/");
    m_references = QFINDTESTDATA("../../../../docs/images/psd2png/ag-psd/");
    m_psdZoo = QFINDTESTDATA("../../3rdparty/psd-zoo/");
}

// The ag-psd based checks skip on their own, so that the psd-zoo ones still run
void tst_LayerEffects::requireAgPsd()
{
    if (m_agPsd.isEmpty() || !QFileInfo::exists(m_agPsd + "read/effects/src.psd"_L1))
        QSKIP("ag-psd submodule is not initialized");
    if (m_references.isEmpty())
        QSKIP("docs/images/psd2png/ag-psd references are missing");
}

QImage tst_LayerEffects::render(const QString &filePath)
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
double tst_LayerEffects::compareImages(const QImage &img1, const QImage &img2)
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

void tst_LayerEffects::similarity_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<double>("minimum");

    // Minimums sit a few points under the scores reached with the effects
    // fixes (about 93-94); the scores before them are noted.
    QTest::newRow("read/effects") << u"read/effects/src"_s << 88.0;                         // before: 74.8
    QTest::newRow("read-write/effects/src") << u"read-write/effects/src"_s << 88.0;         // before: 76.3
    QTest::newRow("read-write/effects/expected") << u"read-write/effects/expected"_s << 88.0; // before: 76.3
    QTest::newRow("write/effects/expected") << u"write/effects/expected"_s << 88.0;         // before: 74.8
    QTest::newRow("read/animation-effects") << u"read/animation-effects/src"_s << 88.0;     // before: 71.4
    QTest::newRow("read-write/animation-effects/src") << u"read-write/animation-effects/src"_s << 88.0; // before: 71.4
}

void tst_LayerEffects::similarity()
{
    requireAgPsd();
    if (QTest::currentTestResolved()) // skipped in requireAgPsd()
        return;
    QFETCH(QString, psd);
    QFETCH(double, minimum);

    const QString psdPath = m_agPsd + psd + ".psd"_L1;
    const QString refPath = m_references + psd + ".png"_L1;
    if (!QFileInfo::exists(psdPath))
        QSKIP(qPrintable("missing "_L1 + psdPath));
    const QImage reference(refPath);
    QVERIFY2(!reference.isNull(), qPrintable(refPath));

    const QImage rendered = render(psdPath);
    QVERIFY(!rendered.isNull());
    if (qEnvironmentVariableIsSet("QTPSD_LAYEREFFECTS_OUTPUT")) {
        const QString out = qEnvironmentVariable("QTPSD_LAYEREFFECTS_OUTPUT") + u'/' + QString(psd).replace(u'/', u'_') + ".png"_L1;
        rendered.save(out);
        // Side by side (reference | QPsdView), enlarged, for inspection
        QImage pair(reference.width() * 2, reference.height(), QImage::Format_ARGB32);
        pair.fill(Qt::white);
        QPainter p(&pair);
        p.drawImage(0, 0, reference);
        p.drawImage(reference.width(), 0, rendered);
        p.end();
        pair.scaled(pair.size() * 3).save(QString(out).replace(".png"_L1, "_pair.png"_L1));
    }

    const double score = compareImages(rendered, reference);
    qInfo().noquote() << psd << "score" << QString::number(score, 'f', 2);
    QVERIFY2(score >= minimum,
             qPrintable(u"%1 scored %2%, expected at least %3%"_s.arg(psd).arg(score, 0, 'f', 2).arg(minimum)));
}

void tst_LayerEffects::effectRegions_data()
{
    QTest::addColumn<QRect>("region");
    QTest::addColumn<double>("minimum");

    // Layers of read/effects/src.psd, each carrying one kind of effect,
    // with room for what the effect paints around the layer
    // (scores with the fixes / before them)
    QTest::newRow("drop shadow") << QRect(22, 117, 154, 63).adjusted(-4, -4, 12, 12) << 95.0;   // 97.2 / 92.2
    QTest::newRow("inner shadow") << QRect(9, 6, 154, 83) << 95.0;                              // 99.9 / 55.4
    QTest::newRow("outer and inner glow") << QRect(121, 80, 63, 33).adjusted(-6, -6, 6, 6) << 95.0; // 99.9 / 99.8
    QTest::newRow("bevel") << QRect(4, 166, 60, 30) << 96.0;                                    // 99.5 / 91.3
    // The layer's effects are switched off (masterFXSwitch): no color overlay
    QTest::newRow("effects switched off") << QRect(19, 7, 77, 27) << 95.0;                      // 100 / 33.3
}

void tst_LayerEffects::effectRegions()
{
    requireAgPsd();
    if (QTest::currentTestResolved()) // skipped in requireAgPsd()
        return;
    QFETCH(QRect, region);
    QFETCH(double, minimum);

    const QImage reference(m_references + "read/effects/src.png"_L1);
    QVERIFY(!reference.isNull());
    const QImage rendered = render(m_agPsd + "read/effects/src.psd"_L1);
    QVERIFY(!rendered.isNull());

    const QRect r = region.intersected(reference.rect());
    const double score = compareImages(rendered.copy(r), reference.copy(r));
    qInfo().noquote() << QTest::currentDataTag() << "score" << QString::number(score, 'f', 2);
    QVERIFY2(score >= minimum,
             qPrintable(u"%1 scored %2%, expected at least %3%"_s.arg(QString::fromLatin1(QTest::currentDataTag()))
                            .arg(score, 0, 'f', 2).arg(minimum)));
}

void tst_LayerEffects::groupEffects()
{
    requireAgPsd();
    if (QTest::currentTestResolved()) // skipped in requireAgPsd()
        return;
    // A drop shadow on a group, lit by the document's global light. There
    // is no Photoshop rendering of this file; its merged image is.
    const QString psdPath = m_agPsd + "read/group-drop-shadows/src.psd"_L1;
    QPsdParser parser;
    parser.load(psdPath);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const QImage merged = model.mergedImage();
    QVERIFY(!merged.isNull());

    const QImage rendered = render(psdPath);
    const double score = compareImages(rendered, merged);
    qInfo().noquote() << "read/group-drop-shadows score" << QString::number(score, 'f', 2);
    QVERIFY2(score >= 95.0, qPrintable(u"scored %1%"_s.arg(score, 0, 'f', 2)));

    // The shadow falls down and to the right of the rectangle (global
    // angle 135 degrees), not straight down (the layer's own 90 degrees)
    const QRgb right = rendered.pixel(720, 300);
    QVERIFY2(qAlpha(right) > 128 && qBlue(right) > qRed(right) + 64,
             qPrintable(u"no shadow right of the rectangle: #%1"_s.arg(right, 8, 16, QChar(u'0'))));
}

void tst_LayerEffects::shapeStrokeEffect_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<QList<QPoint>>("points");

    // An ellipse or rectangle shape (fill #F0F0F0, edge at x = 40 and 160 on
    // row 100) with a stroke effect. Points on the band, just beside it and
    // inside the fill; scores before the fix are noted.
    // Outside 12 px, smooth red to blue gradient laid out over the stroked
    // bounds (red at x = 28, blue at x = 172)                      (68.78)
    QTest::newRow("effect/stroke_gradient_smooth")
            << u"effect/stroke_gradient_smooth"_s
            << QList<QPoint>{ {29, 100}, {34, 100}, {38, 100}, {45, 100}, {100, 100},
                              {150, 100}, {162, 100}, {170, 100}, {175, 100}, {25, 100} };
    // Inside 16 px, two-stop red to blue stripes at 45 degrees: solid red
    // (the last stop is reached only at the very end)               (62.82)
    QTest::newRow("effect/stroke_gradient_stripes")
            << u"effect/stroke_gradient_stripes"_s
            << QList<QPoint>{ {42, 100}, {54, 100}, {58, 100}, {100, 100}, {100, 42},
                              {142, 100}, {146, 100}, {158, 100}, {158, 158}, {36, 100} };
    // Outside 16 px, pattern at an angle                            (89.07)
    QTest::newRow("effect/stroke_pattern_angle")
            << u"effect/stroke_pattern_angle"_s
            << QList<QPoint>{ {30, 100}, {37, 100}, {45, 100}, {100, 100}, {100, 30},
                              {165, 100}, {170, 100}, {100, 170}, {20, 100} };
}

void tst_LayerEffects::shapeStrokeEffect()
{
    QFETCH(QString, psd);
    QFETCH(QList<QPoint>, points);

    if (m_psdZoo.isEmpty())
        QSKIP("psd-zoo submodule is not initialized");
    const QString psdPath = m_psdZoo + psd + ".psd"_L1;
    if (!QFileInfo::exists(psdPath))
        QSKIP(qPrintable("missing "_L1 + psdPath));

    // Truth is the composite Photoshop stored in the file
    QPsdParser parser;
    parser.load(psdPath);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const QImage merged = model.mergedImage().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!merged.isNull());
    const QImage rendered = render(psdPath);
    QCOMPARE(rendered.size(), merged.size());

    for (const QPoint &pt : std::as_const(points)) {
        const QRgb want = merged.pixel(pt);
        const QRgb got = rendered.pixel(pt);
        const int diff = qMax(qMax(qAbs(qRed(want) - qRed(got)), qAbs(qGreen(want) - qGreen(got))),
                              qMax(qAbs(qBlue(want) - qBlue(got)), qAbs(qAlpha(want) - qAlpha(got))));
        QVERIFY2(diff <= 24, qPrintable(u"(%1, %2): #%3, Photoshop #%4"_s.arg(pt.x()).arg(pt.y())
                                            .arg(got, 8, 16, QChar(u'0')).arg(want, 8, 16, QChar(u'0'))));
    }

    const double score = compareImages(rendered, merged);
    qInfo().noquote() << psd << "score" << QString::number(score, 'f', 2);
    QVERIFY2(score >= 98.0, qPrintable(u"%1 scored %2%"_s.arg(psd).arg(score, 0, 'f', 2)));
}

void tst_LayerEffects::bevelStyle_data()
{
    QTest::addColumn<QString>("file");
    // Outer bevel leaves the layer unchanged; stroke emboss shades only the stroke
    QTest::newRow("outer") << u"bevel/outer"_s;
    QTest::newRow("stroke_emboss") << u"bevel/stroke_emboss"_s;
}

void tst_LayerEffects::bevelStyle()
{
    QFETCH(QString, file);
    if (m_psdZoo.isEmpty())
        QSKIP("psd-zoo submodule is not initialized");
    const QString psdPath = m_psdZoo + file + ".psd"_L1;
    if (!QFileInfo::exists(psdPath))
        QSKIP(qPrintable("missing "_L1 + psdPath));

    QPsdParser parser;
    parser.load(psdPath);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const QImage merged = model.mergedImage().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!merged.isNull());
    const QImage rendered = render(psdPath);
    const double score = compareImages(rendered, merged);
    qInfo().noquote() << file << "score" << QString::number(score, 'f', 2);
    QVERIFY2(score >= 99.0, qPrintable(u"scored %1%"_s.arg(score, 0, 'f', 2)));
}

QTEST_MAIN(tst_LayerEffects)
#include "tst_layereffects.moc"
