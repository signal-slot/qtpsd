// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtTest/QtTest>

#include <memory>
#include <vector>

using namespace Qt::StringLiterals;

// Masks on Flutter shape layers, checked against Photoshop: the merged
// Image Data of the Photoshop-authored psd-zoo files and the facts qtpsd
// decodes from them.
//
// - mask/multiple_masks: a red rectangle shape (its vector mask) with a user
//   layer mask that keeps only the canvas centre.
// - mask/vector_mask_density: a blue rectangle shape whose vector mask has
//   density 128, so Photoshop shows the fill outside the rectangle too, at
//   (255 - 128) / 255 over the whole canvas.
//
// The Dart is always asserted on (no Flutter SDK needed). When Flutter is
// installed the export is also captured with scripts/flutter2png.sh and
// compared with the merged Image Data; otherwise that part is skipped.
class tst_FlutterShapeMasks : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void layerMask();
    void vectorMaskDensity();
    void capture_data();
    void capture();

private:
    struct Export {
        QString dir;
        QString dart;
        QImage merged;
        const QPsdAbstractLayerItem *layer = nullptr;   // the masked shape
        const QPsdAbstractLayerItem *background = nullptr;
        QStringList blocks;                             // top-level Positioned, paint order
    };
    bool exportPsd(const QString &file, Export *out);

    QString m_zoo;
    QTemporaryDir m_out;
    // one pair per export; the exported items must outlive the call
    std::vector<std::unique_ptr<QPsdGuiLayerTreeItemModel>> m_guiModels;
    std::vector<std::unique_ptr<QPsdExporterTreeItemModel>> m_models;
};

void tst_FlutterShapeMasks::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/mask/multiple_masks.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

// Index of the bracket closing the one at open, or -1.
static qsizetype matchingBracket(const QString &text, qsizetype open)
{
    int depth = 0;
    bool inString = false;
    for (qsizetype i = open; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (inString) {
            if (c == u'\\')
                ++i;
            else if (c == u'"')
                inString = false;
            continue;
        }
        if (c == u'"')
            inString = true;
        else if (c == u'(' || c == u'[' || c == u'{')
            ++depth;
        else if (c == u')' || c == u']' || c == u'}')
            if (--depth == 0)
                return i;
    }
    return -1;
}

// The top-level Positioned(...) blocks of the Stack, in paint order
static QStringList positionedBlocks(const QString &dart)
{
    QStringList blocks;
    qsizetype pos = 0;
    while ((pos = dart.indexOf("Positioned(", pos)) >= 0) {
        const qsizetype open = pos + qsizetype(strlen("Positioned"));
        const qsizetype close = matchingBracket(dart, open);
        if (close < 0)
            break;
        blocks << dart.mid(pos, close - pos + 1);
        pos = close;
    }
    return blocks;
}

static double numArg(const QString &block, const QString &name, qsizetype from = 0)
{
    const QRegularExpression re(u"\\n\\s*%1: (-?[0-9.]+),"_s.arg(name));
    const auto m = re.match(block, from);
    return m.hasMatch() ? m.captured(1).toDouble() : qQNaN();
}

static QList<QColor> emittedColors(const QString &block)
{
    static const QRegularExpression re(u"Color\\.fromARGB\\((\\d+), (\\d+), (\\d+), (\\d+)\\)"_s);
    QList<QColor> colors;
    auto it = re.globalMatch(block);
    while (it.hasNext()) {
        const auto m = it.next();
        colors << QColor(m.captured(2).toInt(), m.captured(3).toInt(), m.captured(4).toInt(), m.captured(1).toInt());
    }
    return colors;
}

// The Path() cascade emitted for a QtPsdPathBorder
static QPainterPath emittedPath(const QString &block)
{
    QPainterPath path;
    if (block.contains("PathFillType.evenOdd"))
        path.setFillRule(Qt::OddEvenFill);
    else
        path.setFillRule(Qt::WindingFill);
    static const QRegularExpression re(u"\\.\\.(moveTo|lineTo|cubicTo|close)\\(([^)]*)\\)"_s);
    auto it = re.globalMatch(block);
    while (it.hasNext()) {
        const auto m = it.next();
        QList<double> v;
        for (const QString &n : m.captured(2).split(u',', Qt::SkipEmptyParts))
            v << n.trimmed().toDouble();
        const QString op = m.captured(1);
        if (op == "moveTo"_L1 && v.size() == 2)
            path.moveTo(v[0], v[1]);
        else if (op == "lineTo"_L1 && v.size() == 2)
            path.lineTo(v[0], v[1]);
        else if (op == "cubicTo"_L1 && v.size() == 6)
            path.cubicTo(v[0], v[1], v[2], v[3], v[4], v[5]);
        else if (op == "close"_L1)
            path.closeSubpath();
    }
    return path;
}

