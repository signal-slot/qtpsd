// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// No-rasterization policy (owner, 2026-12-23) for the QtQuick exporter, on
// Photoshop-authored psd-zoo files. What Qt Quick cannot draw natively stays
// unsupported: the element is kept, only the attribute is omitted, and the
// omission is reported as layer name + attribute. No image stands in for a
// text, shape, fill, gradient, stroke, effect or blend.
//
// Per file and effect mode (QtQuick and QtQuick NoGPU) the test asserts:
//  1. every image file written maps to an allowed kind, and its content is what
//     that kind holds (a file name alone allows nothing):
//      - a pixel (image) layer or its linked image: the layer's own pixels,
//        with at most its fill opacity and raster mask in the alpha;
//      - a pattern tile: the pattern of that id as decoded from the file, at
//        its own size;
//      - a LUT: the lookup table of a Curves or Gradient Map adjustment
//        (256x1) or of a diamond gradient fill (one row, one texel per entry
//        of the decoded ramp), whatever the size of the layer;
//      - an adjustment weight: the canvas-sized raster mask and clipping-base
//        coverage of that adjustment;
//      - the raster mask of a layer (applied at runtime): the size of the
//        mask's rectangle and the decoded values as alpha (scaled by the
//        mask's density) on black. An image layer has its mask in the alpha of
//        its own PNG and gets no mask image;
//      - the merged image of a PSD without layers.
//     This runs over every PSD/PSB of psd-zoo (export only, nothing is
//     rendered). No psd-zoo file has export hints, so no image is allowed for
//     being marked as one;
//  2. text layers stay Text items and shape layers stay native shapes (the
//     exported QML still carries them);
//  3. the omissions the exporter reports name an existing layer.
//
// 2 and 3 run over a representative list of files.
//
// tst_psdexporter_qtquick_mask_once compares the pixels of masked image layers
// with Photoshop's.
// The PSDs are only read; the expected facts come from what qtpsd decodes of
// Photoshop-authored files, never from a third-party PSD reader.

#include "policyassert.h"

#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/QPsdImageLayerItem>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdFolderLayerItem>
#include <QtPsdGui/qpsdadjustments.h>

#include <QtCore/QDirIterator>
#include <QtCore/QFileInfo>
#include <QtCore/QSet>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <memory>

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
    QImage linkedImage;     // the decoded linked file (image layers), or null
    double fillOpacity = 1.0;   // as saved into the PNG of an image layer
    QList<QRgb> diamondLut;     // ramp of a diamond gradient fill
    const QPsdAbstractLayerItem *item = nullptr;    // owned by Doc::models
    const QPsdAbstractLayerItem *clipBase = nullptr;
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
    struct Models {
        QPsdGuiLayerTreeItemModel gui;
        QPsdExporterTreeItemModel exporter;
    };
    struct Doc {
        bool ok = false;
        std::shared_ptr<Models> models;
        QList<LayerFacts> layers;
        QSet<QString> names;
        QSize canvas;
    };
    static void collect(const Models &models, const QModelIndex &parent,
                        QList<LayerFacts> *out);
    static Doc inspect(const QString &psd);
    static bool imageAllowed(const QString &dir, const QString &file, const Doc &doc, QString *why);
    static bool isImageLayerPicture(const QImage &written, const LayerFacts &l, bool linked);
    static bool isPatternTile(const QImage &written, const QString &id, const Doc &doc);
    static bool isLut(const QImage &written, const LayerFacts &l);
    static bool isWeight(const QImage &written, const LayerFacts &l, const Doc &doc);
    static bool isRasterMask(const QString &dir, const QString &file, const LayerFacts &l,
                             QString *why);
    static bool imageHasMask(const QString &dir, const LayerFacts &l, QString *why);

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

// Of the files above, the one whose layer mask is on a layer other than an
// image layer (a gradient fill) and no plain rectangle clip, so the export
// writes it as a mask image.
static const char *const maskImageFile = "psb/layer_mask.psb";

