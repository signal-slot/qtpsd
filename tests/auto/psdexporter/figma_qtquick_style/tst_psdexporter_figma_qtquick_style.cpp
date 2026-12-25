// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtGui/QImage>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtTest/QtTest>

#include <cmath>
#include <functional>

using namespace Qt::StringLiterals;

// Exports the synthetic style document (style.json) with the QtQuick
// exporter and no export hints and checks the generated QML text (no
// rendering): image fill modes, bars, stroke widths with caps and joins, and
// font weights. Nothing is rendered or probed, so it needs no MultiEffect.
class tst_PsdExporterFigmaQtQuickStyle : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void imageFillModes_data();
    void imageFillModes();
    void unspecifiedFitKeepsPreserveAspectFit();
    void bars_data();
    void bars();
    void strokeWidthCapJoin();
    void fontWeights();
    void digitSpacing();
    void noExtraImages();

private:
    struct Block { QString type; QString text; };
    // Every "Type {" block (balanced braces) of the given type, with its text
    static QList<QString> blocks(const QString &qml, const QString &type)
    {
        QList<QString> result;
        const QRegularExpression re(u"(?:^|\\n)\\s*"_s + type + u" \\{\n"_s);
        for (auto it = re.globalMatch(qml); it.hasNext();) {
            const auto m = it.next();
            const int begin = qml.indexOf(u'{', m.capturedStart());
            int depth = 1, i = begin + 1;
            for (; i < qml.size() && depth > 0; ++i)
                depth += qml[i] == u'{' ? 1 : qml[i] == u'}' ? -1 : 0;
            result << qml.mid(begin, i - begin);
        }
        return result;
    }
    // The value of a property written at the top level of a block
    static QString prop(const QString &block, const QString &name)
    {
        int depth = 0;
        for (const QString &line : block.split(u'\n')) {
            const QString t = line.trimmed();
            if (depth == 1 && t.startsWith(name + u": "_s))
                return t.mid(name.size() + 2);
            for (const QChar c : line)
                depth += c == u'{' ? 1 : c == u'}' ? -1 : 0;
        }
        return {};
    }
    static QString exportQml(QPsdExporterTreeItemModel *model, QTemporaryDir *out, QStringList *images = nullptr)
    {
        if (!out->isValid() || !FigmaSynthetic::exportWith("QtQuick", model, out->path()))
            return {};
        QFile qml(out->filePath(u"MainWindow.ui.qml"_s));
        if (!qml.open(QIODevice::ReadOnly))
            return {};
        QString text = QString::fromUtf8(qml.readAll());
        text.replace(u"\r\n"_s, u"\n"_s);
        if (images) {
            QDirIterator it(out->path(), {u"*.png"_s, u"*.jpg"_s, u"*.svg"_s}, QDir::Files,
                            QDirIterator::Subdirectories);
            while (it.hasNext())
                images->append(QFileInfo(it.next()).fileName());
            images->sort();
        }
        return text;
    }

    QString m_style;
    QTemporaryDir m_images;
    QTemporaryDir m_out;
    QString m_qml;
    QStringList m_written;
};

void tst_PsdExporterFigmaQtQuickStyle::initTestCase()
{
    m_style = QFINDTESTDATA("../../shared/figma_synthetic/style.json");
    QVERIFY2(!m_style.isEmpty(), "style.json not found");
    QVERIFY(m_images.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_images.path()));
    // The image fills of style.json name the picture `stylechecker`
    const QString checker = QFINDTESTDATA("../../shared/figma_synthetic/style_checker.png");
    QVERIFY2(!checker.isEmpty(), "style_checker.png not found");
    QVERIFY(QFile::copy(checker, QDir(m_images.path()).filePath(u"stylechecker.png"_s)));
    QVERIFY(QPsdImporterPlugin::plugin("figma"));
    QVERIFY(QPsdExporterPlugin::plugin("QtQuick"));

    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_style, m_images.path()));
    m_qml = exportQml(&model, &m_out, &m_written);
    QVERIFY(!m_qml.isEmpty());
}

