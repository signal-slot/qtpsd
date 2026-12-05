// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

// ag-psd write/group-blend: vector-only shape layers (SoCo + vector mask, no
// pixels) whose layer record rect is empty
class tst_ShapeEmptyRect : public QObject
{
    Q_OBJECT
private slots:
    void render();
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

void tst_ShapeEmptyRect::render()
{
    const QString psd = QFINDTESTDATA("../../3rdparty/ag-psd/test/write/group-blend/expected.psd");
    if (psd.isEmpty())
        QSKIP("ag-psd submodule not available");
    const QImage rendered = renderPsdView(psd);
    QVERIFY(!rendered.isNull());
    // Composite over white, like the reference PNGs
    QImage img(rendered.size(), QImage::Format_RGB32);
    img.fill(Qt::white);
    {
        QPainter p(&img);
        p.drawImage(0, 0, rendered);
    }
    QCOMPARE(img.size(), QSize(573, 351));
    auto px = [&](int x, int y) { return img.pixelColor(x, y); };
    auto near = [](const QColor &c, int r, int g, int b) {
        return qAbs(c.red() - r) < 40 && qAbs(c.green() - g) < 40 && qAbs(c.blue() - b) < 40;
    };
    QVERIFY2(near(px(150, 150), 255, 0, 0), qPrintable(px(150, 150).name()));
    QVERIFY2(near(px(250, 200), 0, 0, 0), qPrintable(px(250, 200).name()));
    QVERIFY2(near(px(350, 250), 0, 0, 255), qPrintable(px(350, 250).name()));
    QVERIFY2(near(px(560, 340), 255, 255, 255), qPrintable(px(560, 340).name()));
}

QTEST_MAIN(tst_ShapeEmptyRect)
#include "tst_shapeemptyrect.moc"
