/**
 * LVGL_UI_L8 build: palette-aware blending hooks for LVGL's L8 renderer.
 *
 * In this build LVGL renders 8 bit L8 straight into bmp_vram(), and our
 * colours are gray(i) where i is an ML palette index, so each L8 pixel
 * *is* a palette index (lv_color_luminance() maps gray v to v exactly).
 * Full opacity fills just copy the index, which is right.  Partial
 * opacity (anti-aliased glyph and corner edges, translucent fills)
 * would average two indices, which is meaningless, so we take over
 * exactly those blends; see lvgl_port_l8_blend() in lvgl_port.c.
 *
 * Included by LVGL's own sources (LV_DRAW_SW_ASM_CUSTOM_INCLUDE, after
 * lvgl_public.h, but sometimes before lv_result_t exists), so: macros
 * and plain C declarations only, no ML headers.  The hooks return int:
 * LVGL only compares the result with LV_RESULT_INVALID.
 */

#ifndef _lvgl_l8_blend_h_
#define _lvgl_l8_blend_h_

// Blends a colour fill with opacity and / or mask into L8 palette
// indices.  dsc is a lv_draw_sw_blend_fill_dsc_t.  Always LV_RESULT_OK.
int lvgl_port_l8_blend(void *dsc);

// Blends we don't handle (layers, images into L8).  Counts them for the
// stats log, and lets LVGL's generic code run.  The UI must not need
// them: the counter should stay 0.
int lvgl_port_l8_unhandled(void);

#define LV_DRAW_SW_COLOR_BLEND_TO_L8_WITH_OPA(dsc)          lvgl_port_l8_blend(dsc)
#define LV_DRAW_SW_COLOR_BLEND_TO_L8_WITH_MASK(dsc)         lvgl_port_l8_blend(dsc)
#define LV_DRAW_SW_COLOR_BLEND_TO_L8_MIX_MASK_OPA(dsc)      lvgl_port_l8_blend(dsc)

#define LV_DRAW_SW_L8_BLEND_NORMAL_TO_L8(...)               lvgl_port_l8_unhandled()
#define LV_DRAW_SW_L8_BLEND_NORMAL_TO_L8_WITH_OPA(...)      lvgl_port_l8_unhandled()
#define LV_DRAW_SW_L8_BLEND_NORMAL_TO_L8_WITH_MASK(...)     lvgl_port_l8_unhandled()
#define LV_DRAW_SW_L8_BLEND_NORMAL_TO_L8_MIX_MASK_OPA(...)  lvgl_port_l8_unhandled()
#define LV_DRAW_SW_AL88_BLEND_NORMAL_TO_L8(...)             lvgl_port_l8_unhandled()
#define LV_DRAW_SW_AL88_BLEND_NORMAL_TO_L8_WITH_OPA(...)    lvgl_port_l8_unhandled()
#define LV_DRAW_SW_AL88_BLEND_NORMAL_TO_L8_WITH_MASK(...)   lvgl_port_l8_unhandled()
#define LV_DRAW_SW_AL88_BLEND_NORMAL_TO_L8_MIX_MASK_OPA(...) lvgl_port_l8_unhandled()
#define LV_DRAW_SW_I1_BLEND_NORMAL_TO_L8(...)               lvgl_port_l8_unhandled()
#define LV_DRAW_SW_I1_BLEND_NORMAL_TO_L8_WITH_OPA(...)      lvgl_port_l8_unhandled()
#define LV_DRAW_SW_I1_BLEND_NORMAL_TO_L8_WITH_MASK(...)     lvgl_port_l8_unhandled()
#define LV_DRAW_SW_I1_BLEND_NORMAL_TO_L8_MIX_MASK_OPA(...)  lvgl_port_l8_unhandled()
#define LV_DRAW_SW_RGB565_BLEND_NORMAL_TO_L8(...)           lvgl_port_l8_unhandled()
#define LV_DRAW_SW_RGB565_BLEND_NORMAL_TO_L8_WITH_OPA(...)  lvgl_port_l8_unhandled()
#define LV_DRAW_SW_RGB565_BLEND_NORMAL_TO_L8_WITH_MASK(...) lvgl_port_l8_unhandled()
#define LV_DRAW_SW_RGB565_BLEND_NORMAL_TO_L8_MIX_MASK_OPA(...) lvgl_port_l8_unhandled()
#define LV_DRAW_SW_RGB888_BLEND_NORMAL_TO_L8(...)           lvgl_port_l8_unhandled()
#define LV_DRAW_SW_RGB888_BLEND_NORMAL_TO_L8_WITH_OPA(...)  lvgl_port_l8_unhandled()
#define LV_DRAW_SW_RGB888_BLEND_NORMAL_TO_L8_WITH_MASK(...) lvgl_port_l8_unhandled()
#define LV_DRAW_SW_RGB888_BLEND_NORMAL_TO_L8_MIX_MASK_OPA(...) lvgl_port_l8_unhandled()

#endif // _lvgl_l8_blend_h_
