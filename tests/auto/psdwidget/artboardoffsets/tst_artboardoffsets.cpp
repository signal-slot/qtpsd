// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

using namespace Qt::Literals::StringLiterals;

// Children of an artboard are placed at their document position, and no
// artboard outline is drawn.
class tst_ArtboardOffsets : public QObject
{
    Q_OBJECT
private slots:
    void rectanglePosition();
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

void tst_ArtboardOffsets::rectanglePosition()
{
    const QString path = QFINDTESTDATA("../../3rdparty/ag-psd/test/read/artboards/src.psd");
    if (path.isEmpty())
        QSKIP("ag-psd submodule is not available");
    const QImage img = renderPsdView(path);
    QVERIFY(!img.isNull());
    // The rectangle lies at its document position, not at the origin.
    QRect red;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            if (img.pixel(x, y) == 0xffd97575)
                red |= QRect(x, y, 1, 1);
    QCOMPARE(red, QRect(279, 799, 598, 458));
    QCOMPARE(img.pixel(100, 900), QRgb(0));

    // The artboard (0,0)-(1081,721) has no outline: its edge row and column
    // are the plain white background, apart from the text.
    for (int x = 0; x < 1082; ++x)
        QVERIFY2(img.pixel(x, 721) == 0xffffffff, qPrintable(u"bottom edge x=%1"_s.arg(x)));
    for (int y = 500; y < 722; ++y)
        QVERIFY2(img.pixel(1081, y) == 0xffffffff, qPrintable(u"right edge y=%1"_s.arg(y)));
    // The rectangle's own border is the fill colour
    QCOMPARE(img.pixel(279, 1000), QRgb(0xffd97575));
    QCOMPARE(img.pixel(876, 1000), QRgb(0xffd97575));
    QCOMPARE(img.pixel(500, 799), QRgb(0xffd97575));
}

QTEST_MAIN(tst_ArtboardOffsets)
#include "tst_artboardoffsets.moc"
