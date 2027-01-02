// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The Slint exporter clips shapes, texts and groups to a layer mask that is a
// hard (rounded) rectangle, and draws the density and the feather of the vector
// mask of a solid shape: a second fill below the shape, and the shadow of a
// Rectangle. Such masks are no longer reported; every other one is.
//
// zoo() compares FemtoVG renders with the Photoshop-merged Image Data of
// psd-zoo files. The other tests use PsdWriter fixtures, whose merged image is
// a placeholder: they check elements, reports and flat colours only.

#include "policyfixtures.h"
#include "renderdiff.h"
#include "slintcapture.h"

#include <QtCore/QBuffer>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtEndian>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdLayerMaskAdjustmentLayerData>
#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;
namespace PD = PolicyFixtures::detail;

class tst_PsdExporterSlintLayerMasks : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void zoo_data();
    void zoo();
    void layerMask_data();
    void layerMask();
    void maskedLayerKinds_data();
    void maskedLayerKinds();
    void exportedProperties();
    void exportedGroup();
    void softVectorMask_data();
    void softVectorMask();
    void limitedDensity_data();
    void limitedDensity();
    void rendered();
};

namespace {

const QRect Canvas(0, 0, PF::CanvasWidth, PF::CanvasHeight);
const QColor Fill = PF::EffectsShapeFillColor;

// The mask data section of a record. rect: of the layer mask (empty: none);
// a density of 255 and a feather of 0 are left out
struct MaskParameters {
    QRect rect;
    int defaultColor = 0;
    int density = 255;
    double feather = 0;
    int vectorDensity = 255;
    double vectorFeather = 0;
};

QPsdLayerMaskAdjustmentLayerData maskData(const MaskParameters &p)
{
    const auto number = [](double v) {
        quint64 bits;
        memcpy(&bits, &v, sizeof(bits));
        const quint64 be = qToBigEndian(bits);
        return QByteArray(reinterpret_cast<const char *>(&be), 8);
    };
    QByteArray payload = p.rect.isEmpty()
        ? QByteArray(16, '\0')
        : PD::u32(p.rect.top()) + PD::u32(p.rect.left()) + PD::u32(p.rect.bottom() + 1) + PD::u32(p.rect.right() + 1);
    payload.append(char(p.rect.isEmpty() ? 255 : p.defaultColor));
    payload.append(char(0x10)); // flags: parameters present
    payload.append(char((p.density < 255 ? 0x01 : 0) | (p.feather > 0 ? 0x02 : 0)
                        | (p.vectorDensity < 255 ? 0x04 : 0) | (p.vectorFeather > 0 ? 0x08 : 0)));
    if (p.density < 255)
        payload.append(char(p.density));
    if (p.feather > 0)
        payload.append(number(p.feather));
    if (p.vectorDensity < 255)
        payload.append(char(p.vectorDensity));
    if (p.vectorFeather > 0)
        payload.append(number(p.vectorFeather));
    while (payload.size() % 4 != 0)
        payload.append('\0');
    QByteArray section = PD::u32(quint32(payload.size())) + payload;
    QBuffer buffer(&section);
    buffer.open(QIODevice::ReadOnly);
    return QPsdLayerMaskAdjustmentLayerData(&buffer);
}

void setMask(PD::Layer *layer, const QImage &mask, const MaskParameters &p)
{
    layer->record.setLayerMaskAdjustmentLayerData(maskData(p));
    if (p.rect.isEmpty())
        return;
    QByteArray pixels;
    for (int y = 0; y < mask.height(); ++y)
        pixels.append(reinterpret_cast<const char *>(mask.constScanLine(y)), mask.width());
    QPsdChannelInfo info;
    info.setId(QPsdChannelInfo::UserSuppliedLayerMask);
    info.setLength(quint32(2 + pixels.size()));
    auto infos = layer->record.channelInfo();
    infos.append(info);
    layer->record.setChannelInfo(infos);
    layer->channels.setChannelData(QPsdChannelInfo::UserSuppliedLayerMask, pixels);
    layer->channels.setChannelCompression(QPsdChannelInfo::UserSuppliedLayerMask, QPsdChannelImageData::RawData);
}

// A mask over the whole canvas: path in `value` on `base`
QImage canvasMask(const QPainterPath &path, int value = 255, int base = 0)
{
    QImage mask(Canvas.size(), QImage::Format_Grayscale8);
    mask.fill(base);
    QPainter painter(&mask);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillPath(path, QColor(value, value, value));
    return mask;
}

QPainterPath rectPath(const QRectF &rect, qreal radius = 0)
{
    QPainterPath path;
    path.addRoundedRect(rect, radius, radius);
    return path;
}

// A solid rectangle shape over FeatureRect: 50,50 100x100
PD::Layer shapeLayer(const PD::Items &fx = {}, const QByteArray &vectorMask = PD::rectangleVectorMask(PF::FeatureRect),
                     QPsdBlend::Mode mode = QPsdBlend::Normal, quint8 opacity = 255)
{
    QHash<QByteArray, QVariant> info {
        { "lyid", PD::layerId(PF::FeatureLayerId) },
        { "SoCo", PD::var(PD::descriptor("null", { { "Clr ", PD::rgb(Fill) } })) },
        { "vmsk", vectorMask },
    };
    if (!fx.isEmpty())
        info.insert("lfx2", PD::effects(fx));
    return PD::makeLayer("Subject", PF::FeatureRect, QColor(), info, mode, opacity);
}

QByteArray triangleVectorMask()
{
    // The rectangle with its last knot on the first one
    QByteArray mask = PD::rectangleVectorMask(PF::FeatureRect);
    mask.replace(mask.size() - 24, 24, mask.mid(mask.size() - 4 * 26 + 2, 24));
    return mask;
}

QVariant colorOverlay()
{
    return PD::var(PD::descriptor("SoFi", {
        { "enab", true },
        { "Md  ", PD::enumValue("BlnM", "Nrml") },
        { "Opct", PD::unitFloat("#Prc", 100.0) },
        { "Clr ", PD::rgb(Qt::green) },
    }));
}

// The pixel layer with a hole: as a clipping base it has no native clip
PD::Layer holedLayer()
{
    auto layer = PD::pixelLayer();
    QByteArray plane(qsizetype(Canvas.width()) * Canvas.height(), char(255));
    plane[0] = 0;
    layer.channels.setChannelData(QPsdChannelInfo::TransparencyMask, plane);
    return layer;
}

// The divider below and the record of a group
QPair<PD::Layer, PD::Layer> group(const QByteArray &name = "Subject", const QByteArray &vectorMask = {},
                                  QPsdBlend::Mode mode = QPsdBlend::PassThrough)
{
    const auto divider = [mode](QPsdSectionDividerSetting::Type type) {
        QPsdSectionDividerSetting s;
        s.setType(type);
        s.setKey(mode);
        return QVariant::fromValue(s);
    };
    auto end = PD::makeLayer("</Layer group>", QRect(), QColor(), {
        { "lyid", PD::layerId(10) },
        { "lsct", divider(QPsdSectionDividerSetting::BoundingSectionDivider) },
    });
    end.record.setFlags(0x18);
    QHash<QByteArray, QVariant> info {
        { "lyid", PD::layerId(11) },
        { "lsct", divider(QPsdSectionDividerSetting::OpenFolder) },
    };
    if (!vectorMask.isEmpty())
        info.insert("vmsk", vectorMask);
    auto folder = PD::makeLayer(name, QRect(), QColor(), info, mode);
    folder.record.setFlags(0x18);
    return { end, folder };
}

struct Exported {
    QString slint;
    QStringList reports; // attributes of the layer "Subject"
    QStringList groupReports; // of the layer "Group"
};

bool exportLayers(const QList<PD::Layer> &layers, const QString &dir, Exported *out)
{
    const QString psd = PD::write(dir, u"fixture.psd"_s, layers, PD::mergedImage(), nullptr);
    const auto result = SlintCapture::exportSlint(psd, dir + u"/export"_s);
    QFile file(dir + u"/export/MainWindow.slint"_s);
    if (!result.ok || !file.open(QIODevice::ReadOnly))
        return false;
    out->slint = QString::fromUtf8(file.readAll());
    out->reports.clear();
    out->groupReports.clear();
    for (const auto &u : result.report) {
        if (u.layerName == "Subject"_L1)
            out->reports.append(u.attribute);
        else if (u.layerName == "Group"_L1)
            out->groupReports.append(u.attribute);
    }
    out->reports.sort();
    return true;
}

// The own properties of every element, "Type" first
QList<QHash<QString, QString>> elements(const QString &slint)
{
    QList<QHash<QString, QString>> ret;
    QList<qsizetype> open;
    static const QRegularExpression head(u"^(?:[\\w-]+ := )?(.*) \\{$"_s);
    static const QRegularExpression property(u"^([\\w-]+): (.*);$"_s);
    for (const QString &full : slint.split(u'\n')) {
        const QString line = full.trimmed();
        if (const auto m = head.match(line); m.hasMatch()) {
            open.append(ret.size());
            ret.append({ { u"Type"_s, m.captured(1) } });
        } else if (line == "}"_L1) {
            open.removeLast();
        } else if (const auto m = property.match(line); m.hasMatch() && !open.isEmpty()) {
            ret[open.last()].insert(m.captured(1), m.captured(2));
        }
    }
    return ret;
}

// "x y width height" of every clipping element, and its radius
QStringList clips(const QString &slint)
{
    QStringList ret;
    for (const auto &e : elements(slint)) {
        if (e.value(u"clip"_s) != "true"_L1)
            continue;
        QString text = u"%1 %2 %3 %4"_s.arg(e.value(u"x"_s), e.value(u"y"_s), e.value(u"width"_s), e.value(u"height"_s));
        for (const char *radius : { "border-radius", "border-top-left-radius", "border-top-right-radius",
                                    "border-bottom-right-radius", "border-bottom-left-radius" }) {
            if (e.contains(QLatin1StringView(radius)))
                text += u' ' + e.value(QLatin1StringView(radius));
        }
        ret.append(text.remove("px"_L1));
    }
    return ret;
}

// The fills a vector mask density of 128 puts all over the canvas
int canvasFills(const QString &slint)
{
    int ret = 0;
    for (const auto &e : elements(slint)) {
        if (e.value(u"width"_s) == "200px"_L1 && e.value(u"background"_s) == Fill.name() + u"7f"_s)
            ++ret;
    }
    return ret;
}

} // namespace

