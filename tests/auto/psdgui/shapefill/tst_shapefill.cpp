// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

using namespace Qt::StringLiterals;

// Fill layers (SoCo, GdFl, PtFl) are defined by their descriptor; their
// pixel channels are only a cached rendering. Photoshop may store a fill
// layer without that cache, with an empty layer rectangle, and still fills
// the whole canvas (clipped by the vector mask, if any). Each row renders a
// psd-tools file with QPsdView and compares one pixel against the merged
// Image Data of a file whose composite is real: the file itself, or, for the
// layers-minimal files (saved without a composite), their layers/ twin, as
// psd-tools' own test_composite_minimal does.
class tst_ShapeFill : public QObject
{
    Q_OBJECT
private slots:
    void fillWithoutPixelCache_data();
    void fillWithoutPixelCache();
};

namespace {

QString psdToolsFile(const QString &name)
{
    return QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/" + name);
}

QImage renderView(const QString &path)
{
    QPsdParser parser;
    parser.load(path);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    QPsdView view;
    const QSize size = model.size();
    if (size.isEmpty())
        return {};
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(size.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(size);
    view.setModel(&model);
    QImage image(size, QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    view.render(&painter);
    painter.end();
    return image;
}

QImage decodeImageData(const QString &path, bool *hasAlpha)
{
    QPsdParser parser;
    parser.load(path);
    *hasAlpha = parser.layerAndMaskInformation().hasMergedAlpha();
    QImage image = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                              parser.colorModeData(), parser.iccProfile());
    return image.convertToFormat(QImage::Format_ARGB32);
}

} // namespace

void tst_ShapeFill::fillWithoutPixelCache_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("reference");
    QTest::addColumn<QPoint>("point");

    // SoCo fill, layer rect 0x0: renders nothing without the fix
    QTest::newRow("layers-minimal/solid-color-fill")
            << u"layers-minimal/solid-color-fill.psd"_s << u"layers/solid-color-fill.psd"_s << QPoint(16, 16);
    // GdFl fill, layer rect 0x0
    QTest::newRow("layers-minimal/gradient-fill")
            << u"layers-minimal/gradient-fill.psd"_s << u"layers/gradient-fill.psd"_s << QPoint(16, 18);
    // PtFl fill, layer rect 0x0
    QTest::newRow("layers-minimal/pattern-fill")
            << u"layers-minimal/pattern-fill.psd"_s << u"layers/pattern-fill.psd"_s << QPoint(10, 14);
    // GdFl fill behind the shapes, layer rect 0x-1, with a vector mask
    QTest::newRow("vector-mask2")
            << u"vector-mask2.psd"_s << u"vector-mask2.psd"_s << QPoint(30, 11);
}

void tst_ShapeFill::fillWithoutPixelCache()
{
    QFETCH(QString, file);
    QFETCH(QString, reference);
    QFETCH(QPoint, point);

    const QString path = psdToolsFile(file);
    const QString referencePath = psdToolsFile(reference);
    if (path.isEmpty() || referencePath.isEmpty())
        QSKIP("psd-tools submodule not checked out");

    const QImage view = renderView(path);
    bool hasAlpha = false;
    const QImage expected = decodeImageData(referencePath, &hasAlpha);
    QVERIFY(!view.isNull());
    QVERIFY(!expected.isNull());
    QVERIFY(view.rect().contains(point));
    QVERIFY(expected.rect().contains(point));

    // Photoshop mattes the colour of a merged image with alpha against
    // white, so its colour channels are the appearance over white
    const QRgb e = expected.pixel(point);
    const int expectedAlpha = hasAlpha ? qAlpha(e) : 255;
    const QRgb v = view.pixel(point);
    const int a = qAlpha(v);
    auto overWhite = [a](int c) { return (c * a + 255 * (255 - a) + 127) / 255; };

    constexpr int Tolerance = 16;
    const QString message = u"view %1 vs Image Data %2 at (%3, %4)"_s
            .arg(v, 8, 16, QChar(u'0')).arg(e, 8, 16, QChar(u'0')).arg(point.x()).arg(point.y());
    QVERIFY2(qAbs(a - expectedAlpha) <= Tolerance, qPrintable(message));
    QVERIFY2(qAbs(overWhite(qRed(v)) - qRed(e)) <= Tolerance, qPrintable(message));
    QVERIFY2(qAbs(overWhite(qGreen(v)) - qGreen(e)) <= Tolerance, qPrintable(message));
    QVERIFY2(qAbs(overWhite(qBlue(v)) - qBlue(e)) <= Tolerance, qPrintable(message));
}

QTEST_MAIN(tst_ShapeFill)
#include "tst_shapefill.moc"
