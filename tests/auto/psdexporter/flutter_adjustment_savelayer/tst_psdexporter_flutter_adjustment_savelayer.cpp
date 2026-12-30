// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdblend.h>
#include <QtPsdCore/QPsdChannelImageData>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QColor>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <array>
#include <functional>

#include "fluttercapture.h"

using namespace Qt::StringLiterals;

// PsdAdjustment, PsdBlend and PsdCameraRaw read the layers below them back
// into an image and paint the result. Inside a group that blends, the result
// belongs to the group: it must be painted between the saveLayer() and the
// restore() of the group's PsdNativeBlend. As repaint boundaries with a layer
// of their own the three widgets ended that canvas, and the group's blend mode
// and opacity were lost.
//
// No psd-zoo file nests them like that, so the documents are put together in
// memory from the layer records of Photoshop-authored files: the bottom layer
// of group/blend_multiply.psd (white), the opaque pixel layer of
// adjustment/invert.psd as a coloured backdrop, and the Multiply group of
// group/blend_multiply.psd with its content replaced by all layers of another
// file (an adjustment, a blended layer or a Camera Raw layer over a
// background). The merged image of that other file is what Photoshop paints
// inside the group; the group is opaque, so its Multiply is
// backdrop * content.
class tst_FlutterAdjustmentSaveLayer : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void paintsOnCanvas_data();
    void paintsOnCanvas();
    void nesting_data();
    void nesting();
    void render_data();
    void render();
    void opacityBelow_data();
    void opacityBelow();

private:
    QString exportParser(const QPsdParser &parser, const QString &outDir);
    void prepareCaptures();

    QString m_zoo;
    QTemporaryDir m_out;
    FlutterCapture::Batch m_batch;
};

using Rgb = std::array<double, 3>;

struct Case {
    const char *widget;
    const char *dart;       // the widget's source file
    const char *file;       // the content of the group
    double photoshop;       // how far the widget may be from Photoshop's pixels
};

static const Case cases[] = {
    { "PsdAdjustment", "psd_adjustment.dart", "adjustment/invert.psd", 2 },
    { "PsdBlend", "psd_blend.dart", "blend_mode/linearburn.psd", 2 },
    { "PsdCameraRaw", "psd_camera_raw.dart", "adjustment/clarity_positive.psd", 4 },
};

static const quint8 halfOpacity = 128;
static const char groupFile[] = "group/blend_multiply.psd";
static const char backdropFile[] = "adjustment/invert.psd"; // its topmost pixel layer

// Off the centre lines, where the layers of the files have their edges
static const QPoint samples[] = {
    { 30, 30 }, { 90, 90 }, { 110, 70 }, { 70, 130 }, { 130, 110 }, { 170, 170 },
};

static Rgb pixel(const QImage &image, const QPoint &p)
{
    const QColor c = image.pixelColor(p);
    const double a = c.alphaF();
    return { 255 + a * (c.red() - 255), 255 + a * (c.green() - 255), 255 + a * (c.blue() - 255) };
}

// The group at the given opacity over the backdrop
static Rgb multiplyGroup(const Rgb &below, const Rgb &content, double opacity)
{
    Rgb r;
    for (int i = 0; i < 3; ++i)
        r[i] = below[i] + opacity * (below[i] * content[i] / 255 - below[i]);
    return r;
}

static double distance(const Rgb &a, const Rgb &b)
{
    double d = 0;
    for (int i = 0; i < 3; ++i)
        d = qMax(d, qAbs(a[i] - b[i]));
    return d;
}

static QString text(const Rgb &c)
{
    return u"(%1, %2, %3)"_s.arg(qRound(c[0])).arg(qRound(c[1])).arg(qRound(c[2]));
}

static QString readFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll()).replace("\r\n"_L1, "\n"_L1);
}

// What build() returns: the widget tree without the helper classes below it
static QString widgetTree(const QString &dart)
{
    const qsizetype begin = dart.indexOf("return "_L1);
    const qsizetype end = dart.indexOf("\n  }\n}"_L1, begin);
    return begin < 0 || end < 0 ? QString() : dart.mid(begin, end - begin);
}

