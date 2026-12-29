// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QFontInfo>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdCore/qpsdlayerandmaskinformation.h>
#include <QtPsdCore/qpsdlayerinfo.h>
#include <QtPsdCore/qpsdlayerrecord.h>
#include <QtPsdCore/qpsdtypetoolobjectsetting.h>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/QPsdTextWarp>
#include <QtPsdGui/qpsdguiglobal.h>

#include <cmath>

using namespace Qt::StringLiterals;

// QPsdTextWarp: the decoded warp of every psd-zoo text_warp/ file and its
// geometry against the Photoshop composite (the merged Image Data) of the
// same file. Nothing but Photoshop's own data is the reference: the warp
// and text descriptors Photoshop wrote and the composite it rendered.
class tst_TextWarp : public QObject
{
    Q_OBJECT
private slots:
    void nullWarp();
    void unsupported();
    void zeroBendIsIdentity();
    void controlPointsMatchMap();
    void horizontalDistortion();

    void decode_data();
    void decode();
    void boundsContainInk_data();
    void boundsContainInk();
    void inkBounds_data();
    void inkBounds();

private:
    struct File {
        bool valid = false;
        QImage ink;             // Grayscale8 of the composite, 255 = ink
        QRect inkRect;          // pixels with more than half ink
        QPsdTextWarp warp;
        QTransform transform;   // text space -> document
        QRectF boundingBox;     // Photoshop's ink bounds of the unwarped text (text space)
        QString text;
        QFont font;
        bool warped = false;
        QRectF itemBounds;
    };
    static File load(const QString &name);
    static QRect inkRect(const QImage &ink);
};

using Style = QPsdTextWarp::Style;

static qreal number(const QVariant &value)
{
    if (value.metaType() == QMetaType::fromType<QPsdUnitFloat>())
        return value.value<QPsdUnitFloat>().value();
    return value.toDouble();
}

QRect tst_TextWarp::inkRect(const QImage &ink)
{
    int x0 = ink.width(), y0 = ink.height(), x1 = -1, y1 = -1;
    for (int y = 0; y < ink.height(); ++y) {
        const uchar *line = ink.constScanLine(y);
        for (int x = 0; x < ink.width(); ++x) {
            if (line[x] > 127) {
                x0 = qMin(x0, x);
                x1 = qMax(x1, x);
                y0 = qMin(y0, y);
                y1 = qMax(y1, y);
            }
        }
    }
    return QRect(QPoint(x0, y0), QPoint(x1, y1));
}

tst_TextWarp::File tst_TextWarp::load(const QString &name)
{
    File file;
    const QString dir = QFINDTESTDATA("../../3rdparty/psd-zoo/text_warp");
    const QString path = QDir(dir).filePath(name + u".psd"_s);
    if (dir.isEmpty() || !QFileInfo::exists(path))
        return file;
    QPsdParser parser;
    parser.load(path);
    // Black text on white: the darkness of the composite is the ink
    file.ink = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(), parser.colorModeData(), parser.iccProfile())
            .convertToFormat(QImage::Format_Grayscale8);
    file.ink.invertPixels();
    file.inkRect = inkRect(file.ink);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &record : records) {
        if (!record.additionalLayerInformation().contains("TySh"))
            continue;
        const QPsdTextLayerItem item(record);
        file.warp = item.textWarp();
        file.warped = item.isWarped();
        file.transform = item.transform();
        file.itemBounds = item.bounds();
        const auto tysh = record.additionalLayerInformation().value("TySh").value<QPsdTypeToolObjectSetting>();
        const auto box = tysh.textData().data().value("boundingBox").value<QPsdDescriptor>().data();
        file.boundingBox = QRectF(QPointF(number(box.value("Left")), number(box.value("Top "))),
                                  QPointF(number(box.value("Rght")), number(box.value("Btom"))));
        const auto runs = item.runs();
        for (const auto &run : runs)
            file.text += run.text;
        file.text = file.text.trimmed();
        if (!runs.isEmpty()) {
            file.font = runs.first().font;
            file.font.setPixelSize(qRound(file.font.pointSizeF()));
            file.font.setHintingPreference(QFont::PreferNoHinting);
        }
        file.valid = true;
        break;
    }
    return file;
}

