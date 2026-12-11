// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdScene>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <cstdio>
#include <tuple>

using namespace Qt::Literals::StringLiterals;

// QPsdView regression guard for the psd-zoo misc, adjustment, bevel, blend_mode, channel, color_mode, filter, layer, layer_comp, smart and text_warp files.
// QPsdView's offscreen rendering is compared with the Photoshop-merged
// composite ("Image Data") decoded by qtpsd from the same Photoshop-authored
// file. Only Photoshop output is used as ground truth.
//
// Three scores are printed for every file ("SCORE <file> tolerant strict
// exact"), so that the CI log shows them:
//  - tolerant: the metric of scripts/measure_qpsdview_similarity.sh (a pixel
//    may match a neighbour within 3x3); reference only.
//  - strict: the same metric without the 3x3 tolerance. The floors are on it.
//  - exact: percentage of the non-blank pixels whose colour (over white) is
//    identical in both images.
//
// Floors: there is no CI run of this suite to read a score from yet, so each
// floor is the strict score measured on one machine (Linux, offscreen, the
// fonts of that machine) minus a margin of 2.0 points, rounded down. It is
// therefore a floor from one environment only: replace it with the lower of
// CI and local once CI prints the scores. Rows that contain text layers are
// capped at kPortableFloor unless QTPSD_STRICT_TEXT_FLOORS is set, because
// text depends on the installed fonts. Raise a floor when rendering improves.
//
// Files that are "composite only" (drawn from the Photoshop composite by
// QPsdView itself, so scoring them would compare the composite with itself)
// or have no usable Photoshop composite are listed in kSkipped with the
// reason and are never scored. QPsdScene::setCompositeFallbackEnabled(false)
// does not exist at this commit (adding it needs a change under src/), so
// these files are the ones that would need it.
//
// Set QTPSD_GUARD_PRINT=1 to print the scores without asserting the floors, and
// QTPSD_GUARD_DUMP=<dir> to also write the composite and the rendering of each
// file there as PNG.
//
// Files below 95 strict are listed as findings in the comments of kRows, with
// what differs.
struct Row {
    const char *file;
    int floor;     // percent, on the strict score
    bool hasText;  // contains text layers: floor capped on other fonts
};

struct Skipped {
    const char *file;
    const char *reason;
};

constexpr int kPortableFloor = 50;

