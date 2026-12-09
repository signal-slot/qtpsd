// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtCore/QCborMap>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdGui/private/qpsdeffectraster_p.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

using namespace Qt::StringLiterals;

// Inner glow (IrGl) profiles of QPsdView against the Photoshop-merged
// composite ("Image Data") of the Photoshop-authored psd-zoo files.
//
// effect/inner_glow_center.psd: a (50,50,150) square at (20,20), 160x160,
// with a Screen, 80 %, #ffffc8, size 30, technique Softer, source Center
// (glwS = SrcC) inner glow. Its Image Data shows the glow at about half
// strength on the edge (135 on row 100 at x = 20), the product of both axes
// in the corner (93 at (20,20)) and full (214) from about 28 px inside.
// The previous linear ramp distance / size gave 56 on the edge.
//
// effect/inner_glow.psd (edge source) already matched exactly and must stay so.
class tst_InnerGlow : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void centerProfile_data();
    void centerProfile();
    void centerWholeLayer();
    void centerFieldShape();
    void centerHostileSize_data();
    void centerHostileSize();
    void edgeSourceUnchanged();

private:
    QString zooFile(const QString &file) const;
    QDir m_zoo;
};

// The Photoshop-merged composite, prepared like tst_image_data_to_image does.
static QImage compositeImage(const QPsdParser &parser)
{
    QImage image = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                              parser.colorModeData(), parser.iccProfile());
    if (image.isNull())
        return image;
    if (!parser.layerAndMaskInformation().hasMergedAlpha())
        image = image.convertToFormat(QImage::Format_RGB32);
    return image.convertToFormat(QImage::Format_ARGB32);
}

// QPsdView rendered offscreen at the document size, as
// scripts/measure_qpsdview_similarity.sh and tst_effectguard do.
static QImage renderPsdView(const QPsdParser &parser)
{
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

static int channelDiff(QRgb a, QRgb b)
{
    return qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))),
                qMax(qAbs(qBlue(a) - qBlue(b)), qAbs(qAlpha(a) - qAlpha(b))));
}

// The Image Data is 8-bit and Photoshop's own blur is not bit-exact with
// ours: neighbouring pixels of its profile step by up to 5 levels on row 100
// (135, 140, 145, ...), so a rendering within half of that, 2 levels, follows
// the profile; the old linear ramp was off by up to 79.
static constexpr int kTolerance = 2;
// effect/inner_glow.psd as rendered before the centre-source change (edge
// source, untouched): a few anti-aliased corner pixels differ by up to 50
// levels, the mean over the document is 2.5416.
static constexpr int kEdgeMaxDiff = 50;
static constexpr double kEdgeMeanDiff = 2.55;

QString tst_InnerGlow::zooFile(const QString &file) const
{
    return m_zoo.filePath(file);
}

void tst_InnerGlow::initTestCase()
{
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/effect/inner_glow_center.psd");
    if (probe.isEmpty() || !QFile::exists(probe))
        QSKIP("psd-zoo submodule is not available");
    m_zoo = QDir(QFileInfo(probe).absolutePath());
    QVERIFY(m_zoo.cdUp());
}

void tst_InnerGlow::centerProfile_data()
{
    QTest::addColumn<int>("row");
    QTest::addColumn<bool>("vertical");
    // Rows and columns through the edge, near the edge and through the middle
    for (int line : {20, 21, 30, 45, 100, 150, 179}) {
        QTest::addRow("row %d", line) << line << false;
        QTest::addRow("column %d", line) << line << true;
    }
}