void tst_TextWarp::nullWarp()
{
    const QPsdTextWarp warp;
    QVERIFY(warp.isNull());
    QVERIFY(!warp.isSupported());
    QCOMPARE(warp.style(), Style::None);
    QCOMPARE(warp.styleName(), "warpNone"_ba);
    QVERIFY(warp.unsupportedReason().isEmpty());
    QCOMPARE(warp.map(QPointF(3, 4)), QPointF(3, 4));
    QCOMPARE(QPsdTextLayerItem().textWarp().style(), Style::None);
    QVERIFY(!QPsdTextLayerItem().isWarped());
}

void tst_TextWarp::unsupported()
{
    const QRectF box(0, -30, 120, 40);
    // A style this class does not know
    QPsdEnum style;
    style.setType("warpStyle"_ba);
    style.setValue("warpFromTheFuture"_ba);
    QPsdDescriptor descriptor;
    descriptor.setData({ { "warpStyle"_ba, QVariant::fromValue(style) }, { "warpValue"_ba, 40.0 } });
    const QPsdTextWarp unknown(descriptor, box);
    QCOMPARE(unknown.style(), Style::Unknown);
    QCOMPARE(unknown.styleName(), "warpFromTheFuture"_ba);
    QCOMPARE(unknown.bend(), 40.0);
    QVERIFY(!unknown.isNull());
    QVERIFY(!unknown.isSupported());
    QCOMPARE(unknown.unsupportedReason(), u"text warp style warpFromTheFuture"_s);
    QCOMPARE(unknown.map(QPointF(10, -20)), QPointF(10, -20));

    // Styles and attributes without a measured geometry
    const QPsdTextWarp arch(Style::Arch, 50, box);
    QVERIFY(!arch.isSupported());
    QCOMPARE(arch.unsupportedReason(), u"text warp style warpArch"_s);
    const QPsdTextWarp custom(Style::Custom, 0, box);
    QVERIFY(!custom.isSupported());
    QCOMPARE(custom.unsupportedReason(), u"text warp style warpCustom"_s);
    const QPsdTextWarp vertical(Style::Arc, 50, box, 0, 0, Qt::Vertical);
    QVERIFY(!vertical.isSupported());
    QCOMPARE(vertical.unsupportedReason(), u"text warp vertical orientation"_s);
    const QPsdTextWarp distorted(Style::Arc, 50, box, 0, 25);
    QVERIFY(!distorted.isSupported());
    QCOMPARE(distorted.unsupportedReason(), u"text warp vertical distortion"_s);
    QCOMPARE(distorted.map(QPointF(10, -20)), QPointF(10, -20));
    const QPsdTextWarp noBox(Style::Arc, 50, QRectF());
    QVERIFY(!noBox.isSupported());
    QCOMPARE(noBox.unsupportedReason(), u"text warp without a text box"_s);

    const QPsdTextWarp arc(Style::Arc, 50, box);
    QVERIFY(arc.isSupported());
    QVERIFY(arc.unsupportedReason().isEmpty());
    QCOMPARE(arc.styleName(), "warpArc"_ba);
}

void tst_TextWarp::zeroBendIsIdentity()
{
    const QRectF box(5, -30, 120, 40);
    for (const Style style : { Style::Arc, Style::ArcLower, Style::ArcUpper, Style::Bulge, Style::ShellLower,
                               Style::ShellUpper, Style::Flag, Style::Wave, Style::Fish, Style::Rise,
                               Style::Fisheye, Style::Inflate, Style::Squeeze, Style::Twist }) {
        const QPsdTextWarp warp(style, 0, box);
        QVERIFY(warp.isSupported());
        for (const QPointF &point : { box.topLeft(), box.center(), QPointF(100, -3), box.bottomRight() }) {
            const QPointF mapped = warp.map(point);
            QVERIFY2(QLineF(point, mapped).length() < 1e-9, qPrintable(QString::fromLatin1(warp.styleName())));
        }
    }
}

