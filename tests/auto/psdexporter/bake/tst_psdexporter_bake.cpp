// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QPainter>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdExporter/qpsdimagestore.h>
#include <QtPsdExporter/qpsdlayerbake.h>

#include <functional>
#include <memory>

using namespace Qt::StringLiterals;

// Ground truth is only the Photoshop-merged Image Data inside the psd-zoo
// files (QPsdGuiLayerTreeItemModel::mergedImage()).

using Caps = QPsdLayerBake::Capabilities;
using Reasons = QPsdLayerBake::Reasons;

Q_DECLARE_METATYPE(QPsdLayerBake::Reasons)
Q_DECLARE_METATYPE(QPsdLayerBake::Capabilities)

namespace {

struct Document {
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
};

std::unique_ptr<Document> load(const QString &file)
{
    auto doc = std::make_unique<Document>();
    doc->model.setSourceModel(&doc->gui);
    doc->model.load(QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file));
    return doc;
}

QModelIndex findLayer(const QPsdExporterTreeItemModel &model, const QString &name,
                      const QModelIndex &parent = {})
{
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex index = model.index(r, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->name() == name)
            return index;
        const QModelIndex found = findLayer(model, name, index);
        if (found.isValid())
            return found;
    }
    return {};
}

// Composite the export the way a target without blend modes, adjustments,
// clipping, masks or effects would: every baked layer as its raster at its
// own z-position, every other layer as its plain raster.
QImage reconstruct(const QPsdExporterTreeItemModel &model, const Caps &caps, bool *ok)
{
    const QImage merged = model.guiLayerTreeItemModel()->mergedImage();
    QImage canvas(merged.size(), QImage::Format_ARGB32_Premultiplied);
    canvas.fill(merged.hasAlphaChannel() ? Qt::transparent : Qt::white);
    QPainter painter(&canvas);
    *ok = true;
    std::function<void(const QModelIndex &)> paint = [&](const QModelIndex &parent) {
        for (int r = model.rowCount(parent) - 1; r >= 0; --r) {
            const QModelIndex index = model.index(r, 0, parent);
            const auto *item = model.layerItem(index);
            if (!item || !item->isVisible())
                continue;
            const auto decision = QPsdLayerBake::decide(&model, index, caps);
            if (decision.bake) {
                const auto result = QPsdLayerBake::bake(&model, index, caps);
                if (!result.isNull())
                    painter.drawImage(result.rect.topLeft(), result.image);
                continue;
            }
            if (item->type() == QPsdAbstractLayerItem::Folder) {
                if (item->opacity() < 1.0)
                    *ok = false;
                paint(index);
                continue;
            }
            const auto mode = item->record().blendMode();
            if (item->type() == QPsdAbstractLayerItem::Adjustment
                || (mode != QPsdBlend::Normal && mode != QPsdBlend::PassThrough)
                || !item->layerMask().isNull() || QPsdLayerBake::layerEffects(item)
                || item->fillOpacity() < 1.0) {
                // Not a plain raster: this simple compositor cannot draw it
                *ok = false;
                continue;
            }
            painter.setOpacity(item->opacity());
            painter.drawImage(item->rect().topLeft(), item->image());
            painter.setOpacity(1.0);
        }
    };
    paint(QModelIndex());
    painter.end();
    return canvas.convertToFormat(QImage::Format_ARGB32);
}

int maxDifference(const QImage &a, const QImage &b)
{
    const QImage x = a.convertToFormat(QImage::Format_ARGB32);
    const QImage y = b.convertToFormat(QImage::Format_ARGB32);
    int worst = 0;
    for (int row = 0; row < x.height(); ++row) {
        const QRgb *l = reinterpret_cast<const QRgb *>(x.constScanLine(row));
        const QRgb *m = reinterpret_cast<const QRgb *>(y.constScanLine(row));
        for (int col = 0; col < x.width(); ++col) {
            // Fully transparent pixels carry no color
            if (qAlpha(l[col]) == 0 && qAlpha(m[col]) == 0)
                continue;
            worst = std::max({ worst,
                               std::abs(qRed(l[col]) - qRed(m[col])),
                               std::abs(qGreen(l[col]) - qGreen(m[col])),
                               std::abs(qBlue(l[col]) - qBlue(m[col])),
                               std::abs(qAlpha(l[col]) - qAlpha(m[col])) });
        }
    }
    return worst;
}

} // namespace

