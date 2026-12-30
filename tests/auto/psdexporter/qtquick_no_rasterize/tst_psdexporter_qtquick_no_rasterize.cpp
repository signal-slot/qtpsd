// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// No-rasterization policy (owner, 2026-12-23) for the QtQuick exporter, on
// Photoshop-authored psd-zoo files. What Qt Quick cannot draw natively stays
// unsupported: the element is kept, only the attribute is omitted, and the
// omission is reported as layer name + attribute. No image stands in for a
// text, shape, fill, gradient, stroke, effect or blend.
//
// Per file and effect mode (QtQuick and QtQuick NoGPU) the test asserts:
//  1. every image file written maps to an allowed kind: a pixel (image) layer
//     or its linked image, a pattern image of a layer with a pattern fill,
//     stroke or overlay, the LUT/weight image of an adjustment layer, the merged
//     image of a PSD without layers, the raster mask of a layer (applied at
//     runtime). A mask image must be that mask and nothing else: the size of
//     the mask's rectangle and the decoded values as alpha (scaled by the
//     mask's density) on black. The partly masked pixels of an image layer it
//     belongs to must get the mask exactly once: from the layer's own PNG or
//     from the runtime mask, not from both and not from neither;
//  2. text layers stay Text items and shape layers stay native shapes (the
//     exported QML still carries them);
//  3. the omissions the exporter reports name an existing layer.
//
// The PNG of a masked image layer has the mask multiplied into its alpha. The
// MultiEffect mask on top of it is a step at alpha 0 (its default thresholds):
// it hides only what the PNG hides already. tst_psdexporter_qtquick_mask_once
// compares the resulting pixels with Photoshop's.
// The PSDs are only read; the expected facts come from what qtpsd decodes of
// Photoshop-authored files, never from a third-party PSD reader.

#include "policyassert.h"

#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/QPsdImageLayerItem>

#include <QtCore/QFileInfo>
#include <QtCore/QSet>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PA = PolicyAssert;

// Exposes the protected file-name helper the exporters save images with
class Namer : public QPsdExporterPlugin
{
public:
    int priority() const override { return 0; }
    QString name() const override { return {}; }
    ExportType exportType() const override { return ExportType(0); }
    bool exportTo(const QPsdExporterTreeItemModel *, const QString &, const ExportConfig &) const override
    {
        return false;
    }
    static QString fileName(const QString &name, const QString &format = u"PNG"_s,
                            const QByteArray &uniqueId = {})
    {
        return imageFileName(name, format, uniqueId);
    }
};

struct LayerFacts
{
    QString name;
    QPsdAbstractLayerItem::Type type;
    bool linked = false;
    QString linkedName;
    QByteArray linkedId;
    QString linkedType;
    bool pattern = false;   // pattern fill, pattern stroke or pattern overlay
    QStringList patternIds;
    bool hasEffects = false;
    bool pathShape = false;
    bool hasPath = false;
    QString text;
    QImage mask;            // raster layer mask as qtpsd decodes it, or null
    QSize maskSize;         // size of the mask's rectangle
    int maskDensity = 255;
    QPoint maskTopLeft;
    int maskDefaultColor = 255;
    QRect rect;             // layer rectangle
    QImage image;           // the layer's own picture (image layers)
};

class tst_QtQuickNoRasterize : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void imagesAreAllowedKinds_data();
    void imagesAreAllowedKinds();
    void elementsStayNative_data();
    void elementsStayNative();
    void omissionsAreReported_data();
    void omissionsAreReported();
    void knownOmissionsAreReported_data();
    void knownOmissionsAreReported();

private:
    struct Doc {
        bool ok = false;
        QList<LayerFacts> layers;
        QSet<QString> names;
    };
    static void collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                        QList<LayerFacts> *out);
    static Doc inspect(const QString &psd);
    static bool imageAllowed(const QString &dir, const QString &file, const Doc &doc, QString *why);
    static bool isRasterMask(const QString &dir, const QString &file, const LayerFacts &l,
                             QString *why);

    QString m_zoo;
};

