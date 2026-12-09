// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QRegion>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtGui/QPainter>
#include <QtQuick/QQuickWindow>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::Literals::StringLiterals;

// Color overlay and combined effects on raster layers: the overlay is baked
// into the layer PNG, so the QML must not colorize it a second time, and a
// layer with a stroke must not apply its effects to both the wrapper and
// the image inside.
class tst_QtQuickEffects : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void colorOverlay();
    void multipleEffects();
    void shapeFrfxStroke_data();
    void shapeFrfxStroke();
    void shapePatternOverlay();
    void insideStroke();

private:
    using LayerPredicate = std::function<bool(const QPsdAbstractLayerItem *)>;
    static const QPsdAbstractLayerItem *findLayer(const QPsdGuiLayerTreeItemModel &model,
                                                  const LayerPredicate &accept,
                                                  const QModelIndex &parent = {});
    static void stripEffectsForSoftware(const QString &dir);
    static QImage render(const QString &dir, const QSize &size, QString *skipReason);
    static QImage overWhite(const QImage &image);
    QImage imageData(const QString &name) const;
    void compareWithImageData(const QString &name, double minimum, QImage *rendered, QImage *truth);
    QString exportPsd(const QString &name, QTemporaryDir &out);
    static QString readQml(const QString &dir);
    static double similarity(const QImage &a, const QImage &b);
    void compareRender(const QString &dir, const QString &name, double minimum);

    QString m_zoo;
};

void tst_QtQuickEffects::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/effect");
    if (!QFileInfo::exists(m_zoo + "/color_overlay.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

QString tst_QtQuickEffects::exportPsd(const QString &name, QTemporaryDir &out)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + name + ".psd");

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    const QString to = out.filePath(name);
    QDir().mkpath(to);
    exporter->exportTo(&model, to, config);
    return to;
}

QString tst_QtQuickEffects::readQml(const QString &dir)
{
    QFile file(dir + "/MainWindow.ui.qml");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll());
}

double tst_QtQuickEffects::similarity(const QImage &a, const QImage &b)
{
    const QImage x = a.convertToFormat(QImage::Format_ARGB32);
    const QImage y = b.convertToFormat(QImage::Format_ARGB32);
    if (x.size() != y.size())
        return 0;
    double diff = 0;
    for (int j = 0; j < x.height(); ++j) {
        const QRgb *p = reinterpret_cast<const QRgb *>(x.constScanLine(j));
        const QRgb *q = reinterpret_cast<const QRgb *>(y.constScanLine(j));
        for (int i = 0; i < x.width(); ++i) {
            diff += qAbs(qRed(p[i]) - qRed(q[i])) + qAbs(qGreen(p[i]) - qGreen(q[i]))
                  + qAbs(qBlue(p[i]) - qBlue(q[i]));
        }
    }
    return 1.0 - diff / (3.0 * 255.0 * x.width() * x.height());
}

// The software scene graph backend (the only one on a headless machine)
// cannot run MultiEffect; it drops the layer it is attached to. Render
// without the effects there: the fill and the stroke are still checked,
// and the shadow is covered by the QML assertions.
void tst_QtQuickEffects::stripEffectsForSoftware(const QString &dir)
{
    if (QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1) {
        QFile file(dir + "/MainWindow.ui.qml");
        QVERIFY(file.open(QIODevice::ReadWrite));
        QString qml = QString::fromUtf8(file.readAll());
        qml.remove(QRegularExpression("layer\\.effect: MultiEffect \\{[^}]*\\}"));
        qml.remove(QRegularExpression("layer\\.enabled: true"));
        file.resize(0);
        file.seek(0);
        file.write(qml.toUtf8());
    }
}

// Render the exported QML offscreen over white at `size`. Null (with
// `skipReason` set) when this environment cannot load or grab QML.
QImage tst_QtQuickEffects::render(const QString &dir, const QSize &size, QString *skipReason)
{
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready) {
        *skipReason = u"QML cannot be loaded in this environment"_s;
        return {};
    }
    view.setColor(Qt::white);
    view.resize(size);
    view.show();
    if (!QTest::qWaitForWindowExposed(&view)) {
        *skipReason = u"The QML window is not exposed in this environment"_s;
        return {};
    }
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull()) {
        *skipReason = u"Cannot grab the QML window in this environment"_s;
        return {};
    }
    QImage rendered(size, QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    QPainter p(&rendered);
    p.drawImage(0, 0, grabbed);
    return rendered;
}

