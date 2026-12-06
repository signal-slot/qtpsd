// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtPsdCore/QPsdParser>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

class tst_Adjustments : public QObject
{
    Q_OBJECT
private slots:
    void selectiveColor();
private:
    QImage render(const QString &path);
};

QImage tst_Adjustments::render(const QString &filePath)
{
    QPsdParser parser;
    parser.load(filePath);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    QPsdView view;
    const QSize canvasSize = model.size();
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);
    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    view.render(&painter);
    return rendered;
}

// read/adjustment-layers stacks every adjustment type over one orange
// stroke; the last one is Selective Color (reds: c+15 m-14 y+33 k+6,
// absolute), which used to be ignored. Expected values are taken from the
// Photoshop render (docs/images/psd2png/ag-psd/read/adjustment-layers).
void tst_Adjustments::selectiveColor()
{
    const QString p = QFINDTESTDATA("../../3rdparty/ag-psd/test/read/adjustment-layers/src.psd");
    if (p.isEmpty())
        QSKIP("ag-psd submodule not checked out");
    const QImage img = render(p);
    QCOMPARE(img.size(), QSize(200, 200));

    const QColor c = img.pixelColor(75, 100);
    QCOMPARE(c.alpha(), 255);
    // Photoshop: (226, 136, 0); without selective color: (255, 124, 0)
    QVERIFY2(qAbs(c.red() - 226) <= 6, qPrintable(c.name()));
    QVERIFY2(qAbs(c.green() - 136) <= 6, qPrintable(c.name()));
    QCOMPARE(c.blue(), 0);
}

QTEST_MAIN(tst_Adjustments)
#include "tst_adjustments.moc"
