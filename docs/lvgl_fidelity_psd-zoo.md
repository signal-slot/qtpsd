# LVGL exporter fidelity on psd-zoo (baseline and final)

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
- Columns: **Baseline** = score; **Unsupported** = number of reportUnsupported entries; **Images** = number of files written under `images/`; **Final** = score of the final-record survey on the integration tip after the native items (same command, `QTPSD_LVGL_SURVEY`; TinyTTF fonts present on the host); the Unsupported and Images columns are the baseline counts. The final survey was run twice and reproduced identically. The "30 lowest-scoring files" list at the end is the baseline list.
- Scored files: 445. Source commit 32646aa8.

## Overall

**Overall average: baseline 85.24%, final 93.10%** over 445 files (+7.85 points).

The final column is measured with the fonts of the host (TinyTTF, `fonts/` in the export). With `QTPSD_LVGL_TTF_FONTS=0` (all text on the built-in Montserrat, as on a host without the font files) the same survey gives an overall average of 91.51%; the guard tests carry both floors for the text and text_warp rows.

| Category | Files | Baseline average | Final average |
|---|---:|---:|---:|
| adjustment | 41 | 74.84 | 87.87 |
| bevel | 8 | 98.40 | 98.40 |
| blend_mode | 28 | 36.91 | 67.48 |
| canvas | 15 | 92.97 | 99.59 |
| channel | 4 | 100.00 | 100.00 |
| color_mode | 16 | 100.00 | 100.00 |
| document | 34 | 93.04 | 99.73 |
| effect | 37 | 83.02 | 85.06 |
| fill | 34 | 85.84 | 100.00 |
| filter | 9 | 100.00 | 100.00 |
| group | 17 | 92.63 | 100.00 |
| layer | 44 | 99.99 | 99.99 |
| layer_comp | 5 | 100.00 | 100.00 |
| mask | 18 | 84.16 | 97.73 |
| misc | 3 | 99.52 | 99.91 |
| psb | 19 | 85.96 | 95.99 |
| shape | 20 | 89.70 | 97.66 |
| smart | 9 | 100.00 | 100.00 |
| text | 67 | 87.54 | 94.49 |
| text_warp | 17 | 65.66 | 67.65 |

## Per category

### adjustment

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| black_white.psd | 9.80 | 1 | 2 | 9.80 |
| brightness.psd | 49.02 | 1 | 2 | 100.00 |
| brightness_legacy.psd | 0.00 | 1 | 2 | 100.00 |
| clarity_clipped.psd | 100.00 | 1 | 1 | 100.00 |
| clarity_dehaze.psd | 100.00 | 1 | 1 | 100.00 |
| clarity_dehaze_both.psd | 98.25 | 1 | 1 | 98.25 |
| clarity_dehaze_max.psd | 40.15 | 1 | 1 | 40.15 |
| clarity_grain_stacked.psd | 33.77 | 3 | 1 | 99.21 |
| clarity_negative.psd | 100.00 | 1 | 1 | 100.00 |
| clarity_positive.psd | 100.00 | 1 | 1 | 100.00 |
| clipped.psd | 84.58 | 1 | 3 | 100.00 |
| color_balance.psd | 100.00 | 1 | 2 | 100.00 |
| color_lookup.psd | 100.00 | 1 | 1 | 100.00 |
| curves.psd | 100.00 | 1 | 2 | 100.00 |
| curves_perchannel.psd | 90.02 | 1 | 2 | 100.00 |
| dehaze_negative.psd | 99.34 | 1 | 1 | 99.34 |
| dehaze_positive.psd | 91.64 | 1 | 1 | 91.64 |
| disabled.psd | 100.00 | 1 | 2 | 100.00 |
| exposure.psd | 0.00 | 1 | 2 | 100.00 |
| gradient_map.psd | 86.45 | 1 | 2 | 86.45 |
| gradient_map_custom.psd | 40.21 | 1 | 2 | 40.21 |
| gradient_map_perceptual.psd | 0.09 | 1 | 1 | 0.09 |
| grain.psd | 100.00 | 1 | 1 | 100.00 |
| grain_blend_overlay.psd | 100.00 | 1 | 1 | 100.00 |
| grain_clipped.psd | 99.98 | 1 | 1 | 99.98 |
| grain_coarse.psd | 99.92 | 1 | 1 | 99.92 |
| grain_fine.psd | 100.00 | 1 | 1 | 100.00 |
| grain_hidden.psd | 100.00 | 1 | 1 | 100.00 |
| grain_max.psd | 99.57 | 1 | 1 | 99.57 |
| grain_smooth_large.psd | 99.63 | 1 | 1 | 99.63 |
| hue_saturation.psd | 100.00 | 1 | 2 | 100.00 |
| invert.psd | 0.00 | 1 | 2 | 100.00 |
| levels.psd | 100.00 | 1 | 2 | 100.00 |
| levels_perchannel.psd | 38.32 | 1 | 2 | 100.00 |
| photo_filter.psd | 100.00 | 1 | 2 | 100.00 |
| posterize.psd | 38.32 | 1 | 2 | 38.32 |
| selective_color.psd | 100.00 | 1 | 2 | 100.00 |
| selective_perchannel.psd | 100.00 | 1 | 2 | 100.00 |
| threshold.psd | 0.00 | 1 | 2 | 0.00 |
| vibrance.psd | 100.00 | 1 | 2 | 100.00 |
| with_mask.psd | 69.47 | 1 | 2 | 100.00 |
| **Category average** | **74.84** | | | **87.87** |

