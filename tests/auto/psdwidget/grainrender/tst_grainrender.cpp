// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

// Grain adjustment layers (grnA) in QPsdView, checked against Photoshop: the
// merged composite ("Image Data") stored in the Photoshop-authored psd-zoo
// files and the layer facts qtpsd decodes from them.
//
// Photoshop's grain noise generator is not documented and is not synthesised.
// QPsdAdjustmentItem draws the pixels the grain layer changes from the
// merged composite instead, when no visible layer above changes them again.
// Before this the grain layer was ignored and QPsdView showed the smooth
// content: inside the red disc of grain_max the standard deviation was about
// 0 against Photoshop's noise.
//
// The adjustment/grain*.psd files are 200x200: a background, a grey
// gradient fill, a red disc ("Ellipse 1") and the grain layer on top
// (clipped to the disc in grain_clipped). In clarity_grain_stacked an Invert
// adjustment above the grain inverts the whole canvas again, so the grain is
// drawn inverted there.

#include <QtTest/QtTest>
#include <QtCore/QFileInfo>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <cmath>
#include <memory>

using namespace Qt::Literals::StringLiterals;

namespace {

struct Loaded {
    std::unique_ptr<QPsdParser> parser;
    std::unique_ptr<QPsdWidgetTreeItemModel> model;
    QImage merged;     // Photoshop's merged Image Data
    quint32 grainId = 0;
    quint32 discId = 0;
    QRect discRect;    // layer rect of "Ellipse 1"
};

void findLayers(const QPsdWidgetTreeItemModel &model, const QModelIndex &parent, Loaded *out)
{
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex idx = model.index(r, 0, parent);
        const auto *it = model.layerItem(idx);
        if (!it)
            continue;
        if (it->type() == QPsdAbstractLayerItem::Adjustment
            && static_cast<const QPsdAdjustmentLayerItem *>(it)->adjustmentKey() == "grnA")
            out->grainId = it->id();
        if (it->name() == "Ellipse 1"_L1) {
            out->discId = it->id();
            out->discRect = it->rect();
        }
        findLayers(model, idx, out);
    }
}

QImage render(QPsdWidgetTreeItemModel &model, quint32 hideId = 0)
{
    const QSize canvasSize = model.size();
    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);
    if (hideId)
        view.setItemVisible(hideId, false);
    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    view.render(&painter);
    painter.end();
    return rendered;
}

// Fraction of pixels whose RGB equals exactly
double exactFraction(const QImage &a, const QImage &b)
{
    qint64 same = 0;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *la = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *lb = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            if ((la[x] & 0xffffff) == (lb[x] & 0xffffff))
                ++same;
        }
    }
    return double(same) / (qint64(a.width()) * a.height());
}

// 100 - mean absolute RGB difference, in percent
double similarity(const QImage &a, const QImage &b)
{
    double diff = 0;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *la = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *lb = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x)
            diff += std::abs(qRed(la[x]) - qRed(lb[x])) + std::abs(qGreen(la[x]) - qGreen(lb[x]))
                    + std::abs(qBlue(la[x]) - qBlue(lb[x]));
    }
    return 100.0 - diff / (3.0 * 255.0 * a.width() * a.height()) * 100.0;
}

// Pixels well inside the disc inscribed in rect
QList<QPoint> discInterior(const QRect &rect)
{
    QList<QPoint> ret;
    const QPointF c = QRectF(rect).center();
    const qreal radius = std::min(rect.width(), rect.height()) / 2.0 - 4.0;
    for (int y = rect.top(); y <= rect.bottom(); ++y) {
        for (int x = rect.left(); x <= rect.right(); ++x) {
            if (std::hypot(x + 0.5 - c.x(), y + 0.5 - c.y()) <= radius)
                ret.append(QPoint(x, y));
        }
    }
    return ret;
}

// Standard deviation of the red channel over the points
double redStdDev(const QImage &image, const QList<QPoint> &points)
{
    double sum = 0, sum2 = 0;
    for (const QPoint &p : points) {
        const double v = qRed(image.pixel(p));
        sum += v;
        sum2 += v * v;
    }
    const double n = points.size();
    const double mean = sum / n;
    return std::sqrt(std::max(0.0, sum2 / n - mean * mean));
}

} // namespace

class tst_GrainRender : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void grainMaxNoise();
    void grainCoarseExact();
    void composite_data();
    void composite();
    void clippedToDisc();
    void invertAboveGrain();
    void hiddenLayerLeavesGrainOut();

private:
    bool load(const QString &file, Loaded *out);
    QString m_zoo;
};

void tst_GrainRender::initTestCase()
{
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/adjustment/grain_max.psd");
    if (probe.isEmpty() || !QFile::exists(probe))
        QSKIP("psd-zoo submodule is not available");
    m_zoo = QFileInfo(probe).absoluteDir().absoluteFilePath(u".."_s);
}

bool tst_GrainRender::load(const QString &file, Loaded *out)
{
    const QString path = m_zoo + u'/' + file;
    if (!QFile::exists(path)) {
        qWarning("%s: file not found", qPrintable(path));
        return false;
    }
    out->parser = std::make_unique<QPsdParser>();
    out->parser->load(path);
    out->model = std::make_unique<QPsdWidgetTreeItemModel>();
    out->model->fromParser(*out->parser);
    out->merged = out->model->mergedImage().convertToFormat(QImage::Format_ARGB32);
    findLayers(*out->model, QModelIndex(), out);
    return !out->merged.isNull() && out->merged.size() == out->model->size() && out->grainId != 0;
}