void tst_InnerGlow::centerProfile()
{
    QFETCH(int, row);
    QFETCH(bool, vertical);

    QPsdParser parser;
    parser.load(zooFile(u"effect/inner_glow_center.psd"_s));
    const QImage expected = compositeImage(parser);
    QVERIFY(!expected.isNull());
    const QImage rendered = renderPsdView(parser);
    QCOMPARE(rendered.size(), expected.size());

    const int length = vertical ? expected.height() : expected.width();
    int worst = 0;
    int worstAt = -1;
    for (int i = 0; i < length; ++i) {
        const int x = vertical ? row : i;
        const int y = vertical ? i : row;
        const int d = channelDiff(rendered.pixel(x, y), expected.pixel(x, y));
        if (d > worst) {
            worst = d;
            worstAt = i;
        }
    }
    const int x = vertical ? row : worstAt;
    const int y = vertical ? worstAt : row;
    QVERIFY2(worst <= kTolerance,
             qPrintable(u"off by %1 at (%2,%3): rendered %4, Image Data %5"_s
                            .arg(worst).arg(x).arg(y)
                            .arg(QColor(rendered.pixel(qMax(0, x), qMax(0, y))).name(),
                                 QColor(expected.pixel(qMax(0, x), qMax(0, y))).name())));
}

void tst_InnerGlow::centerWholeLayer()
{
    QPsdParser parser;
    parser.load(zooFile(u"effect/inner_glow_center.psd"_s));
    const QImage expected = compositeImage(parser);
    const QImage rendered = renderPsdView(parser);
    QCOMPARE(rendered.size(), expected.size());

    int worst = 0;
    qint64 total = 0;
    for (int y = 0; y < expected.height(); ++y) {
        for (int x = 0; x < expected.width(); ++x) {
            const int d = channelDiff(rendered.pixel(x, y), expected.pixel(x, y));
            worst = qMax(worst, d);
            total += d;
        }
    }
    const double mean = double(total) / (expected.width() * expected.height());
    qInfo("inner_glow_center: max channel difference %d, mean %.4f", worst, mean);
    QVERIFY2(worst <= kTolerance, qPrintable(u"max channel difference %1"_s.arg(worst)));
    QVERIFY2(mean < 0.5, qPrintable(u"mean channel difference %1"_s.arg(mean)));
}

// Facts of the Image Data, as intensities of the glow (0 none, 1 full):
// with base 50 and the screened glow colour at 255 in red, red = 50 + 205 *
// 0.8 * intensity. Edge 135 -> 0.52, corner 93 -> 0.26 = 0.52^2, 10 px in
// (x = 30 on row 100) 179 -> 0.79, flat 214 -> 1 from 28 px in.
void tst_InnerGlow::centerFieldShape()
{
    QImage coverage(160, 160, QImage::Format_Alpha8);
    coverage.fill(255);
    const QVector<float> field = QtPsdGui::innerGlowCenterField(coverage, 30);
    QCOMPARE(field.size(), 160 * 160);
    auto at = [&](int x, int y) { return field[y * 160 + x]; };
    const double edge = (135 - 50) / (205 * 0.8);
    const double corner = (93 - 50) / (205 * 0.8);
    const double tenIn = (179 - 50) / (205 * 0.8);
    const double eps = 0.02; // 3 levels of red out of 164
    QVERIFY2(qAbs(at(0, 80) - edge) < eps, qPrintable(QString::number(at(0, 80))));
    QVERIFY2(qAbs(at(80, 0) - edge) < eps, qPrintable(QString::number(at(80, 0))));
    QVERIFY2(qAbs(at(159, 80) - edge) < eps, qPrintable(QString::number(at(159, 80))));
    QVERIFY2(qAbs(at(0, 0) - corner) < eps, qPrintable(QString::number(at(0, 0))));
    QVERIFY2(qAbs(at(10, 80) - tenIn) < eps, qPrintable(QString::number(at(10, 80))));
    QVERIFY(at(28, 80) > 0.99f);
    QCOMPARE(at(80, 80), 1.0f);

    // Outside the coverage the field is 0 and inside it rises monotonically
    QImage inset(40, 40, QImage::Format_Alpha8);
    inset.fill(0);
    for (int y = 10; y < 30; ++y)
        memset(inset.scanLine(y) + 10, 255, 20);
    const QVector<float> small = QtPsdGui::innerGlowCenterField(inset, 5);
    QCOMPARE(small[20 * 40 + 2], 0.0f);
    for (int x = 10; x < 14; ++x)
        QVERIFY(small[20 * 40 + x] < small[20 * 40 + x + 1]);
    QVERIFY(qFuzzyCompare(small[20 * 40 + 14], 1.0f)); // size - 1 px in
}