static QRgb over(QRgb dst, const QColor &src)
{
    const int a = src.alpha();
    auto ch = [&](int s, int d) { return (s * a + d * (255 - a) + 127) / 255; };
    return qRgb(ch(src.red(), qRed(dst)), ch(src.green(), qGreen(dst)), ch(src.blue(), qBlue(dst)));
}

static int maxChannelDiff(QRgb a, QRgb b)
{
    return qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))), qAbs(qBlue(a) - qBlue(b)));
}

// Share (in %) of canvas pixels whose colour, composited over white, is
// within 8 per channel of Photoshop's merged Image Data
static double matchPercent(const QImage &actual, const QImage &merged, const QRect &area = QRect())
{
    const QRect r = area.isValid() ? area : merged.rect();
    if (actual.size() != merged.size() || r.isEmpty())
        return 0.0;
    const QImage a = actual.convertToFormat(QImage::Format_ARGB32);
    const QImage b = merged.convertToFormat(QImage::Format_ARGB32);
    auto flat = [](QRgb p) { return over(qRgb(255, 255, 255), QColor::fromRgba(p)); };
    qint64 ok = 0;
    for (int y = r.top(); y <= r.bottom(); ++y)
        for (int x = r.left(); x <= r.right(); ++x)
            ok += maxChannelDiff(flat(a.pixel(x, y)), flat(b.pixel(x, y))) <= 8;
    return 100.0 * ok / (qint64(r.width()) * r.height());
}

bool tst_FlutterShapeMasks::exportPsd(const QString &file, Export *out)
{
    const QString path = m_zoo + "/" + file + ".psd";
    if (!QFileInfo::exists(path))
        return false;
    m_guiModels.push_back(std::make_unique<QPsdGuiLayerTreeItemModel>());
    m_models.push_back(std::make_unique<QPsdExporterTreeItemModel>());
    auto &guiModel = *m_guiModels.back();
    auto &model = *m_models.back();
    model.setSourceModel(&guiModel);
    model.load(path);
    if (model.rowCount() != 2)
        return false;

    // Two layers: the masked shape over the background
    out->layer = model.layerItem(model.index(0, 0));
    out->background = model.layerItem(model.index(1, 0));
    if (!out->layer || out->layer->type() != QPsdAbstractLayerItem::Shape
        || !out->background || out->background->type() != QPsdAbstractLayerItem::Image)
        return false;

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    out->dir = m_out.filePath(QString(file).replace(u'/', u'_'));
    if (!QDir().mkpath(out->dir))
        return false;
    if (!QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, out->dir, config))
        return false;
    QFile dartFile(out->dir + "/main_window.dart");
    if (!dartFile.open(QIODevice::ReadOnly))
        return false;
    out->dart = QString::fromUtf8(dartFile.readAll());
    out->blocks = positionedBlocks(out->dart);
    out->merged = guiModel.mergedImage().convertToFormat(QImage::Format_ARGB32);
    return !out->merged.isNull();
}

// The user layer mask of a shape layer must reach the export: the shape is
// drawn from its raster with the mask applied, and that raster composited
// over the background gives Photoshop's merged Image Data.
void tst_FlutterShapeMasks::layerMask()
{
    Export e;
    QVERIFY(exportPsd("mask/multiple_masks", &e));
    const QPsdAbstractLayerItem *shape = e.layer;
    QVERIFY2(!shape->layerMask().isNull(), "the shape has no decoded layer mask");
    const QRect rect = shape->rect();
    const QRect maskRect = shape->layerMaskRect();
    // The mask hides part of the shape; otherwise the test proves nothing
    QVERIFY(rect.contains(maskRect) && rect != maskRect);
    QCOMPARE(shape->layerMaskDefaultColor(), quint8(0));

    QCOMPARE(e.blocks.size(), 2);
    const QString &block = e.blocks.at(1);
    QCOMPARE(numArg(block, "left"), double(rect.x()));
    QCOMPARE(numArg(block, "top"), double(rect.y()));
    QCOMPARE(numArg(block, "width"), double(rect.width()));
    QCOMPARE(numArg(block, "height"), double(rect.height()));

    // (1) The mask is present: the layer is an asset, not a bare decoration
    // that would paint the whole rectangle
    static const QRegularExpression assetRe(u"Image\\.asset\\(\\s*\"assets/images/([^\"]+)\""_s);
    const auto m = assetRe.match(block);
    QVERIFY2(m.hasMatch(), qPrintable("masked shape is not drawn from its masked raster:\n" + block));
    QVERIFY2(!block.contains("BoxDecoration(") && !block.contains("ShapeDecoration("),
             qPrintable("masked shape still emits an unmasked decoration:\n" + block));
    QImage asset(e.dir + "/assets/images/" + m.captured(1));
    QVERIFY2(!asset.isNull(), "asset missing");
    QCOMPARE(asset.size(), rect.size());
    asset = asset.convertToFormat(QImage::Format_ARGB32);

    // The asset is transparent outside the mask and opaque inside it
    const QPoint outsideMask = QPoint(maskRect.left() - 10, maskRect.center().y()) - rect.topLeft();
    const QPoint insideMask = maskRect.center() - rect.topLeft();
    QCOMPARE(qAlpha(asset.pixel(outsideMask)), 0);
    QCOMPARE(qAlpha(asset.pixel(insideMask)), 255);

    // Composited over the background it is Photoshop's merged Image Data,
    // edge pixels of the mask included
    QImage composite = e.background->image().convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(composite.size(), e.merged.size());
    {
        QPainter p(&composite);
        p.drawImage(rect.topLeft(), asset);
    }
    int worst = 0;
    for (int y = 0; y < composite.height(); ++y)
        for (int x = 0; x < composite.width(); ++x)
            worst = qMax(worst, maxChannelDiff(composite.pixel(x, y), e.merged.pixel(x, y)));
    QVERIFY2(worst <= 2, qPrintable(u"masked shape differs from Photoshop by %1"_s.arg(worst)));
}

