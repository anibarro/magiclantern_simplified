/**
 * LVGL port for Magic Lantern: display, tick and memory glue.
 *
 * Display: LVGL renders 8 bit L8 straight into bmp_vram(), the ML
 * indexed buffer that exists on every supported cam: on Digic 4 / 5
 * it's the real Canon BMP overlay, on FEATURE_VRAM_RGBA cams it's ML's
 * own buffer, which the core converts to RGBA (refresh_yuv_from_rgb()).
 * So this module needs no cam specific code, and one .mo works on all
 * cams.  No draw buffer, no conversion step.  See doc/lvgl_ui/DESIGN.md
 * section 8.
 *
 * How 8 bit L8 becomes palette indices: our colours are given to LVGL
 * as gray(i), i being an ML palette index (lvgl_port_colour_hex()), and
 * LVGL's RGB -> L8 conversion maps gray v to exactly v.  Full opacity
 * draws copy the index; partial opacity (anti-aliased edges) is mixed
 * in palette space by lvgl_port_l8_blend(), see lvgl_l8_blend.h.
 *
 * On cams where menu.c double buffers (Digic 4 / 5) LVGL draws into
 * Canon's idle BMP buffer and flush_cb() copies each finished area to
 * the visible one, so no half drawn area is ever shown.
 *
 * The cost is colour depth: the usable portable palette is a 42 step
 * gray ramp plus about 16 accent colours.
 */

#include <dryos.h>
#include <bmp.h>
#include <timer.h>

#include "lvgl.h"
#include "lvgl_port.h"
#include "src/draw/sw/blend/lv_draw_sw_blend_private.h"
#include "lvgl_l8_blend.h"

// We always render at the ML "LCD" geometry; bmp_vram() points to
// the 720x480 area, with BMPPITCH between lines.  HDMI is TODO,
// see DESIGN.md.
#define LVGL_PORT_W 720
#define LVGL_PORT_H 480

static int lvgl_port_initialised = 0;
static struct lvgl_port_stats port_stats; // see lvgl_port_take_stats()
static lv_display_t *lvgl_display = NULL;
static int display_started = 0;
static int double_buffered = 0; // see lvgl_port_set_double_buffered()
static void *draw_buf = NULL;   // where LVGL draws: bmp_vram() or the idle buffer
// ours, see lvgl_port_set_owned_area(); others draw on the rest
static lv_area_t owned = { 0, 0, LVGL_PORT_W - 1, LVGL_PORT_H - 1 };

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
// far coarser than 12 bits anyway.  Filled lazily, see rgb_to_ml():
// computing all of it took 200-300 ms on EOS M, and only a few dozen
// entries are ever used.  0: not computed yet (0 is transparent, never
// a result).
static uint8_t rgb444_to_ml[4096];

// Palette index -> 0xRRGGBB, for blending in palette space.
// INDEX_RGB_UNKNOWN: transparent, or not a stable portable colour.
#define INDEX_RGB_UNKNOWN 0x01000000
static uint32_t index_rgb[256];

static int color_dist(int r1, int g1, int b1, int r2, int g2, int b2)
{
    // cheap perceptual-ish weighting, green matters most
    int dr = r1 - r2;
    int dg = g1 - g2;
    int db = b1 - b2;
    return 3 * dr * dr + 4 * dg * dg + 2 * db * db;
}

// Nearest portable palette index of RGB444 colour i
static uint8_t nearest_index(int i)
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
    return best_index;
}

void lvgl_port_palette_init(void)
{
    static int done = 0;
    if (done)
        return;
    for (int i = 0; i < 256; i++)
        index_rgb[i] = INDEX_RGB_UNKNOWN;
    for (int j = 0; j < COUNT(ml_palette); j++)
    {
        const struct ml_palette_entry *p = &ml_palette[j];
        index_rgb[p->index] = (p->r << 16) | (p->g << 8) | p->b;
    }
    for (int j = 0; j < COUNT(ml_gray_ramp); j++)
        index_rgb[ML_GRAY_RAMP_FIRST_INDEX + j] = ml_gray_ramp[j] * 0x010101;
    done = 1;
}

// Any task may call this (ML text is drawn from many): two tasks
// computing the same entry at once store the same value.
static inline uint32_t rgb_to_ml(uint32_t rgb)
{
    int i = ((rgb >> 12) & 0xf00) | ((rgb >> 8) & 0x0f0) | ((rgb >> 4) & 0x00f);
    uint8_t index = rgb444_to_ml[i];
    if (index == 0)
    {
        index = nearest_index(i);
        rgb444_to_ml[i] = index;
    }
    return index;
}