### bevel

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| chisel_hard.psd | 97.82 | 1 | 2 | 97.82 |
| chisel_soft.psd | 97.82 | 1 | 2 | 97.82 |
| emboss.psd | 95.93 | 1 | 2 | 95.93 |
| emboss_style.psd | 98.64 | 1 | 2 | 98.64 |
| outer.psd | 100.00 | 1 | 2 | 100.00 |
| pillow.psd | 99.17 | 1 | 2 | 99.17 |
| stroke_emboss.psd | 100.00 | 1 | 2 | 100.00 |
| texture.psd | 97.82 | 1 | 2 | 97.82 |
| **Category average** | **98.40** | | | **98.40** |

### blend_mode

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| blend_interior_effects.psd | 99.98 | 1 | 2 | 100.00 |
| color.psd | 0.00 | 1 | 2 | 0.00 |
| colorburn.psd | 0.00 | 1 | 2 | 0.00 |
| colordodge.psd | 0.00 | 1 | 2 | 100.00 |
| darken.psd | 100.00 | 1 | 2 | 100.00 |
| darkercolor.psd | 100.00 | 1 | 3 | 100.00 |
| difference.psd | 100.00 | 0 | 2 | 100.00 |
| dissolve.psd | 66.55 | 1 | 2 | 66.55 |
| divide.psd | 38.32 | 1 | 2 | 100.00 |
| exclusion.psd | 0.00 | 1 | 2 | 100.00 |
| hardlight.psd | 0.00 | 1 | 2 | 100.00 |
| hardmix.psd | 0.00 | 1 | 2 | 100.00 |
| hue.psd | 0.00 | 1 | 2 | 0.00 |
| lighten.psd | 0.00 | 1 | 2 | 100.00 |
| lightercolor.psd | 15.15 | 1 | 3 | 15.15 |
| linearburn.psd | 100.00 | 1 | 2 | 100.00 |
| lineardodge.psd | 100.00 | 0 | 2 | 100.00 |
| linearlight.psd | 38.32 | 1 | 2 | 100.00 |
| luminosity.psd | 0.00 | 1 | 2 | 0.00 |
| multiply.psd | 100.00 | 0 | 2 | 100.00 |
| opacity_fill_blend_combined.psd | 1.58 | 1 | 3 | 1.58 |
| overlay.psd | 0.00 | 1 | 2 | 0.00 |
| pinlight.psd | 38.32 | 1 | 2 | 100.00 |
| saturation.psd | 0.00 | 1 | 2 | 0.00 |
| screen.psd | 0.00 | 1 | 2 | 100.00 |
| softlight.psd | 6.24 | 1 | 2 | 6.24 |
| subtract.psd | 100.00 | 0 | 2 | 100.00 |
| vividlight.psd | 28.97 | 1 | 2 | 100.00 |
| **Category average** | **36.91** | | | **67.48** |

### canvas

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| 1024.psd | 100.00 | 0 | 2 | 100.00 |
| 1x1.psd | 100.00 | 0 | 1 | 100.00 |
| 1x1_rgb.psd | 100.00 | 0 | 2 | 100.00 |
| 4000.psd | 100.00 | 0 | 2 | 100.00 |
| 4000x3000.psd | 100.00 | 0 | 2 | 100.00 |
| 512.psd | 100.00 | 0 | 2 | 100.00 |
| landscape.psd | 70.90 | 1 | 1 | 98.12 |
| large.psd | 56.86 | 2 | 1 | 97.63 |
| no_background.psd | 100.00 | 0 | 1 | 100.00 |
| portrait.psd | 66.85 | 1 | 1 | 98.05 |
| purple_bg.psd | 100.00 | 0 | 1 | 100.00 |
| tall.psd | 100.00 | 0 | 2 | 100.00 |
| transparent.psd | 100.00 | 0 | 1 | 100.00 |
| transparent_background.psd | 100.00 | 0 | 1 | 100.00 |
| wide.psd | 100.00 | 0 | 2 | 100.00 |
| **Category average** | **92.97** | | | **99.59** |

