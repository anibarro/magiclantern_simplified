/**
 * LVGL port for Magic Lantern: display, tick and memory glue.
 *
 * Display: LVGL renders into a small RGB565 buffer (partial mode),
 * and our flush callback converts to ML palette indices, writing
 * into bmp_vram().  That 8-bit indexed buffer exists on every
 * supported cam: on Digic 4 / 5 it's the real Canon BMP overlay,
 * on FEATURE_VRAM_RGBA cams it's ML's own buffer, which the core
 * converts to RGBA (refresh_yuv_from_rgb()).  So this module
 * needs no cam specific code, and one .mo works on all cams.
 *
 * The cost is colour depth: the usable portable palette is
 * a 42 step gray ramp plus about 16 accent colours.  See
 * doc/lvgl_ui/DESIGN.md for why this is still good enough,
 * and how a direct RGBA path could be added later.
 */

#include <dryos.h>
#include <bmp.h>
#include <timer.h>

#include "lvgl.h"
#include "lvgl_port.h"

// We always render at the ML "LCD" geometry; bmp_vram() points to
// the 720x480 area, with BMPPITCH between lines.  HDMI is TODO,
// see DESIGN.md.
#define LVGL_PORT_W 720
#define LVGL_PORT_H 480

// Draw buffer height and how flush_cb writes to the screen.
//
// TEMPORARY experiment: we don't know yet which is fastest on a real
// cam (uncached VRAM writes, 8 kB data cache), and qemu timing means
// nothing.  So each menu session uses the next variant, and the stats
// log names it; one cam test then compares them all.  Pick one and
// remove the table once measured, see DESIGN.md "Frame timing".
enum { FLUSH_BYTE, FLUSH_WORD, FLUSH_COPY };
static const struct lvgl_port_variant
{
    const char *name;
    int buf_lines;  // 48 lines * 720 px * 2 bytes = 69120 bytes
    int flush;
} variants[] = {
    { "byte48", 48, FLUSH_BYTE }, // one byte store per pixel
    { "word48", 48, FLUSH_WORD }, // one 32 bit store per 4 pixels
    { "copy48", 48, FLUSH_COPY }, // convert a line in cache, then memcpy
    { "word12", 12, FLUSH_WORD }, // smaller buffer, closer to cache size
};
static int variant = 0;

static int lvgl_port_initialised = 0;
static struct lvgl_port_stats port_stats; // see lvgl_port_take_stats()
static lv_display_t *lvgl_display = NULL;
static void *draw_buf = NULL;

// one converted line, in cacheable RAM, for FLUSH_COPY
static uint32_t line_buf[LVGL_PORT_W / 4];

// Reference RGB for the portable ML palette indices.  This mirrors
// indexed2rgbLUT[] in src/bmp.c, which in turn emulates the Canon
// DryOS palette on Digic 4 / 5.  If one changes, check the other.
//
// We deliberately skip:
//  0x00 and 0x03, transparent; drawing these would show LV through
//  the menu.
//  0x14 - 0x25, these are unused (magenta) or modified at runtime by
//  FEATURE_COLOR_SCHEME, so their colour is not stable.
struct ml_palette_entry
{
    uint8_t index;
    uint8_t r, g, b;
};

static const struct ml_palette_entry ml_palette[] = {
    { 0x01, 0xeb, 0xeb, 0xeb }, // COLOR_WHITE
    { 0x02, 0x00, 0x00, 0x00 }, // COLOR_BLACK
    { 0x04, 0xa3, 0x38, 0x00 },
    { 0x05, 0x20, 0xbb, 0xd9 }, // COLOR_CYAN
    { 0x06, 0x00, 0x99, 0x00 }, // COLOR_GREEN1
    { 0x07, 0x01, 0xad, 0x01 }, // COLOR_GREEN2
    { 0x08, 0xea, 0x00, 0x01 }, // COLOR_RED
    { 0x09, 0x00, 0x42, 0xd4 }, // COLOR_LIGHT_BLUE
    { 0x0a, 0xb9, 0xbb, 0x8c },
    { 0x0b, 0x1c, 0x23, 0x7e }, // COLOR_BLUE
    { 0x0c, 0xc8, 0x00, 0x00 }, // COLOR_DARK_RED
    { 0x0d, 0x00, 0x00, 0xa8 },
    { 0x0e, 0xc9, 0x00, 0x9a }, // COLOR_MAGENTA
    { 0x0f, 0xd1, 0xc0, 0x00 }, // COLOR_YELLOW
    { 0x11, 0xd9, 0x5e, 0x4c },
    { 0x12, 0x00, 0x3e, 0x4b },
    { 0x13, 0xe7, 0x6d, 0x00 }, // COLOR_ORANGE
};