uint32_t lvgl_port_colour_hex(uint32_t rgb)
{
    // gray(i): LVGL's L8 conversion gives back exactly i
    return rgb_to_ml(rgb) * 0x010101;
}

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

uint8_t lvgl_port_mix_index(uint8_t src, uint8_t dst, uint32_t a)
{
    return mix_index(src, dst, a);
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

void lvgl_port_count_unused_draw(void)
{
    port_stats.unused_draws++;
}

int lvgl_port_l8_unhandled(void)
{
    port_stats.l8_unhandled++;
    return LV_RESULT_INVALID;
}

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
    lvgl_port_palette_init();
    port_stats.lut_us = (uint32_t)get_us_clock() - t0;

    lv_init();
    lv_tick_set_cb(tick_cb);

    lvgl_display = lv_display_create(LVGL_PORT_W, LVGL_PORT_H);
    if (lvgl_display == NULL)
        return -1;
    lv_display_set_color_format(lvgl_display, LV_COLOR_FORMAT_L8);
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
        return 0; // called on every redraw
    // the buffer is set in lvgl_port_refresh(): it can move
    draw_buf = NULL;
    display_started = 1;
    return 0;
}

void lvgl_port_display_stop(void)
{
    display_started = 0;
    draw_buf = NULL;
}

void lvgl_port_invalidate_all(void)
{
    if (lvgl_display == NULL)
        return;
    lv_obj_invalidate(lv_display_get_screen_active(lvgl_display));
}

// LVGL redraws only what changed in its own frame.  Others may draw on
// the screen while the menu is open (ML or Canon code; e.g.
// menu_redraw_flood() lets Canon draw on the front buffer again after
// the menu opens), which classic hides by repainting everything on
// every redraw.  We check instead: on menu redraws, a sparse grid of the
// screen against our frame, a few hundred reads.
//  - Double buffered (Digic 4 / 5): our frame is intact in the idle
//    buffer; compare the visible one with it, copy the whole frame if
//    they differ (~11-16 ms on EOS M).
//  - Not (Digic 6+): LVGL draws in the only buffer, so we keep the grid
//    of what we drew, compare before the next redraw, and redraw all if
//    it changed.
// Only the owned area is checked; others draw on the rest.
#define CHECK_STEP_X 45  // 16 columns
#define CHECK_STEP_Y 30  // 16 rows
#define CHECK_COUNT ((LVGL_PORT_H / CHECK_STEP_Y) * (LVGL_PORT_W / CHECK_STEP_X))

static uint8_t frame_samples[CHECK_COUNT]; // single buffer: what we drew there
static int frame_samples_valid = 0;

// Compares the grid of a with b, or with frame_samples if b is NULL;
// with save, stores a's grid in frame_samples instead.  Returns 1 if
// they differ.
static int check_grid(const uint8_t *a, const uint8_t *b, int save)
{
    int n = 0;
    for (int y = CHECK_STEP_Y / 2; y < LVGL_PORT_H; y += CHECK_STEP_Y)
    {
        if (y < owned.y1 || y > owned.y2)
            continue;
        uint32_t row = y * BMPPITCH;
        for (int x = CHECK_STEP_X / 2; x < LVGL_PORT_W; x += CHECK_STEP_X)
        {
            if (x < owned.x1 || x > owned.x2)
                continue;
            if (n >= CHECK_COUNT)
                return 0;
            uint8_t v = a[row + x];
            if (save)
                frame_samples[n] = v;
            else if (v != (b ? b[row + x] : frame_samples[n]))
                return 1;
            n++;
        }
    }
    return 0;
}

// Copies our whole frame (the owned area) to the screen again
static void copy_whole_frame(uint8_t *real)
{
    uint32_t t0 = (uint32_t)get_us_clock();
    for (int32_t y = owned.y1; y <= owned.y2; y++)
    {
        uint32_t offset = y * BMPPITCH + owned.x1;
        memcpy(real + offset, (uint8_t *)draw_buf + offset, owned.x2 - owned.x1 + 1);
    }
    port_stats.flush_us += (uint32_t)get_us_clock() - t0;
    port_stats.overdrawn++;
}

// Double buffered: scrolled in the idle buffer, to copy after rendering
static lv_area_t scrolled;
static int scrolled_pending = 0;