### channel

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| alpha.psd | 100.00 | 0 | 2 | 100.00 |
| multiple_alpha.psd | 100.00 | 0 | 2 | 100.00 |
| selection.psd | 100.00 | 0 | 2 | 100.00 |
| spot_color.psd | 100.00 | 0 | 2 | 100.00 |
| **Category average** | **100.00** | | | **100.00** |

### color_mode

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| bitmap_1bit.psd | 100.00 | 0 | 1 | 100.00 |
| bitmap_mode.psd | 100.00 | 0 | 1 | 100.00 |
| cmyk_16bit.psd | 100.00 | 0 | 1 | 100.00 |
| cmyk_mode.psd | 100.00 | 0 | 2 | 100.00 |
| cmyk_with_color.psd | 100.00 | 0 | 2 | 100.00 |
| depth_16bit.psd | 100.00 | 0 | 1 | 100.00 |
| depth_16bit_layers.psd | 100.00 | 0 | 3 | 100.00 |
| depth_32bit.psd | 100.00 | 0 | 1 | 100.00 |
| depth_32bit_layers.psd | 100.00 | 0 | 1 | 100.00 |
| grayscale_16bit.psd | 100.00 | 0 | 2 | 100.00 |
| grayscale_alpha.psd | 100.00 | 0 | 2 | 100.00 |
| grayscale_mode.psd | 100.00 | 0 | 2 | 100.00 |
| indexed_color.psd | 100.00 | 0 | 1 | 100.00 |
| lab_mode.psd | 100.00 | 0 | 2 | 100.00 |
| lab_with_layers.psd | 100.00 | 0 | 2 | 100.00 |
| multichannel_mode.psd | 100.00 | 0 | 1 | 100.00 |
| **Category average** | **100.00** | | | **100.00** |

### document

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| artboard.psd | 100.00 | 0 | 0 | 100.00 |
| artboard_bg_black.psd | 100.00 | 0 | 0 | 100.00 |
| artboard_bg_custom_color.psd | 100.00 | 0 | 0 | 100.00 |
| artboard_bg_transparent.psd | 100.00 | 0 | 0 | 100.00 |
| artboard_bg_white.psd | 100.00 | 0 | 0 | 100.00 |
| artboard_different_backgrounds.psd | 100.00 | 0 | 0 | 100.00 |
| artboard_with_text_and_adjustment.psd | 99.59 | 2 | 0 | 100.00 |
| artboards_grid_four.psd | 80.83 | 0 | 0 | 100.00 |
| artboards_three_sizes.psd | 100.00 | 0 | 0 | 100.00 |
| artboards_two.psd | 69.76 | 0 | 0 | 100.00 |
| blank_document.psd | 100.00 | 0 | 1 | 100.00 |
| dpi_300.psd | 70.59 | 2 | 1 | 97.27 |
| flattened.psd | 100.00 | 0 | 1 | 100.00 |
| flattened_bg.psd | 100.00 | 0 | 1 | 100.00 |
| foreground_background_color.psd | 100.00 | 0 | 2 | 100.00 |
| frame_ellipse.psd | 100.00 | 0 | 1 | 100.00 |
| frame_hidden.psd | 100.00 | 0 | 1 | 100.00 |
| frame_inside_artboard.psd | 100.00 | 0 | 0 | 100.00 |
| frame_overlapping_canvas_edge.psd | 100.00 | 0 | 1 | 100.00 |
| frame_rect.psd | 100.00 | 0 | 1 | 100.00 |
| frame_two.psd | 100.00 | 0 | 1 | 100.00 |
| guides.psd | 100.00 | 0 | 1 | 100.00 |
| guides_grid.psd | 100.00 | 0 | 1 | 100.00 |
| guides_hv.psd | 100.00 | 0 | 2 | 100.00 |
| guides_multiple.psd | 100.00 | 0 | 1 | 100.00 |
| high_resolution.psd | 44.65 | 2 | 1 | 98.04 |
| icc_adobe_rgb.psd | 100.00 | 0 | 2 | 100.00 |
| icc_none.psd | 100.00 | 0 | 2 | 100.00 |
| icc_prophoto_rgb.psd | 100.00 | 0 | 2 | 100.00 |
| icc_srgb.psd | 100.00 | 0 | 2 | 100.00 |
| pixel_aspect_nonsquare.psd | 100.00 | 0 | 2 | 100.00 |
| resolution_150dpi.psd | 64.95 | 2 | 1 | 95.69 |
| resolution_600dpi.psd | 32.96 | 2 | 1 | 99.72 |
| resolution_96dpi.psd | 100.00 | 0 | 2 | 100.00 |
| **Category average** | **93.04** | | | **99.73** |