void tst_TextWarp::controlPointsMatchMap()
{
    // The patch passes through its corner control points, and the four
    // corners of the box are where the layout of the control points starts
    const QRectF box(5, -30, 120, 40);
    for (const Style style : { Style::Arc, Style::ArcLower, Style::Bulge, Style::ShellUpper, Style::Fish, Style::Twist }) {
        const QPsdTextWarp warp(style, 35, box);
        const auto points = warp.controlPoints();
        QCOMPARE(points.size(), 16);
        QVERIFY(QLineF(warp.map(box.topLeft()), points.at(0)).length() < 1e-9);
        QVERIFY(QLineF(warp.map(box.topRight()), points.at(3)).length() < 1e-9);
        QVERIFY(QLineF(warp.map(box.bottomLeft()), points.at(12)).length() < 1e-9);
        QVERIFY(QLineF(warp.map(box.bottomRight()), points.at(15)).length() < 1e-9);
    }
    // Rise at bend 50 lowers the left edge by the height of the box
    const QPsdTextWarp rise(Style::Rise, 50, box);
    QCOMPARE(rise.map(box.topLeft()), box.bottomLeft());
    QCOMPARE(rise.map(box.topRight()), box.topRight());
    // Arc keeps the corners of the bottom edge (bend > 0) or of the top
    // edge (bend < 0)
    const QPsdTextWarp arc(Style::Arc, 50, box);
    QVERIFY(QLineF(arc.map(box.bottomLeft()), box.bottomLeft()).length() < 1e-9);
    QVERIFY(QLineF(arc.map(box.bottomRight()), box.bottomRight()).length() < 1e-9);
    const QPsdTextWarp negative(Style::Arc, -50, box);
    QVERIFY(QLineF(negative.map(box.topLeft()), box.topLeft()).length() < 1e-9);
    // ... and turns the left edge by bend * 90 degrees: at 50 the top left
    // corner goes out and down by height * sin 45 and height * (1 - cos 45)
    const QPointF corner = arc.map(box.topLeft()) - box.topLeft();
    QVERIFY(qAbs(corner.x() + 40 * std::sin(M_PI_4)) < 1e-9);
    QVERIFY(qAbs(corner.y() - 40 * (1 - std::cos(M_PI_4))) < 1e-9);
}

void tst_TextWarp::horizontalDistortion()
{
    // Heights scale about the middle line by 1 + h * (2u - 1)
    const QRectF box(0, 0, 100, 40);
    const QPsdTextWarp warp(Style::Flag, 0, box, 50);
    QCOMPARE(warp.map(QPointF(0, 0)), QPointF(0, 10));
    QCOMPARE(warp.map(QPointF(0, 40)), QPointF(0, 30));
    QCOMPARE(warp.map(QPointF(100, 0)), QPointF(100, -10));
    QCOMPARE(warp.map(QPointF(50, 0)), QPointF(50, 0));
    QCOMPARE(warp.map(QPointF(100, 20)), QPointF(100, 20));
}