class tst_QPsdExporterBake : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();

    void decision_data();
    void decision();

    void nativeCapabilities_data();
    void nativeCapabilities();

    void notBaked_data();
    void notBaked();

    void bakedPixels_data();
    void bakedPixels();

    void exactness();
    void fullyHiddenLayer();

    void bakedFileName_data();
    void bakedFileName();
    void save();
};

void tst_QPsdExporterBake::initTestCase()
{
    if (QFINDTESTDATA("../../3rdparty/psd-zoo/blend_mode/overlay.psd"_L1).isEmpty())
        QSKIP("psd-zoo submodule not checked out");
}

void tst_QPsdExporterBake::decision_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<bool>("bake");
    QTest::addColumn<Reasons>("reasons");
    QTest::addColumn<int>("effects");

    const Reasons none;
    QTest::newRow("overlay") << u"blend_mode/overlay.psd"_s << u"Overlay Layer"_s << true << Reasons(QPsdLayerBake::BlendMode) << 0;
    QTest::newRow("overlay background") << u"blend_mode/overlay.psd"_s << u"Background"_s << false << none << 0;
    QTest::newRow("screen") << u"blend_mode/screen.psd"_s << u"Screen Layer"_s << true << Reasons(QPsdLayerBake::BlendMode) << 0;
    QTest::newRow("multiply") << u"blend_mode/multiply.psd"_s << u"Multiply Layer"_s << true << Reasons(QPsdLayerBake::BlendMode) << 0;
    QTest::newRow("invert") << u"adjustment/invert.psd"_s << u"Invert 1"_s << true << Reasons(QPsdLayerBake::Adjustment) << 0;
    QTest::newRow("invert content") << u"adjustment/invert.psd"_s << u"Colored"_s << false << none << 0;
    QTest::newRow("threshold") << u"adjustment/threshold.psd"_s << u"Threshold 1"_s << true << Reasons(QPsdLayerBake::Adjustment) << 0;
    QTest::newRow("clipped adjustment") << u"adjustment/clipped.psd"_s << u"Brightness/Contrast 1"_s << true
                                        << (QPsdLayerBake::Adjustment | QPsdLayerBake::Clipping) << 0;
    QTest::newRow("masked adjustment") << u"adjustment/with_mask.psd"_s << u"Brightness/Contrast 1"_s << true
                                       << (QPsdLayerBake::Adjustment | QPsdLayerBake::LayerMask) << 0;
    QTest::newRow("clipping_mask clipped") << u"mask/clipping_mask.psd"_s << u"Clipped Layer"_s << true << Reasons(QPsdLayerBake::Clipping) << 0;
    QTest::newRow("clipping_mask base") << u"mask/clipping_mask.psd"_s << u"Base Layer"_s << false << none << 0;
    QTest::newRow("clipping_chain 1") << u"mask/clipping_chain.psd"_s << u"Clipped 1"_s << true << Reasons(QPsdLayerBake::Clipping) << 0;
    QTest::newRow("clipping_chain 2") << u"mask/clipping_chain.psd"_s << u"Clipped 2"_s << true << Reasons(QPsdLayerBake::Clipping) << 0;
    QTest::newRow("mask") << u"mask/mask.psd"_s << u"Masked Layer"_s << true << Reasons(QPsdLayerBake::LayerMask) << 0;
    QTest::newRow("group blend_multiply") << u"group/blend_multiply.psd"_s << u"Multiply Group"_s << true << Reasons(QPsdLayerBake::GroupBlendMode) << 0;
    QTest::newRow("group blend_multiply child") << u"group/blend_multiply.psd"_s << u"Content"_s << false << none << 0;
    QTest::newRow("group opacity") << u"group/opacity.psd"_s << u"Semi-transparent Group"_s << false << none << 0;
    QTest::newRow("satin") << u"effect/satin.psd"_s << u"Satin"_s << true << Reasons(QPsdLayerBake::Effect) << int(Caps::Satin);
    QTest::newRow("inner_glow_center") << u"effect/inner_glow_center.psd"_s << u"Inner Glow Center"_s << true << Reasons(QPsdLayerBake::Effect) << int(Caps::InnerGlow);
    QTest::newRow("color_overlay_blendmode") << u"effect/color_overlay_blendmode.psd"_s << u"ColorOverlayBlend"_s << true
                                             << Reasons(QPsdLayerBake::Effect) << int(Caps::ColorOverlay);
    QTest::newRow("multiple_effects") << u"effect/multiple_effects.psd"_s << u"MultiEffect"_s << true << Reasons(QPsdLayerBake::Effect)
                                      << int(Caps::DropShadow | Caps::ColorOverlay | Caps::Stroke);
    QTest::newRow("effects disabled") << u"effect/disabled.psd"_s << u"WithDisabledEffect"_s << false << none << 0;
}