// Of the files above, those with a masked image layer
static const char *const maskedImageLayerFiles[] = {
    "mask/density.psd", "mask/feather.psd", "mask/mask_inverted.psd",
};

// Every PSD and PSB of psd-zoo, relative to it
static QStringList zooFiles()
{
    const QDir zoo(QStringLiteral(PSD_ZOO_DIR));
    QStringList found;
    QDirIterator it(zoo.path(), { u"*.psd"_s, u"*.psb"_s }, QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
        found << zoo.relativeFilePath(it.next());
    found.sort();
    return found;
}

// Known violations of the policy, both effect modes: the pattern fill layer
// (no vector path) is written as the filled area at layer size instead of the
// pattern tile. Each entry is one rejected image, named as the check reports it.
static const struct {
    const char *file;
    const char *violation;
} knownViolations[] = {
    { "fill/pattern.psd", "images/pattern_fill.png (200x200, no allowed source layer)" },
    { "fill/pattern_angle_0.psd", "images/pattern_fill_1.png (200x200, no allowed source layer)" },
    { "fill/pattern_angle_30.psd", "images/pattern_fill_1.png (200x200, no allowed source layer)" },
    { "fill/pattern_angle_45_scale_50.psd", "images/pattern_fill_1.png (200x200, no allowed source layer)" },
    { "fill/pattern_angle_negative_scale_200.psd", "images/pattern_fill_1.png (200x200, no allowed source layer)" },
    { "psb/pattern_fill.psb", "images/pattern_fill_1.png (200x200, no allowed source layer)" },
};

// Files whose export outside NoGPU writes an image of each content-checked
// kind, so that the checks are known to have something to check
static const struct {
    const char *file;
    const char *image;  // part of the image's path
} writtenImages[] = {
    { "shape/stroke_pattern_angle.psd", "images/pattern_" },
    { "fill/gradient_diamond.psd", "_diamond_lut" },
    { "adjustment/curves.psd", "_lut" },
    { "adjustment/clipped.psd", "_weight" },
};

void tst_QtQuickNoRasterize::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/text/single_text_layer.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickNoRasterize::collect(const Models &models, const QModelIndex &parent,
                                     QList<LayerFacts> *out)
{
    const QPsdExporterTreeItemModel &model = models.exporter;
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex idx = model.index(r, 0, parent);
        const auto *item = model.layerItem(idx);
        if (item) {
            LayerFacts f;
            f.item = item;
            const QModelIndex clipBase = models.gui.clippingMaskIndex(model.mapToSource(idx));
            if (clipBase.isValid())
                f.clipBase = models.gui.layerItem(clipBase);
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
            // The PNG of a layer without effects leaves the fill opacity to QML
            if (f.hasEffects)
                f.fillOpacity = item->fillOpacity();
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
                f.image = image->image();
                if (!linked.type.isEmpty()) {
                    f.linkedImage = image->linkedImage();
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
                const auto gradient = shape->fillGradient();
                if (gradient.type == "Dmnd")
                    f.diamondLut = gradient.lut;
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
        collect(models, idx, out);
    }
}

tst_QtQuickNoRasterize::Doc tst_QtQuickNoRasterize::inspect(const QString &psd)
{
    Doc d;
    d.models = std::make_shared<Models>();
    QPsdExporterTreeItemModel &model = d.models->exporter;
    model.setSourceModel(&d.models->gui);
    model.load(psd);
    collect(*d.models, QModelIndex(), &d.layers);
    // The canvas the exporter uses: the artboards' bounding box, if there are any
    QRect artboards;
    for (int r = 0; r < model.rowCount(); ++r) {
        const auto *item = model.layerItem(model.index(r, 0));
        if (item && item->type() == QPsdAbstractLayerItem::Folder) {
            const QRect rect = static_cast<const QPsdFolderLayerItem *>(item)->artboardRect();
            if (rect.isValid())
                artboards |= rect;
        }
    }
    d.canvas = artboards.isEmpty() ? model.size() : artboards.size();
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

// Whether the file is the raster mask of layer l and nothing else.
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
    return true;
}

// Whether the PNG of the masked image layer l has the mask in its alpha: the
// layer's own alpha times the mask, each applied once.
bool tst_QtQuickNoRasterize::imageHasMask(const QString &dir, const LayerFacts &l, QString *why)
{
    const QImage mask = l.mask.convertToFormat(QImage::Format_Grayscale8);
    const QString own = u"images/"_s + (l.linked
            ? Namer::fileName(l.linkedName, l.linkedType, l.linkedId) : Namer::fileName(l.name));
    const QImage layer = QImage(dir + u'/' + own).convertToFormat(QImage::Format_ARGB32);
    const QImage source = l.image.convertToFormat(QImage::Format_ARGB32);
    if (layer.isNull() || layer.size() != source.size()) {
        *why = u"no image %1 of the size of the masked layer '%2'"_s.arg(own, l.name);
        return false;
    }
    for (int y = 0; y < layer.height(); ++y) {
        for (int x = 0; x < layer.width(); ++x) {
            const QPoint inMask = l.rect.topLeft() + QPoint(x, y) - l.maskTopLeft;
            const int value = mask.valid(inMask) ? mask.constScanLine(inMask.y())[inMask.x()]
                                                 : l.maskDefaultColor;
            const int coverage = 255 - l.maskDensity * (255 - value) / 255;
            const int expected = qAlpha(source.pixel(x, y)) * coverage / 255;
            if (qAlpha(layer.pixel(x, y)) != expected) {
                *why = u"alpha of %1 (layer '%2') at %3,%4 is %5, expected %6"_s.arg(own, l.name)
                        .arg(x).arg(y).arg(qAlpha(layer.pixel(x, y))).arg(expected);
                return false;
            }
        }
    }
    return true;
}

// The alpha of the image layer l at pixel x, y of its picture: its own alpha,
// times its fill opacity and its raster mask, each applied once.
static int layerAlpha(const LayerFacts &l, const QImage &mask, const QRgb source, int x, int y)
{
    int alpha = qAlpha(source);
    if (l.fillOpacity < 1.0)
        alpha = qRound(alpha * l.fillOpacity);
    if (l.mask.isNull())
        return alpha;
    const QPoint inMask = l.rect.topLeft() + QPoint(x, y) - l.maskTopLeft;
    const int value = mask.valid(inMask) ? mask.constScanLine(inMask.y())[inMask.x()]
                                         : l.maskDefaultColor;
    return alpha * (255 - l.maskDensity * (255 - value) / 255) / 255;
}

// Whether the written picture is the image layer's own (or its linked file's)
bool tst_QtQuickNoRasterize::isImageLayerPicture(const QImage &written, const LayerFacts &l,
                                                 bool linked)
{
    const QImage source = (linked ? l.linkedImage : l.image).convertToFormat(QImage::Format_ARGB32);
    if (source.isNull() || written.size() != source.size())
        return false;
    const QImage picture = written.convertToFormat(QImage::Format_ARGB32);
    const QImage mask = l.mask.convertToFormat(QImage::Format_Grayscale8);
    // A linked JPEG is written as JPEG again, which is not lossless
    const bool lossy = linked && (l.linkedType.compare("jpg"_L1, Qt::CaseInsensitive) == 0
                                  || l.linkedType.compare("jpeg"_L1, Qt::CaseInsensitive) == 0);
    const int tolerance = lossy ? 8 : 0;
    qint64 difference = 0;
    for (int y = 0; y < picture.height(); ++y) {
        for (int x = 0; x < picture.width(); ++x) {
            const QRgb a = picture.pixel(x, y);
            const QRgb b = source.pixel(x, y);
            const int alpha = lossy ? 255 : layerAlpha(l, mask, b, x, y);
            if (qAlpha(a) != alpha)
                return false;
            if (alpha == 0)
                continue;
            const int d = qAbs(qRed(a) - qRed(b)) + qAbs(qGreen(a) - qGreen(b))
                    + qAbs(qBlue(a) - qBlue(b));
            if (!lossy && d > 0)
                return false;
            difference += d;
        }
    }
    return difference <= qint64(tolerance) * 3 * picture.width() * picture.height();
}

static bool samePixels(const QImage &written, const QImage &expected)
{
    return !expected.isNull() && written.size() == expected.size()
            && written.convertToFormat(QImage::Format_ARGB32)
                    == expected.convertToFormat(QImage::Format_ARGB32);
}

// The tile of the pattern as qtpsd decodes it: not the area the pattern fills
bool tst_QtQuickNoRasterize::isPatternTile(const QImage &written, const QString &id, const Doc &doc)
{
    return samePixels(written, doc.models->gui.patternImage(id));
}

// A lookup table of one row: the Curves or Gradient Map table of an adjustment
// layer, or the ramp of a diamond gradient fill
bool tst_QtQuickNoRasterize::isLut(const QImage &written, const LayerFacts &l)
{
    if (written.height() != 1)
        return false;
    if (l.type == QPsdAbstractLayerItem::Adjustment) {
        const auto *adj = dynamic_cast<const QPsdAdjustmentLayerItem *>(l.item);
        if (!adj)
            return false;
        const QImage lut = QtPsdGui::adjustmentShaderParams(adj).lut;
        return written.width() == 256 && samePixels(written, lut);
    }
    if (l.diamondLut.isEmpty() || written.width() != l.diamondLut.size())
        return false;
    QImage lut(int(l.diamondLut.size()), 1, QImage::Format_ARGB32);
    for (int i = 0; i < l.diamondLut.size(); ++i)
        lut.setPixel(i, 0, l.diamondLut.at(i));
    return samePixels(written, lut);
}

// Where an adjustment applies, over the canvas: its raster mask and the
// coverage of the layer it is clipped to
bool tst_QtQuickNoRasterize::isWeight(const QImage &written, const LayerFacts &l, const Doc &doc)
{
    const auto *adj = dynamic_cast<const QPsdAdjustmentLayerItem *>(l.item);
    if (!adj || written.size() != doc.canvas)
        return false;
    const QImage weight = QtPsdGui::adjustmentWeightMask(adj, l.clipBase, doc.canvas);
    return !weight.isNull()
            && written.convertToFormat(QImage::Format_Grayscale8)
                    == weight.convertToFormat(QImage::Format_Grayscale8);
}

bool tst_QtQuickNoRasterize::imageAllowed(const QString &dir, const QString &file, const Doc &doc,
                                          QString *why)
{
    const QFileInfo fi(file);
    const QString base = fi.completeBaseName();
    const QImage written(dir + u'/' + file);
    if (written.isNull()) {
        *why = u"does not load"_s;
        return false;
    }
    const QString size = u"%1x%2"_s.arg(written.width()).arg(written.height());
    if (doc.layers.isEmpty()) {
        *why = size + u", not the merged image of the PSD without layers"_s;
        return fi.fileName().startsWith(u"merged"_s)
                && samePixels(written, doc.models->gui.mergedImage());
    }
    const auto matches = [&](const QString &expectedFile) {
        const QFileInfo e(expectedFile);
        return base == e.completeBaseName() || stripCounter(base) == e.completeBaseName();
    };
    // Each layer the name can stand for is tried; several may share a name
    QStringList failures;
    for (const auto &l : doc.layers) {
        // The pattern tile is saved once per pattern id as "pattern_<id>"
        if (l.pattern) {
            for (const QString &id : l.patternIds) {
                if (id.isEmpty() || !matches(Namer::fileName(u"pattern_"_s + id)))
                    continue;
                if (isPatternTile(written, id, doc))
                    return true;
                failures << u"not the tile of pattern %1"_s.arg(id);
            }
        }
        if (!l.mask.isNull() && l.type != QPsdAbstractLayerItem::Image
                && matches(Namer::fileName(l.name + u"_mask"_s))) {
            QString maskFailure;
            if (isRasterMask(dir, file, l, &maskFailure))
                return true;
            failures << maskFailure;
        }
        if (l.type == QPsdAbstractLayerItem::Image) {
            const bool own = matches(Namer::fileName(l.name));
            const bool linked = l.linked
                    && matches(Namer::fileName(l.linkedName, l.linkedType, l.linkedId));
            if ((own && isImageLayerPicture(written, l, false))
                    || (linked && isImageLayerPicture(written, l, true)))
                return true;
            if (own || linked)
                failures << u"not the pixels of image layer '%1' (layer %2x%3)"_s.arg(l.name)
                        .arg(l.rect.width()).arg(l.rect.height());
        }
        if ((l.type == QPsdAbstractLayerItem::Adjustment
             && matches(Namer::fileName(l.name + u"_lut"_s)))
                || (!l.diamondLut.isEmpty()
                    && matches(Namer::fileName(l.name + u"_diamond_lut"_s)))) {
            if (isLut(written, l))
                return true;
            failures << u"not the lookup table of '%1'"_s.arg(l.name);
        }
        if (l.type == QPsdAbstractLayerItem::Adjustment
                && matches(Namer::fileName(l.name + u"_weight"_s))) {
            if (isWeight(written, l, doc))
                return true;
            failures << u"not the weight of adjustment '%1'"_s.arg(l.name);
        }
    }
    failures.removeDuplicates();
    *why = size + u", "_s + (failures.isEmpty() ? u"no allowed source layer"_s
                                               : failures.join(u"; "_s));
    return false;
}

void tst_QtQuickNoRasterize::imagesAreAllowedKinds_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("noGpu");
    const QStringList all = zooFiles();
    for (const QString &f : all) {
        QTest::newRow(qPrintable(f + u" GPU"_s)) << f << false;
        QTest::newRow(qPrintable(f + u" NoGPU"_s)) << f << true;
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
    QString known;
    for (const auto &k : knownViolations) {
        if (file == QLatin1StringView(k.file) && violations.removeOne(QLatin1StringView(k.violation)))
            known = QLatin1StringView(k.violation);
    }
    QVERIFY2(violations.isEmpty(), qPrintable(u"images with no allowed source: "_s + violations.join(u", "_s)));
    if (!noGpu) {
        for (const auto &w : writtenImages) {
            if (file == QLatin1StringView(w.file))
                QVERIFY2(!r.images.filter(QLatin1StringView(w.image)).isEmpty(), w.image);
        }
    }
    // The mask check above has something to check on this file
    if (!noGpu && file == QLatin1StringView(maskImageFile)) // NoGPU reports the mask
        QVERIFY2(!r.images.filter(u"_mask"_s).isEmpty(), "no mask image was written");

    // Masked image layers: the mask is in the PNG and only there
    int maskedImageLayers = 0;
    for (const auto &l : doc.layers) {
        if (l.type != QPsdAbstractLayerItem::Image || l.mask.isNull())
            continue;
        ++maskedImageLayers;
        QString why;
        QVERIFY2(imageHasMask(r.dir, l, &why), qPrintable(why));
        const QString maskImage = u"images/"_s + Namer::fileName(l.name + u"_mask"_s);
        QVERIFY2(!r.images.contains(maskImage), qPrintable(maskImage));
    }
    for (const char *masked : maskedImageLayerFiles) {
        if (file == QLatin1StringView(masked)) {
            QCOMPARE(maskedImageLayers, 1);
            QVERIFY2(!r.code.contains(u"_rmask_"_s), qPrintable(r.code));
        }
    }

    // Last, so that the checks above apply to these files too. An entry that no
    // longer occurs makes the row an unexpected pass: remove it then.
    for (const auto &k : knownViolations) {
        if (file == QLatin1StringView(k.file)) {
            QEXPECT_FAIL("", "pattern fill layer baked at layer size", Continue);
            QVERIFY2(known.isEmpty(), qPrintable(known));
        }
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
    // Outer glow and gradient overlay on these files are drawn outside NoGPU,
    // so only NoGPU omits and reports them.
    row("effect/outer_glow.psd", true, "Outer Glow Layer", "outer glow effect");
    row("effect/gradient_overlay.psd", true, "Gradient Overlay Target", "gradient overlay effect");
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