void lvgl_port_scroll_area(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t dy)
{
    lv_area_t a = { x1, y1, x2, y2 };
    const lv_area_t *area = &a;
    lv_obj_t *screen = lv_display_get_screen_active(lvgl_display);
    int32_t h = lv_area_get_height(area);
    if (draw_buf == NULL || dy >= h || -dy >= h)
    {
        lv_obj_invalidate_area(screen, area);
        return;
    }
    if (dy == 0)
        return;

    // rows move by dy; start from the side they move to
    uint8_t *buf = draw_buf;
    int32_t w = lv_area_get_width(area);
    lv_area_t uncovered = *area;
    if (dy < 0)
    {
        for (int32_t y = area->y1; y <= area->y2 + dy; y++)
            memcpy(buf + y * BMPPITCH + area->x1, buf + (y - dy) * BMPPITCH + area->x1, w);
        uncovered.y1 = area->y2 + dy + 1;
    }
    else
    {
        for (int32_t y = area->y2; y >= area->y1 + dy; y--)
            memcpy(buf + y * BMPPITCH + area->x1, buf + (y - dy) * BMPPITCH + area->x1, w);
        uncovered.y2 = area->y1 + dy - 1;
    }
    lv_obj_invalidate_area(screen, &uncovered);

    if (double_buffered)
    {
        if (scrolled_pending)
        {
            scrolled.x1 = MIN(scrolled.x1, area->x1);
            scrolled.y1 = MIN(scrolled.y1, area->y1);
            scrolled.x2 = MAX(scrolled.x2, area->x2);
            scrolled.y2 = MAX(scrolled.y2, area->y2);
        }
        else
            scrolled = *area;
        scrolled_pending = 1;
    }
}

static void invalidate_owned(void)
{
    if (lvgl_display != NULL && owned.x1 <= owned.x2 && owned.y1 <= owned.y2)
        lv_obj_invalidate_area(lv_display_get_screen_active(lvgl_display), &owned);
}

void lvgl_port_set_owned_area(int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    lv_area_t area = {
        MAX(x1, 0), MAX(y1, 0),
        MIN(x2, LVGL_PORT_W - 1), MIN(y2, LVGL_PORT_H - 1)
    };
    if (memcmp(&area, &owned, sizeof(area)) == 0)
        return;
    // others drew where we take over now: show our frame there again
    int grows = area.x1 < owned.x1 || area.y1 < owned.y1
             || area.x2 > owned.x2 || area.y2 > owned.y2;
    owned = area;
    frame_samples_valid = 0; // the grid changes
    if (grows)
        invalidate_owned();
}

int lvgl_port_refresh(int check_overdraw)
{
    if (lvgl_display == NULL || !display_started)
        return 0;

    // Render in place.  The buffer may move (display mode changes):
    // then point LVGL at the new one and redraw it all.
    uint8_t *vram = double_buffered ? bmp_vram_idle() : bmp_vram();
    if (vram == NULL)
        return 0; // ML will ask for a redraw later
    if ((void *)vram != draw_buf)
    {
        lv_display_set_buffers_with_stride(lvgl_display, vram, NULL,
                                           BMPPITCH * LVGL_PORT_H, BMPPITCH,
                                           LV_DISPLAY_RENDER_MODE_DIRECT);
        draw_buf = vram;
        lvgl_port_invalidate_all();
        frame_samples_valid = 0;
    }

    if (check_overdraw && !double_buffered && frame_samples_valid
        && check_grid(draw_buf, NULL, 0))
    {
        invalidate_owned();
        port_stats.overdrawn++;
    }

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
    uint8_t *real = bmp_vram_real();
    if (scrolled_pending)
    {
        // flush_cb copied only the uncovered rows
        if (double_buffered && real != NULL && (void *)real != draw_buf)
        {
            for (int32_t y = scrolled.y1; y <= scrolled.y2; y++)
            {
                uint32_t offset = y * BMPPITCH + scrolled.x1;
                memcpy(real + offset, (uint8_t *)draw_buf + offset, lv_area_get_width(&scrolled));
            }
            port_stats.px += lv_area_get_size(&scrolled);
        }
        scrolled_pending = 0;
    }
    if (check_overdraw && double_buffered && real != NULL && (void *)real != draw_buf
        && check_grid(real, draw_buf, 0))
        copy_whole_frame(real);
    if (!double_buffered)
    {
        check_grid(draw_buf, NULL, 1); // what we drew, for the next check
        frame_samples_valid = 1;
    }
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
    draw_buf = NULL; // re-target on the next refresh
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