void tst_QPsdExporterBake::decision()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(bool, bake);
    QFETCH(Reasons, reasons);
    QFETCH(int, effects);

    const auto doc = load(file);
    const QModelIndex index = findLayer(doc->model, layer);
    QVERIFY2(index.isValid(), qPrintable(layer));

    // A target that expresses nothing beyond Normal blending
    const auto decision = QPsdLayerBake::decide(&doc->model, index, Caps());
    QCOMPARE(decision.bake, bake);
    QCOMPARE(decision.reasons, reasons);
    QCOMPARE(decision.effects.toInt(), effects);
    QCOMPARE(decision.why.isEmpty(), !bake);
}

void tst_QPsdExporterBake::nativeCapabilities_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<Caps>("caps");

    Caps overlay;
    overlay.blendModes = { QPsdBlend::Overlay };
    QTest::newRow("native overlay") << u"blend_mode/overlay.psd"_s << u"Overlay Layer"_s << overlay;

    Caps groupMultiply;
    groupMultiply.groupBlendModes = { QPsdBlend::Multiply };
    QTest::newRow("native group multiply") << u"group/blend_multiply.psd"_s << u"Multiply Group"_s << groupMultiply;

    Caps adjustments;
    adjustments.adjustments = true;
    QTest::newRow("native adjustments") << u"adjustment/invert.psd"_s << u"Invert 1"_s << adjustments;

    Caps clipping;
    clipping.clipping = true;
    QTest::newRow("native clipping") << u"mask/clipping_mask.psd"_s << u"Clipped Layer"_s << clipping;

    Caps masks;
    masks.layerMasks = true;
    QTest::newRow("native layer masks") << u"mask/mask.psd"_s << u"Masked Layer"_s << masks;

    Caps satin;
    satin.effects = Caps::Satin;
    QTest::newRow("native satin") << u"effect/satin.psd"_s << u"Satin"_s << satin;

    Caps overlayMode;
    overlayMode.effects = Caps::ColorOverlay;
    overlayMode.overlayBlendModes = { QPsdBlend::Overlay };
    QTest::newRow("native overlay blend in color overlay") << u"effect/color_overlay_blendmode.psd"_s << u"ColorOverlayBlend"_s << overlayMode;
}

void tst_QPsdExporterBake::nativeCapabilities()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(Caps, caps);

    const auto doc = load(file);
    const QModelIndex index = findLayer(doc->model, layer);
    QVERIFY(index.isValid());
    QVERIFY(QPsdLayerBake::decide(&doc->model, index, Caps()).bake);
    const auto decision = QPsdLayerBake::decide(&doc->model, index, caps);
    QVERIFY2(!decision.bake, qPrintable(decision.why));
}