void tst_TextWarp::decode_data()
{
    QTest::addColumn<Style>("style");
    QTest::addColumn<QByteArray>("styleName");
    QTest::addColumn<qreal>("bend");
    QTest::addColumn<qreal>("horizontal");
    QTest::addColumn<qreal>("vertical");
    QTest::addColumn<bool>("supported");

    // What Photoshop stored in the warp descriptor of each file
    QTest::newRow("arc") << Style::Arc << "warpArc"_ba << 50.0 << 0.0 << 0.0 << true;
    QTest::newRow("arclower") << Style::ArcLower << "warpArcLower"_ba << 50.0 << 0.0 << 0.0 << true;
    QTest::newRow("arcupper") << Style::ArcUpper << "warpArcUpper"_ba << 50.0 << 0.0 << 0.0 << true;
    QTest::newRow("bulge") << Style::Bulge << "warpBulge"_ba << 50.0 << 0.0 << 0.0 << true;
    QTest::newRow("fish") << Style::Fish << "warpFish"_ba << 50.0 << 0.0 << 0.0 << true;
    QTest::newRow("fisheye") << Style::Fisheye << "warpFisheye"_ba << 50.0 << 0.0 << 0.0 << true;
    QTest::newRow("flag") << Style::Flag << "warpFlag"_ba << 50.0 << 0.0 << 0.0 << true;
    QTest::newRow("hdistort") << Style::Arc << "warpArc"_ba << 30.0 << 50.0 << 0.0 << true;
    QTest::newRow("inflate") << Style::Inflate << "warpInflate"_ba << 50.0 << 0.0 << 0.0 << true;
    QTest::newRow("negative") << Style::Arc << "warpArc"_ba << -50.0 << 0.0 << 0.0 << true;
    QTest::newRow("rise") << Style::Rise << "warpRise"_ba << 50.0 << 0.0 << 0.0 << true;
    QTest::newRow("shelllower") << Style::ShellLower << "warpShellLower"_ba << 50.0 << 0.0 << 0.0 << true;
    QTest::newRow("shellupper") << Style::ShellUpper << "warpShellUpper"_ba << 50.0 << 0.0 << 0.0 << true;
    QTest::newRow("squeeze") << Style::Squeeze << "warpSqueeze"_ba << 50.0 << 0.0 << 0.0 << true;
    QTest::newRow("twist") << Style::Twist << "warpTwist"_ba << 50.0 << 0.0 << 0.0 << true;
    // The vertical distortion has no measured geometry
    QTest::newRow("vdistort") << Style::Arc << "warpArc"_ba << 30.0 << 0.0 << 50.0 << false;
    QTest::newRow("wave") << Style::Wave << "warpWave"_ba << 50.0 << 0.0 << 0.0 << true;
}

void tst_TextWarp::decode()
{
    QFETCH(Style, style);
    QFETCH(QByteArray, styleName);
    QFETCH(qreal, bend);
    QFETCH(qreal, horizontal);
    QFETCH(qreal, vertical);
    QFETCH(bool, supported);

    const File file = load(QString::fromLatin1(QTest::currentDataTag()));
    if (!file.valid)
        QSKIP("psd-zoo text_warp is not available");
    const QPsdTextWarp warp = file.warp;
    QVERIFY(file.warped);
    QVERIFY(!warp.isNull());
    QCOMPARE(warp.style(), style);
    QCOMPARE(warp.styleName(), styleName);
    QCOMPARE(warp.bend(), bend);
    QCOMPARE(warp.horizontalDistortion(), horizontal);
    QCOMPARE(warp.verticalDistortion(), vertical);
    QCOMPARE(warp.orientation(), Qt::Horizontal);
    QCOMPARE(warp.isSupported(), supported);
    QCOMPARE(warp.unsupportedReason(), supported ? QString() : u"text warp vertical distortion"_s);

    // The box is the 'bounds' of the text descriptor in text space: the
    // baseline origin is 0,0, so it starts at the origin, reaches above it
    // by the ascent and below by the descent, and the text transform moves
    // it onto the layer item's bounds
    const QRectF box = warp.box();
    QCOMPARE(box.left(), 0.0);
    QVERIFY(box.top() < 0 && box.bottom() > 0 && box.width() > 0);
    const QRectF mapped = file.transform.mapRect(box);
    QVERIFY(qAbs(mapped.left() - file.itemBounds.left()) < 1e-6 && qAbs(mapped.top() - file.itemBounds.top()) < 1e-6
            && qAbs(mapped.right() - file.itemBounds.right()) < 1e-6 && qAbs(mapped.bottom() - file.itemBounds.bottom()) < 1e-6);
    // Photoshop's ink bounds of the unwarped text lie inside it
    QVERIFY(box.adjusted(-0.01, -0.01, 0.01, 0.01).contains(file.boundingBox));
    QCOMPARE(warp.controlPoints().size(), 16);
}

