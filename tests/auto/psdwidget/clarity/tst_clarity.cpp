// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

// Guard for the Camera Raw filter adjustment (clrd) in QPsdView: Clarity and
// Dehaze (applyCameraRaw in src/psdgui/qpsdadjustments.cpp).
//
// Each psd-zoo file is a 200x200 document: a grey radial gradient, a red
// (200,60,40) disc ("Ellipse 1") in its middle and a clrd layer on top.
// QPsdView's rendering is compared with the Photoshop-merged composite
// ("Image Data") stored in the same file; every expected value is read from
// that Image Data.
//
//  - clarity_positive.psd (Clarity +60): Photoshop darkens the grey midtones,
//    e.g. the ring pixel (100,30) from 172 to 161; QPsdView used to ignore
//    Clarity (172). The rendering must be within RingTolerance of the Image
//    Data there.
//  - clarity_dehaze_max.psd (Clarity +100, Dehaze +100): Photoshop darkens the
//    rim of the disc, (64,100) has red 142 against 178 at the centre, and
//    keeps the centre's green at 25. QPsdView rendered red 190 at the rim and
//    a green of 0 in the whole disc (Dehaze strength 0.999 and a wide guided
//    filter). The rim's red must be <= RimRedMax and the centre's green within
//    CentreGreenTolerance of the Image Data.
//  - On both files the mean absolute error against the Image Data must stay
//    below the bound set when the model was fitted (6.07 resp. 6.79 levels
//    before, 1.58 resp. 3.78 after).

#include <QtTest/QtTest>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

using namespace Qt::Literals::StringLiterals;

namespace {

constexpr int RingTolerance = 5;
constexpr int RimRedMax = 160;
constexpr int CentreGreenTolerance = 8;

QImage renderPsdView(const QPsdParser &parser)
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

// The Photoshop-merged composite, prepared like tst_image_data_to_image does
QImage compositeImage(const QPsdParser &parser)
{
    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());
        if (!parser.layerAndMaskInformation().hasMergedAlpha())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    if (!image.isNull())
        image = image.convertToFormat(QImage::Format_ARGB32);
    return image;
}

double meanAbsError(const QImage &a, const QImage &b)
{
    double sum = 0.0;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *la = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *lb = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            sum += qAbs(qRed(la[x]) - qRed(lb[x])) + qAbs(qGreen(la[x]) - qGreen(lb[x]))
                + qAbs(qBlue(la[x]) - qBlue(lb[x]));
        }
    }
    return sum / (3.0 * a.width() * a.height());
}

QString rgbString(QRgb c)
{
    return u"(%1,%2,%3)"_s.arg(qRed(c)).arg(qGreen(c)).arg(qBlue(c));
}

} // namespace

class tst_Clarity : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void clarityPositive();
    void clarityDehazeMax();

private:
    // Loads a file, checks it carries a clrd layer, renders it and decodes
    // its Image Data; returns the bounds of the disc layer ("Ellipse 1")
    QRect load(const QString &file, QImage *rendered, QImage *composite);

    QDir m_adjustment;
};

void tst_Clarity::initTestCase()
{
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/adjustment/clarity_dehaze_max.psd");
    if (probe.isEmpty() || !QFile::exists(probe))
        QSKIP("psd-zoo submodule is not available");
    m_adjustment = QDir(QFileInfo(probe).absolutePath());
}

QRect tst_Clarity::load(const QString &file, QImage *rendered, QImage *composite)
{
    const QString path = m_adjustment.filePath(file);
    if (!QFile::exists(path)) {
        QTest::qFail(qPrintable(u"%1: file not found"_s.arg(path)), __FILE__, __LINE__);
        return {};
    }
    QPsdParser parser;
    parser.load(path);

    QRect disc;
    bool hasCameraRaw = false;
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &record : records) {
        if (record.additionalLayerInformation().contains("clrd"))
            hasCameraRaw = true;
        if (record.name().startsWith("Ellipse"))
            disc = record.rect();
    }
    if (!hasCameraRaw) {
        QTest::qFail(qPrintable(u"%1: no Camera Raw filter (clrd) layer"_s.arg(file)), __FILE__, __LINE__);
        return {};
    }

    *composite = compositeImage(parser);
    *rendered = renderPsdView(parser).convertToFormat(QImage::Format_ARGB32);
    if (composite->isNull() || rendered->size() != composite->size()) {
        QTest::qFail(qPrintable(u"%1: rendering %2x%3 vs Image Data %4x%5"_s.arg(file)
                                .arg(rendered->width()).arg(rendered->height())
                                .arg(composite->width()).arg(composite->height())),
                     __FILE__, __LINE__);
        return {};
    }
    return disc;
}

