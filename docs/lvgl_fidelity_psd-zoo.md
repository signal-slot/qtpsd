# LVGL exporter fidelity on psd-zoo (baseline)

This document records how close the LVGL exporter (`src/plugins/psdexporter/lvgl/`) gets to Photoshop on the psd-zoo corpus, **after plan #584 removed all rasterization (baking) from the exporter**. It is not a similarity report and does not replace `docs/similarity_report_psd-zoo.md`, whose LVGL average still counts the old baking.

## How the numbers were made

- Command (Linux, headless, Debug build of qtpsd):

  ```sh
  export QT_QPA_PLATFORM=offscreen
  QTPSD_LVGL_CAPTURE=$CONNECTED_DEPS_DIR/lvgl_capture_build/capture_env.sh \
  QTPSD_LVGL_SURVEY=lvgl_baseline.tsv \
  ctest -R lvgl_capture_selftest      # in build/check; runs tst_psdexporter_lvgl_capture_selftest::survey
  ```

- Each psd-zoo `.psd`/`.psb` whose Image Data decodes is exported with the LVGL exporter, rendered by the LVGL v9.4.0 harness (`tools/lvgl_capture`, built through FetchContent, driven by `scripts/lvgl2png.sh`) and scored with the shared helper `tests/auto/psdexporter/shared/lvglcapture.h`, which uses the same metric as the `flutter_*_score` tests.
- Ground truth is only the Photoshop-merged composite stored in each file's own Image Data. No third-party PSD reader was used.
- Nothing is baked: the exporter draws natively with LVGL or leaves an attribute out and reports it (`reportUnsupported`). Images written are only allowed image content (image layers, linked images, pattern fills, adjustment LUT/weight images, merged image of a PSD without layers, layers marked as image by export hint); a nonzero image count is not by itself baking.
- Scores are in percent. A file that failed to export or render counts as 0 (marked FAIL); this baseline has 0 FAIL.
- Columns: **Baseline** = score; **Unsupported** = number of reportUnsupported entries; **Images** = number of files written under `images/`; **Final** is left empty for the final-record item.
- Scored files: 445. Source commit 32646aa8.

## Overall

**Overall average: 85.24%** over 445 files.

| Category | Files | Average |
|---|---:|---:|
| adjustment | 41 | 74.84 |
| bevel | 8 | 98.40 |
| blend_mode | 28 | 36.91 |
| canvas | 15 | 92.97 |
| channel | 4 | 100.00 |
| color_mode | 16 | 100.00 |
| document | 34 | 93.04 |
| effect | 37 | 83.02 |
| fill | 34 | 85.84 |
| filter | 9 | 100.00 |
| group | 17 | 92.63 |
| layer | 44 | 99.99 |
| layer_comp | 5 | 100.00 |
| mask | 18 | 84.16 |
| misc | 3 | 99.52 |
| psb | 19 | 85.96 |
| shape | 20 | 89.70 |
| smart | 9 | 100.00 |
| text | 67 | 87.54 |
| text_warp | 17 | 65.66 |

## Per category

### adjustment

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| black_white.psd | 9.80 | 1 | 2 | |
| brightness.psd | 49.02 | 1 | 2 | |
| brightness_legacy.psd | 0.00 | 1 | 2 | |
| clarity_clipped.psd | 100.00 | 1 | 1 | |
| clarity_dehaze.psd | 100.00 | 1 | 1 | |
| clarity_dehaze_both.psd | 98.25 | 1 | 1 | |
| clarity_dehaze_max.psd | 40.15 | 1 | 1 | |
| clarity_grain_stacked.psd | 33.77 | 3 | 1 | |
| clarity_negative.psd | 100.00 | 1 | 1 | |
| clarity_positive.psd | 100.00 | 1 | 1 | |
| clipped.psd | 84.58 | 1 | 3 | |
| color_balance.psd | 100.00 | 1 | 2 | |
| color_lookup.psd | 100.00 | 1 | 1 | |
| curves.psd | 100.00 | 1 | 2 | |
| curves_perchannel.psd | 90.02 | 1 | 2 | |
| dehaze_negative.psd | 99.34 | 1 | 1 | |
| dehaze_positive.psd | 91.64 | 1 | 1 | |
| disabled.psd | 100.00 | 1 | 2 | |
| exposure.psd | 0.00 | 1 | 2 | |
| gradient_map.psd | 86.45 | 1 | 2 | |
| gradient_map_custom.psd | 40.21 | 1 | 2 | |
| gradient_map_perceptual.psd | 0.09 | 1 | 1 | |
| grain.psd | 100.00 | 1 | 1 | |
| grain_blend_overlay.psd | 100.00 | 1 | 1 | |
| grain_clipped.psd | 99.98 | 1 | 1 | |
| grain_coarse.psd | 99.92 | 1 | 1 | |
| grain_fine.psd | 100.00 | 1 | 1 | |
| grain_hidden.psd | 100.00 | 1 | 1 | |
| grain_max.psd | 99.57 | 1 | 1 | |
| grain_smooth_large.psd | 99.63 | 1 | 1 | |
| hue_saturation.psd | 100.00 | 1 | 2 | |
| invert.psd | 0.00 | 1 | 2 | |
| levels.psd | 100.00 | 1 | 2 | |
| levels_perchannel.psd | 38.32 | 1 | 2 | |
| photo_filter.psd | 100.00 | 1 | 2 | |
| posterize.psd | 38.32 | 1 | 2 | |
| selective_color.psd | 100.00 | 1 | 2 | |
| selective_perchannel.psd | 100.00 | 1 | 2 | |
| threshold.psd | 0.00 | 1 | 2 | |
| vibrance.psd | 100.00 | 1 | 2 | |
| with_mask.psd | 69.47 | 1 | 2 | |
| **Category average** | **74.84** | | | |

