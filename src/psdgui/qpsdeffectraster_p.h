// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDEFFECTRASTER_P_H
#define QPSDEFFECTRASTER_P_H

//
//  W A R N I N G
//  -------------
//
// This file is not part of the Qt API. It exists for the convenience
// of other Qt classes. This header file may change from version to
// version without notice, or even be removed.
//
// We mean it.
//

#include <QtCore/QCborMap>
#include <QtCore/QVector>
#include <QtGui/QColor>
#include <QtGui/QImage>
#include <QtPsdGui/qpsdguiglobal.h>

QT_BEGIN_NAMESPACE

// Rasterization of the inner layer effects satin (satn) and inner glow
// (IrGl), shared by QPsdView and the exporters. The effect records are the
// QCborMaps returned by QPsdAbstractLayerItem::satin() and
// QPsdAbstractLayerItem::innerGlow(): "color" (#rrggbb), "opacity" (0-1),
// "mode" (blend mode key), and for satin "angle", "distance", "size",
// "invert", for inner glow "size" and "center".
//
// A coverage image is any image whose alpha channel gives the area the
// effect is clipped to, 0-255 per pixel; it is read as Format_Alpha8.
// All images and fields are in layer coordinates (0,0 is the layer's
// top-left corner), and fields hold one float per pixel, row-major.
namespace QtPsdGui {

// Two-pass chamfer (3-4) distance from the nearest outside pixel (coverage
// below 128 or beyond the image border), in pixels.
Q_PSDGUI_EXPORT QVector<float> effectDistanceFromEdge(const QImage &coverage);

// Separable box blur over a float field, two passes.
Q_PSDGUI_EXPORT void effectBoxBlurField(QVector<float> &field, int w, int h, int radius);

// Satin fold field: difference of the coverage shifted by +/- the light
// offset, blurred by size, optionally inverted.
Q_PSDGUI_EXPORT QVector<float> satinField(const QImage &coverage, qreal angleDegrees,
                                          qreal distance, qreal size, bool invert);
Q_PSDGUI_EXPORT QVector<float> satinField(const QImage &coverage, const QCborMap &satin);

// Inner glow intensity field from a distance-from-edge map: rising from the
// centre (center = true) or falling from the edge over `size` pixels.
// This is the edge-source profile; the centre variant is a linear
// approximation kept for callers that only have a distance map.
Q_PSDGUI_EXPORT QVector<float> innerGlowField(const QVector<float> &distance, qreal size,
                                              bool center);

// Centre-source (glwS = SrcC) inner glow intensity, technique Softer: the
// coverage (zero outside the image) convolved with a separable triangle
// kernel of half-width `size`, weights size - |k|. This reproduces the
// Photoshop Image Data of psd-zoo effect/inner_glow_center.psd: about half
// strength on the edge, the product of both axes in corners, full at `size`
// pixels inside.
Q_PSDGUI_EXPORT QVector<float> innerGlowCenterField(const QImage &coverage, qreal size);

// Intensity field of an inner glow record: innerGlowCenterField() for the
// centre source, innerGlowField(effectDistanceFromEdge(), size, false) for
// the edge source.
Q_PSDGUI_EXPORT QVector<float> innerGlowField(const QImage &coverage, const QCborMap &innerGlow);

// The ARGB32 (not premultiplied) colour image of an effect: `color` with
// alpha = clamp(intensity) * opacity * coverage, ready to be blended over the
// layer content with the effect's blend mode.
Q_PSDGUI_EXPORT QImage effectColorImage(const QImage &coverage, const QColor &color,
                                        const QVector<float> &intensity, qreal opacity);
// Same, with colour and opacity taken from an effect record.
Q_PSDGUI_EXPORT QImage effectColorImage(const QImage &coverage, const QCborMap &effect,
                                        const QVector<float> &intensity);

// Colour images of the satin and the inner glow of `effect` clipped to
// `coverage`; a null image when the record is empty or the coverage is empty.
Q_PSDGUI_EXPORT QImage satinImage(const QImage &coverage, const QCborMap &satin);
Q_PSDGUI_EXPORT QImage innerGlowImage(const QImage &coverage, const QCborMap &innerGlow);

// Blend mode of an effect record ("mode").
Q_PSDGUI_EXPORT QPsdBlend::Mode effectBlendMode(const QCborMap &effect);

// Apply satin and then inner glow (either record may be empty) to a layer's
// rendered pixels, clipped to the layer's own coverage, as QPsdView does for
// raster layers. Returns an ARGB32 image of the same size in layer
// coordinates; `layerImage` is returned unchanged (converted to ARGB32) when
// both records are empty.
Q_PSDGUI_EXPORT QImage applyInnerEffects(const QImage &layerImage, const QCborMap &satin,
                                         const QCborMap &innerGlow);

} // namespace QtPsdGui

QT_END_NAMESPACE

#endif // QPSDEFFECTRASTER_P_H
