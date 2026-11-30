/**
 * Draw types our UI never uses, cut out of the module.
 *
 * LVGL's software renderer dispatches every draw task type from one
 * switch (execute_drawing() in lv_draw_sw.c), so the linker keeps all
 * of them: shadows, images, arcs, lines, blur, triangles, layers, mask
 * rectangles, ~30 kB we never call.  The Makefile links with
 * --wrap=<function> for each, so the switch calls these stubs instead,
 * and --gc-sections drops the real code.  No LVGL patch needed.
 *
 * If one is ever reached the UI started using that draw type: each
 * stub counts (unused_draws in the stats log, the host test checks 0)
 * and draws nothing.  Remove it from LVGL_UI_WRAPS to get it back.
 */

#include "lvgl_port.h"

#define UNUSED_DRAW(name) \
    void __wrap_##name(void) { lvgl_port_count_unused_draw(); }

// Signatures don't matter: the caller passes its arguments, we ignore
// them, nothing is returned (all are void).
UNUSED_DRAW(lv_draw_sw_box_shadow)
UNUSED_DRAW(lv_draw_sw_image)
UNUSED_DRAW(lv_draw_sw_arc)
UNUSED_DRAW(lv_draw_line_iterate)
UNUSED_DRAW(lv_draw_sw_blur)
UNUSED_DRAW(lv_draw_sw_triangle)
UNUSED_DRAW(lv_draw_sw_layer)
UNUSED_DRAW(lv_draw_sw_mask_rect)
UNUSED_DRAW(lv_draw_sw_line)

// No images, no files: LVGL's init sets up the file system layer and the
// image decoders and caches anyway (lv_init()); these keep it from
// pulling them in (~10 kB).  Called once at init, so they don't count.
// lv_deinit() would destroy the caches these never made; we never call
// it, LVGL stays up as long as the module (lvgl_port_init()).
#define UNUSED_INIT(name) \
    void __wrap_##name(void) { }

UNUSED_INIT(lv_fs_init)
UNUSED_INIT(lv_image_decoder_init)
UNUSED_INIT(lv_bin_decoder_init)