void tst_PsdExporterSlintLayerMasks::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_PsdExporterSlintLayerMasks::zoo_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor"); // of the similarity score
    QTest::addColumn<int>("maxDiff");  // of any colour channel
    // Comments: the score with the mask left out, then the measured score and
    // channel difference (slint-viewer 1.19.1, FemtoVG)
    QTest::newRow("multiple_masks") << u"mask/multiple_masks.psd"_s << 99.50 << 2; // 43.13 -> 100.00, 0
    QTest::newRow("vector_mask_density") << u"mask/vector_mask_density.psd"_s << 99.50 << 2; // 65.09 -> 100.00, 0
    QTest::newRow("vector_mask_feather") << u"mask/vector_mask_feather.psd"_s << 99.50 << 10; // 92.32 -> 100.00, 5
    // The difference is at the antialiased edge of the circle
    QTest::newRow("layer_mask.psb") << u"psb/layer_mask.psb"_s << 99.50 << 40; // 10.66 -> 100.00, 30
    // Opaque all over the canvas: hides nothing
    QTest::newRow("depth_16bit.psb") << u"psb/depth_16bit.psb"_s << 99.50 << 17; // 100.00 -> 100.00, 12
}

void tst_PsdExporterSlintLayerMasks::zoo()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    QFETCH(int, maxDiff);

    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto s = SlintCapture::exportScore(psd, dir.path());
    QVERIFY2(s.exported, qPrintable(s.log));
    QCOMPARE(s.report, QStringList());
    const QStringList unallowed = SlintCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(), qPrintable(unallowed.join(u", "_s)));

    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const QImage truth = SlintCapture::decodeImageData(psd);
    SlintCapture::renderScore(&s, truth, dir.path(), root);
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    const int diff = RenderDiff::maxChannelDiff(truth, QImage(dir.filePath(u"render.png"_s)), false);
    if (qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT")) {
        fprintf(stderr, "SCORE\t%s\t%.2f\t%d\n", qPrintable(file), s.score, diff);
        return;
    }
    QVERIFY2(s.score >= floor, qPrintable(u"score %1 < floor %2"_s.arg(s.score).arg(floor)));
    QVERIFY2(diff <= maxDiff, qPrintable(u"channel difference %1 > %2"_s.arg(diff).arg(maxDiff)));
}