// The widgets around every use of widget, outermost first
static QList<QStringList> ancestors(const QString &tree, const QString &widget)
{
    static const QRegularExpression token(uR"("(?:[^"\\]|\\.)*"|([A-Za-z_.]*)\(|\))"_s);
    QList<QStringList> result;
    QStringList open;
    for (auto it = token.globalMatch(tree); it.hasNext();) {
        const auto m = it.next();
        const QString all = m.captured(0);
        if (all.startsWith(u'"'))
            continue;
        if (all == ")"_L1) {
            if (open.isEmpty())
                return {};
            open.removeLast();
            continue;
        }
        if (m.captured(1) == widget)
            result.append(open);
        open.append(m.captured(1));
    }
    return result;
}

static QPsdSectionDividerSetting::Type divider(const QPsdLayerRecord &record)
{
    const auto info = record.additionalLayerInformation();
    return info.value(info.contains("lsdk") ? "lsdk"_ba : "lsct"_ba).value<QPsdSectionDividerSetting>().type();
}

static bool isFolder(const QPsdLayerRecord &record)
{
    const auto type = divider(record);
    return type == QPsdSectionDividerSetting::OpenFolder || type == QPsdSectionDividerSetting::ClosedFolder;
}

static void setLayers(QPsdParser *parser, const QList<QPsdLayerRecord> &records, const QList<QPsdChannelImageData> &channels)
{
    QPsdLayerAndMaskInformation information = parser->layerAndMaskInformation();
    QPsdLayerInfo layers = information.layerInfo();
    layers.setRecords(records);
    layers.setChannelImageData(channels);
    information.setLayerInfo(layers);
    parser->setLayerAndMaskInformation(information);
}

static QPsdParser load(const QString &file)
{
    QPsdParser parser;
    parser.load(file);
    return parser;
}

static qsizetype topPixelLayer(const QPsdLayerInfo &layers)
{
    const auto records = layers.records();
    for (qsizetype i = records.size() - 1; i >= 0; --i) {
        if (!records.at(i).rect().isEmpty())
            return i;
    }
    return -1;
}

// The document with its topmost pixel layer at the given opacity
static QPsdParser withLayerOpacity(QPsdParser parser, quint8 opacity)
{
    const QPsdLayerInfo layers = parser.layerAndMaskInformation().layerInfo();
    auto records = layers.records();
    const qsizetype i = topPixelLayer(layers);
    if (i >= 0)
        records[i].setOpacity(opacity);
    setLayers(&parser, records, layers.channelImageData());
    return parser;
}

// The document outer with the topmost pixel layer of backdrop below its group
// and the group's content replaced by all layers of inner. Records are stored bottom to top: the layers below the group, its
// end marker, its content, the folder itself.
static QPsdParser nested(QPsdParser outer, const QPsdParser &backdrop, const QPsdParser &inner, quint8 groupOpacity)
{
    const QPsdLayerInfo from = outer.layerAndMaskInformation().layerInfo();
    const QPsdLayerInfo content = inner.layerAndMaskInformation().layerInfo();
    const QPsdLayerInfo colored = backdrop.layerAndMaskInformation().layerInfo();
    const qsizetype pixels = topPixelLayer(colored);
    const auto all = from.records();
    qsizetype marker = -1;
    qsizetype folder = -1;
    for (qsizetype i = 0; i < all.size(); ++i) {
        if (marker < 0 && divider(all.at(i)) == QPsdSectionDividerSetting::BoundingSectionDivider)
            marker = i;
        if (isFolder(all.at(i)))
            folder = i;
    }
    if (marker < 0 || folder < marker || pixels < 0)
        return {};
    auto records = all.first(marker);
    auto channels = from.channelImageData().first(marker);
    records << colored.records().at(pixels) << all.at(marker) << content.records() << all.at(folder);
    channels << colored.channelImageData().at(pixels) << from.channelImageData().at(marker)
             << content.channelImageData() << from.channelImageData().at(folder);
    records.last().setOpacity(groupOpacity);
    setLayers(&outer, records, channels);
    return outer;
}

void tst_FlutterAdjustmentSaveLayer::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR) + u'/';
    if (!QFileInfo::exists(m_zoo + QLatin1StringView(groupFile)))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

// Returns the exported main_window.dart, or an empty string
QString tst_FlutterAdjustmentSaveLayer::exportParser(const QPsdParser &parser, const QString &outDir)
{
    if (!QDir().mkpath(outDir))
        return {};
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    guiModel.fromParser(parser);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, outDir, config))
        return {};
    const QString dart = outDir + "/main_window.dart";
    return QFileInfo::exists(dart) ? dart : QString();
}

static void addCases()
{
    QTest::addColumn<int>("index");
    for (int i = 0; i < int(std::size(cases)); ++i)
        QTest::newRow(cases[i].widget) << i;
}

void tst_FlutterAdjustmentSaveLayer::paintsOnCanvas_data()
{
    addCases();
}

// Without Flutter: the shipped widget has no composited layer of its own
void tst_FlutterAdjustmentSaveLayer::paintsOnCanvas()
{
    QFETCH(int, index);
    const QString source = readFile(QStringLiteral(PROJECT_ROOT) + "/src/plugins/psdexporter/flutter/"_L1
                                    + QLatin1StringView(cases[index].dart));
    QVERIFY(!source.isEmpty());
    for (const char *word : { "isRepaintBoundary", "alwaysNeedsCompositing", "updateCompositedLayer", "addToScene", "pushLayer", "addLayer" })
        QVERIFY2(!source.contains(QLatin1StringView(word)), word);
    QVERIFY(source.contains("void paint(PaintingContext context, Offset offset)"_L1));
}