### bevel

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| chisel_hard.psd | 97.82 | 1 | 2 | |
| chisel_soft.psd | 97.82 | 1 | 2 | |
| emboss.psd | 95.93 | 1 | 2 | |
| emboss_style.psd | 98.64 | 1 | 2 | |
| outer.psd | 100.00 | 1 | 2 | |
| pillow.psd | 99.17 | 1 | 2 | |
| stroke_emboss.psd | 100.00 | 1 | 2 | |
| texture.psd | 97.82 | 1 | 2 | |
| **Category average** | **98.40** | | | |

### blend_mode

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| blend_interior_effects.psd | 99.98 | 1 | 2 | |
| color.psd | 0.00 | 1 | 2 | |
| colorburn.psd | 0.00 | 1 | 2 | |
| colordodge.psd | 0.00 | 1 | 2 | |
| darken.psd | 100.00 | 1 | 2 | |
| darkercolor.psd | 100.00 | 1 | 3 | |
| difference.psd | 100.00 | 0 | 2 | |
| dissolve.psd | 66.55 | 1 | 2 | |
| divide.psd | 38.32 | 1 | 2 | |
| exclusion.psd | 0.00 | 1 | 2 | |
| hardlight.psd | 0.00 | 1 | 2 | |
| hardmix.psd | 0.00 | 1 | 2 | |
| hue.psd | 0.00 | 1 | 2 | |
| lighten.psd | 0.00 | 1 | 2 | |
| lightercolor.psd | 15.15 | 1 | 3 | |
| linearburn.psd | 100.00 | 1 | 2 | |
| lineardodge.psd | 100.00 | 0 | 2 | |
| linearlight.psd | 38.32 | 1 | 2 | |
| luminosity.psd | 0.00 | 1 | 2 | |
| multiply.psd | 100.00 | 0 | 2 | |
| opacity_fill_blend_combined.psd | 1.58 | 1 | 3 | |
| overlay.psd | 0.00 | 1 | 2 | |
| pinlight.psd | 38.32 | 1 | 2 | |
| saturation.psd | 0.00 | 1 | 2 | |
| screen.psd | 0.00 | 1 | 2 | |
| softlight.psd | 6.24 | 1 | 2 | |
| subtract.psd | 100.00 | 0 | 2 | |
| vividlight.psd | 28.97 | 1 | 2 | |
| **Category average** | **36.91** | | | |

### canvas

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| 1024.psd | 100.00 | 0 | 2 | |
| 1x1.psd | 100.00 | 0 | 1 | |
| 1x1_rgb.psd | 100.00 | 0 | 2 | |
| 4000.psd | 100.00 | 0 | 2 | |
| 4000x3000.psd | 100.00 | 0 | 2 | |
| 512.psd | 100.00 | 0 | 2 | |
| landscape.psd | 70.90 | 1 | 1 | |
| large.psd | 56.86 | 2 | 1 | |
| no_background.psd | 100.00 | 0 | 1 | |
| portrait.psd | 66.85 | 1 | 1 | |
| purple_bg.psd | 100.00 | 0 | 1 | |
| tall.psd | 100.00 | 0 | 2 | |
| transparent.psd | 100.00 | 0 | 1 | |
| transparent_background.psd | 100.00 | 0 | 1 | |
| wide.psd | 100.00 | 0 | 2 | |
| **Category average** | **92.97** | | | |

### channel

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| alpha.psd | 100.00 | 0 | 2 | |
| multiple_alpha.psd | 100.00 | 0 | 2 | |
| selection.psd | 100.00 | 0 | 2 | |
| spot_color.psd | 100.00 | 0 | 2 | |
| **Category average** | **100.00** | | | |

