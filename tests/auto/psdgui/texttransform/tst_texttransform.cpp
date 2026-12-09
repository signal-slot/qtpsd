// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The TySh record of a Photoshop text layer holds the transform from the
// layer's text space to the document, stored as xx, xy, yx, yy, tx, ty.
// QPsdTextLayerItem kept it private and read every length the text engine
// stores out of its yy entry alone, so a layer that is only turned lost its
// size: psd-zoo text/rotated.psd has (0.7071, 0.7071, -0.7071, 0.7071), a
// plain 45 degree turn, and its 30 px text decoded as 21.21 px. Nothing
// could see the angle at all.
//
// The layer now publishes the transform and the angle, and scales its
// lengths by the length of the transform's axis vectors instead of by yy.
// Every fact asserted here is measured on a Photoshop-authored psd-zoo file
// or on the Photoshop-merged Image Data stored inside one.

#include <QtTest/QtTest>

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtGui/QImage>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/qpsdlayerinfo.h>
#include <QtPsdCore/qpsdlayerrecord.h>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <functional>

using namespace Qt::StringLiterals;

namespace {

QString zooTextDir()
{
    return QFINDTESTDATA("../../3rdparty/psd-zoo/text");
}

QString zooTextFile(const QString &name)
{
    const QString dir = zooTextDir();
    if (dir.isEmpty())
        return {};
    return QDir(dir).filePath(name + u".psd"_s);
}

QStringList zooTextFiles()
{
    const QString dir = zooTextDir();
    if (dir.isEmpty() || !QFileInfo(dir).isDir())
        return {};
    return QDir(dir).entryList({ u"*.psd"_s }, QDir::Files, QDir::Name);
}

// Calls visit() for every text layer of the file.
void forTextLayers(const QString &psd, const std::function<void(const QPsdTextLayerItem &)> &visit)
{
    QPsdParser parser;
    parser.load(psd);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &record : records) {
        if (!record.additionalLayerInformation().contains(QByteArrayLiteral("TySh")))
            continue;
        const QPsdTextLayerItem layer(record);
        visit(layer);
    }
}

// The Photoshop-merged Image Data of the file, as the viewer shows it.
QImage mergedComposite(const QString &psd)
{
    QPsdParser parser;
    parser.load(psd);
    const auto header = parser.fileHeader();
    QImage image = QtPsdGui::imageDataToImage(parser.imageData(), header,
                                              parser.colorModeData(), parser.iccProfile());
    if (!parser.layerAndMaskInformation().hasMergedAlpha())
        image = image.convertToFormat(QImage::Format_RGB32);
    return image;
}

// Bounding box of the pixels that differ from the Image Data's background,
// that is, of the text itself.
QRectF inkBox(const QImage &image)
{
    const QImage src = image.convertToFormat(QImage::Format_ARGB32);
    if (src.isNull())
        return {};
    const uchar *background = src.constScanLine(0);
    QRectF box;
    for (int y = 0; y < src.height(); ++y) {
        const uchar *scan = src.constScanLine(y);
        for (int x = 0; x < src.width(); ++x) {
            const uchar *pixel = scan + x * 4;
            if (qAbs(int(pixel[0]) - int(background[0])) > 8
                || qAbs(int(pixel[1]) - int(background[1])) > 8
                || qAbs(int(pixel[2]) - int(background[2])) > 8) {
                box = box.isNull() ? QRectF(x, y, 1, 1) : box.united(QRectF(x, y, 1, 1));
            }
        }
    }
    return box;
}

} // namespace

class tst_QPsdTextTransform : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();

    void rotatedTransform();
    void rotatedFontSize();
    void rotatedComposite();
    void unrotatedLayer();
    void unrotatedFilesKeepTheirTransform();
    void fontSize_data();
    void fontSize();

private:
    QString m_zoo;
};

void tst_QPsdTextTransform::initTestCase()
{
    m_zoo = zooTextDir();
    if (!QFileInfo(m_zoo + "/rotated.psd").exists())
        QSKIP("psd-zoo submodule is not checked out");
}