### effect

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| color_overlay.psd | 100.00 | 0 | 2 | 100.00 |
| color_overlay_blendmode.psd | 55.44 | 1 | 2 | 55.44 |
| combined_3.psd | 94.11 | 3 | 2 | 95.07 |
| disabled.psd | 100.00 | 0 | 2 | 100.00 |
| drop_shadow.psd | 94.76 | 1 | 2 | 94.76 |
| drop_shadow_knockout.psd | 91.62 | 1 | 2 | 91.62 |
| drop_shadow_noise.psd | 100.00 | 1 | 2 | 100.00 |
| drop_shadow_spread.psd | 100.00 | 1 | 2 | 100.00 |
| global_light.psd | 100.00 | 1 | 2 | 100.00 |
| gradient_overlay.psd | 0.00 | 1 | 2 | 0.00 |
| gradient_overlay2.psd | 0.00 | 1 | 2 | 0.00 |
| gradient_overlay_classic.psd | 100.00 | 1 | 1 | 100.00 |
| gradient_overlay_linear.psd | 100.00 | 1 | 1 | 100.00 |
| gradient_overlay_perceptual.psd | 100.00 | 1 | 1 | 100.00 |
| gradient_overlay_perceptual_radial.psd | 100.00 | 1 | 1 | 100.00 |
| gradient_overlay_smooth.psd | 100.00 | 1 | 1 | 100.00 |
| gradient_overlay_stripes.psd | 100.00 | 1 | 1 | 100.00 |
| inner_glow.psd | 93.40 | 1 | 2 | 100.00 |
| inner_glow_center.psd | 15.30 | 1 | 2 | 15.30 |
| inner_shadow.psd | 94.73 | 1 | 2 | 99.78 |
| knockout_deep.psd | 100.00 | 0 | 3 | 100.00 |
| knockout_shallow.psd | 100.00 | 0 | 3 | 100.00 |
| multiple_effects.psd | 97.00 | 1 | 2 | 97.00 |
| multiple_styled_layers.psd | 96.87 | 3 | 4 | 96.87 |
| outer_glow.psd | 100.00 | 1 | 2 | 100.00 |
| outer_glow_spread.psd | 100.00 | 1 | 2 | 100.00 |
| pattern_overlay_angle.psd | 2.80 | 1 | 1 | 2.80 |
| satin.psd | 12.86 | 1 | 2 | 12.86 |
| scaled.psd | 94.76 | 1 | 2 | 94.76 |
| stroke_center.psd | 99.49 | 0 | 2 | 99.49 |
| stroke_effect.psd | 100.00 | 0 | 2 | 100.00 |
| stroke_gradient.psd | 100.00 | 0 | 2 | 100.00 |
| stroke_gradient_smooth.psd | 76.25 | 1 | 1 | 100.00 |
| stroke_gradient_stripes.psd | 60.87 | 1 | 1 | 100.00 |
| stroke_inside.psd | 100.00 | 0 | 2 | 100.00 |
| stroke_outside.psd | 100.00 | 0 | 2 | 100.00 |
| stroke_pattern_angle.psd | 91.41 | 1 | 1 | 91.41 |
| **Category average** | **83.02** | | | **85.06** |

### fill

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| gradient_angle.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_diamond.psd | 0.00 | 1 | 1 | 100.00 |
| gradient_dither.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_interp_all_stacked.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_interp_classic.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_interp_classic_midpoint.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_interp_linear.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_interp_linear_reverse_dither.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_interp_perceptual.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_interp_perceptual_angle.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_interp_perceptual_diamond.psd | 0.28 | 1 | 1 | 100.00 |
| gradient_interp_perceptual_radial.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_interp_perceptual_reflected.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_interp_perceptual_scale_offset.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_interp_smooth.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_interp_smooth_transparency.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_interp_stripes.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_interp_stripes_five.psd | 93.26 | 0 | 1 | 100.00 |
| gradient_interp_stripes_radial.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_linear.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_opacity_stops.psd | 100.00 | 0 | 0 | 100.00 |
| gradient_radial.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_reflected.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_three_stops.psd | 100.00 | 0 | 1 | 100.00 |
| multiple_solid_colors.psd | 100.00 | 0 | 4 | 100.00 |
| opacity.psd | 100.00 | 0 | 2 | 100.00 |
| opacity_1.psd | 100.00 | 0 | 2 | 100.00 |
| pattern.psd | 0.00 | 1 | 1 | 100.00 |
| pattern_angle_0.psd | 42.17 | 1 | 1 | 100.00 |
| pattern_angle_30.psd | 58.49 | 1 | 1 | 99.99 |
| pattern_angle_45_scale_50.psd | 87.84 | 1 | 1 | 99.98 |
| pattern_angle_negative_scale_200.psd | 36.66 | 1 | 1 | 99.92 |
| solid_color_fill.psd | 100.00 | 0 | 2 | 100.00 |
| vs_opacity.psd | 100.00 | 0 | 2 | 100.00 |
| **Category average** | **85.84** | | | **100.00** |