// Representative Photoshop-authored files: text, shapes with gradient and
// pattern strokes, effects, blend modes, groups and masks.
static const char *const files[] = {
    "text/single_text_layer.psd", "text/faux_bold.psd", "text/all_caps.psd",
    "text/small_caps.psd", "text/tracking.psd", "text/horizontal_scale.psd",
    "text/vertical_scale.psd", "text/rotated.psd", "text/vertical.psd",
    "text/emoji.psd", "text/underline.psd", "text/mixed_styles.psd",
    "text/drop_shadow.psd", "text/with_effect.psd", "text/list_bullet.psd",
    "text/rasterized.psd",
    "shape/gradient_fill.psd", "shape/stroke_gradient.psd",
    "shape/stroke_gradient_perceptual.psd", "shape/stroke_pattern_angle.psd",
    "shape/pattern_fill_angle.psd", "shape/vector_stroke.psd", "shape/no_fill.psd",
    "shape/ellipse.psd", "shape/path_bezier.psd",
    "effect/color_overlay.psd", "effect/satin.psd", "effect/inner_glow.psd",
    "effect/inner_glow_center.psd", "effect/outer_glow.psd", "effect/stroke_effect.psd",
    "effect/stroke_gradient.psd", "effect/gradient_overlay.psd",
    "effect/multiple_effects.psd", "effect/drop_shadow_knockout.psd",
    "effect/knockout_deep.psd", "effect/pattern_overlay_angle.psd",
    "blend_mode/dissolve.psd", "blend_mode/multiply.psd", "blend_mode/color.psd",
    "blend_mode/hardmix.psd", "blend_mode/vividlight.psd",
    "group/passthrough.psd", "group/nested_groups_blend.psd", "group/with_vector_mask.psd",
    "group/blend_clipped.psd",
    "mask/multiple_masks.psd", "mask/density.psd", "mask/feather.psd",
    "mask/mask_inverted.psd", "psb/layer_mask.psb",
};

// Of the files above, those with a layer mask that is not a plain rectangle
// clip, so the export writes it as a mask image.
static const char *const maskImageFiles[] = {
    "mask/density.psd", "mask/feather.psd", "mask/mask_inverted.psd",
    "psb/layer_mask.psb", // the mask of a gradient fill layer
};

void tst_QtQuickNoRasterize::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/text/single_text_layer.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickNoRasterize::collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                                     QList<LayerFacts> *out)
{
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex idx = model.index(r, 0, parent);
        const auto *item = model.layerItem(idx);
        if (item) {
            LayerFacts f;
            f.name = item->name();
            f.type = item->type();
            f.mask = item->layerMask();
            f.maskSize = item->layerMaskRect().size();
            f.maskDensity = item->layerMaskDensity();
            f.maskTopLeft = item->layerMaskRect().topLeft();
            f.maskDefaultColor = item->layerMaskDefaultColor();
            f.rect = item->rect();
            f.hasEffects = !item->effects().isEmpty() || !item->dropShadow().isEmpty()
                    || item->border();
            f.pattern = item->patternFill() != nullptr;
            if (item->patternFill())
                f.patternIds << item->patternFill()->patternID();
            if (item->border() && item->border()->patternFill()) {
                f.pattern = true;
                f.patternIds << item->border()->patternFill()->patternID();
            }
            if (item->type() == QPsdAbstractLayerItem::Image) {
                const auto *image = static_cast<const QPsdImageLayerItem *>(item);
                const auto linked = image->linkedFile();
                f.image = linked.type.isEmpty() ? image->image() : image->linkedImage();
                if (!linked.type.isEmpty()) {
                    f.linked = true;
                    f.linkedName = linked.name;
                    f.linkedId = linked.uniqueId;
                    f.linkedType = QString::fromLatin1(linked.type.trimmed());
                }
            } else if (item->type() == QPsdAbstractLayerItem::Shape) {
                const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
                if (!shape->vscgPatternId().isEmpty() || !shape->strokePatternId().isEmpty())
                    f.pattern = true;
                f.patternIds << shape->vscgPatternId() << shape->strokePatternId();
                f.hasPath = shape->pathInfo().type != QPsdAbstractLayerItem::PathInfo::None;
            } else if (item->type() == QPsdAbstractLayerItem::Text) {
                const auto *text = static_cast<const QPsdTextLayerItem *>(item);
                // Runs of different styles are separate Text items: keep the first
                for (const auto &run : text->runs()) {
                    if (!run.text.trimmed().isEmpty()) {
                        f.text = run.text;
                        break;
                    }
                }
            }
            out->append(f);
        }
        collect(model, idx, out);
    }
}

