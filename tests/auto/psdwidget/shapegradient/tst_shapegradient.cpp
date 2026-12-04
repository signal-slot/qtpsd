// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

// ag-psd read/blend-if: a shape layer with a vscg linear gradient at angle
// -180 (light on the left, dark on the right in Photoshop)
class tst_ShapeGradient : public QObject
{
    Q_OBJECT
private slots:
    void gradientAngle();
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

void tst_ShapeGradient::gradientAngle()
{
    const QString psd = QFINDTESTDATA("../../3rdparty/ag-psd/test/read/blend-if/src.psd");
    if (psd.isEmpty())
        QSKIP("ag-psd submodule not available");
    const QImage img = renderPsdView(psd);
    QVERIFY(!img.isNull());
    QVERIFY(img.width() > 990 && img.height() > 500);
    const int left = qGray(img.pixel(5, 500));
    const int right = qGray(img.pixel(990, 500));
    QVERIFY2(left > right + 100, qPrintable(QStringLiteral("left=%1 right=%2").arg(left).arg(right)));
}

QTEST_MAIN(tst_ShapeGradient)
#include "tst_shapegradient.moc"