### filter

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| add_noise.psd | 100.00 | 0 | 2 | 100.00 |
| emboss.psd | 100.00 | 0 | 2 | 100.00 |
| gaussian_blur.psd | 100.00 | 0 | 2 | 100.00 |
| median.psd | 100.00 | 0 | 2 | 100.00 |
| motion_blur.psd | 100.00 | 0 | 2 | 100.00 |
| radial_blur.psd | 100.00 | 0 | 2 | 100.00 |
| spherize.psd | 100.00 | 0 | 2 | 100.00 |
| twirl.psd | 100.00 | 0 | 2 | 100.00 |
| unsharp_mask.psd | 100.00 | 0 | 2 | 100.00 |
| **Category average** | **100.00** | | | **100.00** |

### group

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| blend_clipped.psd | 100.00 | 0 | 3 | 100.00 |
| blend_mode.psd | 100.00 | 0 | 3 | 100.00 |
| blend_multiply.psd | 0.00 | 0 | 3 | 100.00 |
| blend_normal.psd | 100.00 | 0 | 3 | 100.00 |
| deep_nesting_10.psd | 100.00 | 0 | 2 | 100.00 |
| empty_group.psd | 100.00 | 0 | 1 | 100.00 |
| group.psd | 100.00 | 0 | 3 | 100.00 |
| group_closed.psd | 100.00 | 0 | 2 | 100.00 |
| many_groups.psd | 100.00 | 0 | 6 | 100.00 |
| nested_groups.psd | 100.00 | 0 | 2 | 100.00 |
| nested_groups_blend.psd | 74.75 | 1 | 3 | 100.00 |
| nesting_5_levels.psd | 100.00 | 0 | 2 | 100.00 |
| opacity.psd | 100.00 | 0 | 2 | 100.00 |
| pass_through_group.psd | 100.00 | 0 | 3 | 100.00 |
| passthrough.psd | 100.00 | 0 | 3 | 100.00 |
| siblings.psd | 100.00 | 0 | 6 | 100.00 |
| with_vector_mask.psd | 100.00 | 0 | 2 | 100.00 |
| **Category average** | **92.63** | | | **100.00** |

### layer

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| 100.psd | 100.00 | 0 | 101 | 100.00 |
| 50.psd | 100.00 | 0 | 1 | 100.00 |
| background_layer.psd | 100.00 | 0 | 2 | 100.00 |
| background_locked.psd | 100.00 | 0 | 2 | 100.00 |
| color_blue.psd | 100.00 | 0 | 2 | 100.00 |
| color_gray.psd | 100.00 | 0 | 2 | 100.00 |
| color_green.psd | 100.00 | 0 | 2 | 100.00 |
| color_orange.psd | 100.00 | 0 | 2 | 100.00 |
| color_red.psd | 100.00 | 0 | 2 | 100.00 |
| color_tag.psd | 100.00 | 0 | 3 | 100.00 |
| color_violet.psd | 100.00 | 0 | 2 | 100.00 |
| color_yellow.psd | 100.00 | 0 | 2 | 100.00 |
| empty.psd | 100.00 | 0 | 1 | 100.00 |
| empty_layer.psd | 100.00 | 0 | 1 | 100.00 |
| flipped_horizontal.psd | 100.00 | 0 | 2 | 100.00 |
| flipped_vertical.psd | 100.00 | 0 | 2 | 100.00 |
| hidden.psd | 100.00 | 0 | 2 | 100.00 |
| linked_layers.psd | 100.00 | 0 | 3 | 100.00 |
| locked_all.psd | 100.00 | 0 | 2 | 100.00 |
| locked_layer.psd | 100.00 | 0 | 2 | 100.00 |
| locked_pixels.psd | 100.00 | 0 | 2 | 100.00 |
| locked_position.psd | 100.00 | 0 | 2 | 100.00 |
| locked_transparent.psd | 100.00 | 0 | 2 | 100.00 |
| long_name.psd | 100.00 | 0 | 2 | 100.00 |
| many_layers.psd | 99.60 | 10 | 1 | 99.70 |
| mixed_layers.psd | 99.76 | 1 | 0 | 99.99 |
| moved.psd | 100.00 | 0 | 2 | 100.00 |
| name_empty.psd | 100.00 | 0 | 2 | 100.00 |
| name_special.psd | 100.00 | 0 | 2 | 100.00 |
| name_special_chars.psd | 100.00 | 0 | 5 | 100.00 |
| name_unicode.psd | 100.00 | 0 | 2 | 100.00 |
| negative_bounds.psd | 100.00 | 0 | 2 | 100.00 |
| opacity.psd | 100.00 | 0 | 2 | 100.00 |
| opacity_1.psd | 100.00 | 0 | 2 | 100.00 |
| opacity_99.psd | 100.00 | 0 | 2 | 100.00 |
| opacity_gradient.psd | 100.00 | 0 | 6 | 100.00 |
| order.psd | 100.00 | 0 | 4 | 100.00 |
| order_rgb.psd | 100.00 | 0 | 4 | 100.00 |
| outside_canvas.psd | 100.00 | 0 | 2 | 100.00 |
| raster_transparency.psd | 100.00 | 0 | 1 | 100.00 |
| rotated.psd | 100.00 | 0 | 2 | 100.00 |
| scaled.psd | 100.00 | 0 | 2 | 100.00 |
| transformed.psd | 100.00 | 0 | 2 | 100.00 |
| transparency_shapes_layer.psd | 100.00 | 1 | 2 | 100.00 |
| **Category average** | **99.99** | | | **99.99** |