tst_QtQuickNoRasterize::Doc tst_QtQuickNoRasterize::inspect(const QString &psd)
{
    Doc d;
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    collect(model, QModelIndex(), &d.layers);
    for (const auto &l : d.layers)
        d.names.insert(l.name.isEmpty() ? QString() : l.name);
    d.ok = true;
    return d;
}

// Strips the de-duplication counter of QPsdImageStore ("name_1.png")
static QString stripCounter(const QString &base)
{
    static const QRegularExpression re(u"_\\d+$"_s);
    QString b = base;
    b.remove(re);
    return b;
}

// How the QML applies the mask image: Soft scales the layer by the mask's
// alpha, Step only hides the pixels where that alpha is 0 (MultiEffect with
// its default mask thresholds), None is no mask effect at all.
enum class RuntimeMask { None, Step, Soft };

static RuntimeMask runtimeMask(const QString &qml, const QString &file)
{
    const qsizetype source = qml.indexOf(u"source: \""_s + file + u'"');
    if (source < 0)
        return RuntimeMask::None;
    // The mask image is a child of the _rmask_N item the effect refers to
    static const QRegularExpression idRe(u"id: (_rmask_\\d+)\\n"_s);
    QRegularExpressionMatch id;
    if (qml.lastIndexOf(idRe, source, &id) < 0)
        return RuntimeMask::None;
    static const QRegularExpression effectRe(u"layer\\.effect: ([\\w.]+) \\{([^{}]*)\\}"_s);
    for (const auto &effect : effectRe.globalMatch(qml)) {
        if (!effect.captured(2).contains(u"maskSource: "_s + id.captured(1) + u'\n'))
            continue;
        const bool step = effect.captured(1) == u"MultiEffect"_s
            && !effect.captured(2).contains(u"maskThreshold"_s)
            && !effect.captured(2).contains(u"maskSpread"_s);
        return step ? RuntimeMask::Step : RuntimeMask::Soft;
    }
    return RuntimeMask::None;
}