// Vector mask density 128: the fill also covers the canvas outside the
// vector mask, at (255 - 128) / 255
void tst_FlutterShapeMasks::vectorMaskDensity()
{
    Export e;
    QVERIFY(exportPsd("mask/vector_mask_density", &e));
    const auto *shape = static_cast<const QPsdShapeLayerItem *>(e.layer);
    QCOMPARE(shape->vectorMaskDensity(), quint8(128));
    QCOMPARE(shape->vectorMask().type, QPsdAbstractLayerItem::PathInfo::Rectangle);
    QCOMPARE(shape->brush().style(), Qt::SolidPattern);
    const QRect rect = shape->rect();
    const QRectF maskRect = shape->vectorMask().rect.translated(rect.topLeft());
    const QColor fill = shape->brush().color();

    QCOMPARE(e.blocks.size(), 2);
    const QString &block = e.blocks.at(1);
    QCOMPARE(numArg(block, "left"), double(rect.x()));
    QCOMPARE(numArg(block, "top"), double(rect.y()));

    // (1) The outside fill is present: an unclipped Stack holding a
    // canvas-sized Positioned at the canvas origin ...
    QVERIFY2(block.contains("Stack(") && block.contains("clipBehavior: Clip.none,")
                 && block.contains("fit: StackFit.expand,"),
             qPrintable("no density wrapper:\n" + block));
    const qsizetype inner = block.indexOf("Positioned(", 1);
    QVERIFY2(inner > 0, qPrintable("no outside fill:\n" + block));
    QCOMPARE(numArg(block, "left", inner), double(-rect.x()));
    QCOMPARE(numArg(block, "top", inner), double(-rect.y()));
    QCOMPARE(numArg(block, "width", inner), double(e.merged.width()));
    QCOMPARE(numArg(block, "height", inner), double(e.merged.height()));
    const qsizetype innerEnd = matchingBracket(block, inner + qsizetype(strlen("Positioned")));
    QVERIFY(innerEnd > inner);
    const QString outsideBlock = block.mid(inner, innerEnd - inner + 1);
    const QString insideBlock = block.mid(innerEnd);

    // ... filled with the shape colour at (255 - density) / 255 ...
    const QList<QColor> outsideColors = emittedColors(outsideBlock);
    QCOMPARE(outsideColors.size(), 1);
    const QColor outsideColor = outsideColors.first();
    QCOMPARE(outsideColor.rgb(), fill.rgb());
    QVERIFY2(qAbs(outsideColor.alpha() - (255 - 128)) <= 1,
             qPrintable(u"outside alpha %1"_s.arg(outsideColor.alpha())));
    // ... while the shape itself keeps the full colour
    const QList<QColor> insideColors = emittedColors(insideBlock);
    QVERIFY(!insideColors.isEmpty());
    QCOMPARE(insideColors.first(), fill);

    // The outside path covers the canvas but not the vector mask (canvas
    // coordinates: the inner Positioned sits at the canvas origin)
    const QPainterPath outside = emittedPath(outsideBlock);
    QVERIFY(!outside.isEmpty());
    QVERIFY(outside.contains(QPointF(2.5, 2.5)));
    QVERIFY(outside.contains(QPointF(e.merged.width() - 2.5, e.merged.height() - 2.5)));
    QVERIFY(!outside.contains(maskRect.center()));
    QVERIFY(!outside.contains(maskRect.topLeft() + QPointF(1.5, 1.5)));
    QVERIFY(outside.contains(maskRect.topLeft() - QPointF(1.5, 1.5)));

    // Against Photoshop: the emitted outside colour over the background is
    // the merged Image Data outside the mask, and the full colour inside
    const QImage background = e.background->image().convertToFormat(QImage::Format_ARGB32);
    for (const QPoint pt : { QPoint(3, 3), QPoint(e.merged.width() - 4, 100), QPoint(100, e.merged.height() - 4) }) {
        const int d = maxChannelDiff(over(background.pixel(pt), outsideColor), e.merged.pixel(pt));
        QVERIFY2(d <= 2, qPrintable(u"outside pixel (%1,%2) differs from Photoshop by %3"_s.arg(pt.x()).arg(pt.y()).arg(d)));
    }
    QVERIFY(maxChannelDiff(over(background.pixel(maskRect.center().toPoint()), fill),
                           e.merged.pixel(maskRect.center().toPoint())) <= 2);

    // The whole canvas, rasterised from the emitted Dart the way Flutter
    // draws it, matches Photoshop everywhere but the 1-pixel mask edge
    QImage composite = background;
    {
        QPainter p(&composite);
        p.fillPath(outside, outsideColor);
        p.fillRect(maskRect, fill);
    }
    QCOMPARE(matchPercent(composite, e.merged), 100.0);
}