void tst_PsdExporterFigmaQtQuickStyle::imageFillModes_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("fillMode");
    QTest::addColumn<bool>("clip");
    QTest::newRow("FILL covers the box") << u"style_image_fill_image.png"_s
        << u"Image.PreserveAspectCrop"_s << true;
    QTest::newRow("FIT contains") << u"style_image_fit_image.png"_s
        << u"Image.PreserveAspectFit"_s << false;
    QTest::newRow("TILE repeats") << u"style_image_tile_image.png"_s
        << u"Image.Tile"_s << false;
    QTest::newRow("STRETCH stretches") << u"style_image_stretch_image.png"_s
        << u"Image.Stretch"_s << false;
}

// The scale mode of the fill picks the Image fillMode; FILL is cropped to the
// item (clip), the picture is the one image the importer put in the model
void tst_PsdExporterFigmaQtQuickStyle::imageFillModes()
{
    QFETCH(QString, file);
    QFETCH(QString, fillMode);
    QFETCH(bool, clip);
    const auto images = blocks(m_qml, u"Image"_s);
    QCOMPARE(images.size(), 4);
    QString found;
    for (const auto &image : images)
        if (prop(image, u"source"_s) == u"\"images/"_s + file + u'"')
            found = image;
    QVERIFY2(!found.isEmpty(), qPrintable(file));
    QCOMPARE(prop(found, u"fillMode"_s), fillMode);
    QCOMPARE(prop(found, u"clip"_s), clip ? u"true"_s : QString());
    // sized to the 200x150 frame, the picture (48x32) is not scaled in the file
    QCOMPARE(prop(found, u"width"_s), u"200"_s);
    QCOMPARE(prop(found, u"height"_s), u"150"_s);
}

// An image layer that is not from Figma (no scale mode) keeps today's output
void tst_PsdExporterFigmaQtQuickStyle::unspecifiedFitKeepsPreserveAspectFit()
{
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_style, m_images.path()));
    for (const char *name : {"Style Image Fill image", "Style Image Tile image"}) {
        const auto index = FigmaSynthetic::findLayer(&model, QString::fromLatin1(name));
        QVERIFY(index.isValid());
        auto *image = const_cast<QPsdImageLayerItem *>(dynamic_cast<const QPsdImageLayerItem *>(model.layerItem(index)));
        QVERIFY(image);
        image->setImageFit(QPsdImageLayerItem::Unspecified);
    }
    QTemporaryDir out;
    const QString qml = exportQml(&model, &out);
    int fit = 0, crop = 0, tile = 0;
    for (const auto &image : blocks(qml, u"Image"_s)) {
        const QString mode = prop(image, u"fillMode"_s);
        fit += mode == "Image.PreserveAspectFit"_L1;
        crop += mode == "Image.PreserveAspectCrop"_L1;
        tile += mode == "Image.Tile"_L1;
    }
    QCOMPARE(crop, 0);
    QCOMPARE(tile, 0);
    QCOMPARE(fit, 3); // two unset + FIT
    QVERIFY(!prop(blocks(qml, u"Image"_s).first(), u"clip"_s).contains(u"true"_s));
}

void tst_PsdExporterFigmaQtQuickStyle::bars_data()
{
    QTest::addColumn<bool>("fractional");
    // The importer rounds a node's box to whole pixels (QPsdAbstractLayerItem
    // keeps a QRect), so the bars come in at whole pixels
    QTest::newRow("as imported") << false;
    // A model that keeps the fraction, as a PSD shape's vector rect inside
    // its whole-pixel layer rect
    QTest::newRow("fractional geometry") << true;
}