void tst_QPsdTextTransform::rotatedTransform()
{
    int layers = 0;
    forTextLayers(zooTextFile(u"rotated"_s), [&](const QPsdTextLayerItem &layer) {
        ++layers;
        const QTransform transform = layer.transform();
        // The TySh record: (0.7071, 0.7071, -0.7071, 0.7071, 89.27, 110.10)
        QVERIFY2(qAbs(transform.m11() - 0.7071) < 0.001, qPrintable(QString::number(transform.m11())));
        QVERIFY2(qAbs(transform.m12() - 0.7071) < 0.001, qPrintable(QString::number(transform.m12())));
        QVERIFY2(qAbs(transform.m21() + 0.7071) < 0.001, qPrintable(QString::number(transform.m21())));
        QVERIFY2(qAbs(transform.m22() - 0.7071) < 0.001, qPrintable(QString::number(transform.m22())));
        QVERIFY2(qAbs(layer.rotationAngle() - 45.0) < 0.5,
                 qPrintable(QString::number(layer.rotationAngle())));
        // A turn, not a shrink: both axis vectors stay one document pixel
        // per text space unit, which is what makes the full font size the
        // right one for a rotated layer.
        const qreal horizontal = std::hypot(transform.m11(), transform.m12());
        const qreal vertical = std::hypot(transform.m21(), transform.m22());
        QVERIFY2(qAbs(horizontal - 1.0) < 0.001, qPrintable(QString::number(horizontal)));
        QVERIFY2(qAbs(vertical - 1.0) < 0.001, qPrintable(QString::number(vertical)));
        // The translation part is the baseline anchor of the text (the
        // record stores it as float, hence the tolerance)
        const QPointF origin = layer.textOrigin();
        QVERIFY2(qAbs(origin.x() - 89.27) < 0.01 && qAbs(origin.y() - 110.10) < 0.01,
                 qPrintable(QStringLiteral("%1, %2").arg(origin.x()).arg(origin.y())));
        // The baseline direction lands 45 degrees down and to the right
        const QPointF anchor = transform.map(QPointF(0, 0));
        const QPointF along = transform.map(QPointF(1, 0)) - anchor;
        QVERIFY2(qAbs(along.x() - along.y()) < 0.001, qPrintable(QString::number(along.y() / along.x(), 'f', 4)));
    });
    QVERIFY(layers > 0);
}

void tst_QPsdTextTransform::rotatedFontSize()
{
    int layers = 0;
    forTextLayers(zooTextFile(u"rotated"_s), [&](const QPsdTextLayerItem &layer) {
        ++layers;
        const auto runs = layer.runs();
        QVERIFY(!runs.isEmpty());
        for (const auto &run : runs) {
            // The EngineData of the layer sets FontSize 30 with 100%
            // HorizontalScale and VerticalScale on the single run of
            // "Rotated", and the transform turns without scaling, so
            // Photoshop draws it at 30 px. Reading yy (0.7071) alone gave
            // 21.21 px; see rotatedComposite() for the composite.
            QVERIFY2(qAbs(run.font.pointSizeF() - 30.0) < 0.05,
                     qPrintable(QString::number(run.font.pointSizeF())));
        }
    });
    QVERIFY(layers > 0);
}

void tst_QPsdTextTransform::rotatedComposite()
{
    const QImage composite = mergedComposite(zooTextFile(u"rotated"_s));
    QVERIFY(!composite.isNull());
    QCOMPARE(composite.size(), QSize(300, 300));
    const QRectF ink = inkBox(composite);
    // The Photoshop composite covers (90, 96) to (178, 183): 89 by 88 px,
    // near enough square, which is the shape one line of text turned by 45
    // degrees makes. Drawn at the 21.21 px the yy entry alone gives, the
    // same turn would cover about 63 by 62, so the composite rules that
    // reading out.
    QVERIFY2(qAbs(ink.width() - 89.0) <= 4.0, qPrintable(QString::number(ink.width())));
    QVERIFY2(qAbs(ink.height() - 88.0) <= 4.0, qPrintable(QString::number(ink.height())));
    QVERIFY2(qAbs(ink.width() - ink.height()) <= 4.0,
             qPrintable(QStringLiteral("%1 vs %2").arg(ink.width()).arg(ink.height())));
}

