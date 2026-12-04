// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtPsdCore/QPsdParser>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

class tst_PatternRender : public QObject
{
    Q_OBJECT
private slots:
    void patternOverlay();
};

void tst_PatternRender::patternOverlay()
{
    const QString path = QFINDTESTDATA("../../3rdparty/ag-psd/test/read/pattern/src.psd");
    if (path.isEmpty())
        QSKIP("ag-psd submodule not checked out");

    QPsdParser parser;
    parser.load(path);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    QPsdView view;
    const QSize size = model.size();
    QVERIFY(!size.isEmpty());
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(size.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(size);
    view.setModel(&model);
    QImage img(size, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    QPainter painter(&img);
    view.render(&painter);
    painter.end();

    // The layers are filled by a pattern overlay (colourful "Tie Dye").
    // Count opaque pixels and how many are clearly coloured and varied.
    int opaque = 0, colourful = 0;
    QSet<QRgb> distinct;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QRgb c = img.pixel(x, y);
            if (qAlpha(c) < 255)
                continue;
            ++opaque;
            const int mx = qMax(qRed(c), qMax(qGreen(c), qBlue(c)));
            const int mn = qMin(qRed(c), qMin(qGreen(c), qBlue(c)));
            if (mx - mn > 60)
                ++colourful;
            if (distinct.size() < 1000)
                distinct.insert(c & 0xfff0f0f0);
        }
    }
    QVERIFY(opaque > 2000);
    QVERIFY(colourful * 10 > opaque * 7);
    QVERIFY(distinct.size() > 50);
}

QTEST_MAIN(tst_PatternRender)
#include "tst_patternrender.moc"
