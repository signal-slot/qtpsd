// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "fluttercapture.h"

#include <QtCore/QCborMap>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainterPath>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Drop shadows of Flutter shape layers.
//
// A path shape carries its shadow in a ShapeDecoration, whose parameter is
// 'shadows' (BoxDecoration's is 'boxShadow'). A pattern fill is drawn below the
// shape element, so the shadow has to be an element of its own below the
// pattern.
//
// No psd-zoo file has a drop shadow on a shape or a pattern fill, so there is
// no Photoshop rendering of the combination: a hard red shadow to the right is
// added in memory to psd-zoo shape layers, and the captures are compared with
// the same export without it.
class tst_FlutterShapeShadow : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void decorations_data();
    void decorations();
    void capture_data();
    void capture();

private:
    struct Case {
        QString file;
        QString layer;
        bool pattern = false;
        bool pathOutline = false;  // the layer has (or is given) a free path
        bool interactive = false;
        bool ellipseAsPath = false;
    };
    struct Export {
        QString dart;
        QPainterPath outline;  // canvas coordinates
        QSize canvas;
    };
    static void addRows(bool interactive);
    Export exportCase(const QString &name, bool shadow);

    QHash<QString, Case> m_cases;
    QHash<QString, Export> m_exports;
    QTemporaryDir m_out;
    FlutterCapture::Batch m_batch;
};

namespace {

constexpr int ShadowDistance = 20;

QModelIndex findShape(const QPsdExporterTreeItemModel &model, const QString &name, const QModelIndex &parent = {})
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Shape && item->name() == name)
            return index;
        const QModelIndex found = findShape(model, name, index);
        if (found.isValid())
            return found;
    }
    return {};
}

QString readText(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll()) : QString();
}

// The argument lists of every call of constructor in code
QStringList calls(const QString &code, const QString &constructor)
{
    QStringList result;
    const QString opening = constructor + u'(';
    for (qsizetype from = code.indexOf(opening); from >= 0; from = code.indexOf(opening, from + 1)) {
        qsizetype i = from + opening.size();
        for (int depth = 1; i < code.size() && depth > 0; ++i) {
            if (code.at(i) == u'(')
                ++depth;
            else if (code.at(i) == u')')
                --depth;
        }
        result.append(code.mid(from, i - from));
    }
    return result;
}

QStringList assets(const QString &dart)
{
    return QDir(QFileInfo(dart).absolutePath() + "/assets/images"_L1).entryList(QDir::Files, QDir::Name);
}

} // namespace

void tst_FlutterShapeShadow::initTestCase()
{
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR "/shape/ellipse_wide.psd")))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());

    const auto add = [this](const char *name, const Case &c) { m_cases.insert(QString::fromLatin1(name), c); };
    add("path", { "shape/ellipse_wide.psd"_L1, "Wide Ellipse"_L1, false, true });
    add("two_paths", { "shape/multiple_on_layer.psd"_L1, "Two Rects"_L1, false, true });
    add("path_interactive", { "shape/ellipse_wide.psd"_L1, "Wide Ellipse"_L1, false, true, true });
    add("rectangle", { "shape/rect_small.psd"_L1, "Small Rect"_L1 });
    add("pattern_layer", { "fill/pattern.psd"_L1, "Pattern Fill"_L1, true });
    add("pattern_rounded", { "shape/pattern_fill_angle.psd"_L1, "Ellipse 1"_L1, true });
    add("pattern_rounded_interactive", { "shape/pattern_fill_angle.psd"_L1, "Ellipse 1"_L1, true, false, true });
    add("pattern_path", { "shape/pattern_fill_angle.psd"_L1, "Ellipse 1"_L1, true, true, false, true });
    add("pattern_path_interactive", { "shape/pattern_fill_angle.psd"_L1, "Ellipse 1"_L1, true, true, true, true });
}

// Exports the case into a directory of its own, with or without the shadow
tst_FlutterShapeShadow::Export tst_FlutterShapeShadow::exportCase(const QString &name, bool shadow)
{
    const QString key = shadow ? name : name + "_plain"_L1;
    if (m_exports.contains(key))
        return m_exports.value(key);

    const Case c = m_cases.value(name);
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR "/") + c.file);
    const QModelIndex index = findShape(model, c.layer);
    if (!index.isValid())
        return {};
    auto *shape = dynamic_cast<QPsdShapeLayerItem *>(const_cast<QPsdAbstractLayerItem *>(model.layerItem(index)));

    if (c.ellipseAsPath) {
        auto info = shape->pathInfo();
        info.path = QPainterPath();
        info.path.addEllipse(info.rect);
        info.type = QPsdAbstractLayerItem::PathInfo::Path;
        shape->setPathInfo(info);
    }
    if (shadow) {
        // Light from the left (180 degrees): the shadow falls to the right
        shape->setDropShadow({ { "color"_L1, "#ff0000"_L1 }, { "opacity"_L1, 1.0 }, { "angle"_L1, 180.0 },
                               { "distance"_L1, ShadowDistance }, { "spread"_L1, 0.0 }, { "size"_L1, 0.0 } });
    }
    if (c.interactive) {
        auto hint = model.layerHint(index);
        hint.id = u"go"_s;
        hint.interactive = true;
        model.setLayerHint(index, hint);
    }

    Export result;
    result.canvas = model.size();
    const auto path = shape->pathInfo();
    const QRect rect = shape->rect();
    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::None: result.outline.addRect(QRectF(QPointF(0, 0), QSizeF(rect.size()))); break;
    case QPsdAbstractLayerItem::PathInfo::Rectangle: result.outline.addRect(path.rect); break;
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle: result.outline.addRoundedRect(path.rect, path.radius, path.radius); break;
    case QPsdAbstractLayerItem::PathInfo::Path: result.outline = path.path; break;
    }
    result.outline.translate(rect.topLeft());

    const QString dir = m_out.filePath(key);
    QDir().mkpath(dir);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, dir, config))
        result.dart = dir + "/main_window.dart"_L1;
    m_exports.insert(key, result);
    return result;
}