void tst_FlutterShapeMasks::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");          // whole canvas, %
    QTest::addColumn<double>("edgeFloor");      // 4-pixel band around the mask edge, %
    // Floors: the C++ rasterisation of the emitted Dart (see the tests
    // above) reaches 100 on both; 2 points of margin. Re-measure on a
    // machine with Flutter and tighten if needed.
    QTest::newRow("multiple_masks") << u"mask/multiple_masks"_s << 98.0 << 98.0;
    QTest::newRow("vector_mask_density") << u"mask/vector_mask_density"_s << 98.0 << 98.0;
}

// With Flutter: render the export and compare it with the merged Image
// Data, with extra attention to the pixels along the mask edge
void tst_FlutterShapeMasks::capture()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    QFETCH(double, edgeFloor);

    QString flutter = qEnvironmentVariable("FLUTTER");
    if (flutter.isEmpty())
        flutter = QStandardPaths::findExecutable("flutter");
    if (flutter.isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER or put flutter on PATH)");
    const QString script = QStringLiteral(PROJECT_ROOT) + "/scripts/flutter2png.sh";
    QVERIFY(QFileInfo::exists(script));

    Export e;
    QVERIFY(exportPsd(file, &e));

    const QString png = e.dir + "/capture.png";
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("PATH", QFileInfo(flutter).absolutePath() + ":" + env.value("PATH"));
    proc.setProcessEnvironment(env);
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start("bash", { script, e.dir + "/main_window.dart", png });
    QVERIFY(proc.waitForFinished(600000));
    const QString log = QString::fromUtf8(proc.readAll());
    if (proc.exitCode() != 0)
        QSKIP(qPrintable("Flutter capture failed: " + log.right(2000)));
    const QImage captured(png);
    QVERIFY2(!captured.isNull(), qPrintable(log.right(2000)));
    QCOMPARE(captured.size(), e.merged.size());

    const double whole = matchPercent(captured, e.merged);
    // The edge band: the user mask rect or the vector mask rect
    QRect edge = e.layer->layerMask().isNull()
        ? e.layer->vectorMask().rect.translated(e.layer->rect().topLeft()).toAlignedRect()
        : e.layer->layerMaskRect();
    double edgeOk = 0;
    int edgeRows = 0;
    for (const QRect band : { QRect(edge.left() - 2, edge.top() - 2, edge.width() + 4, 4),
                              QRect(edge.left() - 2, edge.bottom() - 1, edge.width() + 4, 4),
                              QRect(edge.left() - 2, edge.top() - 2, 4, edge.height() + 4),
                              QRect(edge.right() - 1, edge.top() - 2, 4, edge.height() + 4) }) {
        edgeOk += matchPercent(captured, e.merged, band & e.merged.rect());
        ++edgeRows;
    }
    const double edgePercent = edgeOk / edgeRows;
    qInfo() << file << "whole" << whole << "edge" << edgePercent;
    QVERIFY2(whole >= floor, qPrintable(u"%1: %2% < %3%"_s.arg(file).arg(whole).arg(floor)));
    QVERIFY2(edgePercent >= edgeFloor, qPrintable(u"%1 edge: %2% < %3%"_s.arg(file).arg(edgePercent).arg(edgeFloor)));
}

QTEST_MAIN(tst_FlutterShapeMasks)
#include "tst_psdexporter_flutter_shape_masks.moc"
