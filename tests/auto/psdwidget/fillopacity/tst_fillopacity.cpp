// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

using namespace Qt::Literals::StringLiterals;

// ag-psd read/fill-opacity: three 1x1 layers (60% normal, 40% linear light,
// linear light with 20% fill opacity) rendered by QPsdView
class tst_FillOpacity : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void layerOpacities();
    void renderMatchesPhotoshop();

private:
    QString m_psd;
    QString m_reference;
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

void tst_FillOpacity::initTestCase()
{
    m_psd = QFINDTESTDATA("../../3rdparty/ag-psd/test/read/fill-opacity/src.psd");
    m_reference = QFINDTESTDATA("../../../../docs/images/psd2png/ag-psd/read/fill-opacity/src.png");
    if (m_psd.isEmpty() || m_reference.isEmpty())
        QSKIP("ag-psd submodule or reference image not available");
}

void tst_FillOpacity::layerOpacities()
{
    QPsdParser parser;
    parser.load(m_psd);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    QCOMPARE(model.size(), QSize(1, 1));
    QCOMPARE(model.rowCount(), 3);
    // The model lists the top layer first: fill opacity 20%, 40%, 60%
    const qreal expectedOpacity[3] = { 1.0, 0.4, 0.6 };
    const qreal expectedFill[3] = { 0.2, 1.0, 1.0 };
    for (int row = 0; row < 3; ++row) {
        const auto *layer = model.layerItem(model.index(row, 0));
        QVERIFY(layer);
        QVERIFY(qAbs(layer->opacity() - expectedOpacity[row]) < 0.01);
        QVERIFY(qAbs(layer->fillOpacity() - expectedFill[row]) < 0.01);
    }
}

void tst_FillOpacity::renderMatchesPhotoshop()
{
    const QImage rendered = renderPsdView(m_psd).convertToFormat(QImage::Format_ARGB32);
    const QImage reference = QImage(m_reference).convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(rendered.size(), QSize(1, 1));
    QCOMPARE(reference.size(), QSize(1, 1));

    const QRgb r = rendered.pixel(0, 0);
    const QRgb p = reference.pixel(0, 0);
    const QString message = u"rendered argb=(%1,%2,%3,%4) reference argb=(%5,%6,%7,%8)"_s
                                .arg(qAlpha(r)).arg(qRed(r)).arg(qGreen(r)).arg(qBlue(r))
                                .arg(qAlpha(p)).arg(qRed(p)).arg(qGreen(p)).arg(qBlue(p));
    constexpr int tolerance = 12;
    QVERIFY2(qAbs(qAlpha(r) - qAlpha(p)) <= tolerance, qPrintable(message));
    QVERIFY2(qAbs(qRed(r) - qRed(p)) <= tolerance, qPrintable(message));
    QVERIFY2(qAbs(qGreen(r) - qGreen(p)) <= tolerance, qPrintable(message));
    QVERIFY2(qAbs(qBlue(r) - qBlue(p)) <= tolerance, qPrintable(message));
}

QTEST_MAIN(tst_FillOpacity)
#include "tst_fillopacity.moc"
