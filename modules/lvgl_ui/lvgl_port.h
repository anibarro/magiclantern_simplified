/**
 * LVGL port for Magic Lantern: display, tick and memory glue.
 *
 * This header is included by LVGL's own sources (via lv_conf.h),
 * so it must not include any ML headers: LVGL is built without
 * ML includes, to keep the two sets of definitions apart.
 */

#ifndef _lvgl_port_h_
#define _lvgl_port_h_

#include <stddef.h>
#include <stdint.h>

// Called by LV_MEM_POOL_ALLOC, once, from lv_init()
void *lvgl_port_pool_alloc(size_t size);

// Called by LV_ASSERT_HANDLER.  Logs; we never intend to halt the cam.
void lvgl_port_assert(const char *file, int line);
#define LV_ASSERT_HANDLER lvgl_port_assert(__FILE__, __LINE__);

// Returns 0 on success.  Safe to call more than once.
int lvgl_port_init(void);

// Palette tables for lvgl_port_colour_hex() and lvgl_port_mix_index();
// cheap, safe to call more than once.  lvgl_port_init() calls it.
void lvgl_port_palette_init(void);

// src palette index drawn over dst with opacity a (0..255), as the
// nearest palette index; any task.  After lvgl_port_palette_init().
uint8_t lvgl_port_mix_index(uint8_t src, uint8_t dst, uint32_t a);

// 0xRRGGBB to give LVGL for this colour: gray(i), i being the nearest
// ML palette index (see lvgl_port.c).  Valid after lvgl_port_init().
uint32_t lvgl_port_colour_hex(uint32_t rgb);

// Between start and stop, lvgl_port_refresh() draws into bmp_vram()
int lvgl_port_display_start(void);
void lvgl_port_display_stop(void);

// Marks the whole screen dirty, e.g. if Canon has drawn over us
void lvgl_port_invalidate_all(void);

// From menu.c's view state: on Digic 4 / 5 we render into
// Canon's idle BMP buffer and copies finished areas to the visible one,
// so the screen never shows a half drawn area (no flicker).
void lvgl_port_set_double_buffered(int double_buffered);

// Render what changed, now.  Returns ms until LVGL wants the next frame
// (animations), 0 if nothing is pending.  check_overdraw: when double
// buffered, also check whether others drew over the visible screen,
// and if so copy our whole frame again (for menu redraws).
int lvgl_port_refresh(int check_overdraw);

// The part of the screen that is ours (inclusive; x1 > x2: none).
// Others draw on the rest: ML's audio meters, and in LiveView
// transparent mode everything but the selected entry (zebras, peaking,
// histogram, ML's bars).  Only this area is checked for overdraw and
// restored.  Default: the whole screen.  An area that grows is
// redrawn.
void lvgl_port_set_owned_area(int32_t x1, int32_t y1, int32_t x2, int32_t y2);
// Scrolls what is drawn in area (ours, fully drawn) by dy rows and
// has LVGL render only the rows uncovered.  The caller moves its
// objects there by dy with invalidation off.  Much cheaper than
// rendering the whole area again for each step of a text scroll.
void lvgl_port_scroll_area(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t dy);

// Work done since the last lvgl_port_take_stats(), for the stats log
struct lvgl_port_stats
{
    uint32_t px;        // pixels drawn
    uint32_t flushes;   // flush_cb calls
    uint32_t render_us; // LVGL: timers, animations, drawing
    uint32_t flush_us;  // copying finished areas to the screen
    uint32_t lut_us;    // palette tables init, once
    uint32_t l8_unhandled; // blends not done in palette space, should be 0
    uint32_t unused_draws; // draw types cut out (lvgl_trim.c) reached, should be 0
    uint32_t overdrawn; // others drew over the visible screen, whole frame copied
};
void lvgl_port_take_stats(struct lvgl_port_stats *stats);

// A draw type cut out of the module was reached (lvgl_trim.c)
void lvgl_port_count_unused_draw(void);

// For the stats log: LVGL heap (LV_MEM_SIZE pool) peak use since
// init and its size, in bytes; where LVGL draws (cacheable?)
void lvgl_port_heap_usage(uint32_t *peak, uint32_t *total);
uint32_t lvgl_port_draw_buf_addr(void);

#endif // _lvgl_port_h_