void tst_QPsdExporterBake::notBaked_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<int>("hint");

    QTest::newRow("hidden layer") << u"layer/hidden.psd"_s << u"Hidden Layer"_s << -1;
    QTest::newRow("merged hint") << u"blend_mode/overlay.psd"_s << u"Overlay Layer"_s << int(QPsdExporterTreeItemModel::ExportHint::Merged);
    QTest::newRow("skip hint") << u"blend_mode/overlay.psd"_s << u"Overlay Layer"_s << int(QPsdExporterTreeItemModel::ExportHint::Skip);
    QTest::newRow("child of hidden group") << u"group/blend_multiply.psd"_s << u"Content"_s << -2;
}

void tst_QPsdExporterBake::notBaked()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(int, hint);

    const auto doc = load(file);
    const QModelIndex index = findLayer(doc->model, layer);
    QVERIFY(index.isValid());
    if (hint >= 0) {
        auto h = doc->model.layerHint(index);
        h.type = QPsdExporterTreeItemModel::ExportHint::Type(hint);
        doc->model.setLayerHint(index, h);
    } else if (hint == -2) {
        // Hide the parent group through its export hint
        auto h = doc->model.layerHint(index.parent());
        h.visible = false;
        doc->model.setLayerHint(index.parent(), h);
    }
    const auto decision = QPsdLayerBake::decide(&doc->model, index, Caps());
    QVERIFY2(!decision.bake, qPrintable(decision.why));
    if (hint == -2) {
        // The hidden group itself is not baked either
        QVERIFY(!QPsdLayerBake::decide(&doc->model, index.parent(), Caps()).bake);
    }
}

void tst_QPsdExporterBake::bakedPixels_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QRect>("rect");

    // Expected rects come from the layer geometry stored in the PSD
    QTest::newRow("overlay") << u"blend_mode/overlay.psd"_s << u"Overlay Layer"_s << QRect(0, 0, 200, 200);
    QTest::newRow("screen") << u"blend_mode/screen.psd"_s << u"Screen Layer"_s << QRect(0, 0, 200, 200);
    QTest::newRow("invert") << u"adjustment/invert.psd"_s << u"Invert 1"_s << QRect(0, 0, 200, 200);
    QTest::newRow("threshold") << u"adjustment/threshold.psd"_s << u"Threshold 1"_s << QRect(0, 0, 200, 200);
    // A clipped adjustment only changes its clip base (TopContent, 50,50 100x100)
    QTest::newRow("clipped adjustment") << u"adjustment/clipped.psd"_s << u"Brightness/Contrast 1"_s << QRect(50, 50, 100, 100);
    // The adjustment's mask reveals the right half only
    QTest::newRow("masked adjustment") << u"adjustment/with_mask.psd"_s << u"Brightness/Contrast 1"_s << QRect(100, 0, 100, 200);
    // Clipped layers are limited to their base layer's pixels
    QTest::newRow("clipping_mask") << u"mask/clipping_mask.psd"_s << u"Clipped Layer"_s << QRect(50, 50, 100, 100);
    QTest::newRow("clipping_chain 1") << u"mask/clipping_chain.psd"_s << u"Clipped 1"_s << QRect(40, 40, 120, 120);
    QTest::newRow("clipping_chain 2") << u"mask/clipping_chain.psd"_s << u"Clipped 2"_s << QRect(40, 40, 120, 60);
    QTest::newRow("mask") << u"mask/mask.psd"_s << u"Masked Layer"_s << QRect(50, 50, 100, 100);
    QTest::newRow("group blend_multiply") << u"group/blend_multiply.psd"_s << u"Multiply Group"_s << QRect(0, 0, 200, 200);
    QTest::newRow("satin") << u"effect/satin.psd"_s << u"Satin"_s << QRect(0, 0, 200, 200);
    QTest::newRow("inner_glow_center") << u"effect/inner_glow_center.psd"_s << u"Inner Glow Center"_s << QRect(20, 20, 160, 160);
    QTest::newRow("color_overlay_blendmode") << u"effect/color_overlay_blendmode.psd"_s << u"ColorOverlayBlend"_s << QRect(0, 0, 200, 200);
}