// The size comes unchecked from the file's IrGl record: non-finite, huge
// or negative values must neither crash nor allocate, and behave like a
// size in Photoshop's 1..250 px range.
void tst_InnerGlow::centerHostileSize_data()
{
    QTest::addColumn<qreal>("size");
    QTest::addColumn<qreal>("equivalent");
    QTest::addRow("NaN") << qQNaN() << qreal(1);
    QTest::addRow("+inf") << qInf() << qreal(1);
    QTest::addRow("-inf") << -qInf() << qreal(1);
    QTest::addRow("negative") << qreal(-1e9) << qreal(1);
    QTest::addRow("zero") << qreal(0) << qreal(1);
    QTest::addRow("huge") << qreal(1e30) << qreal(250);
    QTest::addRow("above int") << qreal(3e9) << qreal(250);
}

void tst_InnerGlow::centerHostileSize()
{
    QFETCH(qreal, size);
    QFETCH(qreal, equivalent);
    QImage coverage(32, 24, QImage::Format_Alpha8);
    coverage.fill(255);
    const QVector<float> field = QtPsdGui::innerGlowCenterField(coverage, size);
    QCOMPARE(field.size(), 32 * 24);
    QCOMPARE(field, QtPsdGui::innerGlowCenterField(coverage, equivalent));
    for (float v : field)
        QVERIFY(qIsFinite(v) && v >= 0.0f && v <= 1.0f + 1e-5f);
}

// The edge-source glow keeps its distance profile, which matches the Image
// Data of effect/inner_glow.psd exactly.
void tst_InnerGlow::edgeSourceUnchanged()
{
    QPsdParser parser;
    parser.load(zooFile(u"effect/inner_glow.psd"_s));
    const QImage expected = compositeImage(parser);
    QVERIFY(!expected.isNull());
    const QImage rendered = renderPsdView(parser);
    QCOMPARE(rendered.size(), expected.size());
    int worst = 0;
    qint64 total = 0;
    for (int y = 0; y < expected.height(); ++y) {
        for (int x = 0; x < expected.width(); ++x) {
            const int d = channelDiff(rendered.pixel(x, y), expected.pixel(x, y));
            worst = qMax(worst, d);
            total += d;
        }
    }
    const double mean = double(total) / (expected.width() * expected.height());
    qInfo("inner_glow: max channel difference %d, mean %.4f", worst, mean);
    QVERIFY2(worst <= kEdgeMaxDiff, qPrintable(u"max channel difference %1"_s.arg(worst)));
    QVERIFY2(mean <= kEdgeMeanDiff, qPrintable(u"mean channel difference %1"_s.arg(mean)));

    // The record path is the distance profile for the edge source
    QPsdGuiLayerTreeItemModel model;
    model.fromParser(parser);
    const QPsdAbstractLayerItem *glowLayer = nullptr;
    for (int row = 0; row < model.rowCount({}) && !glowLayer; ++row) {
        const auto *item = model.layerItem(model.index(row, 0, {}));
        if (item && !item->innerGlow().isEmpty())
            glowLayer = item;
    }
    QVERIFY(glowLayer);
    const QCborMap glow = glowLayer->innerGlow();
    QVERIFY(!glow.value("center"_L1).toBool());
    const QImage image = glowLayer->image();
    QCOMPARE(QtPsdGui::innerGlowField(image, glow),
             QtPsdGui::innerGlowField(QtPsdGui::effectDistanceFromEdge(image),
                                      glow.value("size"_L1).toDouble(), false));
}

QTEST_MAIN(tst_InnerGlow)
#include "tst_innerglow.moc"