### layer_comp

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| appearance.psd | 100.00 | 1 | 2 | 100.00 |
| comp.psd | 100.00 | 0 | 3 | 100.00 |
| comps.psd | 100.00 | 0 | 3 | 100.00 |
| position.psd | 100.00 | 0 | 2 | 100.00 |
| visibility.psd | 100.00 | 0 | 4 | 100.00 |
| **Category average** | **100.00** | | | **100.00** |

### mask

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| clipping_chain.psd | 37.21 | 2 | 4 | 100.00 |
| clipping_mask.psd | 26.01 | 1 | 2 | 100.00 |
| clipping_mask_chain.psd | 50.41 | 2 | 3 | 100.00 |
| density.psd | 100.00 | 0 | 2 | 100.00 |
| disabled.psd | 100.00 | 0 | 2 | 100.00 |
| feather.psd | 100.00 | 0 | 2 | 100.00 |
| mask.psd | 100.00 | 0 | 2 | 100.00 |
| mask_disabled.psd | 100.00 | 0 | 2 | 100.00 |
| mask_inverted.psd | 100.00 | 0 | 2 | 100.00 |
| multiple_layer_masks.psd | 100.00 | 0 | 3 | 100.00 |
| multiple_masks.psd | 42.10 | 1 | 1 | 100.00 |
| vector_mask_combined.psd | 100.00 | 0 | 1 | 100.00 |
| vector_mask_density.psd | 66.72 | 1 | 1 | 66.72 |
| vector_mask_disabled.psd | 100.00 | 0 | 1 | 100.00 |
| vector_mask_ellipse.psd | 100.00 | 0 | 1 | 100.00 |
| vector_mask_feather.psd | 92.38 | 1 | 1 | 92.38 |
| vector_mask_rectangle.psd | 100.00 | 0 | 1 | 100.00 |
| vector_mask_triangle.psd | 100.00 | 0 | 2 | 100.00 |
| **Category average** | **84.16** | | | **97.73** |

### misc

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| complex_layout.psd | 99.81 | 3 | 2 | 99.95 |
| mixed_text_shape_raster.psd | 98.74 | 2 | 2 | 99.77 |
| normal_content.psd | 100.00 | 0 | 2 | 100.00 |
| **Category average** | **99.52** | | | **99.91** |

### psb

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| artboards.psb | 69.76 | 0 | 0 | 100.00 |
| blank.psb | 100.00 | 0 | 1 | 100.00 |
| clarity_and_grain.psb | 99.93 | 2 | 1 | 99.93 |
| cmyk.psb | 100.00 | 0 | 1 | 100.00 |
| depth_16bit.psb | 100.00 | 1 | 1 | 100.00 |
| depth_32bit.psb | 100.00 | 0 | 1 | 100.00 |
| gradient_and_adjustment.psb | 0.01 | 1 | 1 | 100.00 |
| grayscale.psb | 100.00 | 0 | 1 | 100.00 |
| group_nested.psb | 100.00 | 0 | 1 | 100.00 |
| lab.psb | 100.00 | 0 | 1 | 100.00 |
| layer_mask.psb | 84.67 | 1 | 1 | 84.67 |
| layers.psb | 100.00 | 0 | 1 | 100.00 |
| many_layers.psb | 100.00 | 0 | 1 | 100.00 |
| pattern_fill.psb | 58.49 | 1 | 1 | 99.99 |
| smart_object.psb | 100.00 | 0 | 2 | 100.00 |
| tall_40000.psb | 100.00 | 0 | 1 | 100.00 |
| text_and_effects.psb | 73.01 | 2 | 1 | 88.63 |
| text_list.psb | 89.58 | 2 | 1 | 92.84 |
| wide_40000.psb | 57.71 | 0 | 1 | 57.71 |
| **Category average** | **85.96** | | | **95.99** |