void tst_TextWarp::boundsContainInk_data()
{
    // Every file with a supported warp (all but vdistort)
    QTest::addColumn<QString>("name");
    for (const char *name : { "arc", "arclower", "arcupper", "bulge", "fish", "fisheye", "flag", "hdistort", "inflate",
                              "negative", "rise", "shelllower", "shellupper", "squeeze", "twist", "wave" })
        QTest::newRow(name) << QString::fromLatin1(name);
}

// Needs no font: the warped image of the rectangle Photoshop stored as the
// ink bounds of the unwarped text (the text descriptor's boundingBox) must
// hold the ink of the composite.
void tst_TextWarp::boundsContainInk()
{
    QFETCH(QString, name);
    const File file = load(name);
    if (!file.valid)
        QSKIP("psd-zoo text_warp is not available");
    QVERIFY(file.warp.isSupported());
    QPolygonF outline;
    const QRectF r = file.boundingBox;
    const int steps = 200;
    for (int k = 0; k < steps; ++k)
        outline << file.warp.map(QPointF(r.left() + r.width() * k / steps, r.top()));
    for (int k = 0; k < steps; ++k)
        outline << file.warp.map(QPointF(r.right(), r.top() + r.height() * k / steps));
    for (int k = 0; k < steps; ++k)
        outline << file.warp.map(QPointF(r.right() - r.width() * k / steps, r.bottom()));
    for (int k = 0; k < steps; ++k)
        outline << file.warp.map(QPointF(r.left(), r.bottom() - r.height() * k / steps));
    outline = file.transform.map(outline);
    QPainterPath path;
    path.addPolygon(outline);
    path.closeSubpath();
    // The image of the rectangle, with one pixel of slack for anti-aliasing
    QImage mask(file.ink.size(), QImage::Format_Grayscale8);
    mask.fill(0);
    {
        QPainter painter(&mask);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(Qt::white, 2.0));
        painter.setBrush(Qt::white);
        painter.drawPath(path);
    }
    int outside = 0;
    int inside = 0;
    for (int y = 0; y < mask.height(); ++y) {
        const uchar *m = mask.constScanLine(y);
        const uchar *ink = file.ink.constScanLine(y);
        for (int x = 0; x < mask.width(); ++x) {
            if (ink[x] <= 127)
                continue;
            if (m[x] > 0)
                ++inside;
            else
                ++outside;
        }
    }
    qInfo() << "ink pixels inside" << inside << "outside" << outside;
    QVERIFY(inside > 100);
    QCOMPARE(outside, 0);
}

void tst_TextWarp::inkBounds_data()
{
    // tolerance: how far, in pixels, each side of the ink bounding box
    // (pixels with more than half ink) may be from the composite's.
    // mismatch: the limit of the summed squared coverage difference between
    // the warped outline and the composite, in percent of the composite's
    // ink. Measured values are in the comments; most of what is left is the
    // anti-aliasing of the two rasterizers.
    // vdistort (Arc with a vertical distortion) is not here: its warp is
    // not supported, see decode().
    QTest::addColumn<int>("tolerance");
    QTest::addColumn<qreal>("mismatch");
    QTest::newRow("arc") << 1 << 2.0; // 0.69
    QTest::newRow("arclower") << 1 << 2.0; // 0.51
    QTest::newRow("arcupper") << 1 << 2.0; // 0.48
    QTest::newRow("bulge") << 1 << 2.0; // 0.56
    QTest::newRow("fish") << 1 << 2.0; // 0.45
    QTest::newRow("fisheye") << 1 << 2.0; // 0.48
    QTest::newRow("flag") << 1 << 2.0; // 0.81
    QTest::newRow("hdistort") << 1 << 4.0; // 2.85
    QTest::newRow("inflate") << 1 << 2.0; // 0.25
    QTest::newRow("negative") << 1 << 2.0; // 0.31
    QTest::newRow("rise") << 1 << 2.0; // 0.43
    QTest::newRow("shelllower") << 1 << 2.0; // 0.40
    QTest::newRow("shellupper") << 1 << 2.0; // 0.41
    QTest::newRow("squeeze") << 1 << 2.0; // 0.51
    QTest::newRow("twist") << 1 << 2.0; // 0.39
    QTest::newRow("wave") << 1 << 2.0; // 0.72
}

