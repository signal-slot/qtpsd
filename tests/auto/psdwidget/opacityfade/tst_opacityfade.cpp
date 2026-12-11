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

using namespace Qt::Literals::StringLiterals;

// Guard: QPsdView fades a layer by its opacity (and fill opacity) to the
// levels Photoshop has in the merged composite ("Image Data") of the same
// file, i.e. 255 - (255 - c) * opacity rounded to the nearest level, not to
// QPainter's constant opacity, which comes out one level lighter
// (psdFaded() in src/psdwidget/qpsdcustomblend_p.h).
// Measure: over the pixels where either image has content (composited over
// white, as in scripts/measure_qpsdview_similarity.sh), the share of pixels
// identical to the Image Data and the mean signed difference in levels
// (rendering minus Image Data, the three channels averaged). Measured with
// QPainter's opacity / with the rounded fade:
//   effect/drop_shadow_knockout  opacity 128/255 and a knocked-out drop shadow
//                                14.36 %, +0.856 / 100.00 %, 0.000
//   layer/opacity_gradient       opacities 26, 64, 128 and 191/255
//                                20.00 %, +0.533 / 100.00 %, 0.000
//   fill/opacity                 fill opacity 128/255
//                                 0.00 %, +0.667 / 100.00 %, 0.000
//   layer/background_locked      opacity 179/255 over part of the canvas
//                                 0.00 %, +1.000 / 100.00 %, 0.000
class tst_OpacityFade : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void fade_data();
    void fade();

private:
    QDir m_zoo;
};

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

void tst_OpacityFade::initTestCase()
{
    // The probe lives in <psd-zoo>/effect; the rows are relative to <psd-zoo>.
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/effect/drop_shadow_knockout.psd");
    if (probe.isEmpty() || !QFile::exists(probe)) {
        QSKIP("psd-zoo submodule is not available");
        return;
    }
    QDir root(QFileInfo(probe).absolutePath());
    QVERIFY2(root.cdUp(), qPrintable(u"cannot reach the psd-zoo root from %1"_s
                                     .arg(QFileInfo(probe).absolutePath())));
    m_zoo = root;
}

void tst_OpacityFade::fade_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("drop_shadow_knockout") << u"effect/drop_shadow_knockout.psd"_s;
    QTest::newRow("opacity_gradient") << u"layer/opacity_gradient.psd"_s;
    QTest::newRow("fill_opacity") << u"fill/opacity.psd"_s;
    QTest::newRow("background_locked") << u"layer/background_locked.psd"_s;
}

void tst_OpacityFade::fade()
{
    QFETCH(QString, file);
    const QString path = m_zoo.filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(u"%1: file not found"_s.arg(file)));

    QPsdParser parser;
    parser.load(path);
    const QImage composite = compositeImage(parser);
    QVERIFY2(!composite.isNull(), "no Image Data composite");
    const QImage rendered = renderPsdView(parser);
    QVERIFY2(!rendered.isNull(), "QPsdView rendering is empty");
    QCOMPARE(rendered.size(), composite.size());

    auto overWhite = [](QRgb p) {
        const int a = qAlpha(p);
        return qRgb((qRed(p) * a + 255 * (255 - a)) / 255, (qGreen(p) * a + 255 * (255 - a)) / 255,
                    (qBlue(p) * a + 255 * (255 - a)) / 255);
    };
    auto blank = [](QRgb p) { return qRed(p) >= 250 && qGreen(p) >= 250 && qBlue(p) >= 250; };
    qint64 content = 0;
    qint64 exact = 0;
    qint64 sum = 0;
    for (int y = 0; y < composite.height(); ++y) {
        for (int x = 0; x < composite.width(); ++x) {
            const QRgb a = overWhite(composite.pixel(x, y));
            const QRgb b = overWhite(rendered.pixel(x, y));
            if (blank(a) && blank(b))
                continue;
            ++content;
            if (a == b)
                ++exact;
            sum += (qRed(b) - qRed(a)) + (qGreen(b) - qGreen(a)) + (qBlue(b) - qBlue(a));
        }
    }
    QVERIFY2(content > 0, qPrintable(u"%1: no content"_s.arg(file)));
    const double exactShare = 100.0 * double(exact) / double(content);
    const double mean = double(sum) / (3.0 * double(content));
    const QString info = u"%1: %2 % of %3 pixels identical to the Image Data, mean difference %4 levels"_s
        .arg(file).arg(exactShare, 0, 'f', 2).arg(content).arg(mean, 0, 'f', 3);
    qInfo().noquote() << info;
    // Room for a few pixels of rounding elsewhere, far from QPainter's bias
    QVERIFY2(exactShare >= 99.9, qPrintable(info));
    QVERIFY2(qAbs(mean) <= 0.01, qPrintable(info));
}

QTEST_MAIN(tst_OpacityFade)

#include "tst_opacityfade.moc"
