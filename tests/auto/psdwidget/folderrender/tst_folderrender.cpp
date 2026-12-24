// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>

#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdGui/QPsdFolderLayerItem>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

using namespace Qt::StringLiterals;

// Folder (group) rendering of QPsdView, checked against the Photoshop-merged
// composite ("Image Data") of Photoshop-authored psd-zoo files. Only that
// composite is used as ground truth.
//
// Each row is a psd-zoo file whose groups exercise one behaviour: plain,
// nested, pass-through and opacity groups, a group with a vector mask, and a
// layer raster mask. The render is compared with the composite over the whole
// canvas, at 1x and at 2x (the view scaled onto a larger device).
//
// No psd-zoo file has a raster mask on a group, so that behaviour (formerly
// checked on psd-tools' masks3.psd) is only a crash-only smoke row here.
class tst_FolderRender : public QObject
{
    Q_OBJECT
private slots:
    void composite_data();
    void composite();
    void crashOnly_data();
    void crashOnly();

private:
    QImage render(const QString &path, qreal scale, QImage *merged = nullptr);
};

static QString zooFile(const QString &relative)
{
    return QFINDTESTDATA("../../3rdparty/psd-zoo/" + relative);
}

static QImage compositeImage(const QPsdParser &parser)
{
    const auto imageData = parser.imageData();
    if (imageData.width() <= 0 || imageData.height() <= 0)
        return QImage();
    QImage image = QtPsdGui::imageDataToImage(imageData, parser.fileHeader(), parser.colorModeData(), parser.iccProfile());
    if (!parser.layerAndMaskInformation().hasMergedAlpha())
        image = image.convertToFormat(QImage::Format_RGB32);
    return image.convertToFormat(QImage::Format_ARGB32);
}

QImage tst_FolderRender::render(const QString &path, qreal scale, QImage *merged)
{
    QPsdParser parser;
    parser.load(path);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    if (merged)
        *merged = compositeImage(parser);

    QPsdView view;
    const QSize canvas = model.size();
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvas.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvas);
    view.setModel(&model);

    QImage out(canvas * scale, QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    QPainter painter(&out);
    view.render(&painter);
    return out;
}

// Mean per-channel difference over the canvas, both composited over white.
static double meanDifference(const QImage &rendered, const QImage &merged, int scale)
{
    qint64 total = 0;
    for (int y = 0; y < merged.height(); ++y) {
        for (int x = 0; x < merged.width(); ++x) {
            const QRgb a = rendered.pixel(x * scale, y * scale);
            const QRgb b = merged.pixel(x, y);
            auto over = [](int c, int alpha) { return (c * alpha + 255 * (255 - alpha)) / 255; };
            total += qAbs(over(qRed(a), qAlpha(a)) - over(qRed(b), qAlpha(b)))
                + qAbs(over(qGreen(a), qAlpha(a)) - over(qGreen(b), qAlpha(b)))
                + qAbs(over(qBlue(a), qAlpha(a)) - over(qBlue(b), qAlpha(b)));
        }
    }
    return double(total) / (3.0 * merged.width() * merged.height());
}

void tst_FolderRender::composite_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("maxMean");

    // maxMean: mean absolute channel difference (0-255) allowed over the canvas.
    QTest::newRow("group") << u"group/group.psd"_s << 3.0;
    QTest::newRow("nested_groups") << u"group/nested_groups.psd"_s << 3.0;
    QTest::newRow("passthrough") << u"group/passthrough.psd"_s << 3.0;
    QTest::newRow("pass_through_group") << u"group/pass_through_group.psd"_s << 3.0;
    QTest::newRow("opacity") << u"group/opacity.psd"_s << 3.0;
    QTest::newRow("with_vector_mask") << u"group/with_vector_mask.psd"_s << 3.0;
    QTest::newRow("layer_raster_mask") << u"mask/mask.psd"_s << 3.0;
}

void tst_FolderRender::composite()
{
    QFETCH(QString, file);
    QFETCH(double, maxMean);
    const QString path = zooFile(file);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule is not checked out");

    for (const int scale : {1, 2}) {
        QImage merged;
        const QImage rendered = render(path, scale, &merged);
        QVERIFY(!rendered.isNull());
        QVERIFY(!merged.isNull());
        const double mean = meanDifference(rendered, merged, scale);
        QVERIFY2(mean < maxMean,
                 qPrintable(u"%1 at %2x: mean difference from the Photoshop composite: %3"_s.arg(file).arg(scale).arg(mean)));
    }
}

// Files that are not Photoshop-authored are smoke inputs only: they must
// parse and render without a crash, assert or hang. Nothing is asserted on
// their pixels.
void tst_FolderRender::crashOnly_data()
{
    QTest::addColumn<QString>("file");
    // A group whose raster mask carves "MASK" out of its content.
    QTest::newRow("masks3") << u"../../3rdparty/psd-tools/tests/psd_files/masks3.psd"_s;
}

void tst_FolderRender::crashOnly()
{
    QFETCH(QString, file);
    const QString path = QFINDTESTDATA(file);
    if (path.isEmpty())
        QSKIP("psd-tools submodule is not checked out");
    for (const qreal scale : {1.0, 2.0})
        QVERIFY(!render(path, scale).isNull());
}

QTEST_MAIN(tst_FolderRender)
#include "tst_folderrender.moc"