### color_mode

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| bitmap_1bit.psd | 100.00 | 0 | 1 | |
| bitmap_mode.psd | 100.00 | 0 | 1 | |
| cmyk_16bit.psd | 100.00 | 0 | 1 | |
| cmyk_mode.psd | 100.00 | 0 | 2 | |
| cmyk_with_color.psd | 100.00 | 0 | 2 | |
| depth_16bit.psd | 100.00 | 0 | 1 | |
| depth_16bit_layers.psd | 100.00 | 0 | 3 | |
| depth_32bit.psd | 100.00 | 0 | 1 | |
| depth_32bit_layers.psd | 100.00 | 0 | 1 | |
| grayscale_16bit.psd | 100.00 | 0 | 2 | |
| grayscale_alpha.psd | 100.00 | 0 | 2 | |
| grayscale_mode.psd | 100.00 | 0 | 2 | |
| indexed_color.psd | 100.00 | 0 | 1 | |
| lab_mode.psd | 100.00 | 0 | 2 | |
| lab_with_layers.psd | 100.00 | 0 | 2 | |
| multichannel_mode.psd | 100.00 | 0 | 1 | |
| **Category average** | **100.00** | | | |

### document

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| artboard.psd | 100.00 | 0 | 0 | |
| artboard_bg_black.psd | 100.00 | 0 | 0 | |
| artboard_bg_custom_color.psd | 100.00 | 0 | 0 | |
| artboard_bg_transparent.psd | 100.00 | 0 | 0 | |
| artboard_bg_white.psd | 100.00 | 0 | 0 | |
| artboard_different_backgrounds.psd | 100.00 | 0 | 0 | |
| artboard_with_text_and_adjustment.psd | 99.59 | 2 | 0 | |
| artboards_grid_four.psd | 80.83 | 0 | 0 | |
| artboards_three_sizes.psd | 100.00 | 0 | 0 | |
| artboards_two.psd | 69.76 | 0 | 0 | |
| blank_document.psd | 100.00 | 0 | 1 | |
| dpi_300.psd | 70.59 | 2 | 1 | |
| flattened.psd | 100.00 | 0 | 1 | |
| flattened_bg.psd | 100.00 | 0 | 1 | |
| foreground_background_color.psd | 100.00 | 0 | 2 | |
| frame_ellipse.psd | 100.00 | 0 | 1 | |
| frame_hidden.psd | 100.00 | 0 | 1 | |
| frame_inside_artboard.psd | 100.00 | 0 | 0 | |
| frame_overlapping_canvas_edge.psd | 100.00 | 0 | 1 | |
| frame_rect.psd | 100.00 | 0 | 1 | |
| frame_two.psd | 100.00 | 0 | 1 | |
| guides.psd | 100.00 | 0 | 1 | |
| guides_grid.psd | 100.00 | 0 | 1 | |
| guides_hv.psd | 100.00 | 0 | 2 | |
| guides_multiple.psd | 100.00 | 0 | 1 | |
| high_resolution.psd | 44.65 | 2 | 1 | |
| icc_adobe_rgb.psd | 100.00 | 0 | 2 | |
| icc_none.psd | 100.00 | 0 | 2 | |
| icc_prophoto_rgb.psd | 100.00 | 0 | 2 | |
| icc_srgb.psd | 100.00 | 0 | 2 | |
| pixel_aspect_nonsquare.psd | 100.00 | 0 | 2 | |
| resolution_150dpi.psd | 64.95 | 2 | 1 | |
| resolution_600dpi.psd | 32.96 | 2 | 1 | |
| resolution_96dpi.psd | 100.00 | 0 | 2 | |
| **Category average** | **93.04** | | | |