void tst_FlutterShapeShadow::addRows(bool interactive)
{
    QTest::addColumn<QString>("name");
    for (const char *name : { "path", "two_paths", "path_interactive", "rectangle", "pattern_layer",
                              "pattern_rounded", "pattern_rounded_interactive", "pattern_path",
                              "pattern_path_interactive" }) {
        if (interactive || !QLatin1StringView(name).endsWith("interactive"_L1))
            QTest::newRow(name) << QString::fromLatin1(name);
    }
}

void tst_FlutterShapeShadow::decorations_data()
{
    addRows(true);
}

void tst_FlutterShapeShadow::decorations()
{
    QFETCH(QString, name);
    const Case c = m_cases.value(name);
    const QString dart = exportCase(name, true).dart;
    QVERIFY(!dart.isEmpty());
    const QString code = readText(dart);
    QCOMPARE(code.count("BoxShadow("_L1), 1);

    // Each decoration names the shadow list its own way
    int shapeShadows = 0;
    for (const QString &decoration : calls(code, u"ShapeDecoration"_s)) {
        QVERIFY2(!decoration.contains("boxShadow:"_L1), qPrintable(code));
        shapeShadows += decoration.contains("shadows: ["_L1);
    }
    int boxShadows = 0;
    for (const QString &decoration : calls(code, u"BoxDecoration"_s)) {
        QVERIFY2(!decoration.contains("shadows:"_L1), qPrintable(code));
        boxShadows += decoration.contains("boxShadow: ["_L1);
    }
    // An interactive path shape without a pattern has its shadow in the box
    // around the Material
    const bool shapeDecoration = c.pathOutline && (c.pattern || !c.interactive);
    QCOMPARE(shapeShadows, shapeDecoration ? 1 : 0);
    QCOMPARE(boxShadows, shapeDecoration ? 0 : 1);

    // The shadow is below the pattern
    QCOMPARE(code.count("QtPsdPattern("_L1), c.pattern ? 1 : 0);
    if (c.pattern)
        QVERIFY2(code.indexOf("BoxShadow("_L1) < code.indexOf("QtPsdPattern("_L1), qPrintable(code));

    // The shadow adds no image
    const QString plain = exportCase(name, false).dart;
    QVERIFY(!plain.isEmpty());
    QCOMPARE(assets(dart), assets(plain));
}

// Not the interactive rows: their MainWindow requires a tap handler, which
// flutter2png.sh does not pass
void tst_FlutterShapeShadow::capture_data()
{
    addRows(false);
}

// The app compiles, the shadow shows beside the shape and leaves the inside of
// the shape as it is without the shadow
void tst_FlutterShapeShadow::capture()
{
    QFETCH(QString, name);
    if (FlutterCapture::flutterExecutable().isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)");
    if (!m_batch.isPrepared()) {
        for (const QString &k : m_cases.keys()) {
            if (m_cases.value(k).interactive)
                continue;
            m_batch.add(k, [this, k] { return exportCase(k, true).dart; });
            m_batch.add(k + "_plain"_L1, [this, k] { return exportCase(k, false).dart; });
        }
        m_batch.prepare(QStringLiteral(PROJECT_ROOT));
    }
    const FlutterCapture::Result with = m_batch.result(name);
    QVERIFY2(with.ok, qPrintable(with.log.right(3000)));
    const FlutterCapture::Result without = m_batch.result(name + "_plain"_L1);
    QVERIFY2(without.ok, qPrintable(without.log.right(3000)));
    const QImage shadowed = QImage(with.png).convertToFormat(QImage::Format_RGB32);
    const QImage plain = QImage(without.png).convertToFormat(QImage::Format_RGB32);
    const Export e = exportCase(name, true);
    QCOMPARE(shadowed.size(), e.canvas);
    QCOMPARE(plain.size(), e.canvas);

    int inside = 0;
    int darkened = 0;
    int shadowPixels = 0;
    for (int y = 0; y < plain.height(); ++y) {
        for (int x = 0; x < plain.width(); ++x) {
            // Two pixels clear of the anti-aliased edge
            if (e.outline.contains(QRectF(x - 2, y - 2, 5, 5))) {
                ++inside;
                darkened += shadowed.pixel(x, y) != plain.pixel(x, y);
            } else if (!e.outline.intersects(QRectF(x - 2, y - 2, 5, 5))) {
                shadowPixels += shadowed.pixel(x, y) == qRgb(255, 0, 0) && plain.pixel(x, y) != qRgb(255, 0, 0);
            }
        }
    }
    QVERIFY(inside > 0);
    QCOMPARE(darkened, 0);
    // A layer as large as the canvas has no room beside it
    if (e.outline.boundingRect().right() + ShadowDistance < e.canvas.width())
        QVERIFY(shadowPixels > 0);
}

QTEST_MAIN(tst_FlutterShapeShadow)
#include "tst_psdexporter_flutter_shape_shadow.moc"