void tst_PsdExporterSlintLayerMasks::layerMask_data()
{
    QTest::addColumn<QImage>("mask");
    QTest::addColumn<QRect>("rect");
    QTest::addColumn<int>("defaultColor");
    QTest::addColumn<int>("density");
    QTest::addColumn<double>("feather");
    QTest::addColumn<PD::Items>("effects");
    QTest::addColumn<QStringList>("clip"); // empty and not reported: hides nothing
    QTest::addColumn<bool>("reported");

    const QRect inner(60, 70, 40, 30);
    const auto solid = [](const QSize &size, int value) {
        QImage mask(size, QImage::Format_Grayscale8);
        mask.fill(value);
        return mask;
    };
    const auto row = [](const char *name, const QImage &mask, const QRect &rect, int defaultColor,
                        const QStringList &clip, bool reported, int density = 255, double feather = 0,
                        const PD::Items &fx = {}) {
        QTest::newRow(name) << mask << rect << defaultColor << density << feather << fx << clip << reported;
    };
    const QStringList innerClip { u"60 70 40 30"_s };

    row("rectangle on black", solid(inner.size(), 255), inner, 0, innerClip, false);
    row("rectangle in the pixels", canvasMask(rectPath(inner)), Canvas, 0, innerClip, false);
    row("rectangle, colour overlay", solid(inner.size(), 255), inner, 0, innerClip, false, 255, 0,
        { { "SoFi", colorOverlay() } });
    row("rounded", canvasMask(rectPath(QRect(60, 60, 80, 60), 20)), Canvas, 0, { u"60 60 80 60 20"_s }, false);
    row("circle", canvasMask(rectPath(QRect(60, 60, 80, 80), 40)), Canvas, 0, { u"60 60 80 80 40"_s }, false);
    QPainterPath oneCorner = rectPath(QRect(60, 60, 80, 60), 20).united(rectPath(QRect(90, 60, 50, 60)))
                                 .united(rectPath(QRect(60, 90, 80, 30)));
    row("one round corner", canvasMask(oneCorner), Canvas, 0, { u"60 60 80 60 20 0 0 0"_s }, false);
    row("all hidden", solid(Canvas.size(), 0), Canvas, 0, { u"50 50 0 0"_s }, false);

    row("opaque", solid(Canvas.size(), 255), Canvas, 0, {}, false);
    row("opaque outside, too", solid(inner.size(), 255), inner, 255, {}, false);
    row("hides only around the layer", canvasMask(rectPath(PF::FeatureRect)), Canvas, 0, {}, false);
    row("no density", solid(inner.size(), 255), inner, 0, {}, false, 0);

    row("hole", solid(inner.size(), 0), inner, 255, {}, true);
    row("grey", solid(inner.size(), 128), inner, 0, {}, true);
    // Grey or soft beyond the antialiased edge of a rounded shape
    const QRect square(60, 60, 80, 80);
    for (const int value : { 128, 192, 200, 230, 254 }) {
        row(qPrintable(u"grey circle %1"_s.arg(value)), canvasMask(rectPath(square, 40), value), Canvas, 0, {}, true);
        row(qPrintable(u"grey rounded %1"_s.arg(value)), canvasMask(rectPath(square, 20), value), Canvas, 0, {}, true);
    }
    row("small grey circle", canvasMask(rectPath(QRect(60, 60, 6, 6), 3), 200), Canvas, 0, {}, true);
    row("grey dot", canvasMask(rectPath(QRect(60, 60, 2, 2)), 140), Canvas, 0, {}, true);
    const auto withRect = [&](qreal radius, const QRect &part, int value) {
        QImage mask = canvasMask(rectPath(square, radius));
        QPainter(&mask).fillRect(part, QColor(value, value, value));
        return mask;
    };
    row("rounded, soft interior", withRect(20, QRect(90, 90, 10, 10), 230), Canvas, 0, {}, true);
    row("circle, soft interior", withRect(40, QRect(99, 99, 1, 1), 230), Canvas, 0, {}, true);
    row("rounded, soft top edge", withRect(20, QRect(85, 60, 30, 1), 200), Canvas, 0, {}, true);
    row("rounded, soft right edge", withRect(20, QRect(139, 85, 1, 30), 230), Canvas, 0, {}, true);
    row("rounded, half a pixel off", canvasMask(rectPath(QRectF(60.5, 60, 80, 80), 20)), Canvas, 0, {}, true);
    row("circle, feathered", canvasMask(rectPath(square, 40)), Canvas, 0, {}, true, 255, 1);
    row("circle, half density", canvasMask(rectPath(square, 40)), Canvas, 0, {}, true, 128);
    row("grey outside", solid(inner.size(), 255), inner, 128, {}, true);
    row("half density", solid(inner.size(), 255), inner, 0, {}, true, 128);
    row("feathered", solid(inner.size(), 255), inner, 0, {}, true, 255, 3);
    row("half a pixel off", canvasMask(rectPath(QRectF(60.5, 70, 40, 30))), Canvas, 0, {}, true);
    QPainterPath ellipse;
    ellipse.addEllipse(QRect(60, 60, 80, 40));
    row("ellipse", canvasMask(ellipse), Canvas, 0, {}, true);
    QPainterPath triangle;
    triangle.addPolygon(QPolygonF({ { 60, 60 }, { 140, 60 }, { 60, 140 } }));
    row("triangle", canvasMask(triangle), Canvas, 0, {}, true);
    row("two rectangles", canvasMask(rectPath(QRect(60, 60, 20, 80)).united(rectPath(QRect(100, 60, 20, 80)))),
        Canvas, 0, {}, true);
    // The stroke follows the edge of the masked layer
    row("rectangle, stroke effect", solid(inner.size(), 255), inner, 0, {}, true, 255, 0,
        { { "FrFX", PD::stroke(Qt::red, 4) } });
}

