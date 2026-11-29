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
 *
 * LVGL_UI_L8 build (prototype, DESIGN.md 8.2): no RGB565 buffer.
 * LVGL renders L8 straight into bmp_vram() (direct mode, BMPPITCH
 * stride), our colours are gray(palette index), and partial opacity
 * is blended in palette space by lvgl_port_l8_blend().
 */

#include <dryos.h>
#include <bmp.h>
#include <timer.h>

#include "lvgl.h"
#include "lvgl_port.h"
#ifdef LVGL_UI_L8
#include "src/draw/sw/blend/lv_draw_sw_blend_private.h"
#include "lvgl_l8_blend.h"
#endif

// We always render at the ML "LCD" geometry; bmp_vram() points to
// the 720x480 area, with BMPPITCH between lines.  HDMI is TODO,
// see DESIGN.md.
#define LVGL_PORT_W 720
#define LVGL_PORT_H 480

// 48 lines * 720 px * 2 bytes = 69120 bytes, only while menu shown.
//
// Measured on EOS M (DESIGN.md "Frame timing"): 12 lines doubled
// LVGL's render time (more strips, each walks the widget tree again),
// so going below 48 lines trades RAM for speed.
#define LVGL_PORT_BUF_LINES 48

static int lvgl_port_initialised = 0;
static struct lvgl_port_stats port_stats; // see lvgl_port_take_stats()
static lv_display_t *lvgl_display = NULL;
static int display_started = 0;
static int double_buffered = 0; // see lvgl_port_set_double_buffered()
static void *draw_buf = NULL; // RGB565 buffer, or bmp_vram() in L8 build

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

#ifdef LVGL_UI_L8
// Palette index -> 0xRRGGBB, for blending in palette space.
// INDEX_RGB_UNKNOWN: transparent, or not a stable portable colour.
#define INDEX_RGB_UNKNOWN 0x01000000
static uint32_t index_rgb[256];

static void build_index_rgb(void)
{
    for (int i = 0; i < 256; i++)
        index_rgb[i] = INDEX_RGB_UNKNOWN;
    for (int j = 0; j < COUNT(ml_palette); j++)
    {
        const struct ml_palette_entry *p = &ml_palette[j];
        index_rgb[p->index] = (p->r << 16) | (p->g << 8) | p->b;
    }
    for (int j = 0; j < COUNT(ml_gray_ramp); j++)
        index_rgb[ML_GRAY_RAMP_FIRST_INDEX + j] = ml_gray_ramp[j] * 0x010101;
}
#endif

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
#ifdef LVGL_UI_L8
    build_index_rgb();
#endif
}

static inline uint32_t rgb_to_ml(uint32_t rgb)
{
    return rgb444_to_ml[((rgb >> 12) & 0xf00) | ((rgb >> 8) & 0x0f0) | ((rgb >> 4) & 0x00f)];
}

uint32_t lvgl_port_colour_hex(uint32_t rgb)
{
#ifdef LVGL_UI_L8
    // gray(i): LVGL's L8 conversion gives back exactly i
    return rgb_to_ml(rgb) * 0x010101;
#else
    return rgb;
#endif
}

#ifdef LVGL_UI_L8
// Mixes src over dst, both palette indices, with opacity a.
static inline uint8_t mix_index(uint8_t src, uint8_t dst, uint32_t a)
{
    if (a >= LV_OPA_MAX || src == dst)
        return src;
    if (a <= LV_OPA_MIN)
        return dst;
    uint32_t s = index_rgb[src];
    uint32_t d = index_rgb[dst];
    if ((s | d) & INDEX_RGB_UNKNOWN)
    {
        // over a transparent pixel (LiveView behind) there is no colour
        // to mix with: take whichever covers more
        return a >= LV_OPA_50 ? src : dst;
    }
    uint32_t na = 255 - a;
    uint32_t r = (((s >> 16) & 0xff) * a + ((d >> 16) & 0xff) * na) / 255;
    uint32_t g = (((s >> 8) & 0xff) * a + ((d >> 8) & 0xff) * na) / 255;
    uint32_t b = ((s & 0xff) * a + (d & 0xff) * na) / 255;
    return rgb_to_ml((r << 16) | (g << 8) | b);
}