QImage tst_QtQuickEffects::overWhite(const QImage &image)
{
    QImage flat(image.size(), QImage::Format_ARGB32);
    flat.fill(Qt::white);
    QPainter p(&flat);
    p.drawImage(0, 0, image);
    return flat;
}

// Photoshop's merged composite (the Image Data) of a psd-zoo file
QImage tst_QtQuickEffects::imageData(const QString &name) const
{
    QPsdParser parser;
    parser.load(m_zoo + "/" + name + ".psd");
    return QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                      parser.colorModeData(), parser.iccProfile());
}

// Render the exported QML offscreen and compare it with the Photoshop
// merged image (the PNG next to each psd-zoo file).
void tst_QtQuickEffects::compareRender(const QString &dir, const QString &name, double minimum)
{
    stripEffectsForSoftware(dir);
    if (QTest::currentTestFailed())
        return;
    const QImage truth(m_zoo + "/" + name + ".png");
    QVERIFY(!truth.isNull());
    QString skipReason;
    const QImage rendered = render(dir, truth.size(), &skipReason);
    if (rendered.isNull())
        QSKIP(qPrintable(skipReason));
    const QImage flat = overWhite(truth);
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP"))
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/" + name + ".png");
    const double s = similarity(rendered, flat);
    qInfo() << name << "similarity" << s;
    QVERIFY2(s > minimum, qPrintable(QString::number(s)));
}

// Export `name`, render it and compare it with Photoshop's Image Data,
// decoded from the same file. `rendered` and `truth` receive both images
// over white.
void tst_QtQuickEffects::compareWithImageData(const QString &name, double minimum,
                                              QImage *rendered, QImage *truth)
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(name, out);
    QVERIFY(!readQml(dir).isEmpty());
    stripEffectsForSoftware(dir);
    if (QTest::currentTestFailed())
        return;
    const QImage decoded = imageData(name);
    QVERIFY(!decoded.isNull());
    *truth = overWhite(decoded);
    QString skipReason;
    *rendered = render(dir, decoded.size(), &skipReason);
    if (rendered->isNull())
        QSKIP(qPrintable(skipReason));
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP"))
        rendered->save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/" + name + ".png");
    const double s = similarity(*rendered, *truth);
    qInfo() << name << "similarity" << s;
    QVERIFY2(s >= minimum, qPrintable(QString::number(s)));
}

// The first layer of the model `accept` returns true for
const QPsdAbstractLayerItem *tst_QtQuickEffects::findLayer(const QPsdGuiLayerTreeItemModel &model,
                                                          const LayerPredicate &accept,
                                                          const QModelIndex &parent)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const QPsdAbstractLayerItem *item = model.layerItem(index);
        if (item && accept(item))
            return item;
        if (const auto *found = findLayer(model, accept, index))
            return found;
    }
    return nullptr;
}

// The first enabled stroke effect of a layer
static const QPsdBorder *firstStroke(const QPsdAbstractLayerItem *item)
{
    for (const QPsdBorder *border : item->borders()) {
        if (border && border->isEnable() && border->size() > 0)
            return border;
    }
    return nullptr;
}

static bool isNear(const QColor &a, const QColor &b, int tolerance)
{
    return qAbs(a.red() - b.red()) <= tolerance && qAbs(a.green() - b.green()) <= tolerance
        && qAbs(a.blue() - b.blue()) <= tolerance;
}

// The stroke band of a layer with rect `rect`: inside the rect for an
// inner stroke, around it for an outer one, both halves for a center one
static QRegion strokeBand(const QRect &rect, const QPsdBorder &border)
{
    const int size = border.size();
    switch (border.position()) {
    case QPsdBorder::Inner:
        return QRegion(rect).subtracted(rect.adjusted(size, size, -size, -size));
    case QPsdBorder::Outer:
        return QRegion(rect.adjusted(-size, -size, size, size)).subtracted(rect);
    case QPsdBorder::Center:
        break;
    }
    const int half = size / 2;
    return QRegion(rect.adjusted(-half, -half, half, half))
            .subtracted(rect.adjusted(half, half, -half, -half));
}