void tst_PsdExporterSlintLayerMasks::layerMask()
{
    QFETCH(QImage, mask);
    QFETCH(QRect, rect);
    QFETCH(int, defaultColor);
    QFETCH(int, density);
    QFETCH(double, feather);
    QFETCH(PD::Items, effects);
    QFETCH(QStringList, clip);
    QFETCH(bool, reported);

    auto layer = shapeLayer(effects);
    setMask(&layer, mask, { rect, defaultColor, density, feather });
    QTemporaryDir dir;
    Exported e;
    QVERIFY(exportLayers({ PD::pixelLayer(), layer }, dir.path(), &e));
    QCOMPARE(e.reports.contains(u"layer mask"_s), reported);
    QCOMPARE(clips(e.slint), clip);
    // The fill stays, below or mixed with a colour overlay
    const QColor color = !effects.isEmpty() && effects.first().first == "SoFi" ? QColor(Qt::green) : Fill;
    QVERIFY2(e.slint.contains("background: "_L1 + color.name()), qPrintable(e.slint));
    QCOMPARE(e.slint.count("Image {"_L1), 1);
}

void tst_PsdExporterSlintLayerMasks::maskedLayerKinds_data()
{
    QTest::addColumn<QString>("kind");
    QTest::newRow("text") << u"text"_s;
    QTest::newRow("group") << u"group"_s;
}