void tst_Clarity::clarityPositive()
{
    QImage rendered, composite;
    const QRect disc = load(u"clarity_positive.psd"_s, &rendered, &composite);
    if (QTest::currentTestFailed())
        return;
    QVERIFY2(!disc.isEmpty(), "no Ellipse layer");

    // A grey ring pixel above the disc
    const QPoint ring(100, 30);
    QVERIFY(!disc.contains(ring));
    const QRgb ps = composite.pixel(ring);
    const QRgb qv = rendered.pixel(ring);
    QVERIFY2(qRed(ps) == qGreen(ps) && qGreen(ps) == qBlue(ps),
             qPrintable(u"Image Data ring pixel is not grey: %1"_s.arg(rgbString(ps))));
    QVERIFY2(qAbs(qRed(qv) - qRed(ps)) <= RingTolerance,
             qPrintable(u"ring %1: QPsdView %2, Image Data %3"_s
                        .arg(u"(100,30)"_s, rgbString(qv), rgbString(ps))));

    const double mae = meanAbsError(rendered, composite);
    qInfo("clarity_positive: ring QPsdView %s, Image Data %s, mean abs error %.3f",
          qPrintable(rgbString(qv)), qPrintable(rgbString(ps)), mae);
    QVERIFY2(mae < 3.0, qPrintable(u"mean abs error %1 (Clarity not applied: 6.07)"_s.arg(mae)));
}

void tst_Clarity::clarityDehazeMax()
{
    QImage rendered, composite;
    const QRect disc = load(u"clarity_dehaze_max.psd"_s, &rendered, &composite);
    if (QTest::currentTestFailed())
        return;
    QVERIFY2(!disc.isEmpty(), "no Ellipse layer");

    // The rim pixel just inside the disc's left edge, and the disc centre
    const QPoint rim(64, 100);
    const QPoint centre(disc.left() + disc.width() / 2, disc.top() + disc.height() / 2);
    QVERIFY2(disc.contains(rim) && rim.x() - disc.left() <= 6,
             qPrintable(u"(64,100) is not on the rim of the disc %1,%2 %3x%4"_s
                        .arg(disc.x()).arg(disc.y()).arg(disc.width()).arg(disc.height())));

    const QRgb psRim = composite.pixel(rim);
    const QRgb qvRim = rendered.pixel(rim);
    const QRgb psCentre = composite.pixel(centre);
    const QRgb qvCentre = rendered.pixel(centre);
    const double mae = meanAbsError(rendered, composite);
    qInfo("clarity_dehaze_max: rim QPsdView %s, Image Data %s; centre (%d,%d) QPsdView %s, Image Data %s; mean abs error %.3f",
          qPrintable(rgbString(qvRim)), qPrintable(rgbString(psRim)), centre.x(), centre.y(),
          qPrintable(rgbString(qvCentre)), qPrintable(rgbString(psCentre)), mae);

    // The Image Data itself: a darkened rim, a centre with green left
    QVERIFY2(qRed(psRim) <= RimRedMax, qPrintable(u"Image Data rim %1"_s.arg(rgbString(psRim))));
    QVERIFY2(qRed(psCentre) > qRed(psRim), qPrintable(u"Image Data centre %1"_s.arg(rgbString(psCentre))));

    QVERIFY2(qRed(qvRim) <= RimRedMax,
             qPrintable(u"rim red %1 > %2 (Image Data %3)"_s.arg(qRed(qvRim)).arg(RimRedMax).arg(qRed(psRim))));
    QVERIFY2(qAbs(qGreen(qvCentre) - qGreen(psCentre)) <= CentreGreenTolerance,
             qPrintable(u"centre green %1, Image Data %2"_s.arg(qGreen(qvCentre)).arg(qGreen(psCentre))));
    QVERIFY2(mae < 5.0, qPrintable(u"mean abs error %1 (before the re-fit: 6.79)"_s.arg(mae)));
}

QTEST_MAIN(tst_Clarity)
#include "tst_clarity.moc"