// Photoshop's noise inside the disc must show up in QPsdView
void tst_GrainRender::grainMaxNoise()
{
    Loaded l;
    QVERIFY(load(u"adjustment/grain_max.psd"_s, &l));
    QVERIFY(!l.discRect.isEmpty());
    const QImage rendered = render(*l.model);
    const auto points = discInterior(l.discRect);
    QVERIFY(points.size() > 1000);
    const double expected = redStdDev(l.merged, points);
    const double actual = redStdDev(rendered, points);
    qInfo("grain_max disc red std dev: QPsdView %.2f, Image Data %.2f", actual, expected);
    QVERIFY2(expected > 5.0, "the Image Data should carry visible grain in the disc");
    QVERIFY2(std::abs(actual - expected) <= 0.10 * expected,
             qPrintable(u"std dev %1 is not within 10 percent of %2"_s.arg(actual).arg(expected)));
}

void tst_GrainRender::grainCoarseExact()
{
    Loaded l;
    QVERIFY(load(u"adjustment/grain_coarse.psd"_s, &l));
    const double exact = exactFraction(render(*l.model), l.merged);
    qInfo("grain_coarse exact match: %.4f%%", exact * 100);
    QVERIFY2(exact >= 0.999, qPrintable(u"exact match %1%"_s.arg(exact * 100)));
}

// Every top-level grain with nothing above it reproduces the Image Data
void tst_GrainRender::composite_data()
{
    QTest::addColumn<QString>("file");
    for (const char *f : {"adjustment/grain.psd", "adjustment/grain_max.psd", "adjustment/grain_fine.psd",
                          "adjustment/grain_smooth_large.psd", "adjustment/grain_blend_overlay.psd",
                          "psb/clarity_and_grain.psb"})
        QTest::newRow(f) << QString::fromLatin1(f);
}

void tst_GrainRender::composite()
{
    QFETCH(QString, file);
    Loaded l;
    QVERIFY(load(file, &l));
    const double exact = exactFraction(render(*l.model), l.merged);
    QVERIFY2(exact >= 0.999, qPrintable(u"exact match %1%"_s.arg(exact * 100)));
}

// A grain clipped to the disc draws the composite over the disc only
void tst_GrainRender::clippedToDisc()
{
    Loaded l;
    QVERIFY(load(u"adjustment/grain_clipped.psd"_s, &l));
    QVERIFY(!l.discRect.isEmpty());
    const QImage rendered = render(*l.model);
    const auto points = discInterior(l.discRect);
    int differing = 0;
    for (const QPoint &p : points) {
        if ((rendered.pixel(p) & 0xffffff) != (l.merged.pixel(p) & 0xffffff))
            ++differing;
    }
    QCOMPARE(differing, 0);
    // Outside the disc the content stays native: the gradient and its noise
    // free surroundings, close to the Image Data
    const QImage without = render(*l.model, l.grainId);
    for (const QPoint &p : { QPoint(10, 10), QPoint(190, 20), QPoint(20, 180), QPoint(180, 180) })
        QCOMPARE(rendered.pixel(p), without.pixel(p));
}

// clarity_grain_stacked: an Invert above the grain flips the grain's region
// again. The merged composite holds the inverted grain, so the grain has to be
// drawn inverted for the Invert on top to give Photoshop's pixels back.
void tst_GrainRender::invertAboveGrain()
{
    Loaded l;
    QVERIFY(load(u"adjustment/clarity_grain_stacked.psd"_s, &l));
    const QImage rendered = render(*l.model);
    const QImage without = render(*l.model, l.grainId);
    const double exact = exactFraction(rendered, l.merged);
    const double exactWithout = exactFraction(without, l.merged);
    qInfo("clarity_grain_stacked exact match: %.4f%% (grain hidden: %.4f%%)", exact * 100, exactWithout * 100);
    QVERIFY2(exact >= 0.999, qPrintable(u"exact match %1%"_s.arg(exact * 100)));
    QVERIFY2(exact > exactWithout, "drawing the grain must beat leaving it out");
    // Before the fix the grain was left out here, which is what hiding it
    // renders. The similarity to the Image Data has to rise above that.
    const double score = similarity(rendered, l.merged);
    const double scoreWithout = similarity(without, l.merged);
    qInfo("clarity_grain_stacked similarity: %.2f%% (grain hidden: %.2f%%)", score, scoreWithout);
    QVERIFY2(score > scoreWithout, qPrintable(u"%1% does not rise above %2%"_s.arg(score).arg(scoreWithout)));
    QVERIFY2(score >= 98.5, qPrintable(u"similarity %1%"_s.arg(score)));
}

// Hiding a layer below the grain in the view must not bring it back through
// the composite
void tst_GrainRender::hiddenLayerLeavesGrainOut()
{
    Loaded l;
    QVERIFY(load(u"adjustment/grain_max.psd"_s, &l));
    QVERIFY(l.discId != 0);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"grain layer 'Grain 1' is not drawn"_s));
    const QImage rendered = render(*l.model, l.discId);
    const QPoint centre = QRectF(l.discRect).center().toPoint();
    // The red disc of the Image Data is gone
    QVERIFY2(qRed(rendered.pixel(centre)) < qRed(l.merged.pixel(centre)) - 50
                 || qGreen(rendered.pixel(centre)) > qGreen(l.merged.pixel(centre)) + 50,
             "the hidden disc is still drawn");
}

QTEST_MAIN(tst_GrainRender)
#include "tst_grainrender.moc"
