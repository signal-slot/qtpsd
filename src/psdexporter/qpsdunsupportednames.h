// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDUNSUPPORTEDNAMES_H
#define QPSDUNSUPPORTEDNAMES_H

#include <QtPsdExporter/qpsdexporterglobal.h>

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtPsdCore/qpsdblend.h>

QT_BEGIN_NAMESPACE

class QPsdAbstractLayerItem;

// The attribute names exporters pass to QPsdExporterPlugin::reportUnsupported
// for blend modes, adjustment layers and layer effects. They follow
// docs/export_unsupported_inventory.md.
namespace QPsdUnsupportedNames {

// A layer effect kind, as Photoshop names it in the Layer Style dialog
enum LayerEffect {
    DropShadow,
    InnerShadow,
    OuterGlow,
    InnerGlow,
    BevelEmboss,
    Satin,
    ColorOverlay,
    GradientOverlay,
    PatternOverlay,
    Stroke,
    LayerEffectCount
};

struct LayerEffects {
    int count[LayerEffectCount] = {};
    // The Type of the (first) enabled gradient overlay ("Dmnd", "Lnr ", ...)
    QByteArray gradientOverlayType;
};

// The attribute name of an effect kind ("drop shadow effect", ...)
Q_PSDEXPORTER_EXPORT QString layerEffectName(LayerEffect effect);

// The layer's enabled effects with their number of instances: lmfx (every
// instance) before lfx2, the legacy lrFX only without either; nothing when
// masterFXSwitch hides them
Q_PSDEXPORTER_EXPORT LayerEffects enabledLayerEffects(const QPsdAbstractLayerItem *item);

// The blend mode a layer composites with; for a group the section divider's
Q_PSDEXPORTER_EXPORT QPsdBlend::Mode effectiveBlendMode(const QPsdAbstractLayerItem *item);

// "Multiply", "Overlay", ...
Q_PSDEXPORTER_EXPORT QString blendModeName(QPsdBlend::Mode mode);

// The Photoshop name of an adjustment layer's kind from its key ("Curves"),
// empty for an unknown key
Q_PSDEXPORTER_EXPORT QString adjustmentKindName(const QByteArray &key);

// "adjustment layer" or "adjustment layer Curves" for an adjustment layer item
Q_PSDEXPORTER_EXPORT QString adjustmentLayerAttribute(const QPsdAbstractLayerItem *item);

} // namespace QPsdUnsupportedNames

QT_END_NAMESPACE

#endif // QPSDUNSUPPORTEDNAMES_H