void tst_PsdExporterSlintLayerMasks::maskedLayerKinds()
{
    QFETCH(QString, kind);
    const QRect inner(60, 70, 40, 30);
    QList<PD::Layer> layers { PD::pixelLayer() };
    PD::Layer *masked = nullptr;
    if (kind == "text"_L1) {
        const QPointF origin(40, 100);
        const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
        layers.append(PD::makeLayer("Subject", bounds.translated(origin).toAlignedRect(), QColor(), {
            { "lyid", PD::layerId(PF::FeatureLayerId) },
            { "TySh", PD::typeTool(u"Text"_s, origin, bounds) },
        }));
        masked = &layers.last();
    } else {
        const auto [end, folder] = group();
        auto child = shapeLayer();
        child.record.setName("Child");
        layers << end << child << folder;
        masked = &layers.last();
    }
    QImage white(inner.size(), QImage::Format_Grayscale8);
    white.fill(255);
    QTemporaryDir dir;
    Exported e;

    setMask(masked, white, { inner });
    QVERIFY(exportLayers(layers, dir.path(), &e));
    QCOMPARE(e.reports, QStringList());
    QCOMPARE(clips(e.slint), QStringList { u"60 70 40 30"_s });

    white.fill(128);
    setMask(masked, white, { inner });
    QVERIFY(exportLayers(layers, dir.path(), &e));
    QCOMPARE(e.reports, QStringList { u"layer mask"_s });
    QCOMPARE(clips(e.slint), QStringList());
}

// A layer whose properties an export hint publishes keeps its own element
void tst_PsdExporterSlintLayerMasks::exportedProperties()
{
    auto layer = shapeLayer();
    QImage white(40, 30, QImage::Format_Grayscale8);
    white.fill(255);
    setMask(&layer, white, { QRect(60, 70, 40, 30) });
    QTemporaryDir dir;
    const QString psd = PD::write(dir.path(), u"fixture.psd"_s, { PD::pixelLayer(), layer }, PD::mergedImage(), nullptr);
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    const QModelIndex index = model.index(0, 0, {});
    QCOMPARE(model.layerName(index), u"Subject"_s);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto *plugin = QPsdExporterPlugin::plugin("Slint");
    for (const bool properties : { false, true }) {
        auto hint = model.layerHint(index);
        hint.id = u"subject"_s;
        if (properties)
            hint.properties = { u"visible"_s };
        model.setLayerHint(index, hint);
        QVERIFY(plugin->exportTo(&model, dir.filePath(u"export"_s), config));
        QCOMPARE(plugin->unsupportedAttributes().size(), properties ? 1 : 0);
        QFile file(dir.filePath(u"export/MainWindow.slint"_s));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(clips(QString::fromUtf8(file.readAll())).size(), properties ? 0 : 1);
    }
}

