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
// (animations), 0 if nothing is pending.  whole_frame: when double
// buffered, copy the whole frame to the screen, not just what changed
// (for menu redraws; wipes what others drew over us).
int lvgl_port_refresh(int whole_frame);
// Work done since the last lvgl_port_take_stats(), for the stats log
struct lvgl_port_stats
{
    uint32_t px;        // pixels drawn
    uint32_t flushes;   // flush_cb calls
    uint32_t render_us; // LVGL: timers, animations, drawing
    uint32_t flush_us;  // copying finished areas to the screen
    uint32_t lut_us;    // palette tables, once, on first init
    uint32_t l8_unhandled; // blends not done in palette space, should be 0
};
void lvgl_port_take_stats(struct lvgl_port_stats *stats);

// For the stats log: LVGL heap (LV_MEM_SIZE pool) peak use since
// init and its size, in bytes; where LVGL draws (cacheable?)
void lvgl_port_heap_usage(uint32_t *peak, uint32_t *total);
uint32_t lvgl_port_draw_buf_addr(void);

#endif // _lvgl_port_h_
