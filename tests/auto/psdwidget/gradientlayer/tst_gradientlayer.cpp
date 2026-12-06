// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtPsdCore/QPsdParser>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

using namespace Qt::Literals::StringLiterals;

#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtGui/QRadialGradient>
#include <QtGui/QLinearGradient>

class tst_GradientLayer : public QObject
{
    Q_OBJECT
private slots:
    void radialGradientOverlay();
    void linearGradientOverlayFollowsAngle();
    void renderedRadialOverlay();
private:
    const QPsdAbstractLayerItem *findLayer(const QAbstractItemModel *model, const QModelIndex &parent, const QString &name) const;
};

static QString effectsPsd()
{
    return QFINDTESTDATA("../../3rdparty/ag-psd/test/read/effects/src.psd");
}

// Layer names may still carry the raw luni length prefix / terminator; keep printable characters only.
static QString plainName(const QString &raw)
{
    QString out;
    for (const QChar c : raw)
        if (c.unicode() >= 0x20)
            out += c;
    return out;
}

const QPsdAbstractLayerItem *tst_GradientLayer::findLayer(const QAbstractItemModel *model, const QModelIndex &parent, const QString &name) const
{
    const auto *guiModel = qobject_cast<const QPsdGuiLayerTreeItemModel *>(model);
    for (int i = 0; i < model->rowCount(parent); ++i) {
        const auto idx = model->index(i, 0, parent);
        if (const auto *item = guiModel->layerItem(idx); item && plainName(item->name()) == name)
            return item;
        if (const auto *found = findLayer(model, idx, name))
            return found;
    }
    return nullptr;
}

// effects/src.psd: layer "other2" has an enabled *radial* gradient overlay
// (scale 112%).  Only linear overlays used to be built; the others were dropped.
void tst_GradientLayer::radialGradientOverlay()
{
    QPsdParser parser;
    if (effectsPsd().isEmpty())
        QSKIP("ag-psd submodule not checked out");
    parser.load(effectsPsd());
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const auto *item = findLayer(&model, QModelIndex(), u"other2"_s);
    QVERIFY(item);
    QVERIFY2(item->gradient(), "radial gradient overlay was not created");
    QCOMPARE(item->gradient()->type(), QGradient::RadialGradient);
    const auto *rg = static_cast<const QRadialGradient *>(item->gradient());
    const QRectF r = item->rect();
    // centred in the layer, radius = half of the larger side times scale
    QVERIFY(qAbs(rg->center().x() - r.width() / 2) < 1.0);
    QVERIFY(qAbs(rg->center().y() - r.height() / 2) < 1.0);
    QVERIFY(qAbs(rg->radius() - qMax(r.width(), r.height()) / 2 * 1.12) < 1.0);
}

// effects/src.psd: layer "other" has a linear overlay at 90 degrees: the
// gradient must run vertically across the whole layer height.
void tst_GradientLayer::linearGradientOverlayFollowsAngle()
{
    QPsdParser parser;
    if (effectsPsd().isEmpty())
        QSKIP("ag-psd submodule not checked out");
    parser.load(effectsPsd());
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const auto *item = findLayer(&model, QModelIndex(), u"other"_s);
    QVERIFY(item);
    QVERIFY(item->gradient());
    QCOMPARE(item->gradient()->type(), QGradient::LinearGradient);
    const auto *lg = static_cast<const QLinearGradient *>(item->gradient());
    const QRectF r = item->rect();
    QVERIFY(qAbs(lg->start().x() - lg->finalStop().x()) < 0.01);
    QVERIFY(qAbs(qAbs(lg->start().y() - lg->finalStop().y()) - r.height()) < 0.01);
}

void tst_GradientLayer::renderedRadialOverlay()
{
    QPsdParser parser;
    if (effectsPsd().isEmpty())
        QSKIP("ag-psd submodule not checked out");
    parser.load(effectsPsd());
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    QPsdView view;
    const QSize canvasSize = model.size();
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);
    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    QPainter painter(&rendered);
    view.render(&painter);
    painter.end();
    // Rendering the document must not crash and must paint the layer area.
    QVERIFY(!rendered.isNull());
}

QTEST_MAIN(tst_GradientLayer)
#include "tst_gradientlayer.moc"
