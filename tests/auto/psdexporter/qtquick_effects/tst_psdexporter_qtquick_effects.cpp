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

// Layer effects in the QtQuick export under the no-rasterization policy
// (owner, 2026-12-23). Effects Qt Quick draws natively stay native: the
// color overlay of a raster layer is a MultiEffect colorization of its own,
// unchanged PNG, and a layer with a solid stroke applies its effects once
// (shadow on the wrapper, colorization on the image). Effects it cannot
// draw (gradient and pattern stroke effects, a pattern overlay on a vector
// shape) are left out and reported; the shape stays a native shape and no
// image is generated for it.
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
    void checkShapeKept(const QString &name, const QPsdAbstractLayerItem *layer,
                        const QString &attribute);
    static QString readQml(const QString &dir);
    static double similarity(const QImage &a, const QImage &b);

    QString m_zoo;
    QList<QPsdExporterPlugin::UnsupportedAttribute> m_reported;
    QString reportedText() const
    {
        QStringList lines;
        for (const auto &u : m_reported)
            lines.append(u.layerName + u": "_s + u.attribute);
        return lines.isEmpty() ? u"nothing reported"_s : lines.join(u"; "_s);
    }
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
    m_reported = exporter->unsupportedAttributes();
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

void tst_QtQuickEffects::colorOverlay()
{
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + "/color_overlay.psd");
    const auto *layer = findLayer(model, [](const QPsdAbstractLayerItem *item) {
        return item->type() == QPsdAbstractLayerItem::Image && !item->effects().isEmpty();
    });
    QVERIFY(layer);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd("color_overlay", out);
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());
    // The overlay replaces the colour of the layer image with a shader
    // (MultiEffect colorization would tint by luminance)
    QVERIFY(!qml.contains("colorization"));
    QCOMPARE(qml.count("fragmentShader: \"coloroverlay.frag.qsb\""), 1);
    QVERIFY2(qml.contains("property color overlayColor: \"#ff0080\""), qPrintable(qml));
    QVERIFY(qml.contains("images/color_overlay_layer.png"));
    QVERIFY2(m_reported.isEmpty(), qPrintable(reportedText()));

    // The PNG is the layer's own pixels, not painted with the overlay color
    const QImage png(dir + "/images/color_overlay_layer.png");
    QVERIFY(!png.isNull());
    QCOMPARE(png.size(), layer->image().size());
    const QPoint center(png.width() / 2, png.height() / 2);
    QCOMPARE(png.pixelColor(center).rgb(), layer->image().pixelColor(center).rgb());
    QVERIFY(png.pixelColor(center).rgb() != QColor(0xff, 0x00, 0x80).rgb());
    // No render comparison: the software backend cannot run the shader (the
    // score is measured by measure_exporter_similarity.sh and the structure
    // by tst_psdexporter_qtquick_color_overlay).
}

void tst_QtQuickEffects::multipleEffects()
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd("multiple_effects", out);
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());
    // Drop shadow, color overlay and solid stroke are all native
    QVERIFY2(m_reported.isEmpty(), qPrintable(reportedText()));
    // The stroke wrapper carries the shadow exactly once, the image inside
    // it the colour overlay shader exactly once.
    QCOMPARE(qml.count("shadowEnabled: true"), 1);
    QCOMPARE(qml.count("fragmentShader: \"coloroverlay.frag.qsb\""), 1);
    const qsizetype wrapper = qml.indexOf("Rectangle {"_L1);
    const qsizetype image = qml.indexOf("source: \"images/multi_effect.png\""_L1);
    QVERIFY(wrapper >= 0 && image > wrapper);
    // layer.effect is written after the children: the colorization inside
    // the Image block, the shadow after it, in the wrapper's block
    const qsizetype colorization = qml.indexOf("fragmentShader: \"coloroverlay.frag.qsb\""_L1);
    QVERIFY2(colorization > image && qml.indexOf("shadowEnabled: true"_L1) > colorization,
             qPrintable(qml));
    QVERIFY2(qml.indexOf("}"_L1, image) > colorization, qPrintable(qml));
    QVERIFY(qml.contains("border.width: 2"));
    QVERIFY(qml.contains("border.color: \"#ffffff00\""));
}

