// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDLAYERBAKE_H
#define QPSDLAYERBAKE_H

#include <QtPsdExporter/qpsdexporterglobal.h>

#include <QtCore/QFlags>
#include <QtCore/QModelIndex>
#include <QtCore/QRect>
#include <QtCore/QSet>
#include <QtCore/QString>
#include <QtGui/QImage>

#include <QtPsdCore/qpsdblend.h>

QT_BEGIN_NAMESPACE

class QPsdAbstractLayerItem;
class QPsdExporterTreeItemModel;
class QPsdImageStore;

// Per-layer bake for export targets that cannot express a Photoshop feature
// (a blend mode, an adjustment layer, clipping, a mask or an effect).
//
// A baked layer keeps its own element at its own z-position with its own id
// or name; only its raster changes. That raster is the layer's coverage cut
// from the Photoshop-merged composite (the Image Data section), opaque (or
// the composite's own alpha) wherever the layer contributes and transparent
// elsewhere. Exporters must:
//  - emit the baked raster with opacity 1, Normal blending and without the
//    layer's masks, clipping or effects drawn on top of it (they are already
//    part of the composite); effects drawn beneath it (drop shadow, outer
//    glow) may stay native, the raster covers them inside its coverage;
//  - not recurse into a baked folder: its raster replaces the subtree;
//  - keep every other layer, and keep the whole-document merged.png fallback
//    for documents without layers only;
//  - prefer native output for anything the target expresses (declared in
//    Capabilities).
class Q_PSDEXPORTER_EXPORT QPsdLayerBake
{
public:
    // What an export target can express natively. A default-constructed
    // Capabilities expresses nothing beyond Normal blending.
    struct Capabilities {
        enum Effect {
            NoEffect = 0x0,
            DropShadow = 0x1,
            InnerShadow = 0x2,
            OuterGlow = 0x4,
            InnerGlow = 0x8,
            BevelEmboss = 0x10,
            Satin = 0x20,
            ColorOverlay = 0x40,
            GradientOverlay = 0x80,
            PatternOverlay = 0x100,
            Stroke = 0x200,
            AllEffects = 0x3ff,
        };
        Q_DECLARE_FLAGS(Effects, Effect)

        // Layer blend modes besides Normal (and PassThrough for groups)
        QSet<QPsdBlend::Mode> blendModes;
        // Group (isolated folder) blend modes besides Normal and PassThrough
        QSet<QPsdBlend::Mode> groupBlendModes;
        // Blend modes of color, gradient and pattern overlays besides Normal
        QSet<QPsdBlend::Mode> overlayBlendModes;
        bool adjustments = false;
        bool clipping = false;
        bool layerMasks = false;
        // Vector masks of non-shape layers and folders (a shape layer's
        // vector mask is its shape)
        bool vectorMasks = false;
        Effects effects;
    };

    enum Reason {
        NoReason = 0x0,
        BlendMode = 0x1,
        GroupBlendMode = 0x2,
        Adjustment = 0x4,
        Clipping = 0x8,
        LayerMask = 0x10,
        VectorMask = 0x20,
        Effect = 0x40,
    };
    Q_DECLARE_FLAGS(Reasons, Reason)

    struct Decision {
        bool bake = false;
        Reasons reasons;
        // Enabled effects of the layer the target cannot express
        Capabilities::Effects effects;
        // Human-readable explanation, e.g. "blend mode Overlay; effect Satin"
        QString why;
    };

    struct Result {
        // Bounding rect of the coverage in canvas coordinates
        QRect rect;
        // ARGB32 image of rect.size(): the merged composite where the layer
        // contributes, transparent elsewhere
        QImage image;
        // Grayscale8 image of rect.size(): the layer's coverage (0 = none)
        QImage coverage;
        // True when placing image at the layer's z-position reproduces the
        // composite exactly, i.e. nothing exported above or around the layer
        // changes the covered pixels again
        bool exact = false;
        // Why the result is not exact (empty when exact)
        QString inexactReason;

        bool isNull() const { return image.isNull(); }
    };

    // Enabled layer effects (masterFXSwitch respected)
    static Capabilities::Effects layerEffects(const QPsdAbstractLayerItem *item);

    // Should the layer at index (an index of model) be baked for a target
    // with caps, and why. Hidden, skipped and Merged-hint layers never are.
    static Decision decide(const QPsdExporterTreeItemModel *model, const QModelIndex &index,
                           const Capabilities &caps);

    // Cut the layer's coverage out of the merged image. caps decides whether
    // outer effects the target cannot draw widen the coverage. Returns a null
    // result when the document has no merged image of canvas size or the
    // layer covers nothing.
    static Result bake(const QPsdExporterTreeItemModel *model, const QModelIndex &index,
                       const Capabilities &caps);
    static Result bake(const QPsdExporterTreeItemModel *model, const QModelIndex &index);

    // File name used for a baked layer: "<snake_case name>_baked.png"
    // ("layer_<id>_baked.png" when the name has no usable characters)
    static QString bakedFileName(const QString &layerName, quint32 layerId = 0);

    // Save result.image as images/<name>_baked.png through store (the store
    // should point at the export's images directory). The image is scaled to
    // scaledSize when that is valid and differs. Returns the stored file name
    // (made unique by the store), or an empty string on failure.
    static QString save(QPsdImageStore &store, const QString &layerName, const Result &result,
                        quint32 layerId = 0, const QSize &scaledSize = {});
};

Q_DECLARE_OPERATORS_FOR_FLAGS(QPsdLayerBake::Capabilities::Effects)
Q_DECLARE_OPERATORS_FOR_FLAGS(QPsdLayerBake::Reasons)

QT_END_NAMESPACE

#endif // QPSDLAYERBAKE_H