void tst_FlutterAdjustmentSaveLayer::nesting_data()
{
    addCases();
}

// The documents put together here are the nesting the render tests are about
void tst_FlutterAdjustmentSaveLayer::nesting()
{
    QFETCH(int, index);
    const Case &c = cases[index];
    QTemporaryDir dir;
    const QString path = exportParser(nested(load(m_zoo + QLatin1StringView(groupFile)), load(m_zoo + QLatin1StringView(backdropFile)), load(m_zoo + QLatin1StringView(c.file)), 255), dir.path());
    QVERIFY(!path.isEmpty());
    const QString dart = readFile(path);
    const auto found = ancestors(widgetTree(dart), QLatin1StringView(c.widget));
    QVERIFY2(found.size() == 1, qPrintable(dart));
    QVERIFY2(found.first().contains("PsdNativeBlend"_L1), qPrintable(found.first().join(" > "_L1)));
    QVERIFY(widgetTree(dart).contains("blendMode: BlendMode.multiply"_L1));
}

static QString plainKey(const Case &c) { return QLatin1StringView(c.widget) + u" alone"_s; }
static QString groupKey(const Case &c, int opacity) { return QLatin1StringView(c.widget) + u" in group %1"_s.arg(opacity); }
static QString belowKey(const Case &c) { return QLatin1StringView(c.widget) + u" over opacity"_s; }

void tst_FlutterAdjustmentSaveLayer::prepareCaptures()
{
    if (m_batch.isPrepared())
        return;
    for (const Case &c : cases) {
        const QString file = m_zoo + QLatin1StringView(c.file);
        const QString out = m_out.filePath(QLatin1StringView(c.widget));
        m_batch.add(plainKey(c), [this, file, out] {
            return exportParser(load(file), out + "_alone"_L1);
        });
        m_batch.add(belowKey(c), [this, file, out] {
            return exportParser(withLayerOpacity(load(file), halfOpacity), out + "_below"_L1);
        });
        for (const int opacity : { 255, int(halfOpacity) }) {
            m_batch.add(groupKey(c, opacity), [this, file, out, opacity] {
                return exportParser(nested(load(m_zoo + QLatin1StringView(groupFile)), load(m_zoo + QLatin1StringView(backdropFile)), load(file), quint8(opacity)),
                                    out + u"_group%1"_s.arg(opacity));
            });
        }
    }
    m_batch.prepare(QStringLiteral(PROJECT_ROOT));
}

#define LOAD_CAPTURE(image, key) \
    QImage image; \
    { \
        const FlutterCapture::Result r = m_batch.result(key); \
        QVERIFY2(r.exported, "export failed"); \
        if (r.timedOut) \
            QFAIL(qPrintable(r.log)); \
        /* Generated code that does not compile is a defect, not a missing tool */ \
        if (r.log.contains("Error: "_L1) && r.log.contains(".dart:"_L1)) \
            QFAIL(qPrintable(r.log.right(4000))); \
        if (!r.ok) \
            QSKIP(qPrintable("Flutter capture failed: " + r.log.right(2000))); \
        image = QImage(r.png); \
        QVERIFY(!image.isNull()); \
    }

#define NEED_FLUTTER() \
    if (FlutterCapture::flutterExecutable().isEmpty()) \
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)"); \
    prepareCaptures()

void tst_FlutterAdjustmentSaveLayer::render_data()
{
    QTest::addColumn<int>("index");
    QTest::addColumn<int>("opacity");
    for (int i = 0; i < int(std::size(cases)); ++i) {
        QTest::addRow("%s, multiply", cases[i].widget) << i << 255;
        QTest::addRow("%s, multiply at half opacity", cases[i].widget) << i << int(halfOpacity);
    }
}