// Gray ramp, COLOR_GRAY(0) .. COLOR_GRAY(100), indices 0x26 - 0x4f
static const uint8_t ml_gray_ramp[] = {
    0x09, 0x12, 0x1b, 0x24, 0x29, 0x2e, 0x32, 0x37, 0x3b, 0x40,
    0x45, 0x49, 0x52, 0x5c, 0x65, 0x6e, 0x75, 0x77, 0x7c, 0x81,
    0x85, 0x8a, 0x8e, 0x93, 0x98, 0x9c, 0xa1, 0xa5, 0xaa, 0xaf,
    0xb3, 0xb8, 0xbc, 0xc1, 0xc6, 0xca, 0xcf, 0xd3, 0xd8, 0xdd,
    0xe1, 0xe6
};
#define ML_GRAY_RAMP_FIRST_INDEX 0x26

// RGB444 -> nearest ML palette index.  4 kB; a full RGB565 table
// would be 64 kB, too much for low mem cams, and the palette is
// far coarser than 12 bits anyway.
static uint8_t rgb444_to_ml[4096];

static int color_dist(int r1, int g1, int b1, int r2, int g2, int b2)
{
    // cheap perceptual-ish weighting, green matters most
    int dr = r1 - r2;
    int dg = g1 - g2;
    int db = b1 - b2;
    return 3 * dr * dr + 4 * dg * dg + 2 * db * db;
}

static void build_palette_lut(void)
{
    for (int i = 0; i < 4096; i++)
    {
        // expand 4 bits to 8: 0xa -> 0xaa
        int r = ((i >> 8) & 0xf) * 0x11;
        int g = ((i >> 4) & 0xf) * 0x11;
        int b = (i & 0xf) * 0x11;

        int best_index = COLOR_BLACK;
        int best_dist = 0x7fffffff;

        for (int j = 0; j < COUNT(ml_palette); j++)
        {
            const struct ml_palette_entry *p = &ml_palette[j];
            int d = color_dist(r, g, b, p->r, p->g, p->b);
            if (d < best_dist)
            {
                best_dist = d;
                best_index = p->index;
            }
        }
        for (int j = 0; j < COUNT(ml_gray_ramp); j++)
        {
            int v = ml_gray_ramp[j];
            int d = color_dist(r, g, b, v, v, v);
            if (d < best_dist)
            {
                best_dist = d;
                best_index = ML_GRAY_RAMP_FIRST_INDEX + j;
            }
        }
        rgb444_to_ml[i] = best_index;
    }
}

// RGB565 -> RGB444 (top 4 bits of each channel) -> ML palette index
static inline uint32_t to_ml(uint32_t c)
{
    return rgb444_to_ml[((c >> 4) & 0xf00) | ((c >> 3) & 0x0f0) | ((c >> 1) & 0x00f)];
}

// 4 pixels in one 32 bit word, first pixel in the low byte
static inline uint32_t to_ml4(const uint16_t *src)
{
    return to_ml(src[0]) | (to_ml(src[1]) << 8)
           | (to_ml(src[2]) << 16) | (to_ml(src[3]) << 24);
}

// Converts one line of w pixels to dst.  BMP VRAM is uncached on
// most cams, so each store is a bus write: FLUSH_WORD writes 4 pixels
// per store, FLUSH_COPY lets memcpy do (burst) multiple word stores.
static void flush_line(uint8_t *dst, const uint16_t *src, int w)
{
    int flush = variants[variant].flush;
    if (flush == FLUSH_COPY)
    {
        // same alignment as dst, so memcpy can use word stores
        uint8_t *line = (uint8_t *)line_buf + ((uintptr_t)dst & 3);
        for (int x = 0; x < w; x++)
            line[x] = to_ml(src[x]);
        memcpy(dst, line, w);
        return;
    }
    if (flush == FLUSH_WORD)
    {
        // bytes until dst is word aligned, then words, then the rest
        while (w > 0 && ((uintptr_t)dst & 3))
        {
            *dst++ = to_ml(*src++);
            w--;
        }
        uint32_t *dst32 = (uint32_t *)dst;
        for (; w >= 4; w -= 4)
        {
            *dst32++ = to_ml4(src);
            src += 4;
        }
        dst = (uint8_t *)dst32;
    }
    while (w-- > 0)
        *dst++ = to_ml(*src++);
}

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    uint8_t *bvram = bmp_vram();
    if (bvram == NULL)
    {
        // can happen during display mode changes; drop the frame,
        // ML will request a redraw later
        lv_display_flush_ready(disp);
        return;
    }

    uint32_t t0 = (uint32_t)get_us_clock();
    const uint16_t *src = (const uint16_t *)px_map;
    int w = area->x2 - area->x1 + 1;
    for (int32_t y = area->y1; y <= area->y2; y++)
    {
        flush_line(bvram + y * BMPPITCH + area->x1, src, w);
        src += w;
    }
    port_stats.px += w * (area->y2 - area->y1 + 1);
    port_stats.flushes++;
    port_stats.flush_us += (uint32_t)get_us_clock() - t0;
    lv_display_flush_ready(disp);
}