int lvgl_port_l8_blend(void *arg)
{
    lv_draw_sw_blend_fill_dsc_t *dsc = arg;
    uint8_t src = lv_color_luminance(dsc->color); // our palette index
    lv_opa_t opa = dsc->opa;
    const lv_opa_t *mask = dsc->mask_buf;
    uint8_t *dest = dsc->dest_buf;
    for (int32_t y = 0; y < dsc->dest_h; y++)
    {
        for (int32_t x = 0; x < dsc->dest_w; x++)
        {
            uint32_t a = opa;
            if (mask != NULL)
                a = (opa >= LV_OPA_MAX) ? mask[x] : LV_OPA_MIX2(mask[x], opa);
            dest[x] = mix_index(src, dest[x], a);
        }
        dest += dsc->dest_stride;
        if (mask != NULL)
            mask += dsc->mask_stride;
    }
    return LV_RESULT_OK;
}

int lvgl_port_l8_unhandled(void)
{
    port_stats.l8_unhandled++;
    return LV_RESULT_INVALID;
}
#endif

// RGB565 -> RGB444 (top 4 bits of each channel) -> ML palette index
static inline uint32_t to_ml(uint32_t c)
{
    return rgb444_to_ml[((c >> 4) & 0xf00) | ((c >> 3) & 0x0f0) | ((c >> 1) & 0x00f)];
}

#ifndef LVGL_UI_L8 // the L8 build has no RGB565 to convert
// 4 pixels in one 32 bit word, first pixel in the low byte
static inline uint32_t to_ml4(const uint16_t *src)
{
    return to_ml(src[0]) | (to_ml(src[1]) << 8)
           | (to_ml(src[2]) << 16) | (to_ml(src[3]) << 24);
}

// Converts one line of w pixels to dst, 4 pixels per 32 bit store.
// On EOS M this flushed ~0.16 us/px against ~0.24 for one byte store
// per pixel; converting a line in a cached buffer and then memcpy()
// was slower (~0.29).  DESIGN.md "Frame timing" has the numbers.
static void flush_line(uint8_t *dst, const uint16_t *src, int w)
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
    while (w-- > 0)
        *dst++ = to_ml(*src++);
}
#endif // !LVGL_UI_L8

#ifdef LVGL_UI_L8
// Already drawn in place: in bmp_vram(), or in Canon's idle buffer when
// double buffered; then we copy the finished area to the screen.
static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    uint32_t t0 = (uint32_t)get_us_clock();
    uint8_t *real = bmp_vram_real();
    if (double_buffered && real != NULL && (void *)real != draw_buf)
    {
        int w = lv_area_get_width(area);
        for (int32_t y = area->y1; y <= area->y2; y++)
        {
            uint32_t offset = y * BMPPITCH + area->x1;
            memcpy(real + offset, (uint8_t *)draw_buf + offset, w);
        }
    }
    port_stats.px += lv_area_get_size(area);
    port_stats.flushes++;
    port_stats.flush_us += (uint32_t)get_us_clock() - t0;
    lv_display_flush_ready(disp);
}
#else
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
#endif // LVGL_UI_L8

#ifdef LVGL_UI_L8
// TEMPORARY diagnostics for the L8 build (black screen and hang on an
// EOS M in LiveView, which qemu can't emulate).  Each event is written
// to the card at once (open, append, close), so the trail survives a
// hang and a battery pull.  Slow, so only the first events of each
// menu session, and few lines per boot.
#define DIAG_LOG "ML/LOGS/LVGLDIAG.LOG"
#define DIAG_MAX_LINES 120
static int diag_lines = 0;
static int diag_refreshes = 0;   // in this menu session
static int diag_retargets = 0;   // since boot

void lvgl_port_diag(const char *what, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    if (diag_lines >= DIAG_MAX_LINES)
        return;
    diag_lines++;
    static char line[96];
    // no "%%" (Canon vsnprintf), values as hex, time in ms since boot
    int len = snprintf(line, sizeof(line), "%d %s %x %x %x %x\n",
                       (int)get_ms_clock(), what, (int)a, (int)b, (int)c, (int)d);
    len = MIN(len, (int)sizeof(line) - 1);
    FILE *f = FIO_CreateFileOrAppend(DIAG_LOG);
    if (f == NULL)
        return;
    FIO_WriteFile(f, line, len);
    FIO_CloseFile(f);
}
#endif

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
    lv_display_set_color_format(lvgl_display, LV_COLOR_FORMAT_DEFAULT);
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
    if (display_started)
        return 0;