// The layer mask of a group with published properties, or of a component, is
// left out: a density inside the group is not drawn either
void tst_PsdExporterSlintLayerMasks::exportedGroup()
{
    using Hint = QPsdExporterTreeItemModel::ExportHint;
    auto soft = shapeLayer();
    soft.record.setName("Child");
    MaskParameters p;
    p.vectorDensity = 128;
    setMask(&soft, {}, p);
    auto [end, folder] = group();
    QImage white(40, 30, QImage::Format_Grayscale8);
    white.fill(255);
    setMask(&folder, white, { QRect(60, 70, 40, 30) });
    QTemporaryDir dir;
    const QString psd = PD::write(dir.path(), u"fixture.psd"_s, { PD::pixelLayer(), end, soft, folder },
                                  PD::mergedImage(), nullptr);
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    const QModelIndex index = model.index(0, 0, {});
    QCOMPARE(model.layerName(index), u"Subject"_s);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto *plugin = QPsdExporterPlugin::plugin("Slint");
    for (const QString &kind : { u"id"_s, u"properties"_s, u"component"_s }) {
        Hint hint;
        hint.id = u"subject"_s;
        if (kind == "properties"_L1)
            hint.properties = { u"visible"_s };
        if (kind == "component"_L1) {
            hint.type = Hint::Component;
            hint.componentName = u"Panel"_s;
        }
        model.setLayerHint(index, hint);
        QDir out(dir.filePath(u"export-"_s + kind));
        QVERIFY(plugin->exportTo(&model, out.path(), config));
        QStringList reports;
        for (const auto &u : plugin->unsupportedAttributes())
            reports.append(u.layerName + u' ' + u.attribute);
        reports.sort();
        const bool drawn = kind == "id"_L1;
        QCOMPARE(reports, drawn ? QStringList() : (QStringList { u"Child vector mask density"_s, u"Subject layer mask"_s }));
        QFile file(out.filePath(kind == "component"_L1 ? u"Panel.slint"_s : u"MainWindow.slint"_s));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(canvasFills(QString::fromUtf8(file.readAll())), drawn ? 1 : 0);
    }
}

void tst_PsdExporterSlintLayerMasks::softVectorMask_data()
{
    QTest::addColumn<QByteArray>("vectorMask");
    QTest::addColumn<int>("density");
    QTest::addColumn<double>("feather");
    QTest::addColumn<PD::Items>("effects");
    QTest::addColumn<QPsdBlend::Mode>("mode");
    QTest::addColumn<bool>("clipped");
    QTest::addColumn<QStringList>("reports");

    const QByteArray rect = PD::rectangleVectorMask(PF::FeatureRect);
    const QByteArray triangle = triangleVectorMask();
    const QString d = u"vector mask density"_s;
    const QString f = u"vector mask feather"_s;
    const PD::Items none;
    QTest::newRow("density") << rect << 128 << 0.0 << none << QPsdBlend::Normal << false << QStringList();
    QTest::newRow("feather") << rect << 255 << 6.0 << none << QPsdBlend::Normal << false << QStringList();
    QTest::newRow("both") << rect << 128 << 6.0 << none << QPsdBlend::Normal << false << QStringList();
    QTest::newRow("triangle, density") << triangle << 128 << 0.0 << none << QPsdBlend::Normal << false << QStringList();
    // Not a rounded rectangle: no box shadow has its edge
    QTest::newRow("triangle, feather") << triangle << 255 << 6.0 << none << QPsdBlend::Normal << false << QStringList { f };
    QTest::newRow("triangle, both") << triangle << 128 << 6.0 << none << QPsdBlend::Normal << false << QStringList { f };
    QTest::newRow("effect") << rect << 128 << 6.0 << PD::Items { { "SoFi", colorOverlay() } } << QPsdBlend::Normal << false
                            << QStringList { d, f };
    // Known colour below the shape only, not all over the canvas
    QTest::newRow("Multiply") << rect << 128 << 0.0 << none << QPsdBlend::Multiply << false << QStringList { d };
    // The clip to the base is omitted: the fill would cover the canvas
    QTest::newRow("clipped") << rect << 128 << 0.0 << none << QPsdBlend::Normal << true << QStringList { u"clipping mask"_s, d };
}

void tst_PsdExporterSlintLayerMasks::softVectorMask()
{
    QFETCH(QByteArray, vectorMask);
    QFETCH(int, density);
    QFETCH(double, feather);
    QFETCH(PD::Items, effects);
    QFETCH(QPsdBlend::Mode, mode);
    QFETCH(bool, clipped);
    QFETCH(QStringList, reports);

    auto layer = shapeLayer(effects, vectorMask, mode);
    MaskParameters p;
    p.vectorDensity = density;
    p.vectorFeather = feather;
    setMask(&layer, {}, p);
    if (clipped)
        layer.record.setClipping(QPsdLayerRecord::NonBase);
    QTemporaryDir dir;
    Exported e;
    QVERIFY(exportLayers({ clipped ? holedLayer() : PD::pixelLayer(), layer }, dir.path(), &e));
    QCOMPARE(e.reports, reports);
    QCOMPARE(e.slint.count("Image {"_L1), 1);
    int shadows = 0;
    for (const auto &element : elements(e.slint)) {
        if (element.contains(u"drop-shadow-color"_s)) {
            ++shadows;
            QCOMPARE(element.value(u"drop-shadow-blur"_s), u"12px"_s); // twice the sigma
        }
    }
    QCOMPARE(canvasFills(e.slint), density < 255 && !reports.contains(u"vector mask density"_s) ? 1 : 0);
    QCOMPARE(shadows, feather > 0 && !reports.contains(u"vector mask feather"_s) ? 1 : 0);
}