// Whether the file is the raster mask of layer l and nothing else, and the
// partly masked pixels of an image layer get it exactly once, from the layer's
// own image or at runtime.
bool tst_QtQuickNoRasterize::isRasterMask(const QString &dir, const QString &file,
                                          const LayerFacts &l, QString *why)
{
    const QImage written = QImage(dir + u'/' + file).convertToFormat(QImage::Format_ARGB32);
    if (written.isNull()) {
        *why = u"mask image of '%1' does not load"_s.arg(l.name);
        return false;
    }
    if (written.size() != l.maskSize || written.size() != l.mask.size()) {
        *why = u"mask image of '%1' is %2x%3, the mask rectangle is %4x%5"_s.arg(l.name)
                .arg(written.width()).arg(written.height())
                .arg(l.maskSize.width()).arg(l.maskSize.height());
        return false;
    }
    const QImage mask = l.mask.convertToFormat(QImage::Format_Grayscale8);
    // Density is how much of the mask's hiding applies
    const auto coverage = [&](int value) { return 255 - l.maskDensity * (255 - value) / 255; };
    for (int y = 0; y < mask.height(); ++y) {
        for (int x = 0; x < mask.width(); ++x) {
            const int alpha = coverage(mask.constScanLine(y)[x]);
            const QRgb pixel = written.pixel(x, y);
            if (pixel != qRgba(0, 0, 0, alpha)) {
                *why = u"mask image of '%1' at %2,%3 is %4, expected alpha %5 on black"_s
                        .arg(l.name).arg(x).arg(y).arg(pixel, 8, 16, QChar(u'0')).arg(alpha);
                return false;
            }
        }
    }
    if (l.type != QPsdAbstractLayerItem::Image)
        return true;

    const QString own = u"images/"_s + (l.linked
            ? Namer::fileName(l.linkedName, l.linkedType, l.linkedId) : Namer::fileName(l.name));
    const QImage layer = QImage(dir + u'/' + own).convertToFormat(QImage::Format_ARGB32);
    const QImage source = l.image.convertToFormat(QImage::Format_ARGB32);
    if (layer.isNull() || layer.size() != source.size()) {
        *why = u"no image %1 of the size of the masked layer '%2'"_s.arg(own, l.name);
        return false;
    }
    bool unmasked = true, masked = true;
    for (int y = 0; y < layer.height(); ++y) {
        for (int x = 0; x < layer.width(); ++x) {
            const QPoint inMask = l.rect.topLeft() + QPoint(x, y) - l.maskTopLeft;
            const int value = mask.valid(inMask) ? mask.constScanLine(inMask.y())[inMask.x()]
                                                 : l.maskDefaultColor;
            const int alpha = qAlpha(source.pixel(x, y));
            unmasked = unmasked && qAlpha(layer.pixel(x, y)) == alpha;
            masked = masked && qAlpha(layer.pixel(x, y)) == alpha * coverage(value) / 255;
        }
    }
    // Both when the mask hides nothing of the layer: nothing to apply twice
    if (unmasked && masked)
        return true;
    if (unmasked || masked) {
        const RuntimeMask runtime = runtimeMask(PA::readGeneratedCode(dir), file);
        if (masked && runtime == RuntimeMask::Soft) {
            *why = u"%1 (layer '%2') has the mask in its alpha and the QML applies it again"_s
                    .arg(own, l.name);
            return false;
        }
        if (unmasked && runtime != RuntimeMask::Soft) {
            *why = u"neither %1 (layer '%2') nor the QML applies the partial coverage of the mask"_s
                    .arg(own, l.name);
            return false;
        }
        return true;
    }
    *why = u"alpha of %1 is neither that of layer '%2' nor that with its mask applied"_s
            .arg(own, l.name);
    return false;
}

bool tst_QtQuickNoRasterize::imageAllowed(const QString &dir, const QString &file, const Doc &doc,
                                          QString *why)
{
    const QFileInfo fi(file);
    const QString base = fi.completeBaseName();
    if (doc.layers.isEmpty()) {
        *why = u"merged image of a PSD without layers"_s;
        return fi.fileName().startsWith(u"merged"_s);
    }
    const auto matches = [&](const QString &expectedFile) {
        const QFileInfo e(expectedFile);
        return base == e.completeBaseName() || stripCounter(base) == e.completeBaseName();
    };
    // A raster mask, checked pixel by pixel; several layers may share a name
    QString maskFailure;
    for (const auto &l : doc.layers) {
        if (l.mask.isNull() || !matches(Namer::fileName(l.name + u"_mask"_s)))
            continue;
        if (isRasterMask(dir, file, l, &maskFailure)) {
            *why = u"raster mask of '%1'"_s.arg(l.name);
            return true;
        }
    }
    for (const auto &l : doc.layers) {
        switch (l.type) {
        case QPsdAbstractLayerItem::Image:
            if (matches(Namer::fileName(l.name)) || (l.linked
                    && matches(Namer::fileName(l.linkedName, l.linkedType, l.linkedId)))) {
                *why = u"image layer '%1'"_s.arg(l.name);
                return true;
            }
            break;
        case QPsdAbstractLayerItem::Adjustment:
            if (matches(Namer::fileName(l.name + u"_lut"_s))
                    || matches(Namer::fileName(l.name + u"_weight"_s))) {
                *why = u"adjustment image of '%1'"_s.arg(l.name);
                return true;
            }
            break;
        default:
            // The pattern tile is saved once per pattern id as "pattern_<id>"
            if (l.pattern) {
                for (const QString &id : l.patternIds) {
                    if (!id.isEmpty() && matches(Namer::fileName(u"pattern_"_s + id))) {
                        *why = u"pattern tile of '%1'"_s.arg(l.name);
                        return true;
                    }
                }
            }
            break;
        }
    }
    *why = maskFailure.isEmpty() ? u"no allowed source layer"_s : maskFailure;
    return false;
}