// 20 bars of 2 x 40 at x = 0.75 + 3.5 * i: each stays a 2px Rectangle at its
// own place and does not overlap its neighbours; where the model holds the
// fraction it is written as it is (x: 0.75), not rounded to a pixel
void tst_PsdExporterFigmaQtQuickStyle::bars()
{
    QFETCH(bool, fractional);
    QFile jf(m_style);
    QVERIFY(jf.open(QIODevice::ReadOnly));
    const QJsonObject document = QJsonDocument::fromJson(jf.readAll()).object()["document"_L1].toObject();
    QMap<QString, QJsonObject> nodes;
    std::function<void(const QJsonObject &)> walk = [&](const QJsonObject &n) {
        nodes.insert(n["name"_L1].toString(), n);
        for (const auto &c : n["children"_L1].toArray())
            walk(c.toObject());
    };
    walk(document);
    const auto box = [&](const QString &name) {
        const auto b = nodes.value(name)["absoluteBoundingBox"_L1].toObject();
        return QRectF(b["x"_L1].toDouble(), b["y"_L1].toDouble(), b["width"_L1].toDouble(), b["height"_L1].toDouble());
    };
    const QRectF frameBox = box(u"Style Bars"_s);

    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_style, m_images.path()));
    QList<double> expectedX; // relative to the frame
    for (int i = 0; i < 20; ++i) {
        const QString name = u"Style Bar %1"_s.arg(i, 2, 10, QLatin1Char('0'));
        const QRectF b = box(name);
        const auto index = FigmaSynthetic::findLayer(&model, name);
        QVERIFY2(index.isValid(), qPrintable(name));
        auto *bar = const_cast<QPsdShapeLayerItem *>(dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(index)));
        QVERIFY2(bar, qPrintable(name));
        QCOMPARE(bar->pathInfo().type, QPsdAbstractLayerItem::PathInfo::Rectangle);
        if (!fractional) {
            expectedX.append(qRound(b.x()) - qRound(frameBox.x()));
            continue;
        }
        const QRect r = bar->rect();
        const double x = r.x() + (b.x() - qRound(b.x()));
        const int left = int(std::floor(x));
        bar->setRect(QRect(left, r.y(), int(std::ceil(x + b.width())) - left, r.height()));
        auto info = bar->pathInfo();
        info.rect = QRectF(x - left, 0, b.width(), b.height());
        bar->setPathInfo(info);
        expectedX.append(b.x() - frameBox.x());
    }

    QTemporaryDir out;
    const QString qml = exportQml(&model, &out);
    QVERIFY(!qml.isEmpty());
    // A bar: a Rectangle of 2 x 40 with the frame's black. As imported it is
    // the element itself; with a fraction it sits at that fraction (x) inside
    // the Item that carries its whole-pixel layer rect (anchors.leftMargin)
    QList<double> xs;
    int fractionalX = 0;
    const auto bar = [&](const QString &rect, double base) -> void {
        if (prop(rect, u"width"_s) != "2"_L1 || prop(rect, u"height"_s) != "40"_L1)
            return;
        QCOMPARE(prop(rect, u"color"_s), u"\"#ff000000\""_s);
        const QString x = prop(rect, u"x"_s);
        const QString margin = prop(rect, u"anchors.leftMargin"_s);
        xs.append(base + (!x.isEmpty() ? x.toDouble() : margin.toDouble()));
        fractionalX += x.contains(u'.') || margin.contains(u'.');
    };
    if (!fractional) {
        for (const auto &rect : blocks(qml, u"Rectangle"_s))
            bar(rect, 0);
    } else {
        for (const auto &item : blocks(qml, u"Item"_s)) {
            if (prop(item, u"height"_s) != "40"_L1 || blocks(item.mid(1), u"Item"_s).size() != 0)
                continue;
            const auto rects = blocks(item, u"Rectangle"_s);
            QCOMPARE(rects.size(), 1);
            bar(rects.first(), prop(item, u"anchors.leftMargin"_s).toDouble());
        }
    }
    QCOMPARE(xs.size(), 20);
    std::sort(xs.begin(), xs.end());
    for (int i = 0; i < 20; ++i)
        QVERIFY2(qAbs(xs.at(i) - expectedX.at(i)) < 1e-6,
                 qPrintable(u"bar %1 at %2, expected %3"_s.arg(i).arg(xs.at(i)).arg(expectedX.at(i))));
    for (int i = 1; i < 20; ++i)
        QVERIFY2(xs.at(i - 1) + 2 <= xs.at(i), qPrintable(u"bars %1 and %2 overlap"_s.arg(i - 1).arg(i)));
    if (fractional) {
        // Written with their fraction, e.g. `x: 0.75`, not as whole pixels
        QVERIFY2(fractionalX == 20, qPrintable(u"%1 fractional of 20"_s.arg(fractionalX)));
    }
}