### shape

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| circle.psd | 100.00 | 0 | 1 | 100.00 |
| ellipse.psd | 100.00 | 0 | 1 | 100.00 |
| ellipse_tall.psd | 88.00 | 1 | 1 | 99.57 |
| ellipse_wide.psd | 88.89 | 1 | 1 | 99.67 |
| gradient_fill.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_fill_perceptual.psd | 100.00 | 0 | 1 | 100.00 |
| gradient_fill_stripes.psd | 100.00 | 0 | 1 | 100.00 |
| multiple_on_layer.psd | 3.31 | 1 | 1 | 100.00 |
| multiple_paths.psd | 100.00 | 0 | 2 | 100.00 |
| no_fill.psd | 100.00 | 0 | 1 | 100.00 |
| path_bezier.psd | 100.00 | 0 | 2 | 100.00 |
| pattern_fill_angle.psd | 59.87 | 1 | 1 | 100.00 |
| rect_full.psd | 100.00 | 0 | 1 | 100.00 |
| rect_small.psd | 100.00 | 0 | 1 | 100.00 |
| saved_path.psd | 100.00 | 0 | 2 | 100.00 |
| square.psd | 100.00 | 0 | 1 | 100.00 |
| stroke_gradient.psd | 90.88 | 1 | 1 | 90.88 |
| stroke_gradient_perceptual.psd | 73.54 | 1 | 1 | 73.54 |
| stroke_pattern_angle.psd | 89.45 | 1 | 1 | 89.45 |
| vector_stroke.psd | 100.00 | 0 | 1 | 100.00 |
| **Category average** | **89.70** | | | **97.66** |

### smart

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| filter_blur.psd | 100.00 | 0 | 2 | 100.00 |
| filter_gaussian_20.psd | 100.00 | 0 | 2 | 100.00 |
| filter_motion_blur.psd | 100.00 | 0 | 2 | 100.00 |
| filter_multiple.psd | 100.00 | 0 | 2 | 100.00 |
| filter_noise.psd | 100.00 | 0 | 2 | 100.00 |
| filter_sharpen.psd | 100.00 | 0 | 2 | 100.00 |
| filter_stack.psd | 100.00 | 0 | 2 | 100.00 |
| object_embedded.psd | 100.00 | 0 | 2 | 100.00 |
| object_linked.psd | 100.00 | 0 | 2 | 100.00 |
| **Category average** | **100.00** | | | **100.00** |

