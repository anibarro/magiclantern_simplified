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

// Allocates the draw buffer; only needed while the menu is shown.
int lvgl_port_display_start(void);
void lvgl_port_display_stop(void);

// Marks the whole screen dirty, e.g. if Canon has drawn over us
void lvgl_port_invalidate_all(void);

// Render what changed, now.  Returns ms until LVGL wants the next frame
// (animations), 0 if nothing is pending.
int lvgl_port_refresh(void);
// Work done since the last lvgl_port_take_stats(), for the stats log
struct lvgl_port_stats
{
    uint32_t px;        // pixels flushed to the screen
    uint32_t flushes;   // flush_cb calls
    uint32_t render_us; // LVGL: timers, animations, drawing into the buffer
    uint32_t flush_us;  // converting and writing to the screen
    uint32_t lut_us;    // palette table, once, on first init
};
void lvgl_port_take_stats(struct lvgl_port_stats *stats);

// For the stats log: LVGL heap (LV_MEM_SIZE pool) peak use since
// init and its size, in bytes; where the draw buffer is (cacheable?)
void lvgl_port_heap_usage(uint32_t *peak, uint32_t *total);
uint32_t lvgl_port_draw_buf_addr(void);

#endif // _lvgl_port_h_
