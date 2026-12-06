// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <limits>
#include <memory>
#include <QtPsdCore/QPsdAdditionalLayerInformationPlugin>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdFolderLayerItem>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

using namespace Qt::Literals::StringLiterals;

// Artboards in QPsdView: the background is drawn at the artboard rectangle,
// under the artboard's contents, and the contents are clipped to it.
class tst_ArtboardRender : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void artboardRectNotFinite();
    void artboardRectClamped();
    void parseArtboard();
    void artboardsTwo();
    void artboardsThreeSizes();

private:
    QString m_zoo;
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

static void verifyPixel(const QImage &image, int x, int y, QRgb expected)
{
    const QRgb actual = image.pixel(x, y);
    const QString message = u"(%1,%2): expected %3 actual %4"_s
                                .arg(x).arg(y)
                                .arg(expected, 8, 16, QChar(u'0'))
                                .arg(actual, 8, 16, QChar(u'0'));
    if (qAlpha(expected) == 0) {
        QVERIFY2(qAlpha(actual) == 0, qPrintable(message));
        return;
    }
    QVERIFY2(qAbs(qAlpha(actual) - qAlpha(expected)) <= 2
                 && qAbs(qRed(actual) - qRed(expected)) <= 2
                 && qAbs(qGreen(actual) - qGreen(expected)) <= 2
                 && qAbs(qBlue(actual) - qBlue(expected)) <= 2,
             qPrintable(message));
}

void tst_ArtboardRender::initTestCase()
{
    m_zoo = QFINDTESTDATA("../../3rdparty/psd-zoo/document/");
}

// The zoo checks read real files: without the plugins that parse group
// sections (lsct) and artboard descriptors (artb), every layer is dropped and
// the view renders black. Fail with that cause instead of with pixel values.
#define REQUIRE_ARTBOARD_PLUGINS() \
    do { \
        for (const QByteArray key : { QByteArrayLiteral("lsct"), QByteArrayLiteral("artb") }) { \
            QVERIFY2(QPsdAdditionalLayerInformationPlugin::plugin(key), \
                     qPrintable(u"no psdadditionallayerinformation plugin for \"%1\"; " \
                                "build the whole project, not only this test"_s \
                                    .arg(QString::fromLatin1(key)))); \
        } \
    } while (false)

static QPsdFolderLayerItem *folderWithRect(double left, double top, double right, double bottom)
{
    const auto rect = QVariantMap {
        { "Left"_L1, left }, { "Top "_L1, top }, { "Rght"_L1, right }, { "Btom"_L1, bottom } };
    const auto artb = QVariantMap { { "artboardRect"_L1, rect } };
    QHash<QByteArray, QVariant> ali;
    ali.insert("artb", artb);
    QPsdLayerRecord record;
    record.setAdditionalLayerInformation(ali);
    return new QPsdFolderLayerItem(record, true);
}

void tst_ArtboardRender::artboardRectNotFinite()
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    for (const double bad : { nan, inf, -inf }) {
        std::unique_ptr<QPsdFolderLayerItem> item(folderWithRect(0, 0, bad, 200));
        QVERIFY(item->artboardRect().isNull());
        item.reset(folderWithRect(bad, 0, 100, 200));
        QVERIFY(item->artboardRect().isNull());
    }
}

void tst_ArtboardRender::artboardRectClamped()
{
    std::unique_ptr<QPsdFolderLayerItem> item(folderWithRect(-1e300, -1e300, 1e300, 1e300));
    QCOMPARE(item->artboardRect(), QRect(-300000, -300000, 600000, 600000));
    item.reset(folderWithRect(10.4, 20.6, 110.4, 220.6));
    QCOMPARE(item->artboardRect(), QRect(10, 21, 100, 200));
}

void tst_ArtboardRender::parseArtboard()
{
    if (m_zoo.isEmpty() || !QFile::exists(m_zoo + "artboards_two.psd"_L1))
        QSKIP("psd-zoo submodule is not available");
    REQUIRE_ARTBOARD_PLUGINS();
    QPsdParser parser;
    parser.load(m_zoo + "artboard_bg_custom_color.psd"_L1);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const QModelIndex artboard = model.index(0, 0);
    QVERIFY(artboard.isValid());
    const auto *folder = dynamic_cast<const QPsdFolderLayerItem *>(model.layerItem(artboard));
    QVERIFY(folder);
    QCOMPARE(folder->artboardRect(), QRect(0, 0, 300, 200));
    QCOMPARE(folder->artboardBackground(), QColor(30, 60, 90));
}

// Two artboards side by side; the first holds a white fill wider than the
// whole document, which must not leak into the gap or the second artboard.
void tst_ArtboardRender::artboardsTwo()
{
    if (m_zoo.isEmpty() || !QFile::exists(m_zoo + "artboards_two.psd"_L1))
        QSKIP("psd-zoo submodule is not available");
    REQUIRE_ARTBOARD_PLUGINS();
    const QImage image = renderPsdView(m_zoo + "artboards_two.psd"_L1);
    QCOMPARE(image.size(), QSize(500, 200));
    verifyPixel(image, 100, 100, qRgb(255, 80, 80)); // red rectangle in "Phone"
    verifyPixel(image, 10, 10, qRgb(255, 255, 255)); // "Phone" white fill
    verifyPixel(image, 250, 100, qRgba(0, 0, 0, 0)); // gap between artboards
    verifyPixel(image, 310, 10, qRgb(255, 255, 255)); // "Tablet" background
    verifyPixel(image, 400, 100, qRgb(80, 80, 255)); // blue ellipse in "Tablet"
}

// Only the first artboard holds content; the others show their background.
void tst_ArtboardRender::artboardsThreeSizes()
{
    if (m_zoo.isEmpty() || !QFile::exists(m_zoo + "artboards_two.psd"_L1))
        QSKIP("psd-zoo submodule is not available");
    REQUIRE_ARTBOARD_PLUGINS();
    const QImage image = renderPsdView(m_zoo + "artboards_three_sizes.psd"_L1);
    QCOMPARE(image.size(), QSize(700, 300));
    verifyPixel(image, 50, 50, qRgb(255, 255, 255)); // "Small"
    verifyPixel(image, 120, 50, qRgba(0, 0, 0, 0));
    verifyPixel(image, 50, 150, qRgba(0, 0, 0, 0));
    verifyPixel(image, 250, 100, qRgb(255, 255, 255)); // "Medium"
    verifyPixel(image, 250, 250, qRgba(0, 0, 0, 0));
    verifyPixel(image, 550, 250, qRgb(255, 255, 255)); // "Large"
}

QTEST_MAIN(tst_ArtboardRender)

#include "tst_artboardrender.moc"