// The shape layer `layer` of psd-zoo file `name` is exported as a native
// shape with its fill: `attribute` is reported for it, no image is generated
// for it, and the inside of the shape shows Photoshop's fill there.
void tst_QtQuickEffects::checkShapeKept(const QString &name, const QPsdAbstractLayerItem *layer,
                                        const QString &attribute)
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(name, out);
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());

    using Unsupported = QPsdExporterPlugin::UnsupportedAttribute;
    QVERIFY2(m_reported.contains(Unsupported{layer->name(), attribute}),
             qPrintable(reportedText()));
    QFile report(QDir(dir).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    QVERIFY(report.open(QIODevice::ReadOnly));
    QVERIFY(QString::fromUtf8(report.readAll()).contains(layer->name() + u'\t' + attribute + u'\n'));

    // Only the other (raster) layers have images; none is the shape's
    const QStringList pngs = QDir(dir + "/images").entryList({ u"*.png"_s }, QDir::Files);
    int rasterLayers = 0;
    {
        QPsdGuiLayerTreeItemModel model;
        model.load(m_zoo + "/" + name + ".psd");
        findLayer(model, [&](const QPsdAbstractLayerItem *item) {
            if (item->type() == QPsdAbstractLayerItem::Image && !item->image().isNull())
                ++rasterLayers;
            return false;
        });
    }
    QVERIFY2(pngs.size() <= rasterLayers, qPrintable(pngs.join(u", "_s)));
    QVERIFY2(qml.contains("Shape {"_L1) || qml.contains("Rectangle {"_L1), qPrintable(qml));

    // Inside the shape, clear of its edges, the export shows the fill
    stripEffectsForSoftware(dir);
    if (QTest::currentTestFailed())
        return;
    const QImage decoded = imageData(name);
    QVERIFY(!decoded.isNull());
    QString skipReason;
    const QImage rendered = render(dir, decoded.size(), &skipReason);
    if (rendered.isNull())
        QSKIP(qPrintable(skipReason));
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP"))
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/" + name + ".png");
    const QColor fill = static_cast<const QPsdShapeLayerItem *>(layer)->brush().color();
    const QColor center = rendered.pixelColor(layer->rect().center());
    QVERIFY2(isNear(center, fill, 8), qPrintable(center.name() + u" vs "_s + fill.name()));
}

// Photoshop stroke effects (FrFX) on shape layers: Qt Quick has no item for
// gradient and pattern strokes. The stroke is left out and reported; the
// shape and its fill stay native.
void tst_QtQuickEffects::shapeFrfxStroke_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<QString>("attribute");
    QTest::newRow("stroke_gradient_stripes") << u"stroke_gradient_stripes"_s << u"gradient stroke effect"_s;
    QTest::newRow("stroke_gradient_smooth") << u"stroke_gradient_smooth"_s << u"gradient stroke effect"_s;
    QTest::newRow("stroke_pattern_angle") << u"stroke_pattern_angle"_s << u"pattern stroke effect"_s;
}

void tst_QtQuickEffects::shapeFrfxStroke()
{
    QFETCH(QString, name);
    QFETCH(QString, attribute);

    // Facts decoded from the Photoshop file: a shape layer whose only
    // stroke is a layer-effect stroke (no vector stroke)
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + "/" + name + ".psd");
    const auto *layer = findLayer(model, [](const QPsdAbstractLayerItem *item) {
        return item->type() == QPsdAbstractLayerItem::Shape && firstStroke(item);
    });
    QVERIFY(layer);
    QVERIFY(firstStroke(layer)->fillType() != QPsdBorder::Solid);
    QCOMPARE(static_cast<const QPsdShapeLayerItem *>(layer)->pen().style(), Qt::NoPen);

    checkShapeKept(name, layer, attribute);
}

// A pattern overlay on a vector shape: Qt Quick has no tiled image fill for
// a path. The overlay is left out and reported; the shape keeps its plain
// fill.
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

    checkShapeKept(name, layer, u"pattern overlay effect"_s);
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