### effect

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| color_overlay.psd | 100.00 | 0 | 2 | |
| color_overlay_blendmode.psd | 55.44 | 1 | 2 | |
| combined_3.psd | 94.11 | 3 | 2 | |
| disabled.psd | 100.00 | 0 | 2 | |
| drop_shadow.psd | 94.76 | 1 | 2 | |
| drop_shadow_knockout.psd | 91.62 | 1 | 2 | |
| drop_shadow_noise.psd | 100.00 | 1 | 2 | |
| drop_shadow_spread.psd | 100.00 | 1 | 2 | |
| global_light.psd | 100.00 | 1 | 2 | |
| gradient_overlay.psd | 0.00 | 1 | 2 | |
| gradient_overlay2.psd | 0.00 | 1 | 2 | |
| gradient_overlay_classic.psd | 100.00 | 1 | 1 | |
| gradient_overlay_linear.psd | 100.00 | 1 | 1 | |
| gradient_overlay_perceptual.psd | 100.00 | 1 | 1 | |
| gradient_overlay_perceptual_radial.psd | 100.00 | 1 | 1 | |
| gradient_overlay_smooth.psd | 100.00 | 1 | 1 | |
| gradient_overlay_stripes.psd | 100.00 | 1 | 1 | |
| inner_glow.psd | 93.40 | 1 | 2 | |
| inner_glow_center.psd | 15.30 | 1 | 2 | |
| inner_shadow.psd | 94.73 | 1 | 2 | |
| knockout_deep.psd | 100.00 | 0 | 3 | |
| knockout_shallow.psd | 100.00 | 0 | 3 | |
| multiple_effects.psd | 97.00 | 1 | 2 | |
| multiple_styled_layers.psd | 96.87 | 3 | 4 | |
| outer_glow.psd | 100.00 | 1 | 2 | |
| outer_glow_spread.psd | 100.00 | 1 | 2 | |
| pattern_overlay_angle.psd | 2.80 | 1 | 1 | |
| satin.psd | 12.86 | 1 | 2 | |
| scaled.psd | 94.76 | 1 | 2 | |
| stroke_center.psd | 99.49 | 0 | 2 | |
| stroke_effect.psd | 100.00 | 0 | 2 | |
| stroke_gradient.psd | 100.00 | 0 | 2 | |
| stroke_gradient_smooth.psd | 76.25 | 1 | 1 | |
| stroke_gradient_stripes.psd | 60.87 | 1 | 1 | |
| stroke_inside.psd | 100.00 | 0 | 2 | |
| stroke_outside.psd | 100.00 | 0 | 2 | |
| stroke_pattern_angle.psd | 91.41 | 1 | 1 | |
| **Category average** | **83.02** | | | |

### fill

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| gradient_angle.psd | 100.00 | 0 | 1 | |
| gradient_diamond.psd | 0.00 | 1 | 1 | |
| gradient_dither.psd | 100.00 | 0 | 1 | |
| gradient_interp_all_stacked.psd | 100.00 | 0 | 1 | |
| gradient_interp_classic.psd | 100.00 | 0 | 1 | |
| gradient_interp_classic_midpoint.psd | 100.00 | 0 | 1 | |
| gradient_interp_linear.psd | 100.00 | 0 | 1 | |
| gradient_interp_linear_reverse_dither.psd | 100.00 | 0 | 1 | |
| gradient_interp_perceptual.psd | 100.00 | 0 | 1 | |
| gradient_interp_perceptual_angle.psd | 100.00 | 0 | 1 | |
| gradient_interp_perceptual_diamond.psd | 0.28 | 1 | 1 | |
| gradient_interp_perceptual_radial.psd | 100.00 | 0 | 1 | |
| gradient_interp_perceptual_reflected.psd | 100.00 | 0 | 1 | |
| gradient_interp_perceptual_scale_offset.psd | 100.00 | 0 | 1 | |
| gradient_interp_smooth.psd | 100.00 | 0 | 1 | |
| gradient_interp_smooth_transparency.psd | 100.00 | 0 | 1 | |
| gradient_interp_stripes.psd | 100.00 | 0 | 1 | |
| gradient_interp_stripes_five.psd | 93.26 | 0 | 1 | |
| gradient_interp_stripes_radial.psd | 100.00 | 0 | 1 | |
| gradient_linear.psd | 100.00 | 0 | 1 | |
| gradient_opacity_stops.psd | 100.00 | 0 | 0 | |
| gradient_radial.psd | 100.00 | 0 | 1 | |
| gradient_reflected.psd | 100.00 | 0 | 1 | |
| gradient_three_stops.psd | 100.00 | 0 | 1 | |
| multiple_solid_colors.psd | 100.00 | 0 | 4 | |
| opacity.psd | 100.00 | 0 | 2 | |
| opacity_1.psd | 100.00 | 0 | 2 | |
| pattern.psd | 0.00 | 1 | 1 | |
| pattern_angle_0.psd | 42.17 | 1 | 1 | |
| pattern_angle_30.psd | 58.49 | 1 | 1 | |
| pattern_angle_45_scale_50.psd | 87.84 | 1 | 1 | |
| pattern_angle_negative_scale_200.psd | 36.66 | 1 | 1 | |
| solid_color_fill.psd | 100.00 | 0 | 2 | |
| vs_opacity.psd | 100.00 | 0 | 2 | |
| **Category average** | **85.84** | | | |