#ifdef LVGL_UI_L8
    // the buffer is bmp_vram(), set in lvgl_port_refresh()
    draw_buf = NULL;
    display_started = 1;
    diag_refreshes = 0;
    lvgl_port_diag("start", double_buffered, (uintptr_t)bmp_vram(),
         (uintptr_t)bmp_vram_real(), (uintptr_t)bmp_vram_idle());
    return 0;
#endif

    uint32_t size = LVGL_PORT_W * LVGL_PORT_BUF_LINES * 2;
    draw_buf = malloc(size);
    if (draw_buf == NULL)
        return -1;
    lv_display_set_buffers(lvgl_display, draw_buf, NULL, size,
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lvgl_port_invalidate_all();
    display_started = 1;
    return 0;
}

void lvgl_port_display_stop(void)
{
    if (!display_started)
        return;
    display_started = 0;
#ifndef LVGL_UI_L8
    // LVGL must not render into a freed buffer; we only call
    // lvgl_port_refresh() between start and stop.
    free(draw_buf);
#endif
    draw_buf = NULL;
}

void lvgl_port_invalidate_all(void)
{
    if (lvgl_display == NULL)
        return;
    lv_obj_invalidate(lv_display_get_screen_active(lvgl_display));
}

int lvgl_port_refresh(void)
{
    if (lvgl_display == NULL || !display_started)
        return 0;
#ifdef LVGL_UI_L8
    // Render in place.  The buffer may move (display mode changes):
    // then point LVGL at the new one and redraw it all.
    uint8_t *vram = double_buffered ? bmp_vram_idle() : bmp_vram();
    if (vram == NULL)
        return 0; // ML will ask for a redraw later
    if ((void *)vram != draw_buf)
    {
        diag_retargets++;
        if (diag_retargets <= 20 || diag_retargets % 64 == 0)
            lvgl_port_diag("retarget", diag_retargets, (uintptr_t)vram,
                 (uintptr_t)bmp_vram_real(), (uintptr_t)draw_buf);
        lv_display_set_buffers_with_stride(lvgl_display, vram, NULL,
                                           BMPPITCH * LVGL_PORT_H, BMPPITCH,
                                           LV_DISPLAY_RENDER_MODE_DIRECT);
        draw_buf = vram;
        lvgl_port_invalidate_all();
    }
    int diag_n = ++diag_refreshes;
    if (diag_n <= 6)
        lvgl_port_diag("refr<", diag_n, (uintptr_t)vram, (uintptr_t)bmp_vram_real(), port_stats.px);
#endif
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
#ifdef LVGL_UI_L8
    if (diag_n <= 6 || t1 - t0 > 300000)
        lvgl_port_diag(diag_n <= 6 ? "refr>" : "slow", diag_n, t1 - t0,
             port_stats.px, port_stats.l8_unhandled);
#endif
    // LVGL's anim timer only pauses on the run after the last
    // animation ends; don't ask for a frame just for that.
    if (next == LV_NO_TIMER_READY || lv_anim_count_running() == 0)
        return 0;
    return MAX(1, (int)next);
}

void lvgl_port_set_double_buffered(int value)
{
    if (!value == !double_buffered)
        return;
    double_buffered = value;
#ifdef LVGL_UI_L8
    draw_buf = NULL; // re-target on the next refresh
#endif
}

void lvgl_port_take_stats(struct lvgl_port_stats *stats)
{
    *stats = port_stats;
    memset(&port_stats, 0, sizeof(port_stats));
}

void lvgl_port_heap_usage(uint32_t *peak, uint32_t *total)
{
    *peak = 0;
    *total = 0;
    if (!lvgl_port_initialised)
        return;
    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon); // walks the pool; only call it rarely
    *peak = mon.max_used;
    *total = mon.total_size;
}

uint32_t lvgl_port_draw_buf_addr(void)
{
    return (uint32_t)(uintptr_t)draw_buf;
}