// Warps the outline of the unwarped text (the text of the layer in its
// font, at the baseline origin) and compares its ink with the composite.
void tst_TextWarp::inkBounds()
{
    QFETCH(int, tolerance);
    QFETCH(qreal, mismatch);

    const File file = load(QString::fromLatin1(QTest::currentDataTag()));
    if (!file.valid)
        QSKIP("psd-zoo text_warp is not available");
    if (QFontInfo(file.font).family() != u"Roboto"_s)
        QSKIP("Roboto is not installed");
    QVERIFY(file.warp.isSupported());

    QPainterPath text;
    text.addText(QPointF(0, 0), file.font, file.text);
    // The outline is Photoshop's unwarped text: its bounds are the ink
    // bounds Photoshop stored
    const QRectF outlineBounds = text.boundingRect();
    QVERIFY2(qAbs(outlineBounds.left() - file.boundingBox.left()) < 1.5 && qAbs(outlineBounds.right() - file.boundingBox.right()) < 1.5
             && qAbs(outlineBounds.top() - file.boundingBox.top()) < 1.5 && qAbs(outlineBounds.bottom() - file.boundingBox.bottom()) < 1.5,
             "the font does not lay the text out as Photoshop did");

    // Flatten, split into steps of at most a pixel, warp every point
    QPainterPath warped;
    const auto polygons = text.toSubpathPolygons();
    for (const QPolygonF &polygon : polygons) {
        QPolygonF out;
        for (qsizetype i = 0; i + 1 < polygon.size(); ++i) {
            const QPointF a = polygon.at(i);
            const QPointF b = polygon.at(i + 1);
            const int n = qMax(1, int(std::ceil(QLineF(a, b).length())));
            for (int k = 0; k < n; ++k)
                out << file.transform.map(file.warp.map(a + (b - a) * (qreal(k) / n)));
        }
        warped.addPolygon(out);
        warped.closeSubpath();
    }
    QImage render(file.ink.size(), QImage::Format_Grayscale8);
    render.fill(0);
    {
        QPainter painter(&render);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillPath(warped, Qt::white);
    }

    const QRect expected = file.inkRect;
    const QRect actual = inkRect(render);
    double difference = 0;
    double ink = 0;
    for (int y = 0; y < render.height(); ++y) {
        const uchar *a = render.constScanLine(y);
        const uchar *b = file.ink.constScanLine(y);
        for (int x = 0; x < render.width(); ++x) {
            const double e = (int(a[x]) - int(b[x])) / 255.0;
            difference += e * e;
            ink += b[x] / 255.0;
        }
    }
    const double percent = 100.0 * difference / ink;
    qInfo().noquote() << u"ink bounds: Photoshop [%1 %2 %3 %4] warp [%5 %6 %7 %8], mismatch %9% of ink"_s
                         .arg(expected.left()).arg(expected.top()).arg(expected.right()).arg(expected.bottom())
                         .arg(actual.left()).arg(actual.top()).arg(actual.right()).arg(actual.bottom())
                         .arg(percent, 0, 'f', 2);
    QVERIFY(qAbs(actual.left() - expected.left()) <= tolerance);
    QVERIFY(qAbs(actual.top() - expected.top()) <= tolerance);
    QVERIFY(qAbs(actual.right() - expected.right()) <= tolerance);
    QVERIFY(qAbs(actual.bottom() - expected.bottom()) <= tolerance);
    QVERIFY2(percent <= mismatch, qPrintable(QString::number(percent)));
}

QTEST_MAIN(tst_TextWarp)
#include "tst_textwarp.moc"