// Similarity of two images over a region only, same metric as similarity()
static double regionSimilarity(const QImage &a, const QImage &b, const QRegion &region)
{
    double diff = 0;
    qint64 count = 0;
    for (const QRect &r : region) {
        const QRect clipped = r.intersected(a.rect()).intersected(b.rect());
        for (int y = clipped.top(); y <= clipped.bottom(); ++y) {
            for (int x = clipped.left(); x <= clipped.right(); ++x) {
                const QRgb p = a.pixel(x, y);
                const QRgb q = b.pixel(x, y);
                diff += qAbs(qRed(p) - qRed(q)) + qAbs(qGreen(p) - qGreen(q)) + qAbs(qBlue(p) - qBlue(q));
                ++count;
            }
        }
    }
    return count ? 1.0 - diff / (3.0 * 255.0 * count) : 0.0;
}

// Number of pixels of a region near `color`
static int countNear(const QImage &image, const QRegion &region, const QColor &color, int tolerance)
{
    int count = 0;
    for (const QRect &r : region) {
        const QRect clipped = r.intersected(image.rect());
        for (int y = clipped.top(); y <= clipped.bottom(); ++y) {
            for (int x = clipped.left(); x <= clipped.right(); ++x) {
                if (isNear(image.pixelColor(x, y), color, tolerance))
                    ++count;
            }
        }
    }
    return count;
}

void tst_QtQuickEffects::colorOverlay()
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd("color_overlay", out);
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());
    // The overlay is baked into the PNG; no colorization on top of it.
    QVERIFY(!qml.contains("colorization"));
    QVERIFY(qml.contains("images/color_overlay_layer.png"));

    // The baked pixels are the overlay color.
    const QImage layer(dir + "/images/color_overlay_layer.png");
    QVERIFY(!layer.isNull());
    QCOMPARE(layer.pixelColor(layer.width() / 2, layer.height() / 2).rgb(), QColor(0xff, 0x00, 0x80).rgb());

    compareRender(dir, "color_overlay", 0.99);
}

void tst_QtQuickEffects::multipleEffects()
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd("multiple_effects", out);
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());
    QVERIFY(!qml.contains("colorization"));
    // The stroke wrapper carries the shadow exactly once.
    QCOMPARE(qml.count("shadowEnabled: true"), 1);
    QCOMPARE(qml.count("opacity:"), 0);
    QVERIFY(qml.contains("border.width: 2"));
    QVERIFY(qml.contains("border.color: \"#ffffff00\""));

    compareRender(dir, "multiple_effects", 0.95);
}

// Photoshop stroke effects (FrFX) on shape layers: Qt Quick has no item for
// gradient and pattern strokes, so the exporter composites them into the
// shape. Before, they were dropped and only the fill was exported.
void tst_QtQuickEffects::shapeFrfxStroke_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<bool>("redStripes");
    QTest::newRow("stroke_gradient_stripes") << u"stroke_gradient_stripes"_s << true;
    QTest::newRow("stroke_gradient_smooth") << u"stroke_gradient_smooth"_s << false;
    QTest::newRow("stroke_pattern_angle") << u"stroke_pattern_angle"_s << false;
}

void tst_QtQuickEffects::shapeFrfxStroke()
{
    QFETCH(QString, name);
    QFETCH(bool, redStripes);

    // Facts decoded from the Photoshop file: a shape layer whose only
    // stroke is a layer-effect stroke (no vector stroke)
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + "/" + name + ".psd");
    const auto *layer = findLayer(model, [](const QPsdAbstractLayerItem *item) {
        return item->type() == QPsdAbstractLayerItem::Shape && firstStroke(item);
    });
    QVERIFY(layer);
    const QPsdBorder *border = firstStroke(layer);
    QVERIFY(border->fillType() != QPsdBorder::Solid);
    QCOMPARE(static_cast<const QPsdShapeLayerItem *>(layer)->pen().style(), Qt::NoPen);
    const QRegion band = strokeBand(layer->rect(), *border);

    QImage rendered, truth;
    compareWithImageData(name, 0.90, &rendered, &truth);
    if (QTest::currentTestResolved())
        return;

    // The stroke band looks like Photoshop's
    const double bandScore = regionSimilarity(rendered, truth, band);
    qInfo() << name << "stroke band similarity" << bandScore;
    QVERIFY2(bandScore >= 0.90, qPrintable(QString::number(bandScore)));

    if (redStripes) {
        // The red stripes of the gradient are in Photoshop's stroke band
        // and in the export
        const QColor red(0xff, 0x00, 0x00);
        QVERIFY(countNear(truth, band, red, 40) > 0);
        QVERIFY2(countNear(rendered, band, red, 40) > 0, "no red stripe in the stroke band");
    }
}