void tst_QPsdExporterBake::bakedPixels()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(QRect, rect);

    const auto doc = load(file);
    const QModelIndex index = findLayer(doc->model, layer);
    QVERIFY(index.isValid());
    const QImage merged = doc->gui.mergedImage().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!merged.isNull());

    const auto result = QPsdLayerBake::bake(&doc->model, index, Caps());
    QVERIFY(!result.isNull());
    QCOMPARE(result.rect, rect);
    QCOMPARE(result.image.size(), rect.size());
    QCOMPARE(result.coverage.size(), rect.size());
    QVERIFY2(result.exact, qPrintable(result.inexactReason));
    QVERIFY(result.inexactReason.isEmpty());

    // Inside the coverage the bake is the merged Image Data, outside it is
    // transparent
    int covered = 0;
    for (int y = 0; y < rect.height(); ++y) {
        for (int x = 0; x < rect.width(); ++x) {
            const QRgb baked = result.image.pixel(x, y);
            if (qGray(result.coverage.pixel(x, y)) > 0) {
                ++covered;
                if (baked != merged.pixel(rect.x() + x, rect.y() + y))
                    QFAIL(qPrintable(u"pixel %1,%2 differs from the merged image"_s.arg(rect.x() + x).arg(rect.y() + y)));
            } else if (qAlpha(baked) != 0) {
                QFAIL(qPrintable(u"pixel %1,%2 outside the coverage is not transparent"_s.arg(rect.x() + x).arg(rect.y() + y)));
            }
        }
    }
    QVERIFY(covered > 0);

    // Painting each baked layer at its z-position over the plain rasters of
    // the other layers reproduces the merged Image Data
    bool reconstructible = false;
    const QImage rendered = reconstruct(doc->model, Caps(), &reconstructible);
    QVERIFY(reconstructible);
    QCOMPARE(maxDifference(rendered, merged), 0);
}

void tst_QPsdExporterBake::exactness()
{
    // The inner group of nested_groups_blend sits in a group that blends
    // with Screen: its bake alone is not the final appearance
    {
        const auto doc = load(u"group/nested_groups_blend.psd"_s);
        const QModelIndex inner = findLayer(doc->model, u"Inner"_s);
        QVERIFY(inner.isValid());
        const auto result = QPsdLayerBake::bake(&doc->model, inner, Caps());
        QVERIFY(!result.isNull());
        QVERIFY(!result.exact);
        QVERIFY(result.inexactReason.contains(u"Outer"_s));
        const QModelIndex outer = findLayer(doc->model, u"Outer"_s);
        QVERIFY(QPsdLayerBake::bake(&doc->model, outer, Caps()).exact);
    }

    // clipping_chain: "Clipped 2" overlaps "Clipped 1" from above; it is
    // baked too (or, for a target that clips natively, an opaque Normal
    // layer), so it repaints the same final pixels and the bake stays exact
    {
        const auto doc = load(u"mask/clipping_chain.psd"_s);
        const QModelIndex below = findLayer(doc->model, u"Clipped 1"_s);
        QVERIFY(QPsdLayerBake::bake(&doc->model, below, Caps()).exact);
        Caps clipping;
        clipping.clipping = true;
        QVERIFY(QPsdLayerBake::bake(&doc->model, below, clipping).exact);
    }

    // A translucent layer exported natively above the bake paints over it
    // again: the bake is not exact
    {
        const auto doc = load(u"blend_mode/opacity_fill_blend_combined.psd"_s);
        const QModelIndex base = findLayer(doc->model, u"Base"_s);
        QVERIFY(base.isValid());
        QVERIFY(QPsdLayerBake::bake(&doc->model, base, Caps()).exact);
        Caps overlay;
        overlay.blendModes = { QPsdBlend::Overlay };
        const auto result = QPsdLayerBake::bake(&doc->model, base, overlay);
        QVERIFY(!result.isNull());
        QVERIFY(!result.exact);
        QVERIFY(result.inexactReason.contains(u"Combined"_s));
    }

    // An unsupported drop shadow widens the coverage by its reach; a target
    // that draws drop shadows keeps the coverage to the layer's pixels
    {
        const auto doc = load(u"effect/multiple_effects.psd"_s);
        const QModelIndex layer = findLayer(doc->model, u"MultiEffect"_s);
        QVERIFY(layer.isValid());
        const QRect layerRect = doc->model.layerItem(layer)->rect();
        const auto wide = QPsdLayerBake::bake(&doc->model, layer, Caps());
        QVERIFY(wide.rect.contains(layerRect));
        QVERIFY(wide.rect != layerRect);
        Caps outer;
        outer.effects = Caps::DropShadow | Caps::Stroke | Caps::OuterGlow;
        const auto tight = QPsdLayerBake::bake(&doc->model, layer, outer);
        QCOMPARE(tight.rect, layerRect);
    }
}