// "Style Check": a 1.5px ring (ELLIPSE) and a 1.5px check mark (VECTOR) with
// round caps and joins: the real stroke width, native ShapePath caps and joins
void tst_PsdExporterFigmaQtQuickStyle::strokeWidthCapJoin()
{
    const auto paths = blocks(m_qml, u"ShapePath"_s);
    int mark = 0, ring = 0;
    for (const auto &path : paths) {
        QCOMPARE(prop(path, u"strokeWidth"_s), u"1.5"_s);
        QCOMPARE(prop(path, u"strokeColor"_s), u"\"#ff1a9933\""_s);
        if (prop(path, u"capStyle"_s).isEmpty()) {
            ++ring;
        } else {
            QCOMPARE(prop(path, u"capStyle"_s), u"ShapePath.RoundCap"_s);
            QCOMPARE(prop(path, u"joinStyle"_s), u"ShapePath.RoundJoin"_s);
            ++mark;
        }
    }
    QCOMPARE(paths.size(), 2);
    QCOMPARE(mark, 1);
    QCOMPARE(ring, 1);
}

// Texts keep their weight as a number; 400 is the default and 700 is bold
void tst_PsdExporterFigmaQtQuickStyle::fontWeights()
{
    QMap<QString, int> weights; // weight written -> count
    int bold = 0, plain = 0;
    for (const auto &text : blocks(m_qml, u"Text"_s)) {
        if (prop(text, u"text"_s) != u"\"42\""_s)
            continue;
        const QString w = prop(text, u"font.weight"_s);
        if (!w.isEmpty()) {
            QVERIFY2(!w.contains(u"Font."_s), qPrintable(w));
            ++weights[w];
        } else if (prop(text, u"font.bold"_s) == "true"_L1) {
            ++bold;
        } else {
            ++plain;
        }
    }
    QCOMPARE(weights.value(u"500"_s), 2); // Digits 500 and Digits Spaced
    QCOMPARE(weights.value(u"600"_s), 1);
    QCOMPARE(weights.size(), 2);
    QCOMPARE(bold, 1);  // 700
    QCOMPARE(plain, 1); // 400
    for (const auto &text : blocks(m_qml, u"Text"_s))
        if (prop(text, u"text"_s) == u"\".5\""_s)
            QVERIFY(prop(text, u"font.weight"_s).isEmpty() && prop(text, u"font.bold"_s).isEmpty());
}

// The digits and the decimal part are separate Text items at the positions
// Figma gives them, with the 40px / 20px sizes written whole; only the
// spaced text has a letterSpacing. Nothing in QML adds space between digits
// of a weight the font has no metrics for (see the handoff)
void tst_PsdExporterFigmaQtQuickStyle::digitSpacing()
{
    int spaced = 0, sized = 0;
    for (const auto &text : blocks(m_qml, u"Text"_s)) {
        const QString spacing = prop(text, u"font.letterSpacing"_s);
        if (!spacing.isEmpty()) {
            QCOMPARE(spacing, u"2.5"_s);
            ++spaced;
        }
        const QString size = prop(text, u"font.pixelSize"_s);
        sized += size == "40"_L1 || size == "20"_L1;
    }
    QCOMPARE(spaced, 1);
    QCOMPARE(sized, 7);
}

// No image is written other than the four fill pictures
void tst_PsdExporterFigmaQtQuickStyle::noExtraImages()
{
    const QStringList expected = {u"style_image_fill_image.png"_s, u"style_image_fit_image.png"_s,
                                  u"style_image_stretch_image.png"_s, u"style_image_tile_image.png"_s};
    QCOMPARE(m_written, expected);
}

QTEST_MAIN(tst_PsdExporterFigmaQtQuickStyle)
#include "tst_psdexporter_figma_qtquick_style.moc"