// A pattern overlay on a vector shape: exported with the pattern, not as
// the plain #808080 fill.
void tst_QtQuickEffects::shapePatternOverlay()
{
    const QString name = u"pattern_overlay_angle"_s;
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + "/" + name + ".psd");
    const auto *layer = findLayer(model, [](const QPsdAbstractLayerItem *item) {
        return item->type() == QPsdAbstractLayerItem::Shape && item->patternFill();
    });
    QVERIFY(layer);
    QVERIFY(static_cast<const QPsdShapeLayerItem *>(layer)->pathInfo().type
            != QPsdAbstractLayerItem::PathInfo::None);
    // Inside the shape, clear of its edges
    const QRect inner = layer->rect().adjusted(8, 8, -8, -8);

    QImage rendered, truth;
    compareWithImageData(name, 0.90, &rendered, &truth);
    if (QTest::currentTestResolved())
        return;

    // Share of the pixels inside the shape that are the pattern's red,
    // its blue, and the plain #808080 of the shape fill
    struct Shares { double red = 0; double blue = 0; double gray = 0; };
    const auto shares = [&inner](const QImage &image) {
        Shares s;
        int count = 0;
        for (int y = inner.top(); y <= inner.bottom(); ++y) {
            for (int x = inner.left(); x <= inner.right(); ++x) {
                const QColor c = image.pixelColor(x, y);
                if (c.red() > c.green() + 80 && c.red() > c.blue() + 80)
                    s.red += 1;
                else if (c.blue() > c.red() + 80 && c.blue() > c.green() + 80)
                    s.blue += 1;
                else if (isNear(c, QColor(0x80, 0x80, 0x80), 8))
                    s.gray += 1;
                ++count;
            }
        }
        s.red /= count;
        s.blue /= count;
        s.gray /= count;
        return s;
    };
    // Photoshop shows a red and blue pattern there ...
    const Shares expected = shares(truth);
    QVERIFY2(expected.red > 0.2 && expected.blue > 0.2, qPrintable(u"red %1 blue %2"_s.arg(expected.red).arg(expected.blue)));
    // ... and so must the export, not the plain shape fill
    const Shares exported = shares(rendered);
    QVERIFY2(exported.gray < 0.05, qPrintable(QString::number(exported.gray)));
    QVERIFY2(exported.red > 0.2 && exported.blue > 0.2, qPrintable(u"red %1 blue %2"_s.arg(exported.red).arg(exported.blue)));
    // The center pixel is one of Photoshop's pattern colors
    const QColor center = rendered.pixelColor(layer->rect().center());
    QVERIFY2(isNear(center, QColor(0xdc, 0x28, 0x28), 48) || isNear(center, QColor(0x28, 0x28, 0xdc), 48)
             || isNear(center, truth.pixelColor(layer->rect().center()), 24),
             qPrintable(center.name()));
}

// An inside stroke on a raster layer covers the layer pixels: it must be
// drawn over the image, not under it.
void tst_QtQuickEffects::insideStroke()
{
    const QString name = u"stroke_inside"_s;
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + "/" + name + ".psd");
    const auto *layer = findLayer(model, [](const QPsdAbstractLayerItem *item) {
        return firstStroke(item) != nullptr;
    });
    QVERIFY(layer);
    const QPsdBorder *border = firstStroke(layer);
    QCOMPARE(border->position(), QPsdBorder::Inner);
    QCOMPARE(border->fillType(), QPsdBorder::Solid);
    const QRect rect = layer->rect();
    // Middle of the band on the left edge
    const QPoint inBand(rect.left() + border->size() / 2, rect.center().y());

    QImage rendered, truth;
    compareWithImageData(name, 0.95, &rendered, &truth);
    if (QTest::currentTestResolved())
        return;

    const QColor red(0xff, 0x00, 0x00);
    QVERIFY(isNear(truth.pixelColor(inBand), red, 8));
    QVERIFY2(isNear(rendered.pixelColor(inBand), red, 8), qPrintable(rendered.pixelColor(inBand).name()));
}

QTEST_MAIN(tst_QtQuickEffects)
#include "tst_psdexporter_qtquick_effects.moc"