void tst_QPsdExporterBake::fullyHiddenLayer()
{
    // An everywhere-hidden (inverted) mask: the decision bakes the masked
    // layer, but it covers nothing, so there is no raster to save
    const auto doc = load(u"mask/mask_inverted.psd"_s);
    const QModelIndex index = findLayer(doc->model, u"MaskInverted"_s);
    QVERIFY(index.isValid());
    QVERIFY(QPsdLayerBake::decide(&doc->model, index, Caps()).bake);
    QVERIFY(QPsdLayerBake::bake(&doc->model, index, Caps()).isNull());
}

void tst_QPsdExporterBake::bakedFileName_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<quint32>("id");
    QTest::addColumn<QString>("expected");

    QTest::newRow("words") << u"Overlay Layer"_s << 3u << u"overlay_layer_baked.png"_s;
    QTest::newRow("camel") << u"ColorOverlayBlend"_s << 3u << u"color_overlay_blend_baked.png"_s;
    QTest::newRow("punctuation") << u"Brightness/Contrast 1"_s << 3u << u"brightness_contrast_1_baked.png"_s;
    QTest::newRow("unicode only") << u"レイヤー"_s << 7u << u"layer_7_baked.png"_s;
    QTest::newRow("empty") << QString() << 0u << u"layer_0_baked.png"_s;
}

void tst_QPsdExporterBake::bakedFileName()
{
    QFETCH(QString, name);
    QFETCH(quint32, id);
    QFETCH(QString, expected);
    QCOMPARE(QPsdLayerBake::bakedFileName(name, id), expected);
}

void tst_QPsdExporterBake::save()
{
    const auto doc = load(u"blend_mode/overlay.psd"_s);
    const QModelIndex index = findLayer(doc->model, u"Overlay Layer"_s);
    const auto result = QPsdLayerBake::bake(&doc->model, index, Caps());
    QVERIFY(!result.isNull());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QPsdImageStore store(QDir(dir.path()), u"images"_s);
    const QString name = QPsdLayerBake::save(store, u"Overlay Layer"_s, result);
    QCOMPARE(name, u"overlay_layer_baked.png"_s);
    const QString path = QDir(dir.path()).filePath(u"images/"_s + name);
    QVERIFY(QFile::exists(path));
    QImage saved(path);
    QCOMPARE(saved.convertToFormat(QImage::Format_ARGB32), result.image);

    // The same raster again maps to the same file
    QCOMPARE(QPsdLayerBake::save(store, u"Overlay Layer"_s, result), name);

    // Scaled output (exporters with image scaling)
    const QString half = QPsdLayerBake::save(store, u"Overlay Layer"_s, result, 0, result.rect.size() / 2);
    QVERIFY(!half.isEmpty());
    QVERIFY(half != name);
    QCOMPARE(QImage(QDir(dir.path()).filePath(u"images/"_s + half)).size(), result.rect.size() / 2);

    // Nothing to save for a null result
    QVERIFY(QPsdLayerBake::save(store, u"Overlay Layer"_s, QPsdLayerBake::Result()).isEmpty());
}

QTEST_MAIN(tst_QPsdExporterBake)
#include "tst_psdexporter_bake.moc"