### filter

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| add_noise.psd | 100.00 | 0 | 2 | |
| emboss.psd | 100.00 | 0 | 2 | |
| gaussian_blur.psd | 100.00 | 0 | 2 | |
| median.psd | 100.00 | 0 | 2 | |
| motion_blur.psd | 100.00 | 0 | 2 | |
| radial_blur.psd | 100.00 | 0 | 2 | |
| spherize.psd | 100.00 | 0 | 2 | |
| twirl.psd | 100.00 | 0 | 2 | |
| unsharp_mask.psd | 100.00 | 0 | 2 | |
| **Category average** | **100.00** | | | |

### group

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| blend_clipped.psd | 100.00 | 0 | 3 | |
| blend_mode.psd | 100.00 | 0 | 3 | |
| blend_multiply.psd | 0.00 | 0 | 3 | |
| blend_normal.psd | 100.00 | 0 | 3 | |
| deep_nesting_10.psd | 100.00 | 0 | 2 | |
| empty_group.psd | 100.00 | 0 | 1 | |
| group.psd | 100.00 | 0 | 3 | |
| group_closed.psd | 100.00 | 0 | 2 | |
| many_groups.psd | 100.00 | 0 | 6 | |
| nested_groups.psd | 100.00 | 0 | 2 | |
| nested_groups_blend.psd | 74.75 | 1 | 3 | |
| nesting_5_levels.psd | 100.00 | 0 | 2 | |
| opacity.psd | 100.00 | 0 | 2 | |
| pass_through_group.psd | 100.00 | 0 | 3 | |
| passthrough.psd | 100.00 | 0 | 3 | |
| siblings.psd | 100.00 | 0 | 6 | |
| with_vector_mask.psd | 100.00 | 0 | 2 | |
| **Category average** | **92.63** | | | |

### layer

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| 100.psd | 100.00 | 0 | 101 | |
| 50.psd | 100.00 | 0 | 1 | |
| background_layer.psd | 100.00 | 0 | 2 | |
| background_locked.psd | 100.00 | 0 | 2 | |
| color_blue.psd | 100.00 | 0 | 2 | |
| color_gray.psd | 100.00 | 0 | 2 | |
| color_green.psd | 100.00 | 0 | 2 | |
| color_orange.psd | 100.00 | 0 | 2 | |
| color_red.psd | 100.00 | 0 | 2 | |
| color_tag.psd | 100.00 | 0 | 3 | |
| color_violet.psd | 100.00 | 0 | 2 | |
| color_yellow.psd | 100.00 | 0 | 2 | |
| empty.psd | 100.00 | 0 | 1 | |
| empty_layer.psd | 100.00 | 0 | 1 | |
| flipped_horizontal.psd | 100.00 | 0 | 2 | |
| flipped_vertical.psd | 100.00 | 0 | 2 | |
| hidden.psd | 100.00 | 0 | 2 | |
| linked_layers.psd | 100.00 | 0 | 3 | |
| locked_all.psd | 100.00 | 0 | 2 | |
| locked_layer.psd | 100.00 | 0 | 2 | |
| locked_pixels.psd | 100.00 | 0 | 2 | |
| locked_position.psd | 100.00 | 0 | 2 | |
| locked_transparent.psd | 100.00 | 0 | 2 | |
| long_name.psd | 100.00 | 0 | 2 | |
| many_layers.psd | 99.60 | 10 | 1 | |
| mixed_layers.psd | 99.76 | 1 | 0 | |
| moved.psd | 100.00 | 0 | 2 | |
| name_empty.psd | 100.00 | 0 | 2 | |
| name_special.psd | 100.00 | 0 | 2 | |
| name_special_chars.psd | 100.00 | 0 | 5 | |
| name_unicode.psd | 100.00 | 0 | 2 | |
| negative_bounds.psd | 100.00 | 0 | 2 | |
| opacity.psd | 100.00 | 0 | 2 | |
| opacity_1.psd | 100.00 | 0 | 2 | |
| opacity_99.psd | 100.00 | 0 | 2 | |
| opacity_gradient.psd | 100.00 | 0 | 6 | |
| order.psd | 100.00 | 0 | 4 | |
| order_rgb.psd | 100.00 | 0 | 4 | |
| outside_canvas.psd | 100.00 | 0 | 2 | |
| raster_transparency.psd | 100.00 | 0 | 1 | |
| rotated.psd | 100.00 | 0 | 2 | |
| scaled.psd | 100.00 | 0 | 2 | |
| transformed.psd | 100.00 | 0 | 2 | |
| transparency_shapes_layer.psd | 100.00 | 1 | 2 | |
| **Category average** | **99.99** | | | |

