// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;

// 1.0 - mean absolute RGB difference of two images flattened onto white.
static double similarity(const QImage &a, const QImage &b)
{
    auto flat = [](const QImage &i) {
        QImage out(i.size(), QImage::Format_RGB32);
        out.fill(Qt::white);
        QPainter p(&out);
        p.drawImage(0, 0, i);
        return out;
    };
    const QImage fa = flat(a), fb = flat(b);
    double sum = 0;
    for (int y = 0; y < fa.height(); ++y) {
        const QRgb *la = reinterpret_cast<const QRgb *>(fa.constScanLine(y));
        const QRgb *lb = reinterpret_cast<const QRgb *>(fb.constScanLine(y));
        for (int x = 0; x < fa.width(); ++x)
            sum += (qAbs(qRed(la[x]) - qRed(lb[x])) + qAbs(qGreen(la[x]) - qGreen(lb[x])) + qAbs(qBlue(la[x]) - qBlue(lb[x]))) / 3.0;
    }
    return 1.0 - sum / (255.0 * fa.width() * fa.height());
}

class tst_Bits32 : public QObject
{
    Q_OBJECT
private slots:
    void composite();
    void psdView();
    void layers();
};

void tst_Bits32::composite()
{
    const QString psd = QFINDTESTDATA("../../3rdparty/ag-psd/test/read/32bits/src.psd");
    const QString ref = QFINDTESTDATA("../../../../docs/images/psd2png/ag-psd/read/32bits/src.png");
    QVERIFY(!psd.isEmpty());
    QVERIFY(!ref.isEmpty());

    QPsdParser parser;
    parser.load(psd);
    QCOMPARE(parser.fileHeader().depth(), 32);
    const QImage reference(ref);
    QVERIFY(!reference.isNull());

    // The merged data of this file is blank, so Image Data falls back to the flattened layers.
    QImage image = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(), parser.colorModeData());
    QVERIFY(!image.isNull());
    QCOMPARE(image.size(), reference.size());
    QVERIFY(QtPsdGui::isBlankImage(image));
    image = QtPsdGui::layersToImage(parser);
    QCOMPARE(image.size(), reference.size());
    const double s = similarity(image, reference);
    QVERIFY2(s > 0.95, qPrintable(u"similarity %1"_s.arg(s)));
}

void tst_Bits32::psdView()
{
    const QString psd = QFINDTESTDATA("../../3rdparty/ag-psd/test/read/32bits/src.psd");
    const QString ref = QFINDTESTDATA("../../../../docs/images/psd2png/ag-psd/read/32bits/src.png");
    QVERIFY(!psd.isEmpty());
    const QImage reference(ref);

    QPsdParser parser;
    parser.load(psd);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    QPsdView view;
    const QSize canvasSize = model.size();
    QCOMPARE(canvasSize, reference.size());
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);
    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    {
        QPainter painter(&rendered);
        view.render(&painter);
    }
    const double s = similarity(rendered, reference);
    QVERIFY2(s > 0.95, qPrintable(u"similarity %1"_s.arg(s)));
}

void tst_Bits32::layers()
{
    const QString psd = QFINDTESTDATA("../../3rdparty/ag-psd/test/read/32bits/src.psd");
    QVERIFY(!psd.isEmpty());
    QPsdParser parser;
    parser.load(psd);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    QCOMPARE(records.size(), 2);
    for (int i = 0; i < records.size(); ++i) {
        const QString ref = QFINDTESTDATA(u"../../3rdparty/ag-psd/test/read/32bits/layer-%1.png"_s.arg(i));
        QVERIFY(!ref.isEmpty());

        const QImage reference(ref);
        const QImage image = QtPsdGui::imageDataToImage(records.at(i).imageData(), parser.fileHeader(), parser.colorModeData());
        QVERIFY(!image.isNull());
        QCOMPARE(image.size(), reference.size());
        const double s = similarity(image, reference);
        QVERIFY2(s > 0.95, qPrintable(u"layer %1 similarity %2"_s.arg(i).arg(s)));
    }
}

QTEST_MAIN(tst_Bits32)
#include "tst_bits32.moc"
