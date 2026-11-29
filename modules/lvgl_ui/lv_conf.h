/**
 * LVGL configuration for the lvgl_ui module, see doc/lvgl_ui/DESIGN.md
 *
 * Only settings that differ from LVGL defaults (lv_conf_internal.h)
 * are listed here.  LVGL defaults enable almost every widget, so
 * we must explicitly turn off what we don't use, or we pay in
 * module size, which is RAM on every cam.
 *
 * Rule of thumb: if a widget isn't used by lvgl_menu.c, keep it disabled.
 * Low mem cams are the limit.
 */

#ifndef _lv_conf_h_
#define _lv_conf_h_
#define LV_CONF_H // LVGL checks this to confirm the include worked

#include <stdint.h>

/* Memory.  LVGL makes many small allocs; ML malloc has noticeable
 * per-alloc overhead (it tracks file / line), so we use LVGL's own TLSF
 * allocator, on one pool that we get from ML malloc on first menu open.
 * String and sprintf funcs are LVGL builtins: we don't have a full libc. */
#define LV_USE_STDLIB_MALLOC    LV_STDLIB_BUILTIN
#define LV_USE_STDLIB_STRING    LV_STDLIB_BUILTIN
#define LV_USE_STDLIB_SPRINTF   LV_STDLIB_BUILTIN
/* EOS M: the menu peaks at ~25 kB (about 100 objects); 40 kB leaves
 * ~36 kB usable after TLSF overhead, ~30 % margin.  The 64 bit host
 * test needs more (bigger pointers, 37.6 kB peak).  A failed alloc
 * only logs (lvgl_port_assert()) and then crashes, so keep a margin;
 * the stats log shows the peak (heap peak / total). */
#if UINTPTR_MAX > 0xffffffffu
#define LV_MEM_SIZE             (64 * 1024)
#else
#define LV_MEM_SIZE             (40 * 1024)
#endif
#define LV_MEM_POOL_INCLUDE     "lvgl_port.h"
#define LV_MEM_POOL_ALLOC       lvgl_port_pool_alloc

/* All LVGL calls are made from menu_redraw_task.  LVGL is not thread safe,
 * any other task wanting to change the UI must go via menu.c state. */
#define LV_USE_OS               LV_OS_NONE

/* LVGL renders L8 straight into the ML 8-bit indexed buffer, which
 * every cam has (on FEATURE_VRAM_RGBA cams the core converts it to
 * RGBA), with gray levels used as palette indices; our hooks blend
 * partial opacity in palette space (lvgl_l8_blend.h).  No draw buffer,
 * no conversion.  See lvgl_port.c and DESIGN.md section 8. */
#define LV_COLOR_FORMAT_DEFAULT LV_COLOR_FORMAT_L8
#define LV_USE_DRAW_SW_ASM          LV_DRAW_SW_ASM_CUSTOM
#define LV_DRAW_SW_ASM_CUSTOM_INCLUDE "lvgl_l8_blend.h"
#define LV_DEF_REFR_PERIOD      40
#define LV_DPI_DEF              130

/* Only formats we need to render to or decode from */
#define LV_DRAW_SW_SUPPORT_RGB565                0
#define LV_DRAW_SW_SUPPORT_L8                    1
#define LV_DRAW_SW_SUPPORT_RGB565_SWAPPED        0
#define LV_DRAW_SW_SUPPORT_RGB565A8              0
#define LV_DRAW_SW_SUPPORT_RGB888                0
#define LV_DRAW_SW_SUPPORT_XRGB8888              0
#define LV_DRAW_SW_SUPPORT_ARGB8888              0
#define LV_DRAW_SW_SUPPORT_ARGB8888_PREMULTIPLIED 0
#define LV_DRAW_SW_SUPPORT_AL88                  0
#define LV_DRAW_SW_SUPPORT_A8                    1
#define LV_DRAW_SW_SUPPORT_I1                    0

/* Rounded corners and simple shadows are what make it look modern;
 * complex gradients, transforms and vector graphics we don't need. */
#define LV_DRAW_SW_COMPLEX                   1
#define LV_DRAW_SW_SHADOW_CACHE_SIZE         0
#define LV_DRAW_SW_CIRCLE_CACHE_SIZE         4
#define LV_DRAW_LAYER_SIMPLE_BUF_SIZE        (8 * 1024)
#define LV_USE_DRAW_SW_COMPLEX_GRADIENTS     0
#define LV_USE_MATRIX                        0
#define LV_USE_VECTOR_GRAPHIC                0
#define LV_USE_FLOAT                         0