void tst_QtQuickNoRasterize::imagesAreAllowedKinds_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("noGpu");
    for (const char *f : files) {
        QTest::newRow(qPrintable(QString::fromLatin1(f) + u" GPU"_s)) << QString::fromLatin1(f) << false;
        QTest::newRow(qPrintable(QString::fromLatin1(f) + u" NoGPU"_s)) << QString::fromLatin1(f) << true;
    }
}

void tst_QtQuickNoRasterize::imagesAreAllowedKinds()
{
    QFETCH(QString, file);
    QFETCH(bool, noGpu);
    const QString psd = m_zoo + u'/' + file;
    QVERIFY(QFileInfo::exists(psd));
    const Doc doc = inspect(psd);
    QVERIFY(doc.ok);

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(noGpu ? PA::QtQuickNoGPU : PA::QtQuick, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    QStringList violations;
    for (const QString &image : r.images) {
        QString why;
        if (!imageAllowed(r.dir, image, doc, &why))
            violations << image + u" ("_s + why + u')';
    }
    QVERIFY2(violations.isEmpty(), qPrintable(u"images with no allowed source: "_s + violations.join(u", "_s)));
    for (const char *masked : maskImageFiles) {
        // The mask check above has something to check on these
        if (file == QLatin1StringView(masked))
            QVERIFY2(!r.images.filter(u"_mask"_s).isEmpty(), "no mask image was written");
    }
}

void tst_QtQuickNoRasterize::elementsStayNative_data()
{
    QTest::addColumn<QString>("file");
    for (const char *f : files)
        QTest::newRow(f) << QString::fromLatin1(f);
}

void tst_QtQuickNoRasterize::elementsStayNative()
{
    QFETCH(QString, file);
    const QString psd = m_zoo + u'/' + file;
    const Doc doc = inspect(psd);
    QVERIFY(doc.ok);
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::QtQuick, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    // Text layers: the exported QML carries the text itself in a Text item
    // (not an Image), shape layers with a path become native shapes.
    int texts = 0, shapes = 0;
    for (const auto &l : doc.layers) {
        if (l.type == QPsdAbstractLayerItem::Text && !l.text.trimmed().isEmpty()) {
            ++texts;
            // The first line is enough; QML string literals escape line breaks
            // and quotes, so compare up to the first special character.
            QString probe = l.text.trimmed().split(QRegularExpression(u"[\\r\\n\\x{2028}\\x{2029}\"\\\\]"_s)).first();
            probe = probe.left(6);
            if (!probe.isEmpty())
                QVERIFY2(r.code.contains(probe),
                         qPrintable(u"text of layer '%1' ('%2') is not in the QML"_s.arg(l.name, probe)));
        }
        shapes += l.type == QPsdAbstractLayerItem::Shape && l.hasPath;
    }
    if (texts) {
        static const QRegularExpression textRe(u"\\b(Text|Label|TextEdit|TextInput)\\s*\\{"_s);
        QVERIFY2(r.code.count(textRe) >= 1,
                 qPrintable(u"no Text item for %1 text layer(s)"_s.arg(texts)));
    }
    if (shapes) {
        static const QRegularExpression nativeShape(u"\\b(Shape|Rectangle|ShapePath)\\s*\\{"_s);
        QVERIFY2(r.code.count(nativeShape) >= 1,
                 qPrintable(u"no native shape for %1 shape layer(s)"_s.arg(shapes)));
    }
    // No Image item points at an image named after a text or shape layer
    for (const QString &image : r.images) {
        const QString base = stripCounter(QFileInfo(image).completeBaseName());
        for (const auto &l : doc.layers) {
            if (l.type == QPsdAbstractLayerItem::Text)
                QVERIFY2(base != QFileInfo(Namer::fileName(l.name)).completeBaseName(),
                         qPrintable(u"text layer '%1' written as image %2"_s.arg(l.name, image)));
        }
    }
}

void tst_QtQuickNoRasterize::omissionsAreReported_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("noGpu");
    for (const char *f : files) {
        QTest::newRow(qPrintable(QString::fromLatin1(f) + u" GPU"_s)) << QString::fromLatin1(f) << false;
        QTest::newRow(qPrintable(QString::fromLatin1(f) + u" NoGPU"_s)) << QString::fromLatin1(f) << true;
    }
}