void tst_QPsdTextTransform::unrotatedLayer()
{
    int layers = 0;
    forTextLayers(zooTextFile(u"single_text_layer"_s), [&](const QPsdTextLayerItem &layer) {
        ++layers;
        const QTransform transform = layer.transform();
        QCOMPARE(layer.rotationAngle(), 0.0);
        // The identity apart from the translation to the text origin
        QCOMPARE(transform.m11(), 1.0);
        QCOMPARE(transform.m12(), 0.0);
        QCOMPARE(transform.m21(), 0.0);
        QCOMPARE(transform.m22(), 1.0);
        QCOMPARE(layer.textOrigin(), QPointF(50.0, 100.0));
        const auto runs = layer.runs();
        QVERIFY(!runs.isEmpty());
        for (const auto &run : runs)
            // EngineData FontSize 24, and both rotation-free scales are 1
            QCOMPARE(run.font.pointSizeF(), 24.0);
    });
    QVERIFY(layers > 0);
}

void tst_QPsdTextTransform::unrotatedFilesKeepTheirTransform()
{
    // Every text layer of every other psd-zoo text file carries the
    // identity transform, so the rotation-free scales are 1 there and the
    // decode stays what it was when it read m22 (also 1). That is what
    // keeps the change to the scales invisible for unrotated text; a file
    // that starts carrying a turn or a scale has to be looked at again.
    const QStringList files = zooTextFiles();
    QVERIFY(!files.isEmpty());
    QStringList changed;
    for (const QString &file : files) {
        const QString name = QFileInfo(file).completeBaseName();
        if (name == u"rotated"_s)
            continue;
        forTextLayers(QDir(m_zoo).filePath(file), [&](const QPsdTextLayerItem &layer) {
            if (qAbs(layer.rotationAngle()) > 1e-6)
                changed.append(name);
            const QTransform transform = layer.transform();
            if (transform.m11() != 1.0 || transform.m12() != 0.0
                || transform.m21() != 0.0 || transform.m22() != 1.0) {
                if (!changed.contains(name))
                    changed.append(name + u" (scaled)"_s);
            }
        });
    }
    QVERIFY2(changed.isEmpty(), qPrintable(changed.join(u", "_s)));
}

void tst_QPsdTextTransform::fontSize_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("size");

    // The decoded size of the first run of these files, unchanged by the
    // rotation-free scales: each carries the identity transform, so the old
    // m22 and the new hypot(m21, m22) are both 1 and the size stays the
    // EngineData FontSize.
    QTest::newRow("single_text_layer") << u"single_text_layer"_s << 24.0;
    QTest::newRow("large_font") << u"large_font"_s << 72.0;
    QTest::newRow("small_font") << u"small_font"_s << 8.0;
    QTest::newRow("with_effect") << u"with_effect"_s << 48.0;
    QTest::newRow("tracking") << u"tracking"_s << 36.0;
    QTest::newRow("leading") << u"leading"_s << 24.0;
    QTest::newRow("baseline_shift") << u"baseline_shift"_s << 36.0;
    QTest::newRow("horizontal_scale") << u"horizontal_scale"_s << 36.0;
    QTest::newRow("vertical_scale") << u"vertical_scale"_s << 36.0;
    QTest::newRow("faux_bold") << u"faux_bold"_s << 30.0;
    QTest::newRow("paragraph_box") << u"paragraph_box"_s << 16.0;
    QTest::newRow("indent_lr") << u"indent_lr"_s << 12.0;
    QTest::newRow("list_bullet_paragraph_box") << u"list_bullet_paragraph_box"_s << 18.0;
    QTest::newRow("list_bullet_three_tiers") << u"list_bullet_three_tiers"_s << 20.0;
}

void tst_QPsdTextTransform::fontSize()
{
    QFETCH(QString, file);
    QFETCH(double, size);

    const QString psd = zooTextFile(file);
    if (!QFileInfo::exists(psd))
        QSKIP(qPrintable(file + u".psd is not in this psd-zoo checkout"_s));
    int layers = 0;
    forTextLayers(psd, [&](const QPsdTextLayerItem &layer) {
        ++layers;
        const auto runs = layer.runs();
        if (runs.isEmpty())
            return;
        QVERIFY2(qAbs(runs.first().font.pointSizeF() - size) < 0.05,
                 qPrintable(QStringLiteral("%1: %2").arg(file).arg(runs.first().font.pointSizeF())));
    });
    QVERIFY(layers > 0);
}

QTEST_MAIN(tst_QPsdTextTransform)
#include "tst_texttransform.moc"