/* Debug.  Asserts call our handler, which logs, it doesn't halt the cam. */
#define LV_USE_LOG              0
#define LV_USE_ASSERT_NULL          1
#define LV_USE_ASSERT_MALLOC        1
#define LV_USE_ASSERT_STYLE         0
#define LV_USE_ASSERT_MEM_INTEGRITY 0
#define LV_USE_ASSERT_OBJ           0
#define LV_ASSERT_USE_CUSTOM_INCLUDE 1
#define LV_ASSERT_CUSTOM_INCLUDE    "lvgl_port.h" // defines LV_ASSERT_HANDLER

#define LV_USE_OBSERVER         0
#define LV_USE_SYSMON           0
#define LV_USE_PERF_MONITOR     0
#define LV_USE_MEM_MONITOR      0
#define LV_USE_PROFILER         0
#define LV_USE_SNAPSHOT         0
#define LV_USE_OBJ_ID           0
#define LV_USE_OBJ_NAME         0
#define LV_USE_OBJ_PROPERTY     0
#define LV_USE_TRANSLATION      0
#define LV_USE_GRIDNAV          0
#define LV_USE_GESTURE_RECOGNITION 0
#define LV_USE_BIDI             0

/* Fonts.  One builtin font so we always have something to draw with,
 * larger sizes can be loaded at runtime from card with lv_binfont
 * (ML/fonts/), so they cost no autoexec.bin space. */
#define LV_FONT_MONTSERRAT_14   0
#define LV_FONT_MONTSERRAT_20   0
/* ML's fonts: LVGL's Montserrat cut down to what ML uses, 2 bpp, made
 * at build time by fonts/subset_font.py (Makefile).  Also draw all of
 * ML's text, see lvgl_font.c. */
#define LV_FONT_CUSTOM_DECLARE  LV_FONT_DECLARE(ml_font_sans_20)
#define LV_FONT_DEFAULT         &ml_font_sans_20
#define LV_USE_FONT_PLACEHOLDER 1
#define LV_USE_FONT_COMPRESSED  0

/* Themes.  Default theme gives the modern look; dark variant
 * because ML is used outdoors at night as much as in daylight. */
#define LV_USE_THEME_DEFAULT        1
#define LV_THEME_DEFAULT_DARK       1
#define LV_THEME_DEFAULT_GROW       0
#define LV_THEME_DEFAULT_TRANSITION_TIME 0
#define LV_USE_THEME_SIMPLE         0
#define LV_USE_THEME_MONO           0

#define LV_USE_FLEX             1
#define LV_USE_GRID             0

/* Widgets, keep this list short: lvgl_menu.c only uses plain objects
 * and labels.  Each enabled widget costs code even when unused, as the
 * default theme references it (~12 kB for these, ARM). */
#define LV_USE_LABEL        1
#define LV_USE_BUTTON       0
#define LV_USE_LIST         0
#define LV_USE_SWITCH       0
#define LV_USE_BAR          0
#define LV_USE_SLIDER       0
#define LV_USE_ROLLER       0
#define LV_USE_DROPDOWN     0
#define LV_USE_TABVIEW      0
#define LV_USE_MSGBOX       0
#define LV_USE_IMAGE        0
#define LV_USE_LINE         0

#define LV_USE_ANIMIMG      0
#define LV_USE_ARC          0
#define LV_USE_ARCLABEL     0
#define LV_USE_BUTTONMATRIX 0
#define LV_USE_CALENDAR     0
#define LV_USE_CANVAS       0
#define LV_USE_CHART        0
#define LV_USE_CHECKBOX     0
#define LV_USE_IMAGEBUTTON  0
#define LV_USE_KEYBOARD     0
#define LV_USE_LED          0
#define LV_USE_MENU         0
#define LV_USE_SCALE        0
#define LV_USE_SPAN         0
#define LV_USE_SPINBOX      0
#define LV_USE_SPINNER      0
#define LV_USE_TABLE        0
#define LV_USE_TEXTAREA     0
#define LV_USE_TILEVIEW     0
#define LV_USE_WIN          0

/* No filesystem drivers yet; FIO wrapper is future work,
 * needed for lv_binfont loading. */
#define LV_USE_FS_STDIO     0
#define LV_USE_FS_POSIX     0
#define LV_USE_FS_FATFS     0

#define LV_BUILD_EXAMPLES   0
#define LV_BUILD_DEMOS      0

#endif // _lv_conf_h_
