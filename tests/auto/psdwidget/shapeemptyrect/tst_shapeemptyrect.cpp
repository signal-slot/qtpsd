// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

class tst_ShapeEmptyRect : public QObject
{
    Q_OBJECT
private slots:
    void photoshopComposite();
    void agPsdSmoke();
};

static QImage renderPsdView(const QString &filePath)
{
    QPsdParser parser;
    parser.load(filePath);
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

// Photoshop-authored psd-zoo file: its only shape layer is a SoCo fill with a
// vector mask and an empty layer record rect (a 32-bit document stores no
// cached pixels for it). The expected colours are read from the
// Photoshop-merged Image Data of the same file.
void tst_ShapeEmptyRect::photoshopComposite()
{
    const QString psd = QFINDTESTDATA("../../3rdparty/psd-zoo/psb/depth_32bit.psb");
    if (psd.isEmpty())
        QSKIP("psd-zoo submodule not available");

    QPsdParser parser;
    parser.load(psd);

    // Decoded fact: a fill layer (SoCo) with a vector mask, no pixel rect
    bool foundEmptyRectShape = false;
    for (const auto &record : parser.layerAndMaskInformation().layerInfo().records()) {
        const auto keys = record.additionalLayerInformation().keys();
        if (record.rect().isEmpty() && keys.contains("SoCo") && keys.contains("vmsk"))
            foundEmptyRectShape = true;
    }
    QVERIFY(foundEmptyRectShape);

    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    QVERIFY(imageData.width() > 0 && imageData.height() > 0);
    QImage composite = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile())
                           .convertToFormat(QImage::Format_RGB32);
    QVERIFY(!composite.isNull());
    QCOMPARE(composite.size(), header.size());

    const QImage rendered = renderPsdView(psd);
    QVERIFY(!rendered.isNull());
    QCOMPARE(rendered.size(), composite.size());
    QImage img(rendered.size(), QImage::Format_RGB32);
    img.fill(Qt::white);
    {
        QPainter p(&img);
        p.drawImage(0, 0, rendered);
    }

    auto near = [](const QColor &a, const QColor &b) {
        return qAbs(a.red() - b.red()) < 40 && qAbs(a.green() - b.green()) < 40
            && qAbs(a.blue() - b.blue()) < 40;
    };
    // Sample the ellipse centre (inside the shape) and the corner (outside)
    // against the composite.
    const QList<QPoint> points = { {img.width() / 2, img.height() / 2}, {2, 2} };
    for (const QPoint &pt : points) {
        const QColor expected = composite.pixelColor(pt);
        const QColor actual = img.pixelColor(pt);
        QVERIFY2(near(actual, expected),
                 qPrintable(QStringLiteral("(%1,%2): rendered %3, Photoshop composite %4")
                                .arg(pt.x()).arg(pt.y()).arg(actual.name(), expected.name())));
    }
    // The shape must actually be visible: the centre differs from the corner
    QVERIFY(!near(composite.pixelColor(points[0]), composite.pixelColor(points[1])));
}

// ag-psd write/group-blend: vector-only shape layers (SoCo + vector mask, no
// pixels) whose layer record rect is empty. Not written by Photoshop, so it is
// only a smoke input: parse and render without crashing.
void tst_ShapeEmptyRect::agPsdSmoke()
{
    const QString psd = QFINDTESTDATA("../../3rdparty/ag-psd/test/write/group-blend/expected.psd");
    if (psd.isEmpty())
        QSKIP("ag-psd submodule not available");
    const QImage rendered = renderPsdView(psd);
    QVERIFY(!rendered.isNull());
}

QTEST_MAIN(tst_ShapeEmptyRect)
#include "tst_shapeemptyrect.moc"