void tst_QtQuickNoRasterize::omissionsAreReported()
{
    QFETCH(QString, file);
    QFETCH(bool, noGpu);
    const QString psd = m_zoo + u'/' + file;
    const Doc doc = inspect(psd);
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(noGpu ? PA::QtQuickNoGPU : PA::QtQuick, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    // Every report line names a layer of the document and a non-empty attribute
    for (const auto &e : r.unsupported) {
        QVERIFY2(!e.second.trimmed().isEmpty(), qPrintable(u"empty attribute for '%1'"_s.arg(e.first)));
        const bool known = doc.names.contains(e.first) || e.first.startsWith(u"<unnamed layer"_s);
        QVERIFY2(known, qPrintable(u"report names unknown layer '%1' (%2)"_s.arg(e.first, e.second)));
    }
}

void tst_QtQuickNoRasterize::knownOmissionsAreReported_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("noGpu");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("attribute");
    const auto row = [](const char *file, bool noGpu, const char *layer, const char *attribute) {
        QTest::newRow(qPrintable(QString::fromLatin1(file) + (noGpu ? u" NoGPU "_s : u" GPU "_s)
                                 + QString::fromLatin1(attribute)))
            << QString::fromLatin1(file) << noGpu << QString::fromLatin1(layer)
            << QString::fromLatin1(attribute);
    };
    // Outer glow and gradient overlay on these files are omitted in both modes.
    for (bool noGpu : { false, true }) {
        row("effect/outer_glow.psd", noGpu, "Outer Glow Layer", "outer glow effect");
        row("effect/gradient_overlay.psd", noGpu, "Gradient Overlay Target", "gradient overlay effect");
    }
    // Drawn natively with a shader (satin, inner glow, Dissolve) or a tiled
    // ShaderEffectSource (pattern paint) outside NoGPU, so only NoGPU omits
    // and reports these.
    row("effect/satin.psd", true, "Satin", "satin effect");
    row("effect/inner_glow.psd", true, "Inner Glow Layer", "inner glow effect");
    row("effect/inner_glow_center.psd", true, "Inner Glow Center", "inner glow effect");
    row("effect/pattern_overlay_angle.psd", true, "Rectangle 1", "pattern overlay effect");
    row("shape/stroke_pattern_angle.psd", true, "Ellipse 1", "pattern stroke");
    row("shape/pattern_fill_angle.psd", true, "Ellipse 1", "pattern fill");
    row("blend_mode/dissolve.psd", true, "Dissolve Layer", "blend mode Dissolve");
    row("effect/color_overlay.psd", true, "Color Overlay Layer", "color overlay effect");
    row("effect/multiple_effects.psd", true, "MultiEffect", "drop shadow effect");
    row("effect/drop_shadow_knockout.psd", true, "KnockoutShadow", "drop shadow effect");
    row("text/with_effect.psd", true, "STYLED", "drop shadow effect");
    row("blend_mode/multiply.psd", true, "Multiply Layer", "blend mode Multiply");
    row("blend_mode/vividlight.psd", true, "Vivid Light Layer", "blend mode VividLight");
    row("group/nested_groups_blend.psd", true, "Outer", "group blend mode Screen");
}

void tst_QtQuickNoRasterize::knownOmissionsAreReported()
{
    QFETCH(QString, file);
    QFETCH(bool, noGpu);
    QFETCH(QString, layer);
    QFETCH(QString, attribute);
    const QString psd = m_zoo + u'/' + file;
    const Doc doc = inspect(psd);
    // The layer is in the Photoshop file (elementsStayNative() checks that its
    // element is kept)
    QVERIFY2(doc.names.contains(layer), qPrintable(u"no layer '%1' in %2"_s.arg(layer, file)));
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(noGpu ? PA::QtQuickNoGPU : PA::QtQuick, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(PA::isReported(r.unsupported, layer, attribute),
             qPrintable(u"not reported: %1 / %2"_s.arg(layer, attribute)));
}

QTEST_MAIN(tst_QtQuickNoRasterize)
#include "tst_psdexporter_qtquick_no_rasterize.moc"