### layer_comp

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| appearance.psd | 100.00 | 1 | 2 | |
| comp.psd | 100.00 | 0 | 3 | |
| comps.psd | 100.00 | 0 | 3 | |
| position.psd | 100.00 | 0 | 2 | |
| visibility.psd | 100.00 | 0 | 4 | |
| **Category average** | **100.00** | | | |

### mask

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| clipping_chain.psd | 37.21 | 2 | 4 | |
| clipping_mask.psd | 26.01 | 1 | 2 | |
| clipping_mask_chain.psd | 50.41 | 2 | 3 | |
| density.psd | 100.00 | 0 | 2 | |
| disabled.psd | 100.00 | 0 | 2 | |
| feather.psd | 100.00 | 0 | 2 | |
| mask.psd | 100.00 | 0 | 2 | |
| mask_disabled.psd | 100.00 | 0 | 2 | |
| mask_inverted.psd | 100.00 | 0 | 2 | |
| multiple_layer_masks.psd | 100.00 | 0 | 3 | |
| multiple_masks.psd | 42.10 | 1 | 1 | |
| vector_mask_combined.psd | 100.00 | 0 | 1 | |
| vector_mask_density.psd | 66.72 | 1 | 1 | |
| vector_mask_disabled.psd | 100.00 | 0 | 1 | |
| vector_mask_ellipse.psd | 100.00 | 0 | 1 | |
| vector_mask_feather.psd | 92.38 | 1 | 1 | |
| vector_mask_rectangle.psd | 100.00 | 0 | 1 | |
| vector_mask_triangle.psd | 100.00 | 0 | 2 | |
| **Category average** | **84.16** | | | |

### misc

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| complex_layout.psd | 99.81 | 3 | 2 | |
| mixed_text_shape_raster.psd | 98.74 | 2 | 2 | |
| normal_content.psd | 100.00 | 0 | 2 | |
| **Category average** | **99.52** | | | |

### psb

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| artboards.psb | 69.76 | 0 | 0 | |
| blank.psb | 100.00 | 0 | 1 | |
| clarity_and_grain.psb | 99.93 | 2 | 1 | |
| cmyk.psb | 100.00 | 0 | 1 | |
| depth_16bit.psb | 100.00 | 1 | 1 | |
| depth_32bit.psb | 100.00 | 0 | 1 | |
| gradient_and_adjustment.psb | 0.01 | 1 | 1 | |
| grayscale.psb | 100.00 | 0 | 1 | |
| group_nested.psb | 100.00 | 0 | 1 | |
| lab.psb | 100.00 | 0 | 1 | |
| layer_mask.psb | 84.67 | 1 | 1 | |
| layers.psb | 100.00 | 0 | 1 | |
| many_layers.psb | 100.00 | 0 | 1 | |
| pattern_fill.psb | 58.49 | 1 | 1 | |
| smart_object.psb | 100.00 | 0 | 2 | |
| tall_40000.psb | 100.00 | 0 | 1 | |
| text_and_effects.psb | 73.01 | 2 | 1 | |
| text_list.psb | 89.58 | 2 | 1 | |
| wide_40000.psb | 57.71 | 0 | 1 | |
| **Category average** | **85.96** | | | |

### shape

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| circle.psd | 100.00 | 0 | 1 | |
| ellipse.psd | 100.00 | 0 | 1 | |
| ellipse_tall.psd | 88.00 | 1 | 1 | |
| ellipse_wide.psd | 88.89 | 1 | 1 | |
| gradient_fill.psd | 100.00 | 0 | 1 | |
| gradient_fill_perceptual.psd | 100.00 | 0 | 1 | |
| gradient_fill_stripes.psd | 100.00 | 0 | 1 | |
| multiple_on_layer.psd | 3.31 | 1 | 1 | |
| multiple_paths.psd | 100.00 | 0 | 2 | |
| no_fill.psd | 100.00 | 0 | 1 | |
| path_bezier.psd | 100.00 | 0 | 2 | |
| pattern_fill_angle.psd | 59.87 | 1 | 1 | |
| rect_full.psd | 100.00 | 0 | 1 | |
| rect_small.psd | 100.00 | 0 | 1 | |
| saved_path.psd | 100.00 | 0 | 2 | |
| square.psd | 100.00 | 0 | 1 | |
| stroke_gradient.psd | 90.88 | 1 | 1 | |
| stroke_gradient_perceptual.psd | 73.54 | 1 | 1 | |
| stroke_pattern_angle.psd | 89.45 | 1 | 1 | |
| vector_stroke.psd | 100.00 | 0 | 1 | |
| **Category average** | **89.70** | | | |