void tst_FlutterAdjustmentSaveLayer::render()
{
    QFETCH(int, index);
    QFETCH(int, opacity);
    NEED_FLUTTER();
    const Case &c = cases[index];
    LOAD_CAPTURE(alone, plainKey(c));
    LOAD_CAPTURE(grouped, groupKey(c, opacity));

    // Photoshop's pixels: the group's content and the layer under the group
    QPsdGuiLayerTreeItemModel content;
    content.load(m_zoo + QLatin1StringView(c.file));
    const QImage merged = content.mergedImage();
    QPsdGuiLayerTreeItemModel outer;
    outer.load(m_zoo + QLatin1StringView(backdropFile));
    const QPsdAbstractLayerItem *backdrop = nullptr;
    for (int row = 0; row < outer.rowCount() && !backdrop; ++row) {
        const auto *item = outer.layerItem(outer.index(row, 0));
        if (item && item->type() == QPsdAbstractLayerItem::Image)
            backdrop = item;
    }
    QVERIFY(!merged.isNull() && backdrop && !backdrop->image().isNull());

    QStringList wrong;
    double effect = 0;
    for (const QPoint &p : samples) {
        const Rgb below = pixel(backdrop->image(), p - backdrop->rect().topLeft());
        const Rgb actual = pixel(grouped, p);
        const Rgb expected = multiplyGroup(below, pixel(alone, p), opacity / 255.0);
        const Rgb photoshop = multiplyGroup(below, pixel(merged, p), opacity / 255.0);
        const QString line = u"(%1, %2): %3, expected %4 (content %5), from Photoshop's pixels %6 (content %7), backdrop %8"_s
            .arg(p.x()).arg(p.y())
            .arg(text(actual), text(expected), text(pixel(alone, p)), text(photoshop), text(pixel(merged, p)), text(below));
        if (qEnvironmentVariableIsSet("QTPSD_SAVELAYER_REPORT"))
            qInfo().noquote() << "COLOR" << QTest::currentDataTag() << line;
        if (distance(actual, expected) > 2 || distance(actual, photoshop) > c.photoshop)
            wrong << line;
        effect = qMax(effect, distance(expected, pixel(alone, p)));
    }
    QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join(u'\n')));
    QVERIFY2(effect > 20, "the group's blend does not show at any sampled point");
}

void tst_FlutterAdjustmentSaveLayer::opacityBelow_data()
{
    addCases();
}

// The widgets capture their children themselves: a child with a repaint
// boundary of its own (Opacity) would not tell them that it changed, e.g. when
// its image arrives after the first frame. The exporter puts such an opacity
// into a PsdLayerEffect, also outside of a group that blends.
void tst_FlutterAdjustmentSaveLayer::opacityBelow()
{
    QFETCH(int, index);
    const Case &c = cases[index];
    QTemporaryDir dir;
    const QPsdParser document = withLayerOpacity(load(m_zoo + QLatin1StringView(c.file)), halfOpacity);
    const QString path = exportParser(document, dir.path());
    QVERIFY(!path.isEmpty());
    const QString dart = readFile(path);
    const auto effects = ancestors(widgetTree(dart), u"PsdLayerEffect"_s);
    QVERIFY2(effects.size() == 1, qPrintable(dart));
    QVERIFY2(effects.first().contains(QLatin1StringView(c.widget)), qPrintable(effects.first().join(" > "_L1)));
    QVERIFY(ancestors(widgetTree(dart), u"Opacity"_s).isEmpty());
    QVERIFY(dart.contains("class PsdLayerEffect extends"_L1));

    // The two whose result is a plain formula of the decoded layer pixels
    std::function<double(double, double)> formula;
    const double alpha = halfOpacity / 255.0;
    if (qstrcmp(c.widget, "PsdAdjustment") == 0)
        formula = [alpha](double b, double s) { return 255 - (b + alpha * (s - b)); };
    else if (qstrcmp(c.widget, "PsdBlend") == 0)
        formula = [alpha](double b, double s) { return b + alpha * (qMax(0.0, b + s - 255) - b); };
    else
        return;

    NEED_FLUTTER();
    LOAD_CAPTURE(image, belowKey(c));
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + QLatin1StringView(c.file));
    QList<const QPsdAbstractLayerItem *> layers; // top to bottom
    for (int row = 0; row < model.rowCount(); ++row) {
        const auto *item = model.layerItem(model.index(row, 0));
        if (item && item->type() == QPsdAbstractLayerItem::Image)
            layers.append(item);
    }
    QCOMPARE(layers.size(), 2);
    for (const QPoint &p : samples) {
        const Rgb above = pixel(layers.at(0)->image(), p - layers.at(0)->rect().topLeft());
        const Rgb below = pixel(layers.at(1)->image(), p - layers.at(1)->rect().topLeft());
        Rgb expected;
        for (int i = 0; i < 3; ++i)
            expected[i] = formula(below[i], above[i]);
        const Rgb actual = pixel(image, p);
        if (qEnvironmentVariableIsSet("QTPSD_SAVELAYER_REPORT"))
            qInfo().noquote() << "COLOR" << QTest::currentDataTag() << "over opacity" << text(actual) << "expected" << text(expected);
        QVERIFY2(distance(actual, expected) <= 2, qPrintable(text(actual) + u", expected "_s + text(expected)));
    }
}

QTEST_MAIN(tst_FlutterAdjustmentSaveLayer)
#include "tst_psdexporter_flutter_adjustment_savelayer.moc"