static uint32_t tick_cb(void)
{
    return (uint32_t)get_ms_clock();
}

void *lvgl_port_pool_alloc(size_t size)
{
    // Lives as long as the module.  If this fails LVGL asserts
    // in lv_init(), and lvgl_port_init() is never retried.
    return malloc(size);
}

void lvgl_port_assert(const char *file, int line)
{
    // LVGL would normally spin forever here.  We'd rather keep the
    // cam usable: log it, and let the caller carry on.  The classic
    // menu is still available by unloading the module.
    DryosDebugMsg(0, 15, "[lvgl_ui] LVGL assert: %s:%d", file, line);
}

int lvgl_port_init(void)
{
    if (lvgl_port_initialised)
        return 0;

    uint32_t t0 = (uint32_t)get_us_clock();
    build_palette_lut();
    port_stats.lut_us = (uint32_t)get_us_clock() - t0;

    lv_init();
    lv_tick_set_cb(tick_cb);

    lvgl_display = lv_display_create(LVGL_PORT_W, LVGL_PORT_H);
    if (lvgl_display == NULL)
        return -1;
    lv_display_set_color_format(lvgl_display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_flush_cb(lvgl_display, flush_cb);

    // We drive rendering ourselves from menu redraws, there's no
    // other task calling lv_timer_handler().  Stop LVGL's periodic
    // refresh timer so it doesn't render behind ML's back.
    lv_timer_t *refr_timer = lv_display_get_refr_timer(lvgl_display);
    if (refr_timer != NULL)
        lv_timer_pause(refr_timer);

    lvgl_port_initialised = 1;
    return 0;
}

int lvgl_port_display_start(void)
{
    if (!lvgl_port_initialised)
        return -1;
    if (draw_buf != NULL)
        return 0;

    uint32_t size = LVGL_PORT_W * variants[variant].buf_lines * 2;
    draw_buf = malloc(size);
    if (draw_buf == NULL)
        return -1;
    lv_display_set_buffers(lvgl_display, draw_buf, NULL, size,
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lvgl_port_invalidate_all();
    return 0;
}

void lvgl_port_display_stop(void)
{
    if (draw_buf == NULL)
        return;
    // LVGL must not render into a freed buffer; we only call
    // lvgl_port_refresh() between start and stop.
    free(draw_buf);
    draw_buf = NULL;
    variant = (variant + 1) % COUNT(variants); // see variants[]
}

void lvgl_port_invalidate_all(void)
{
    if (lvgl_display == NULL)
        return;
    lv_obj_invalidate(lv_display_get_screen_active(lvgl_display));
}

int lvgl_port_refresh(void)
{
    if (lvgl_display == NULL || draw_buf == NULL)
        return 0;
    // runs LVGL's timers: animations, deferred deletes etc.  Returns
    // ms until the next one is due; nothing due when nothing animates
    // (the anim timer pauses itself, and so does the refresh timer).
    //
    // Invalidating resumes the refresh timer (disp_event_cb() in
    // lv_display.c), so lv_timer_handler() may already render, when
    // its period is up.  Either way it's this task, and the stats
    // count both calls as render time.
    uint32_t t0 = (uint32_t)get_us_clock();
    uint32_t flush_us = port_stats.flush_us;
    uint32_t next = lv_timer_handler();
    lv_refr_now(lvgl_display); // render what's still dirty, now
    uint32_t t1 = (uint32_t)get_us_clock();
    port_stats.render_us += (t1 - t0) - (port_stats.flush_us - flush_us);
    // LVGL's anim timer only pauses on the run after the last
    // animation ends; don't ask for a frame just for that.
    if (next == LV_NO_TIMER_READY || lv_anim_count_running() == 0)
        return 0;
    return MAX(1, (int)next);
}

void lvgl_port_take_stats(struct lvgl_port_stats *stats)
{
    *stats = port_stats;
    memset(&port_stats, 0, sizeof(port_stats));
}

const char *lvgl_port_variant_name(void)
{
    return variants[variant].name;
}

uint32_t lvgl_port_draw_buf_addr(void)
{
    return (uint32_t)(uintptr_t)draw_buf;
}