### smart

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| filter_blur.psd | 100.00 | 0 | 2 | |
| filter_gaussian_20.psd | 100.00 | 0 | 2 | |
| filter_motion_blur.psd | 100.00 | 0 | 2 | |
| filter_multiple.psd | 100.00 | 0 | 2 | |
| filter_noise.psd | 100.00 | 0 | 2 | |
| filter_sharpen.psd | 100.00 | 0 | 2 | |
| filter_stack.psd | 100.00 | 0 | 2 | |
| object_embedded.psd | 100.00 | 0 | 2 | |
| object_linked.psd | 100.00 | 0 | 2 | |
| **Category average** | **100.00** | | | |

### text

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| align_center.psd | 90.73 | 1 | 1 | |
| align_justify.psd | 98.03 | 1 | 1 | |
| align_left.psd | 88.82 | 1 | 1 | |
| align_right.psd | 90.58 | 1 | 1 | |
| all_caps.psd | 83.77 | 1 | 1 | |
| anti_alias_crisp.psd | 79.11 | 1 | 1 | |
| anti_alias_none.psd | 84.25 | 2 | 1 | |
| anti_alias_sharp.psd | 80.39 | 1 | 1 | |
| anti_alias_smooth.psd | 82.03 | 1 | 1 | |
| anti_alias_strong.psd | 80.70 | 2 | 1 | |
| baseline_shift.psd | 72.59 | 2 | 1 | |
| bold.psd | 70.92 | 3 | 1 | |
| drop_shadow.psd | 99.11 | 3 | 2 | |
| emoji.psd | 40.44 | 3 | 1 | |
| faux_bold.psd | 78.34 | 2 | 1 | |
| faux_italic.psd | 86.90 | 2 | 1 | |
| horizontal_scale.psd | 74.24 | 2 | 1 | |
| hyphenation.psd | 97.84 | 1 | 1 | |
| indent_lr.psd | 98.28 | 1 | 1 | |
| italic.psd | 81.31 | 2 | 1 | |
| justify_all.psd | 98.13 | 1 | 1 | |
| large_font.psd | 56.64 | 2 | 1 | |
| leading.psd | 92.45 | 1 | 1 | |
| list_alpha_lower.psd | 89.64 | 2 | 1 | |
| list_alpha_upper.psd | 89.50 | 2 | 1 | |
| list_bullet.psd | 89.54 | 2 | 1 | |
| list_bullet_bold_font.psd | 79.75 | 3 | 1 | |
| list_bullet_centered.psd | 89.10 | 2 | 1 | |
| list_bullet_colored.psd | 91.21 | 3 | 1 | |
| list_bullet_paragraph_box.psd | 95.43 | 2 | 1 | |
| list_bullet_three_tiers.psd | 93.83 | 2 | 1 | |
| list_bullet_with_effect.psd | 74.92 | 3 | 1 | |
| list_mixed_with_plain.psd | 94.90 | 2 | 1 | |
| list_nested.psd | 93.58 | 2 | 1 | |
| list_numbered.psd | 89.58 | 2 | 1 | |
| list_numbered_long.psd | 92.42 | 2 | 1 | |
| list_numbered_mixed_fonts.psd | 85.01 | 6 | 1 | |
| list_numbered_nested_alpha.psd | 94.42 | 2 | 1 | |
| list_numbered_paragraph_box.psd | 94.81 | 2 | 1 | |
| list_numbered_zero_prefix.psd | 90.93 | 2 | 1 | |
| list_roman_lower.psd | 89.88 | 2 | 1 | |
| list_roman_upper.psd | 88.87 | 2 | 1 | |
| list_two_layers.psd | 91.18 | 4 | 1 | |
| long_content.psd | 99.14 | 1 | 1 | |
| mixed_fonts.psd | 89.69 | 3 | 1 | |
| mixed_styles.psd | 92.02 | 1 | 1 | |
| multiline.psd | 90.01 | 1 | 1 | |
| multiple_text_layers.psd | 92.49 | 3 | 1 | |
| nobreak.psd | 100.00 | 1 | 1 | |
| on_shape.psd | 99.61 | 2 | 1 | |
| paragraph_box.psd | 98.10 | 1 | 1 | |
| paragraph_indent.psd | 98.48 | 1 | 1 | |
| paragraph_spacing.psd | 99.09 | 1 | 1 | |
| positioned.psd | 92.29 | 1 | 1 | |
| rasterized.psd | 100.00 | 0 | 2 | |
| rotated.psd | 71.69 | 3 | 1 | |
| single_text_layer.psd | 93.47 | 1 | 1 | |
| small_caps.psd | 80.42 | 2 | 1 | |
| small_font.psd | 98.41 | 1 | 1 | |
| strikethrough.psd | 86.35 | 1 | 1 | |
| tracking.psd | 76.81 | 1 | 1 | |
| underline.psd | 78.75 | 1 | 1 | |
| vertical.psd | 89.02 | 2 | 1 | |
| vertical_scale.psd | 68.18 | 2 | 1 | |
| white_on_black.psd | 98.68 | 1 | 0 | |
| with_color.psd | 99.42 | 1 | 1 | |
| with_effect.psd | 68.70 | 3 | 1 | |
| **Category average** | **87.54** | | | |