// The fill outside the vector mask covers the canvas: it is drawn only when
// everything that limits the shape is drawn too. Otherwise it would show where
// Photoshop shows nothing.
void tst_PsdExporterSlintLayerMasks::limitedDensity_data()
{
    QTest::addColumn<QImage>("mask");       // layer mask of the shape or the group over the canvas
    QTest::addColumn<bool>("onGroup");      // the limit is on the group around the shape
    QTest::addColumn<int>("depth");         // groups between the limit and the shape
    QTest::addColumn<QByteArray>("vectorMask"); // of the group
    QTest::addColumn<int>("vectorDensity");
    QTest::addColumn<double>("vectorFeather");
    QTest::addColumn<bool>("clipped");
    QTest::addColumn<QPsdBlend::Mode>("mode"); // of the group
    QTest::addColumn<QString>("omitted");   // what is reported of the limit; empty: it is drawn
    const auto row = [](const char *name, bool onGroup, const QImage &mask, const QString &omitted, int depth = 0) {
        QTest::newRow(name) << mask << onGroup << depth << QByteArray() << 255 << 0.0 << false
                            << QPsdBlend::PassThrough << omitted;
    };
    const auto groupRow = [](const char *name, const QByteArray &vectorMask, int density, double feather, bool clipped,
                             QPsdBlend::Mode mode, const QString &omitted) {
        QTest::newRow(name) << QImage() << true << 0 << vectorMask << density << feather << clipped << mode << omitted;
    };
    const QImage hard = canvasMask(rectPath(QRect(60, 70, 40, 30)));
    const QImage grey = canvasMask(rectPath(QRect(60, 70, 40, 30)), 128);
    const QImage soft = canvasMask(rectPath(QRectF(60.5, 70.5, 40, 30)));
    QPainterPath triangle;
    triangle.addPolygon(QPolygonF({ { 60, 60 }, { 140, 60 }, { 60, 140 } }));
    const QString layerMask = u"layer mask"_s;
    row("hard layer mask", false, hard, {});
    row("grey layer mask", false, grey, layerMask);
    row("soft layer mask", false, soft, layerMask);
    row("irregular layer mask", false, canvasMask(triangle), layerMask);
    row("group, hard layer mask", true, hard, {});
    row("group, grey layer mask", true, grey, layerMask);
    row("group, soft layer mask", true, soft, layerMask);
    row("group, irregular layer mask", true, canvasMask(triangle), layerMask);
    row("outer group, hard layer mask", true, hard, {}, 1);
    row("outer group, grey layer mask", true, grey, layerMask, 1);
    const QByteArray rect = PD::rectangleVectorMask(PF::FeatureRect);
    const auto pass = QPsdBlend::PassThrough;
    groupRow("group, vector mask", rect, 255, 0, false, pass, {});
    groupRow("group, triangle vector mask", triangleVectorMask(), 255, 0, false, pass, u"vector mask"_s);
    groupRow("group, vector mask density", rect, 128, 0, false, pass, u"vector mask density"_s);
    groupRow("group, vector mask feather", rect, 255, 3, false, pass, u"vector mask feather"_s);
    groupRow("group, clipped", {}, 255, 0, true, pass, u"clipping mask"_s);
    groupRow("group, Normal", {}, 255, 0, false, QPsdBlend::Normal, {});
    groupRow("group, Dissolve", {}, 255, 0, false, QPsdBlend::Dissolve, u"group blend mode Dissolve"_s);
}