static const Row kRows[] = {
    {"adjustment/black_white.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/brightness.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 0.00
    {"adjustment/brightness_legacy.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/clarity_clipped.psd", 97, false}, // tolerant 100.00, strict 99.96, exact 41.67
    {"adjustment/clarity_dehaze.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 43.55
    {"adjustment/clarity_dehaze_both.psd", 97, false}, // tolerant 100.00, strict 99.86, exact 22.64
    {"adjustment/clarity_dehaze_max.psd", 97, false}, // tolerant 99.98, strict 99.37, exact 25.43
    {"adjustment/clarity_negative.psd", 97, false}, // tolerant 100.00, strict 99.96, exact 52.28
    {"adjustment/clarity_positive.psd", 97, false}, // tolerant 100.00, strict 99.73, exact 32.15
    {"adjustment/clipped.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/color_balance.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/color_lookup.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 39.00
    {"adjustment/curves.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/curves_perchannel.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/dehaze_negative.psd", 97, false}, // tolerant 100.00, strict 99.87, exact 29.77
    {"adjustment/dehaze_positive.psd", 97, false}, // tolerant 100.00, strict 99.62, exact 27.64
    {"adjustment/disabled.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/exposure.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/gradient_map.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/gradient_map_custom.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 0.00
    {"adjustment/gradient_map_perceptual.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 33.50
    {"adjustment/hue_saturation.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/invert.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/levels.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/levels_perchannel.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/photo_filter.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 0.00
    {"adjustment/posterize.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/selective_color.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/selective_perchannel.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/threshold.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"adjustment/vibrance.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 0.00
    {"adjustment/with_mask.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"bevel/chisel_hard.psd", 97, false}, // tolerant 100.00, strict 99.88, exact 89.35
    {"bevel/chisel_soft.psd", 97, false}, // tolerant 100.00, strict 99.88, exact 89.35
    {"bevel/emboss.psd", 97, false}, // tolerant 100.00, strict 99.92, exact 83.69
    {"bevel/emboss_style.psd", 97, false}, // tolerant 100.00, strict 99.71, exact 91.22
    {"bevel/outer.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"bevel/pillow.psd", 97, false}, // tolerant 100.00, strict 99.70, exact 93.61
    {"bevel/stroke_emboss.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"bevel/texture.psd", 97, false}, // tolerant 100.00, strict 99.88, exact 89.34
    {"blend_mode/blend_interior_effects.psd", 97, false}, // tolerant 100.00, strict 100.00, exact 75.94
    {"blend_mode/color.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/colorburn.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/colordodge.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/darken.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/darkercolor.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/difference.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/dissolve.psd", 31, false}, // tolerant 100.00, strict 33.89, exact 33.89 FINDING: Dissolve: Photoshop dithers with a pseudo-random pixel pattern, QPsdView with a regular pattern (20030 of 40000 px differ); the tolerant score hides it because every neighbourhood holds both values
    {"blend_mode/divide.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/exclusion.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/hardlight.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/hardmix.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/hue.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/lighten.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/lightercolor.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/linearburn.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/lineardodge.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/linearlight.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 0.00
    {"blend_mode/luminosity.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 0.00
    {"blend_mode/multiply.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/opacity_fill_blend_combined.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/overlay.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/pinlight.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 0.00
    {"blend_mode/saturation.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/screen.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/softlight.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/subtract.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"blend_mode/vividlight.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"channel/alpha.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"channel/multiple_alpha.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"channel/selection.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"channel/spot_color.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/depth_16bit.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/depth_16bit_layers.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/grayscale_16bit.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/grayscale_alpha.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/grayscale_mode.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/lab_mode.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"color_mode/lab_with_layers.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"filter/add_noise.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"filter/emboss.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"filter/gaussian_blur.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"filter/median.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"filter/motion_blur.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"filter/radial_blur.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"filter/spherize.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"filter/twirl.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"filter/unsharp_mask.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/100.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/50.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/background_layer.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/background_locked.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 0.00
    {"layer/color_blue.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/color_gray.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/color_green.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/color_orange.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/color_red.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/color_tag.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/color_violet.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/color_yellow.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/empty.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/empty_layer.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/flipped_horizontal.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/flipped_vertical.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/hidden.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/linked_layers.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/locked_all.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/locked_layer.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/locked_pixels.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/locked_position.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/locked_transparent.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/long_name.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/many_layers.psd", 88, true}, // tolerant 99.78, strict 90.73, exact 6.01 FINDING: glyph-edge coverage of the text layer differs (max channel diff 122, 1790 px over 8 in the box 11,10-63,248); the shape and position match (ten text layers)
    {"layer/mixed_layers.psd", 97, true}, // tolerant 99.99, strict 99.83, exact 98.91
    {"layer/moved.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/name_empty.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/name_special.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/name_special_chars.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/name_unicode.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/negative_bounds.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/opacity.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 0.00
    {"layer/opacity_1.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/opacity_99.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 0.00
    {"layer/opacity_gradient.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 20.00
    {"layer/order.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/order_rgb.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/outside_canvas.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/rotated.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/scaled.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/transformed.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer/transparency_shapes_layer.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer_comp/appearance.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer_comp/comp.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer_comp/comps.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer_comp/position.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"layer_comp/visibility.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"misc/complex_layout.psd", 97, true}, // tolerant 99.87, strict 99.13, exact 95.70
    {"misc/mixed_text_shape_raster.psd", 97, true}, // tolerant 99.79, strict 99.20, exact 97.38
    {"misc/normal_content.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"smart/filter_blur.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"smart/filter_gaussian_20.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"smart/filter_motion_blur.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"smart/filter_multiple.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"smart/filter_noise.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"smart/filter_sharpen.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"smart/filter_stack.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"smart/object_embedded.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"smart/object_linked.psd", 98, false}, // tolerant 100.00, strict 100.00, exact 100.00
    {"text_warp/arc.psd", 91, true}, // tolerant 96.96, strict 93.99, exact 60.43 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
    {"text_warp/arclower.psd", 93, true}, // tolerant 98.18, strict 95.59, exact 73.97 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
    {"text_warp/arcupper.psd", 93, true}, // tolerant 97.38, strict 95.53, exact 73.95 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
    {"text_warp/bulge.psd", 93, true}, // tolerant 96.87, strict 95.33, exact 75.66 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
    {"text_warp/fish.psd", 90, true}, // tolerant 94.11, strict 92.15, exact 65.84 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
    {"text_warp/fisheye.psd", 93, true}, // tolerant 97.62, strict 95.21, exact 72.73 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
    {"text_warp/flag.psd", 92, true}, // tolerant 96.74, strict 94.35, exact 63.72 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
    {"text_warp/hdistort.psd", 92, true}, // tolerant 97.32, strict 94.49, exact 63.73 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
    {"text_warp/inflate.psd", 93, true}, // tolerant 97.36, strict 95.21, exact 72.53 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
    {"text_warp/negative.psd", 93, true}, // tolerant 97.66, strict 95.41, exact 70.16 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
    {"text_warp/rise.psd", 92, true}, // tolerant 96.96, strict 94.82, exact 66.26 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
    {"text_warp/shelllower.psd", 93, true}, // tolerant 97.64, strict 95.44, exact 73.58 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
    {"text_warp/shellupper.psd", 93, true}, // tolerant 97.92, strict 95.83, exact 75.51 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
    {"text_warp/squeeze.psd", 92, true}, // tolerant 97.55, strict 94.75, exact 67.74 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
    {"text_warp/twist.psd", 92, true}, // tolerant 97.45, strict 94.09, exact 64.00 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
    {"text_warp/vdistort.psd", 85, true}, // tolerant 97.72, strict 87.43, exact 26.24 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
    {"text_warp/wave.psd", 90, true}, // tolerant 95.95, strict 92.40, exact 56.09 FINDING: warped text: the outline is off by a fraction of a pixel along the warp (max channel diff 40, a few hundred px over 8 along the glyph edges)
};

static const Skipped kSkipped[] = {
    {"adjustment/clarity_grain_stacked.psd", "Grain layer: QPsdAdjustmentItem draws the changed region from the Photoshop composite"},
    {"adjustment/grain.psd", "Grain layer: QPsdAdjustmentItem draws the changed region from the Photoshop composite"},
    {"adjustment/grain_blend_overlay.psd", "Grain layer: QPsdAdjustmentItem draws the changed region from the Photoshop composite"},
    {"adjustment/grain_clipped.psd", "Grain layer: QPsdAdjustmentItem draws the changed region from the Photoshop composite"},
    {"adjustment/grain_coarse.psd", "Grain layer: QPsdAdjustmentItem draws the changed region from the Photoshop composite"},
    {"adjustment/grain_fine.psd", "Grain layer: QPsdAdjustmentItem draws the changed region from the Photoshop composite"},
    {"adjustment/grain_hidden.psd", "Grain layer: QPsdAdjustmentItem draws the changed region from the Photoshop composite"},
    {"adjustment/grain_max.psd", "Grain layer: QPsdAdjustmentItem draws the changed region from the Photoshop composite"},
    {"adjustment/grain_smooth_large.psd", "Grain layer: QPsdAdjustmentItem draws the changed region from the Photoshop composite"},
    {"color_mode/bitmap_1bit.psd", "no layer records: QPsdScene draws the Photoshop composite"},
    {"color_mode/bitmap_mode.psd", "no layer records: QPsdScene draws the Photoshop composite"},
    {"color_mode/cmyk_16bit.psd", "CMYK document: QPsdScene draws the Photoshop composite"},
    {"color_mode/cmyk_mode.psd", "CMYK document: QPsdScene draws the Photoshop composite"},
    {"color_mode/cmyk_with_color.psd", "CMYK document: QPsdScene draws the Photoshop composite"},
    {"color_mode/depth_32bit.psd", "no layer records: QPsdScene draws the Photoshop composite"},
    {"color_mode/depth_32bit_layers.psd", "no layer records: QPsdScene draws the Photoshop composite"},
    {"color_mode/indexed_color.psd", "no layer records: QPsdScene draws the Photoshop composite"},
    {"color_mode/multichannel_mode.psd", "no layer records: QPsdScene draws the Photoshop composite"},
    {"layer/raster_transparency.psd", "document alpha: QPsdScene clips the render to the alpha of the Photoshop composite"},
};

class tst_Miscguard : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void similarity_data();
    void similarity();
    void skipped_data();
    void skipped();

private:
    QDir m_zoo;
};

// Why QPsdView would draw (part of) this document from the Photoshop
// composite instead of from its layers, or an empty string. Such a file would
// be scored against itself, so it must be listed in kSkipped. This is what
// QPsdScene::setCompositeFallbackEnabled(false) would switch off if it
// existed.
static QString compositeDrawnReason(const QPsdParser &parser, const QPsdWidgetTreeItemModel &model)
{
    if (parser.fileHeader().colorMode() == QPsdFileHeader::CMYK)
        return u"CMYK document: QPsdScene draws the Photoshop composite"_s;
    if (model.rowCount() == 0)
        return u"no layer records: QPsdScene draws the Photoshop composite"_s;
    for (const auto &record : parser.layerAndMaskInformation().layerInfo().records()) {
        if (record.additionalLayerInformation().contains("grnA"))
            return u"Grain layer: QPsdAdjustmentItem draws the changed region from the Photoshop composite"_s;
    }
    if (!model.documentAlphaMask().isNull())
        return u"document alpha: QPsdScene clips the render to the alpha of the Photoshop composite"_s;
    return {};
}

static QImage renderPsdView(const QPsdParser &parser, QString *compositeReason)
{
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    *compositeReason = compositeDrawnReason(parser, model);
    const QSize canvasSize = model.size();
    if (canvasSize.isEmpty())
        return QImage();

    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    if (auto *scene = qobject_cast<QPsdScene *>(view.scene()))
        scene->setCompositeFallbackEnabled(false);
    view.setModel(&model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    view.render(&painter);
    painter.end();
    return rendered;
}

// The Photoshop-merged composite, prepared like tst_image_data_to_image does.
static QImage compositeImage(const QPsdParser &parser)
{
    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());
        if (!parser.layerAndMaskInformation().hasMergedAlpha())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    if (!image.isNull() && image.format() != QImage::Format_ARGB32)
        image = image.convertToFormat(QImage::Format_ARGB32);
    return image;
}

struct Scores {
    double tolerant = 0.0;
    double strict = 0.0;
    double exact = 0.0;
};

// The metric of tst_psdexporter_similarity (compareImages); `strict` is the
// same without the 3x3 neighbour tolerance.
static Scores compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return {};

    const QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    const QImage b = img2.convertToFormat(QImage::Format_ARGB32);

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        return {(r * alpha + 255 * (255 - alpha)) / 255,
                (g * alpha + 255 * (255 - alpha)) / 255,
                (b * alpha + 255 * (255 - alpha)) / 255};
    };

    auto rgbToHsv = [](int r, int g, int b) -> std::tuple<double, double, double> {
        const double rf = r / 255.0;
        const double gf = g / 255.0;
        const double bf = b / 255.0;
        const double cmax = qMax(qMax(rf, gf), bf);
        const double cmin = qMin(qMin(rf, gf), bf);
        const double diff = cmax - cmin;
        double h = 0.0;
        if (diff > 0.0) {
            // Pick the dominant channel by index instead of comparing the values:
            // an exact float equality on converted colours is fragile.
            const int dominant = (rf >= gf && rf >= bf) ? 0 : ((gf >= bf) ? 1 : 2);
            if (dominant == 0)
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            else if (dominant == 1)
                h = 60.0 * ((bf - rf) / diff + 2.0);
            else
                h = 60.0 * ((rf - gf) / diff + 4.0);
        }
        if (h < 0.0)
            h += 360.0;
        return {h, cmax > 0.0 ? (diff / cmax) : 0.0, cmax};
    };

    auto pixelDist = [&](QRgb p1, QRgb p2) -> double {
        const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
        const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
        const auto [h1, s1, v1] = rgbToHsv(cr1, cg1, cb1);
        const auto [h2, s2, v2] = rgbToHsv(cr2, cg2, cb2);
        double hDiff = qAbs(h1 - h2);
        if (hDiff > 180.0)
            hDiff = 360.0 - hDiff;
        hDiff /= 180.0;
        const double sDiff = qAbs(s1 - s2);
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;
    auto ramp = [](double d) -> double {
        return qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0);
    };

    const int w = a.width();
    const int h = a.height();
    QList<const QRgb *> linesA(h), linesB(h);
    for (int y = 0; y < h; ++y) {
        linesA[y] = reinterpret_cast<const QRgb *>(a.scanLine(y));
        linesB[y] = reinterpret_cast<const QRgb *>(b.scanLine(y));
    }

    double totalDiff = 0.0;
    double totalDiffStrict = 0.0;
    qint64 pixelsWithContent = 0;
    qint64 identical = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const QRgb p1 = linesA[y][x];
            const QRgb p2 = linesB[y][x];
            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 && cr2 >= 250 && cg2 >= 250 && cb2 >= 250)
                continue;
            ++pixelsWithContent;
            if (cr1 == cr2 && cg1 == cg2 && cb1 == cb2)
                ++identical;
            double d = pixelDist(p1, p2);
            totalDiffStrict += ramp(d);
            if (d > rampStart) {
                for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                    const int ny = y + dy;
                    if (ny < 0 || ny >= h)
                        continue;
                    for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                        const int nx = x + dx;
                        if (nx < 0 || nx >= w || (dx == 0 && dy == 0))
                            continue;
                        d = qMin(d, pixelDist(p1, linesB[ny][nx]));
                        d = qMin(d, pixelDist(linesA[ny][nx], p2));
                    }
                }
            }
            totalDiff += ramp(d);
        }
    }
    if (pixelsWithContent == 0)
        return {100.0, 100.0, 100.0};
    const double n = static_cast<double>(pixelsWithContent);
    return {100.0 * (1.0 - totalDiff / n), 100.0 * (1.0 - totalDiffStrict / n), 100.0 * identical / n};
}

static QString sizeToString(const QSize &size)
{
    return u"%1x%2"_s.arg(size.width()).arg(size.height());
}

void tst_Miscguard::initTestCase()
{
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/misc/normal_content.psd");
    if (probe.isEmpty() || !QFile::exists(probe)) {
        QSKIP("psd-zoo submodule is not available");
        return;
    }
    QDir root(QFileInfo(probe).absolutePath());
    QVERIFY2(root.cdUp(), qPrintable(u"cannot reach the psd-zoo root from %1"_s
                                     .arg(QFileInfo(probe).absolutePath())));
    m_zoo = root;
}

void tst_Miscguard::similarity_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("floor");
    const bool strictText = qEnvironmentVariableIsSet("QTPSD_STRICT_TEXT_FLOORS");
    for (const auto &row : kRows) {
        const int floor = (row.hasText && !strictText) ? qMin(row.floor, kPortableFloor) : row.floor;
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << floor;
    }
}

void tst_Miscguard::similarity()
{
    QFETCH(QString, file);
    QFETCH(int, floor);

    const QString path = m_zoo.filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(u"%1: file not found"_s.arg(file)));

    QPsdParser parser;
    parser.load(path);
    const QSize docSize = parser.fileHeader().size();
    QVERIFY2(!docSize.isEmpty(), qPrintable(u"%1: no PSD file header"_s.arg(file)));

    const QImage composite = compositeImage(parser);
    QVERIFY2(!composite.isNull(), "no Image Data composite");
    QVERIFY2(composite.size() == docSize,
             qPrintable(u"%1: composite is %2, not the document size %3"_s
                        .arg(file).arg(sizeToString(composite.size())).arg(sizeToString(docSize))));

    QString compositeReason;
    const QImage rendered = renderPsdView(parser, &compositeReason);
    if (qEnvironmentVariableIsSet("QTPSD_GUARD_PRINT")) {
        std::fprintf(stdout, "\nCOMPOSITE %s %s\n", qPrintable(file), qPrintable(compositeReason));
        std::fflush(stdout);
    } else {
        QVERIFY2(compositeReason.isEmpty(),
                 qPrintable(u"%1: %2; list it in kSkipped, it cannot be scored"_s.arg(file, compositeReason)));
    }
    QVERIFY2(!rendered.isNull(), "QPsdView rendering is empty");
    QVERIFY2(rendered.size() == docSize,
             qPrintable(u"%1: rendering is %2, not the document size %3"_s
                        .arg(file).arg(sizeToString(rendered.size())).arg(sizeToString(docSize))));

    const Scores s = compareImages(composite, rendered);
    // Not qInfo(): QTest drops messages once a test has logged too many warnings.
    std::fprintf(stdout, "\nSCORE %s tolerant=%.3f strict=%.3f exact=%.3f\n",
                 qPrintable(file), s.tolerant, s.strict, s.exact);
    std::fflush(stdout);
    const QString dump = qEnvironmentVariable("QTPSD_GUARD_DUMP");
    if (!dump.isEmpty()) {
        // For looking at a difference: the composite and the rendering as PNG
        const QString base = dump + u"/"_s + QString(file).replace(u'/', u'_');
        composite.save(base + u"_composite.png"_s);
        rendered.save(base + u"_render.png"_s);
    }
    if (qEnvironmentVariableIsSet("QTPSD_GUARD_PRINT"))
        return;
    QVERIFY2(s.strict >= floor, qPrintable(u"%1: strict similarity %2 < floor %3"_s
                                               .arg(file).arg(s.strict, 0, 'f', 2).arg(floor)));
}

void tst_Miscguard::skipped_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("reason");
    for (const auto &row : kSkipped) {
        if (!*row.file)
            continue;
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << QString::fromLatin1(row.reason);
    }
}

void tst_Miscguard::skipped()
{
    QFETCH(QString, file);
    QFETCH(QString, reason);
    QVERIFY2(QFile::exists(m_zoo.filePath(file)), qPrintable(u"%1: file not found"_s.arg(file)));
    QSKIP(qPrintable(u"%1 is not scored: %2"_s.arg(file, reason)));
}

QTEST_MAIN(tst_Miscguard)

#include "tst_miscguard.moc"