### text

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| align_center.psd | 90.73 | 1 | 1 | 93.11 |
| align_justify.psd | 98.03 | 1 | 1 | 98.35 |
| align_left.psd | 88.82 | 1 | 1 | 91.22 |
| align_right.psd | 90.58 | 1 | 1 | 90.08 |
| all_caps.psd | 83.77 | 1 | 1 | 92.54 |
| anti_alias_crisp.psd | 79.11 | 1 | 1 | 95.21 |
| anti_alias_none.psd | 84.25 | 2 | 1 | 99.91 |
| anti_alias_sharp.psd | 80.39 | 1 | 1 | 93.06 |
| anti_alias_smooth.psd | 82.03 | 1 | 1 | 98.46 |
| anti_alias_strong.psd | 80.70 | 2 | 1 | 97.33 |
| baseline_shift.psd | 72.59 | 2 | 1 | 96.97 |
| bold.psd | 70.92 | 3 | 1 | 97.15 |
| drop_shadow.psd | 99.11 | 3 | 2 | 99.97 |
| emoji.psd | 40.44 | 3 | 1 | 40.03 |
| faux_bold.psd | 78.34 | 2 | 1 | 96.06 |
| faux_italic.psd | 86.90 | 2 | 1 | 88.80 |
| horizontal_scale.psd | 74.24 | 2 | 1 | 96.48 |
| hyphenation.psd | 97.84 | 1 | 1 | 97.90 |
| indent_lr.psd | 98.28 | 1 | 1 | 98.17 |
| italic.psd | 81.31 | 2 | 1 | 89.99 |
| justify_all.psd | 98.13 | 1 | 1 | 98.60 |
| large_font.psd | 56.64 | 2 | 1 | 98.24 |
| leading.psd | 92.45 | 1 | 1 | 94.81 |
| list_alpha_lower.psd | 89.64 | 2 | 1 | 93.32 |
| list_alpha_upper.psd | 89.50 | 2 | 1 | 93.13 |
| list_bullet.psd | 89.54 | 2 | 1 | 94.00 |
| list_bullet_bold_font.psd | 79.75 | 3 | 1 | 95.88 |
| list_bullet_centered.psd | 89.10 | 2 | 1 | 89.80 |
| list_bullet_colored.psd | 91.21 | 3 | 1 | 98.16 |
| list_bullet_paragraph_box.psd | 95.43 | 2 | 1 | 97.82 |
| list_bullet_three_tiers.psd | 93.83 | 2 | 1 | 94.82 |
| list_bullet_with_effect.psd | 74.92 | 3 | 1 | 87.97 |
| list_mixed_with_plain.psd | 94.90 | 2 | 1 | 96.93 |
| list_nested.psd | 93.58 | 2 | 1 | 96.55 |
| list_numbered.psd | 89.58 | 2 | 1 | 92.84 |
| list_numbered_long.psd | 92.42 | 2 | 1 | 95.67 |
| list_numbered_mixed_fonts.psd | 85.01 | 6 | 1 | 94.80 |
| list_numbered_nested_alpha.psd | 94.42 | 2 | 1 | 95.83 |
| list_numbered_paragraph_box.psd | 94.81 | 2 | 1 | 96.97 |
| list_numbered_zero_prefix.psd | 90.93 | 2 | 1 | 95.23 |
| list_roman_lower.psd | 89.88 | 2 | 1 | 92.44 |
| list_roman_upper.psd | 88.87 | 2 | 1 | 90.49 |
| list_two_layers.psd | 91.18 | 4 | 1 | 94.57 |
| long_content.psd | 99.14 | 1 | 1 | 98.43 |
| mixed_fonts.psd | 89.69 | 3 | 1 | 93.83 |
| mixed_styles.psd | 92.02 | 1 | 1 | 93.82 |
| multiline.psd | 90.01 | 1 | 1 | 95.34 |
| multiple_text_layers.psd | 92.49 | 3 | 1 | 96.07 |
| nobreak.psd | 100.00 | 1 | 1 | 100.00 |
| on_shape.psd | 99.61 | 2 | 1 | 100.00 |
| paragraph_box.psd | 98.10 | 1 | 1 | 97.79 |
| paragraph_indent.psd | 98.48 | 1 | 1 | 97.17 |
| paragraph_spacing.psd | 99.09 | 1 | 1 | 97.38 |
| positioned.psd | 92.29 | 1 | 1 | 95.48 |
| rasterized.psd | 100.00 | 0 | 2 | 100.00 |
| rotated.psd | 71.69 | 3 | 1 | 98.59 |
| single_text_layer.psd | 93.47 | 1 | 1 | 97.09 |
| small_caps.psd | 80.42 | 2 | 1 | 83.44 |
| small_font.psd | 98.41 | 1 | 1 | 97.18 |
| strikethrough.psd | 86.35 | 1 | 1 | 97.69 |
| tracking.psd | 76.81 | 1 | 1 | 97.79 |
| underline.psd | 78.75 | 1 | 1 | 96.10 |
| vertical.psd | 89.02 | 2 | 1 | 89.89 |
| vertical_scale.psd | 68.18 | 2 | 1 | 98.93 |
| white_on_black.psd | 98.68 | 1 | 0 | 99.89 |
| with_color.psd | 99.42 | 1 | 1 | 100.00 |
| with_effect.psd | 68.70 | 3 | 1 | 79.52 |
| **Category average** | **87.54** | | | **94.49** |

### text_warp

| File | Baseline | Unsupported | Images | Final |
|---|---:|---:|---:|---:|
| arc.psd | 65.87 | 2 | 1 | 66.12 |
| arclower.psd | 58.10 | 3 | 1 | 64.70 |
| arcupper.psd | 55.60 | 3 | 1 | 59.31 |
| bulge.psd | 55.84 | 3 | 1 | 68.62 |
| fish.psd | 67.09 | 3 | 1 | 83.25 |
| fisheye.psd | 69.45 | 3 | 1 | 71.01 |
| flag.psd | 64.34 | 2 | 1 | 77.48 |
| hdistort.psd | 70.92 | 3 | 1 | 63.39 |
| inflate.psd | 68.95 | 3 | 1 | 64.45 |
| negative.psd | 56.70 | 3 | 1 | 48.92 |
| rise.psd | 62.17 | 3 | 1 | 59.57 |
| shelllower.psd | 58.68 | 3 | 1 | 61.77 |
| shellupper.psd | 55.02 | 3 | 1 | 58.34 |
| squeeze.psd | 74.28 | 3 | 1 | 70.65 |
| twist.psd | 72.90 | 3 | 1 | 72.62 |
| vdistort.psd | 81.17 | 3 | 1 | 68.12 |
| wave.psd | 79.06 | 2 | 1 | 91.71 |
| **Category average** | **65.66** | | | **67.65** |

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
