/**
 * LVGL configuration for the headless capture harness.
 * Only enables features needed for the generated C UIs, PNG decoding,
 * and snapshot rendering.
 */

#ifndef LV_CONF_H
#define LV_CONF_H

/* clang-format off */

#ifndef __ASSEMBLER__
#include <stdint.h>
#endif

/*====================
   COLOR SETTINGS
 *====================*/
#define LV_COLOR_DEPTH 32

/*====================
   MEMORY SETTINGS
 *====================*/
/* Host-side tool: use the C library allocator so large canvases and
 * image decode/encode are not capped by LVGL's built-in heap */
#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB

/*====================
   DISPLAY SETTINGS
 *====================*/
#define LV_DPI_DEF 130

/*====================
   DRAWING
 *====================*/
#define LV_USE_DRAW_SW 1
#define LV_USE_DRAW_SW_COMPLEX_GRADIENTS 1
#define LV_USE_DRAW_ARM2D 0
#define LV_USE_NEON 0
#define LV_USE_DRAW_SW_ASM LV_DRAW_SW_ASM_NONE

#define LV_GRADIENT_MAX_STOPS 8

/* Vector drawing (lv_draw_vector on a canvas layer, rendered by the bundled
 * ThorVG): shape layers with a custom path or an ellipse */
#define LV_USE_FLOAT 1
#define LV_USE_MATRIX 1
#define LV_USE_VECTOR_GRAPHIC 1
#define LV_USE_THORVG_INTERNAL 1

/*====================
   LOGGING
 *====================*/
#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1

/*====================
   FILESYSTEM
 *====================*/
#define LV_USE_FS_STDIO 1
#if LV_USE_FS_STDIO
    #define LV_FS_STDIO_LETTER 'A'
    #define LV_FS_STDIO_PATH ""
    #define LV_FS_STDIO_CACHE_SIZE 0
#endif

/*====================
   FONTS
 *====================*/
/* The generated code maps PSD font sizes to the nearest Montserrat size */
#define LV_FONT_MONTSERRAT_8  1
#define LV_FONT_MONTSERRAT_10 1
#define LV_FONT_MONTSERRAT_12 1
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_16 1
#define LV_FONT_MONTSERRAT_18 1
#define LV_FONT_MONTSERRAT_20 1
#define LV_FONT_MONTSERRAT_22 1
#define LV_FONT_MONTSERRAT_24 1
#define LV_FONT_MONTSERRAT_26 1
#define LV_FONT_MONTSERRAT_28 1
#define LV_FONT_MONTSERRAT_30 1
#define LV_FONT_MONTSERRAT_32 1
#define LV_FONT_MONTSERRAT_34 1
#define LV_FONT_MONTSERRAT_36 1
#define LV_FONT_MONTSERRAT_38 1
#define LV_FONT_MONTSERRAT_40 1
#define LV_FONT_MONTSERRAT_42 1
#define LV_FONT_MONTSERRAT_44 1
#define LV_FONT_MONTSERRAT_46 1
#define LV_FONT_MONTSERRAT_48 1

/*====================
   LIBS
 *====================*/
#define LV_USE_LODEPNG 1

/* TinyTTF: the generated code loads the text's own font files from the
 * export's fonts/ directory ("A:fonts/...") at the exact pixel size */
#define LV_USE_TINY_TTF 1
#if LV_USE_TINY_TTF
    #define LV_TINY_TTF_FILE_SUPPORT 1
    #define LV_TINY_TTF_CACHE_GLYPH_CNT 256
    #define LV_TINY_TTF_CACHE_KERNING_CNT 256
#endif

/* FreeType: color emoji, whose bitmaps TinyTTF cannot draw. CMakeLists.txt
 * defines it as 1 when it finds the library. */
#ifndef LV_USE_FREETYPE
    #define LV_USE_FREETYPE 0
#endif
#if LV_USE_FREETYPE
    #define LV_FREETYPE_USE_LVGL_PORT 0
    #define LV_FREETYPE_CACHE_FT_GLYPH_CNT 256
#endif

/*====================
   OTHERS
 *====================*/
#define LV_USE_SNAPSHOT 1

/*====================
   WIDGETS (minimal)
 *====================*/
#define LV_USE_LABEL 1
#define LV_USE_SPAN 1    /* lv_spangroup: text with mixed run styles */
#define LV_USE_IMAGE 1
#define LV_USE_CANVAS 1  /* vector-drawn shape paths */
#define LV_USE_BUTTON 1
#define LV_USE_SLIDER 1

/* clang-format on */

#endif /* LV_CONF_H */