### text_warp

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---|
| arc.psd | 65.87 | 2 | 1 | |
| arclower.psd | 58.10 | 3 | 1 | |
| arcupper.psd | 55.60 | 3 | 1 | |
| bulge.psd | 55.84 | 3 | 1 | |
| fish.psd | 67.09 | 3 | 1 | |
| fisheye.psd | 69.45 | 3 | 1 | |
| flag.psd | 64.34 | 2 | 1 | |
| hdistort.psd | 70.92 | 3 | 1 | |
| inflate.psd | 68.95 | 3 | 1 | |
| negative.psd | 56.70 | 3 | 1 | |
| rise.psd | 62.17 | 3 | 1 | |
| shelllower.psd | 58.68 | 3 | 1 | |
| shellupper.psd | 55.02 | 3 | 1 | |
| squeeze.psd | 74.28 | 3 | 1 | |
| twist.psd | 72.90 | 3 | 1 | |
| vdistort.psd | 81.17 | 3 | 1 | |
| wave.psd | 79.06 | 2 | 1 | |
| **Category average** | **65.66** | | | |

## 30 lowest-scoring files

Attributes are the `layer: attribute` entries of `unsupported_attributes.txt` from exporting the file with the same LVGL exporter. Ties at 0.00 are sorted by path.

| File | Baseline | Reported (layer: attribute) |
|---|---:|---|
| adjustment/brightness_legacy.psd | 0.00 | Brightness/Contrast 1: adjustment layer Brightness/Contrast |
| adjustment/exposure.psd | 0.00 | Exposure 1: adjustment layer Exposure |
| adjustment/invert.psd | 0.00 | Invert 1: adjustment layer Invert |
| adjustment/threshold.psd | 0.00 | Threshold 1: adjustment layer Threshold |
| blend_mode/color.psd | 0.00 | Color Layer: blend mode Color |
| blend_mode/colorburn.psd | 0.00 | Color Burn Layer: blend mode Color Burn |
| blend_mode/colordodge.psd | 0.00 | Color Dodge Layer: blend mode Color Dodge |
| blend_mode/exclusion.psd | 0.00 | Exclusion Layer: blend mode Exclusion |
| blend_mode/hardlight.psd | 0.00 | Hard Light Layer: blend mode Hard Light |
| blend_mode/hardmix.psd | 0.00 | Hard Mix Layer: blend mode Hard Mix |
| blend_mode/hue.psd | 0.00 | Hue Layer: blend mode Hue |
| blend_mode/lighten.psd | 0.00 | Lighten Layer: blend mode Lighten |
| blend_mode/luminosity.psd | 0.00 | Luminosity Layer: blend mode Luminosity |
| blend_mode/overlay.psd | 0.00 | Overlay Layer: blend mode Overlay |
| blend_mode/saturation.psd | 0.00 | Saturation Layer: blend mode Saturation |
| blend_mode/screen.psd | 0.00 | Screen Layer: blend mode Screen |
| effect/gradient_overlay.psd | 0.00 | Gradient Overlay Target: gradient overlay effect |
| effect/gradient_overlay2.psd | 0.00 | GradOverlay: gradient overlay effect |
| fill/gradient_diamond.psd | 0.00 | Diamond Gradient: diamond gradient fill |
| fill/pattern.psd | 0.00 | Pattern Fill: pattern fill |
| group/blend_multiply.psd | 0.00 | (none reported) |
| psb/gradient_and_adjustment.psb | 0.01 | Invert 1: adjustment layer Invert |
| adjustment/gradient_map_perceptual.psd | 0.09 | Gradient Map 1: adjustment layer Gradient Map |
| fill/gradient_interp_perceptual_diamond.psd | 0.28 | Gradient Fill 1: diamond gradient fill |
| blend_mode/opacity_fill_blend_combined.psd | 1.58 | Combined: blend mode Overlay |
| effect/pattern_overlay_angle.psd | 2.80 | Rectangle 1: pattern overlay effect |
| shape/multiple_on_layer.psd | 3.31 | Two Rects: path geometry |
| blend_mode/softlight.psd | 6.24 | Soft Light Layer: blend mode Soft Light |
| adjustment/black_white.psd | 9.80 | Black & White 1: adjustment layer Black & White |
| effect/satin.psd | 12.86 | Satin: satin effect |