void tst_PsdExporterSlintLayerMasks::limitedDensity()
{
    QFETCH(QImage, mask);
    QFETCH(bool, onGroup);
    QFETCH(int, depth);
    QFETCH(QByteArray, vectorMask);
    QFETCH(int, vectorDensity);
    QFETCH(double, vectorFeather);
    QFETCH(bool, clipped);
    QFETCH(QPsdBlend::Mode, mode);
    QFETCH(QString, omitted);
    const QString density = u"vector mask density"_s;

    for (const double feather : { 0.0, 6.0 }) {
        auto shape = shapeLayer();
        MaskParameters p;
        p.vectorDensity = 128;
        p.vectorFeather = feather;
        if (!onGroup)
            p.rect = Canvas;
        setMask(&shape, mask, p);
        QList<PD::Layer> layers { clipped ? holedLayer() : PD::pixelLayer() };
        if (onGroup) {
            auto [end, folder] = group("Group", vectorMask, mode);
            MaskParameters g;
            g.rect = mask.isNull() ? QRect() : Canvas;
            g.vectorDensity = vectorDensity;
            g.vectorFeather = vectorFeather;
            setMask(&folder, mask, g);
            if (clipped)
                folder.record.setClipping(QPsdLayerRecord::NonBase);
            layers.append(end);
            const auto [innerEnd, inner] = group("Inner");
            if (depth > 0)
                layers.append(innerEnd);
            layers.append(shape);
            if (depth > 0)
                layers.append(inner);
            layers.append(folder);
        } else {
            layers.append(shape);
        }
        QTemporaryDir dir;
        Exported e;
        QVERIFY(exportLayers(layers, dir.path(), &e));
        QStringList reports;
        if (!omitted.isEmpty())
            reports = onGroup ? QStringList { density } : QStringList { omitted, density };
        QCOMPARE(e.reports, reports);
        QCOMPARE(e.groupReports, onGroup && !omitted.isEmpty() ? QStringList { omitted } : QStringList());
        QCOMPARE(canvasFills(e.slint), omitted.isEmpty() ? 1 : 0);
        // The feather stays at the shape: it is drawn without the density
        QCOMPARE(e.slint.contains("drop-shadow-blur: 12px;"_L1), feather > 0);
        QCOMPARE(e.slint.count("Image {"_L1), 1);
    }
}

// Flat colours of a render, against the compositing arithmetic: the opacity
// of the layer applies to both fills at once, and clips cut inside groups
void tst_PsdExporterSlintLayerMasks::rendered()
{
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));

    // Half of the fill outside the vector mask, at half opacity, in a group
    // that shows 20,20 160x100, below a shape hidden by its mask
    auto soft = shapeLayer({}, PD::rectangleVectorMask(PF::FeatureRect), QPsdBlend::Normal, 128);
    soft.record.setName("Soft");
    MaskParameters p;
    p.vectorDensity = 128;
    p.vectorFeather = 4;
    setMask(&soft, {}, p);
    auto [end, folder] = group();
    const QRect shown(20, 20, 160, 100);
    QImage white(shown.size(), QImage::Format_Grayscale8);
    white.fill(255);
    setMask(&folder, white, { shown });
    auto hidden = shapeLayer();
    QImage black(Canvas.size(), QImage::Format_Grayscale8);
    black.fill(0);
    setMask(&hidden, black, { Canvas });

    QTemporaryDir dir;
    Exported e;
    QVERIFY(exportLayers({ PD::pixelLayer(), end, soft, folder, hidden }, dir.path(), &e));
    QVERIFY(!QFile::exists(dir.filePath(u"export/unsupported_attributes.txt"_s)));
    const auto r = SlintCapture::render(dir.filePath(u"export"_s), dir.filePath(u"render.png"_s), root, Canvas.size());
    QVERIFY2(r.ok, qPrintable(r.log.right(2000)));
    const QImage image(dir.filePath(u"render.png"_s));

    const auto near = [&](const QPoint &at, double alpha) {
        const QColor got = image.pixelColor(at);
        const auto mix = [&](int below, int above) { return below + (above - below) * alpha; };
        const QColor &below = PF::PixelLayerColor;
        const bool ok = qAbs(got.red() - mix(below.red(), Fill.red())) <= 2.5
            && qAbs(got.green() - mix(below.green(), Fill.green())) <= 2.5
            && qAbs(got.blue() - mix(below.blue(), Fill.blue())) <= 2.5;
        if (!ok)
            qWarning() << at << got << "alpha" << alpha;
        return ok;
    };
    const double opacity = 128 / 255.0;
    const double outside = 127 / 255.0;
    QVERIFY(near({ 100, 90 }, opacity));            // inside the vector mask
    QVERIFY(near({ 25, 25 }, opacity * outside));   // outside it, in the group's mask
    QVERIFY(near({ 175, 115 }, opacity * outside));
    QVERIFY(near({ 10, 60 }, 0));                   // outside the group's mask
    QVERIFY(near({ 100, 125 }, 0));
}

QTEST_MAIN(tst_PsdExporterSlintLayerMasks)
#include "tst_psdexporter_slint_layer_masks.moc"
