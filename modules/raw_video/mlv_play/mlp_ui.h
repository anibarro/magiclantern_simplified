/*
 * MLP8: player UI for mlv_play on the EOS M (touch screen), included by mlv_play.c.
 *
 *  - touch control bar: timeline (tap to seek), Prev, Pause, Next, Color, All/Exact,
 *    Del, Grid, Exit; also usable with the keys (SET/Q shows it, left/right select)
 *  - clip info text only while paused (drawing it cost frames while playing)
 *  - delete with a confirmation dialog
 *  - grid view: 3x3 thumbnails (first frame of each clip, developed on the engine
 *    and scaled on Canon's resizer, cached), length and size of each clip
 *
 * Touch coordinates: Canon's touch driver (TouchState.c, state at 0x4D3B0) calls the
 * handler stored at 0x4D3B0+0x48 = 0x4D3F8 as handler(x, y, flag, id) on every touch
 * update (FF3352E8, FF335654...); the default handler FF334A98 only logs
 * "[def. handler] x=%d y=%d fTouch=%d ID=%d". We chain our own handler there while
 * the player runs and use the GUI touch events (MODULE_KEY_TOUCH/UNTOUCH_1_FINGER)
 * for press and release.
 *
 * Generated with Anthropic Claude (see LLM_POLICY.md). GPL-2.0-or-later.
 */

#ifndef _mlp_ui_h_
#define _mlp_ui_h_

#define MLPU_TOUCH_CBR_PTR  0x4D3F8

static CONFIG_INT("play.fullscreen", mlv_play_fullscreen, 1);

/* ---------------------------------------------------------------- touch */

typedef void (*mlpu_touch_fn)(int, int, int, int);
static mlpu_touch_fn mlpu_touch_old = 0;
static volatile int mlpu_tx = -1, mlpu_ty = -1;        /* last reported position */
static volatile uint32_t mlpu_touch_calls = 0;
static int mlpu_down_x = -1, mlpu_down_y = -1;          /* where the finger went down */
static int mlpu_tap_x = -1, mlpu_tap_y = -1;            /* last tap, for the log */

static void mlpu_touch_cbr(int x, int y, int flag, int id)
{
    mlpu_tx = x & 0xFFFF;
    mlpu_ty = y & 0xFFFF;
    mlpu_touch_calls++;
    if (mlpu_touch_old) mlpu_touch_old(x, y, flag, id);
}

static void mlpu_touch_install(void)
{
    if (mlpu_touch_old) return;
    if (!is_camera("EOSM", "2.0.2")) return;
    uint32_t old = MEM(MLPU_TOUCH_CBR_PTR);
    if (old < 0xFF000000 && !(old >= 0x00001000 && old < 0x00800000)) return;  /* not a code address */
    if (old == (uint32_t) &mlpu_touch_cbr) return;
    mlpu_touch_old = (mlpu_touch_fn) old;
    MEM(MLPU_TOUCH_CBR_PTR) = (uint32_t) &mlpu_touch_cbr;
}

static void mlpu_touch_remove(void)
{
    if (!mlpu_touch_old) return;
    if (MEM(MLPU_TOUCH_CBR_PTR) == (uint32_t) &mlpu_touch_cbr)
    {
        MEM(MLPU_TOUCH_CBR_PTR) = (uint32_t) mlpu_touch_old;
    }
    mlpu_touch_old = 0;
}

static int mlpu_touch_valid(int x, int y)
{
    return mlpu_touch_calls && x >= 0 && x < 720 && y >= 0 && y < 480;
}

/* MLP8b: the hook above was never called in playback (log: 0 reports). The driver
 * also keeps the first finger's position at 0x4D3B0+0x58 = 0x4D408 (x, y halfwords;
 * FF33578C stores it, FF3352EC reads it for the handler; 0x2CF = 719 clamp nearby). */
#define MLPU_TOUCH_POS 0x4D408
static uint32_t mlpu_touch_events = 0, mlpu_touch_raw = 0;

static void mlpu_touch_read(void)
{
    if (!is_camera("EOSM", "2.0.2")) return;
    uint32_t v = MEM(MLPU_TOUCH_POS);
    mlpu_touch_raw = v;
    mlpu_tx = v & 0xFFFF;
    mlpu_ty = v >> 16;
    mlpu_touch_calls++;
}

/* key -> 1 if it completed a tap (coordinates in *x, *y; -1 if unknown) */
static int mlpu_touch_key(uint32_t key, int *x, int *y, int *dy)
{
    if (key == MODULE_KEY_TOUCH_1_FINGER || key == MODULE_KEY_UNTOUCH_1_FINGER)
    {
        mlpu_touch_events++;
        mlpu_touch_read();
    }
    if (key == MODULE_KEY_TOUCH_1_FINGER)
    {
        mlpu_down_x = mlpu_tx; mlpu_down_y = mlpu_ty;
        return 0;
    }
    if (key == MODULE_KEY_UNTOUCH_1_FINGER)
    {
        int ux = mlpu_tx, uy = mlpu_ty;
        if (mlpu_down_x < 0) { mlpu_down_x = ux; mlpu_down_y = uy; }
        /* the release point: the driver reports every move, so it is current by now */
        *x = ux; *y = uy;
        *dy = (mlpu_touch_valid(ux, uy) && mlpu_touch_valid(mlpu_down_x, mlpu_down_y)) ? uy - mlpu_down_y : 0;
        if (!mlpu_touch_valid(*x, *y)) { *x = -1; *y = -1; }
        mlpu_tap_x = *x; mlpu_tap_y = *y;
        mlpu_down_x = mlpu_down_y = -1;
        return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- shared state */

static void mlpu_log(const char *fmt, ...);

/* what is on screen (set by the render task) */
static volatile uint32_t mlpu_cur_frame = 0, mlpu_total_frames = 0, mlpu_fps1000 = 0;
static volatile uint32_t mlv_play_seek_req = 0;     /* 1 + position in 1/1000 of the clip */
static volatile uint32_t mlv_play_seek_gen = 0;
static volatile uint32_t mlv_play_seek_frame = 0;   /* MLP9c: 1 + video frame to show */
static int mlpu_seek_mode = 0;                      /* MLP9c: Up selected the timeline handle */
static volatile int mlpu_grid_active = 0;           /* grid view owns the screen and the engine */
static volatile int mlpu_render_parked = 0;
static volatile int mlv_play_grid_req = 0;
static CONFIG_INT("play.sound", mlv_play_sound, 1);
static CONFIG_INT("play.volume", mlv_play_volume, 5);
static int mlpu_vol_open = 0;                       /* MLP11b: volume slider shown */
static uint32_t mlpu_vol_t = 0;
static int mlpu_info_shown = 0;                     /* height of the info panel on screen (OSD task) */
/* MLP10d: the render task only publishes what is on screen; the OSD task alone draws
 * text and bar over it, so they never fight over the overlay */
static screen_msg_t mlpu_info_msg;
static volatile uint32_t mlpu_info_gen = 0;
static volatile int mlpu_video_dirty = 0;
static volatile uint32_t mlpu_shown_gen = 0;        /* MLP11: seek generation of the frame on screen */           /* screen cleared: the paused frame is drawn again */
static void mlp_draw_info(const screen_msg_t *m);
static void mlpa_service(void);
static void mlpa_release(void);
static volatile int mlpa_active_hint = 0;
static void mlp_clear_info(void);
static struct msg_queue *mlpu_grid_queue = 0;

static void mlpu_publish(frame_buf_t *b)
{
    mlpu_cur_frame = b->frameNo;
    mlpu_total_frames = b->frameTotal;
    mlpu_fps1000 = b->fps1000;
    mlpu_shown_gen = b->seekGen;
    if (memcmp(&mlpu_info_msg, &b->messages, sizeof(screen_msg_t)))
    {
        memcpy(&mlpu_info_msg, &b->messages, sizeof(screen_msg_t));
        mlpu_info_gen++;
    }
}

static void mlpu_fmt_time(char *s, int len, uint32_t frames, uint32_t fps1000)
{
    if (!fps1000) { snprintf(s, len, "--:--"); return; }
    uint32_t sec = (uint32_t)((uint64_t) frames * 1000 / fps1000);
    snprintf(s, len, "%d:%02d", sec / 60, sec % 60);
}

static void mlpu_fmt_size(char *s, int len, uint64_t bytes)
{
    uint32_t mb = (uint32_t)(bytes >> 20);
    if (mb >= 1000)
    {
        uint32_t gb10 = (uint32_t)((bytes * 10) >> 30);
        snprintf(s, len, "%d.%d GB", gb10 / 10, gb10 % 10);
    }
    else
    {
        snprintf(s, len, "%d MB", mb);
    }
}

static const char *mlpu_basename(const char *path)
{
    const char *b = strrchr(path, '/');
    return b ? b + 1 : path;
}

static int mlpu_log_line(char *line, int len)
{
    return snprintf(line, len, "  MLP8 ui: %d touch events, last tap %d,%d (raw %x) | full screen %d\n",
        mlpu_touch_events, mlpu_tap_x, mlpu_tap_y, mlpu_touch_raw, mlv_play_fullscreen);
}

/* LVGL menu-inspired palette, using only portable Canon BMP indices.
 * Keep the playback overlay independent of the optional lvgl_ui module. */
#define MLPU_SURFACE  COLOR_GRAY(5)
#define MLPU_CARD     COLOR_GRAY(15)
#define MLPU_FOCUS    COLOR_GRAY(23)
#define MLPU_TRACK    COLOR_GRAY(33)
#define MLPU_MUTED    COLOR_GRAY(67)
#define MLPU_ACCENT   COLOR_ORANGE

/* Small rounded corners without allocating a surface or changing the palette. */
static void mlpu_card(int color, int x, int y, int w, int h)
{
    static const uint8_t inset[] = { 5, 3, 2, 1, 1 };
    const int r = COUNT(inset);
    bmp_fill(color, x, y + r, w, h - 2 * r);
    for (int i = 0; i < r; i++)
    {
        int pad = inset[i];
        bmp_fill(color, x + pad, y + i, w - 2 * pad, 1);
        bmp_fill(color, x + pad, y + h - i - 1, w - 2 * pad, 1);
    }
}

/* DryOS's formatter prints %.Ns literally. Fit the string using the loaded
 * camera font, then use an ordinary %s for the bitmap text renderer. */
static void mlpu_print_clipped(uint32_t font, int x, int y, int width, const char *text)
{
    char clipped[96];
    int n = MIN(bmp_strlen_clipped(font, text, width), (int) sizeof(clipped) - 1);
    if (text[n])
    {
        const int dots_width = bmp_string_width(font, "...");
        if (width >= dots_width)
        {
            n = MIN(bmp_strlen_clipped(font, text, width - dots_width), (int) sizeof(clipped) - 4);
            memcpy(clipped, text, n);
            memcpy(clipped + n, "...", 4);
        }
        else
        {
            memcpy(clipped, text, n);
            clipped[n] = 0;
        }
    }
    else
    {
        memcpy(clipped, text, n);
        clipped[n] = 0;
    }
    bmp_printf(font, x, y, "%s", clipped);
}

/* ---------------------------------------------------------------- confirmation dialog */

#define MLPU_DLG_W 460
#define MLPU_DLG_H 170
#define MLPU_DLG_X ((720 - MLPU_DLG_W) / 2)
#define MLPU_DLG_Y ((480 - MLPU_DLG_H) / 2)

static void mlpu_dialog_draw(const char *title, const char *line, int choice)
{
    int x = MLPU_DLG_X, y = MLPU_DLG_Y;
    mlpu_card(MLPU_SURFACE, x, y, MLPU_DLG_W, MLPU_DLG_H);
    bmp_printf(FONT(FONT_MED_LARGE, COLOR_WHITE, MLPU_SURFACE) | FONT_ALIGN_CENTER, 360, y + 15, "%s", title);
    mlpu_print_clipped(FONT(FONT_SMALL, MLPU_MUTED, MLPU_SURFACE) | FONT_ALIGN_CENTER, 360, y + 60, 420, line);
    int bw = 160, bh = 44, by = y + MLPU_DLG_H - bh - 14;
    int bx0 = 360 - bw - 20, bx1 = 360 + 20;
    int cancel_bg = choice == 0 ? MLPU_ACCENT : MLPU_CARD;
    int delete_bg = choice == 1 ? COLOR_RED : MLPU_CARD;
    mlpu_card(cancel_bg, bx0, by, bw, bh);
    mlpu_card(delete_bg, bx1, by, bw, bh);
    bmp_printf(FONT(FONT_MED, choice == 0 ? COLOR_BLACK : COLOR_WHITE, cancel_bg) | FONT_ALIGN_CENTER, bx0 + bw / 2, by + 10, "Cancel");
    bmp_printf(FONT(FONT_MED, COLOR_WHITE, delete_bg) | FONT_ALIGN_CENTER, bx1 + bw / 2, by + 10, "Delete");
}

/* blocks on the given key queue; 1 = confirmed */
static int mlpu_confirm(struct msg_queue *queue, const char *title, const char *line)
{
    int choice = 0;
    int result = -1;
    mlpu_dialog_draw(title, line, choice);
    for (int t = 0; t < 600 && result < 0 && !mlv_play_render_abort; t++)    /* 60 s, then cancel */
    {
        uint32_t key;
        mlpa_service();
        if (msg_queue_receive(queue, &key, mlpa_active_hint ? 20 : 100)) { if (mlv_play_render_abort) break; continue; }
        if (mlv_play_render_abort) break;
        int x, y, dy;
        if (mlpu_touch_key(key, &x, &y, &dy))
        {
            int by = MLPU_DLG_Y + MLPU_DLG_H - 44 - 14;
            if (x < 0) continue;
            if (y >= by - 10 && y < by + 54)
            {
                if (x >= 360 - 180 - 10 && x < 360 - 10) result = 0;
                else if (x >= 360 + 10 && x < 360 + 190) result = 1;
            }
            else if (x < MLPU_DLG_X || x >= MLPU_DLG_X + MLPU_DLG_W || y < MLPU_DLG_Y || y >= MLPU_DLG_Y + MLPU_DLG_H)
            {
                result = 0;
            }
            continue;
        }
        switch (key)
        {
            case MODULE_KEY_PRESS_LEFT: case MODULE_KEY_WHEEL_LEFT: case MODULE_KEY_WHEEL_UP:
                choice = 0; mlpu_dialog_draw(title, line, choice); break;
            case MODULE_KEY_PRESS_RIGHT: case MODULE_KEY_WHEEL_RIGHT: case MODULE_KEY_WHEEL_DOWN:
                choice = 1; mlpu_dialog_draw(title, line, choice); break;
            case MODULE_KEY_PRESS_SET: case MODULE_KEY_JOY_CENTER:
                result = choice; break;
            case MODULE_KEY_Q: case MODULE_KEY_MENU: case MODULE_KEY_PICSTYLE:
                result = 0; break;
        }
    }
    bmp_fill(COLOR_EMPTY, MLPU_DLG_X, MLPU_DLG_Y, MLPU_DLG_W, MLPU_DLG_H);
    return result == 1;
}

/* ---------------------------------------------------------------- control bar */

#define MLPU_BAR_H    94
#define MLPU_BAR_Y    (480 - MLPU_BAR_H)
#define MLPU_BAR_X    12
#define MLPU_BAR_W    (720 - 2 * MLPU_BAR_X)
#define MLPU_TL_Y     (MLPU_BAR_Y + 14)
#define MLPU_TL_X0    112
#define MLPU_TL_X1    546
#define MLPU_VOL_X    650
#define MLPU_VOL_W    54
#define MLPU_BTN_Y    (MLPU_BAR_Y + 39)
#define MLPU_BTN_H    45
#define MLPU_BTN_GAP  4

enum { MLPU_B_PREV, MLPU_B_PAUSE, MLPU_B_NEXT, MLPU_B_COLOR, MLPU_B_ALL, MLPU_B_DEL, MLPU_B_GRID, MLPU_B_EXIT, MLPU_BTN_N };

static const uint8_t mlpu_btn_width[MLPU_BTN_N] = { 56, 88, 56, 128, 124, 68, 76, 64 };

static int mlpu_btn_x(int b)
{
    int x = MLPU_BAR_X + 4;
    for (int i = 0; i < b; i++) x += mlpu_btn_width[i] + MLPU_BTN_GAP;
    return x;
}

static int mlpu_btn_at(int x)
{
    for (int b = 0; b < MLPU_BTN_N; b++)
    {
        int left = mlpu_btn_x(b);
        if (x >= left && x < left + mlpu_btn_width[b]) return b;
    }
    return -1;
}

static int mlpu_bar_shown = 0;
static int mlpu_bar_sel = MLPU_B_PAUSE;
static uint32_t mlpu_bar_drawn_frame = 0xFFFFFFFF;

#include "mlp_icons.h"

static void mlpu_paint_icon(const uint8_t *mask, int side, int cx, int cy, int enabled, int focused)
{
    static const uint8_t normal[]   = { 0, COLOR_GRAY(37), COLOR_GRAY(68), COLOR_WHITE };
    static const uint8_t selected[] = { 0, COLOR_GRAY(34), COLOR_GRAY(17), COLOR_BLACK };
    static const uint8_t disabled[] = { 0, COLOR_GRAY(17), COLOR_GRAY(28), COLOR_GRAY(45) };
    const uint8_t *pal = !enabled ? disabled : focused ? selected : normal;
    for (int y = 0; y < side; y++)
    {
        const uint8_t *row = mask + y * (side / 4);
        int start = 0, level = 0;
        for (int x = 0; x <= side; x++)
        {
            int next = x == side ? 0 : (row[x / 4] >> (2 * (x & 3))) & 3;
            if (next == level) continue;
            if (level) bmp_fill(pal[level], cx - side / 2 + start, cy - side / 2 + y, x - start, 1);
            start = x;
            level = next;
        }
    }
}

static void mlpu_draw_icon(int b, int cx, int cy, int enabled, int focused)
{
    const uint8_t *mask;
    int side = 32;
    switch (b)
    {
        case MLPU_B_PREV:  mask = &mlpu_icon_prev[0][0]; break;
        case MLPU_B_PAUSE: side = 36; mask = mlv_play_paused ? &mlpu_icon_play[0][0] : &mlpu_icon_pause[0][0]; break;
        case MLPU_B_NEXT:  mask = &mlpu_icon_next[0][0]; break;
        case MLPU_B_DEL:   mask = &mlpu_icon_trash[0][0]; break;
        case MLPU_B_GRID:  mask = &mlpu_icon_clips[0][0]; break;
        default:           mask = &mlpu_icon_exit[0][0]; break;
    }
    mlpu_paint_icon(mask, side, cx, cy, enabled, focused);
}

static const char *mlpu_image_mode(void)
{
    if (mlv_play_engine)
    {
        if (mlpe.ok < 0) return "Engine off";
        if (!mlv_play_hw_resize) return "Engine CPU";
        return mlpr.ok < 0 ? "Resize off" : "Engine HW";
    }
    if (mlv_play_quality) return mlv_play_hw16 ? "Fast" : "Fast 14";
    return mlv_play_hw16 ? "Color" : "Color 14";
}

/* MLP9: Prev/Next only when there is a clip before/after this one */
static int mlpu_btn_enabled(int b)
{
    if (b != MLPU_B_PREV && b != MLPU_B_NEXT) return 1;
    int pos = -1;
    for (uint32_t i = 0; i < mlv_playlist_entries; i++)
    {
        if (!strcmp(mlv_playlist[i].fullPath, mlv_play_current_filename)) { pos = i; break; }
    }
    if (pos < 0) return 0;
    return b == MLPU_B_PREV ? pos > 0 : pos + 1 < (int) mlv_playlist_entries;
}

static void mlpu_btn_move(int direction)
{
    for (int b = mlpu_bar_sel + direction; b >= 0 && b < MLPU_BTN_N; b += direction)
    {
        if (mlpu_btn_enabled(b)) { mlpu_bar_sel = b; break; }
    }
}

/* MLP11b: volume slider, a vertical bar above the volume box (drag it, or Up/Down) */
#define MLPU_VS_X   MLPU_VOL_X
#define MLPU_VS_W   MLPU_VOL_W
#define MLPU_VS_Y   146
#define MLPU_VS_H   (MLPU_BAR_Y - MLPU_VS_Y - 6)
#define MLPU_VS_T0  (MLPU_VS_Y + 34)            /* track top / bottom */
#define MLPU_VS_T1  (MLPU_VS_Y + MLPU_VS_H - 12)
static void mlpu_vol_draw(void)
{
    mlpu_card(MLPU_SURFACE, MLPU_VS_X, MLPU_VS_Y, MLPU_VS_W, MLPU_VS_H);
    bmp_printf(FONT(FONT_MONO_20, COLOR_WHITE, MLPU_SURFACE) | FONT_ALIGN_CENTER, MLPU_VS_X + MLPU_VS_W / 2, MLPU_VS_Y + 6,
               mlv_play_volume ? "%d" : "0", mlv_play_volume);
    int th = MLPU_VS_T1 - MLPU_VS_T0, cx = MLPU_VS_X + MLPU_VS_W / 2;
    int fill = th * COERCE(mlv_play_volume, 0, 10) / 10;
    if (fill < th) bmp_fill(MLPU_TRACK, cx - 4, MLPU_VS_T0, 8, th - fill);
    if (fill) bmp_fill(MLPU_ACCENT, cx - 4, MLPU_VS_T1 - fill, 8, fill);
    mlpu_card(COLOR_WHITE, cx - 12, MLPU_VS_T1 - fill - 5, 24, 10);
}

static void mlpu_bar_draw_timeline(void);
static void mlpu_vol_show(void)
{
    mlpu_vol_open = 1;
    mlpu_vol_t = get_ms_clock();
    mlpu_vol_draw();
    mlpu_bar_draw_timeline();
}

static void mlpu_vol_close(void)
{
    if (!mlpu_vol_open) return;
    mlpu_vol_open = 0;
    bmp_fill(COLOR_EMPTY, MLPU_VS_X, MLPU_VS_Y, MLPU_VS_W, MLPU_VS_H);
    if (mlpu_bar_shown) mlpu_bar_draw_timeline();
}

static int mlpu_vol_hit(int x, int y)
{
    return mlpu_vol_open && x >= MLPU_VS_X - 16 && x < MLPU_VS_X + MLPU_VS_W + 8 && y >= MLPU_VS_Y && y < MLPU_VS_Y + MLPU_VS_H;
}

static void mlpu_vol_set(int v)
{
    v = COERCE(v, 0, 10);
    mlpu_vol_t = get_ms_clock();
    if (v == (int) mlv_play_volume) return;
    mlv_play_volume = v;
    mlpu_vol_draw();
    mlpu_bar_draw_timeline();
}

static void mlpu_vol_at(int y)
{
    int th = MLPU_VS_T1 - MLPU_VS_T0;
    mlpu_vol_set((MLPU_VS_T1 - y) * 10 / th + ((MLPU_VS_T1 - y) * 10 % th > th / 2));
}

static void mlpu_bar_draw_timeline(void)
{
    char t0[16], t1[16];
    uint32_t total = mlpu_total_frames, cur = MIN(mlpu_cur_frame, total);
    mlpu_fmt_time(t0, sizeof(t0), cur, mlpu_fps1000);
    mlpu_fmt_time(t1, sizeof(t1), total, mlpu_fps1000);
    bmp_fill(MLPU_SURFACE, MLPU_BAR_X, MLPU_BAR_Y + 5, MLPU_BAR_W, MLPU_BTN_Y - MLPU_BAR_Y - 5);
    bmp_printf(FONT(FONT_MONO_20, COLOR_WHITE, MLPU_SURFACE), 22, MLPU_TL_Y - 4, "%s", t0);
    bmp_printf(FONT(FONT_MONO_20, MLPU_MUTED, MLPU_SURFACE) | FONT_ALIGN_RIGHT, 640, MLPU_TL_Y - 4, "%s", t1);
    int vol_bg = mlpu_vol_open ? MLPU_FOCUS : MLPU_CARD;
    mlpu_card(vol_bg, MLPU_VOL_X, MLPU_BAR_Y + 6, MLPU_VOL_W, 28);
    const uint8_t *volume_icon = mlv_play_volume ? &mlpu_icon_volume[0][0] : &mlpu_icon_mute[0][0];
    mlpu_paint_icon(volume_icon, 24, MLPU_VOL_X + MLPU_VOL_W / 2, MLPU_BAR_Y + 20, 1, 0);
    int ty = MLPU_TL_Y + 4, tw = MLPU_TL_X1 - MLPU_TL_X0;
    int px = total ? (int)((uint64_t) tw * cur / total) : 0;
    bmp_fill(MLPU_TRACK, MLPU_TL_X0, ty, tw, 5);
    if (px) bmp_fill(MLPU_ACCENT, MLPU_TL_X0, ty, px, 5);
    if (mlpu_seek_mode)
        mlpu_card(MLPU_ACCENT, MLPU_TL_X0 + px - 9, ty - 7, 18, 19);
    mlpu_card(COLOR_WHITE, MLPU_TL_X0 + px - 6, ty - 4, 12, 13);
    mlpu_bar_drawn_frame = cur;
}

static void mlpu_bar_draw(void)
{
    mlpu_card(MLPU_SURFACE, MLPU_BAR_X, MLPU_BAR_Y, MLPU_BAR_W, MLPU_BAR_H - 4);
    mlpu_bar_draw_timeline();
    for (int b = 0; b < MLPU_BTN_N; b++)
    {
        int x = mlpu_btn_x(b), w = mlpu_btn_width[b];
        int enabled = mlpu_btn_enabled(b);
        int focused = enabled && b == mlpu_bar_sel && !mlpu_seek_mode;
        int bg = !enabled ? MLPU_SURFACE : focused ? MLPU_ACCENT : MLPU_CARD;
        int fg = focused ? COLOR_BLACK : COLOR_WHITE;
        mlpu_card(bg, x, MLPU_BTN_Y, w, MLPU_BTN_H);
        if (b == MLPU_B_COLOR || b == MLPU_B_ALL)
        {
            const char *label = b == MLPU_B_COLOR ? "Image" : "Timing";
            const char *value = b == MLPU_B_COLOR ? mlpu_image_mode() : mlv_play_exact_fps ? "Real time" : "All frames";
            bmp_printf(FONT(FONT_SMALL, focused ? COLOR_BLACK : MLPU_MUTED, bg) | FONT_ALIGN_CENTER,
                       x + w / 2, MLPU_BTN_Y + 4, "%s", label);
            bmp_printf(FONT(FONT_MED, fg, bg) | FONT_ALIGN_CENTER,
                       x + w / 2, MLPU_BTN_Y + 17, "%s", value);
        }
        else
            mlpu_draw_icon(b, x + w / 2, MLPU_BTN_Y + MLPU_BTN_H / 2, enabled, focused);
    }
}

static void mlpu_bar_hide(void)
{
    if (!mlpu_bar_shown) return;
    mlpu_bar_shown = 0;
    mlpu_seek_mode = 0;
    mlpu_vol_close();
    bmp_fill(COLOR_EMPTY, 0, MLPU_BAR_Y, 720, MLPU_BAR_H);
}

static void mlpu_bar_show(void)
{
    mlpu_bar_shown = 1;
    mlpu_bar_draw();
}

static void mlv_play_delete_confirmed(void);

static void mlpu_bar_act(int b)
{
    if (!mlpu_btn_enabled(b)) return;
    switch (b)
    {
        case MLPU_B_PREV:  mlv_play_prev(); break;
        case MLPU_B_PAUSE: mlv_play_paused = !mlv_play_paused; break;
        case MLPU_B_NEXT:  mlv_play_next(); break;
        case MLPU_B_COLOR: mlv_play_osd_quality(NULL, 0, 1); break;
        case MLPU_B_ALL:   mlv_play_exact_fps = !mlv_play_exact_fps; break;
        case MLPU_B_DEL:   mlv_play_delete_confirmed(); break;
        case MLPU_B_GRID:
            mlpu_log("MLP9 Grid pressed (%s)\n", mlv_play_current_filename);
            mlv_play_grid_req = 1;
            mlv_play_paused = 0;
            strcpy(mlv_play_next_filename, "");
            mlv_play_stopfile = 1;
            break;
        default:           mlv_play_render_abort = 1; break;
    }
}

/* the Del button / trash key: ask first, playback paused meanwhile */
static void mlv_play_delete_confirmed(void)
{
    int was_paused = mlv_play_paused;
    mlv_play_paused = 1;
    char line[96], size[16];
    uint64_t bytes = 0;
    for (uint32_t i = 0; i < mlv_playlist_entries; i++)
    {
        if (!strcmp(mlv_playlist[i].fullPath, mlv_play_current_filename)) bytes = mlv_playlist[i].fileSize;
    }
    mlpu_fmt_size(size, sizeof(size), bytes);
    snprintf(line, sizeof(line), "%s - %s", mlpu_basename(mlv_play_current_filename), size);
    int bar = mlpu_bar_shown;
    mlpu_bar_hide();
    if (mlpu_confirm(mlv_play_queue_osd, "Delete this clip?", line))
    {
        mlv_play_paused = 0;
        mlv_play_delete_request();
        return;
    }
    mlv_play_paused = was_paused;
    if (bar) mlpu_bar_show();
}

/* tap on the bar: 1 if handled */
static int mlpu_bar_tap(int x, int y)
{
    if (x < MLPU_BAR_X || x >= MLPU_BAR_X + MLPU_BAR_W || y < MLPU_BAR_Y || y >= 480 - 4) return 0;
    if (y < MLPU_BTN_Y && x >= MLPU_VOL_X - 4)
    {
        if (mlpu_vol_open) mlpu_vol_close(); else mlpu_vol_show();
        return 1;
    }
    if (y < MLPU_BTN_Y)
    {
        if (x >= MLPU_TL_X0 - 16 && x < MLPU_TL_X1 + 16 && mlpu_total_frames)
        {
            int pm = COERCE((x - MLPU_TL_X0) * 1000 / (MLPU_TL_X1 - MLPU_TL_X0), 0, 999);
            mlv_play_seek_req = 1 + pm;
            mlpu_cur_frame = (uint64_t) mlpu_total_frames * pm / 1000;
        }
        return 1;
    }
    int b = mlpu_btn_at(x);
    if (b < 0 || y >= MLPU_BTN_Y + MLPU_BTN_H) return 0;
    if (!mlpu_btn_enabled(b)) return 1;
    mlpu_bar_sel = b;
    mlpu_bar_act(b);
    return 1;
}

/* MLP9c: move the timeline handle by some frames (paused: 1 frame, playing: 1 second) */
static void mlpu_seek_step(int dir, int big)
{
    uint32_t total = mlpu_total_frames;
    if (!total) return;
    int step = 1;
    if (big || !mlv_play_paused) step = MAX((int)((mlpu_fps1000 + 500) / 1000), 1);
    int f = (int) mlpu_cur_frame + dir * step;
    f = COERCE(f, 0, (int) total - 1);
    mlpu_cur_frame = f;
    mlv_play_seek_frame = 1 + f;
    mlpu_bar_draw_timeline();
}

/* MLP10d: the whole overlay follows one rule, checked by the OSD task before every key wait:
 * paused = info panel (if enabled) + bar; playing = nothing, except the bar for 3 s after a key */
static uint32_t mlpu_info_drawn_gen = 0;
static void mlpu_overlay_update(void)
{
    if (mlv_play_render_abort || mlv_play_grid_req || mlpu_grid_active) return;
    int want_info = mlv_play_info && mlv_play_paused && mlpu_info_gen;
    if (want_info)
    {
        if (mlv_play_info == 2 || !mlpu_info_shown || mlpu_info_drawn_gen != mlpu_info_gen)
        {
            if (mlv_play_info == 2) mlv_play_info = 1;
            mlp_draw_info(&mlpu_info_msg);
            mlpu_info_drawn_gen = mlpu_info_gen;
        }
    }
    else if (mlpu_info_shown)
    {
        mlp_clear_info();
    }
    if (mlv_play_paused && !mlpu_bar_shown) mlpu_bar_show();
}

/* the OSD task: keys and touch while a clip plays */
static void mlpu_osd_task(void *priv)
{
    mlpu_bar_shown = 0;
    mlpu_bar_sel = MLPU_B_PAUSE;
    uint32_t last_activity = get_ms_clock();
    uint32_t last_timeline = 0;
    int last_paused = -1, last_exact = -1;
    const char *last_mode = NULL;

    TASK_LOOP
    {
        uint32_t key;
        mlpu_overlay_update();
        mlpa_service();     /* MLP11c: sound runs in this task */
        int got = !msg_queue_receive(mlv_play_queue_osd, &key, mlpa_active_hint ? 20 : 100);
        if (mlv_play_render_abort) break;

        if (mlpu_grid_active)
        {
            /* the grid view reads the keys itself */
            if (got && mlpu_grid_queue) msg_queue_post(mlpu_grid_queue, key);
            mlpu_bar_shown = 0;
            continue;
        }

        /* MLP10c: a new clip cleared the screen: the bar comes back (always while paused) */
        if (got && !key)
        {
            /* the screen was cleared: nothing of ours is on it any more */
            mlpu_info_shown = 0;
            if ((mlpu_bar_shown || mlv_play_paused) && !mlv_play_grid_req) { mlpu_bar_show(); last_paused = mlv_play_paused; }
            if (mlpu_vol_open) mlpu_vol_draw();
            continue;
        }

        if (got && key)
        {
            int x, y, dy;
            if (key == MODULE_KEY_TOUCH_1_FINGER || key == MODULE_KEY_UNTOUCH_1_FINGER)
            {
                if (mlpu_vol_open) last_activity = get_ms_clock();
                /* MLP11b: the volume slider follows the finger while it is down */
                if (mlpu_vol_open && key == MODULE_KEY_TOUCH_1_FINGER)
                {
                    mlpu_touch_key(key, &x, &y, &dy);
                    if (mlpu_vol_hit(mlpu_tx, mlpu_ty))
                    {
                        mlpu_vol_at(mlpu_ty);
                        uint32_t k2 = 0;
                        int up = 0;
                        for (int n = 0; n < 500 && !up && !mlv_play_render_abort; n++)     /* at most 15 s */
                        {
                            mlpa_service();
                            if (!msg_queue_receive(mlv_play_queue_osd, &k2, 30))
                            {
                                if (k2 == MODULE_KEY_UNTOUCH_1_FINGER) { mlpu_touch_key(k2, &x, &y, &dy); up = 1; }
                                else continue;
                            }
                            else mlpu_touch_read();
                            if (mlpu_vol_hit(mlpu_tx, mlpu_ty) || (mlpu_tx >= MLPU_VS_X - 40 && mlpu_tx < 720)) mlpu_vol_at(mlpu_ty);
                        }
                        last_activity = get_ms_clock();
                        continue;
                    }
                    continue;
                }
                if (mlpu_vol_open && key == MODULE_KEY_UNTOUCH_1_FINGER && mlpu_touch_key(key, &x, &y, &dy))
                {
                    /* a tap elsewhere closes the slider (the volume box toggles it) */
                    if (!(mlpu_bar_shown && x >= 0 && y >= MLPU_BAR_Y && mlpu_bar_tap(x, y))) mlpu_vol_close();
                    continue;
                }
                if (mlpu_touch_key(key, &x, &y, &dy))
                {
                    if (mlpu_bar_shown && x >= 0 && mlpu_bar_tap(x, y))
                    {
                        last_activity = get_ms_clock();
                        if (!mlv_play_render_abort && !mlv_play_grid_req) mlpu_bar_draw();
                    }
                    else if (!mlpu_bar_shown)
                    {
                        last_activity = get_ms_clock();
                        mlpu_bar_show();
                    }
                }
                continue;
            }

            last_activity = get_ms_clock();

            /* MLP11b: keys of the volume slider */
            if (mlpu_vol_open)
            {
                int handled = 1;
                switch (key)
                {
                    case MODULE_KEY_PRESS_UP: case MODULE_KEY_WHEEL_UP: case MODULE_KEY_WHEEL_RIGHT:
                        mlpu_vol_set(mlv_play_volume + 1); break;
                    case MODULE_KEY_PRESS_DOWN: case MODULE_KEY_WHEEL_DOWN: case MODULE_KEY_WHEEL_LEFT:
                        mlpu_vol_set((int) mlv_play_volume - 1); break;
                    case MODULE_KEY_PRESS_SET: case MODULE_KEY_JOY_CENTER: case MODULE_KEY_Q: case MODULE_KEY_MENU:
                        mlpu_vol_close(); break;
                    default: handled = 0; mlpu_vol_close(); break;
                }
                if (handled) continue;
            }

            /* MLP9c: Up selects the timeline handle; Left/Right (or wheel) move it */
            if (mlpu_seek_mode && mlpu_bar_shown)
            {
                int handled = 1;
                switch (key)
                {
                    case MODULE_KEY_PRESS_LEFT:  mlpu_seek_step(-1, 0); break;
                    case MODULE_KEY_PRESS_RIGHT: mlpu_seek_step(1, 0); break;
                    case MODULE_KEY_WHEEL_UP: case MODULE_KEY_WHEEL_LEFT:   mlpu_seek_step(-1, 1); break;
                    case MODULE_KEY_WHEEL_DOWN: case MODULE_KEY_WHEEL_RIGHT: mlpu_seek_step(1, 1); break;
                    case MODULE_KEY_PRESS_UP: break;
                    case MODULE_KEY_PRESS_DOWN: case MODULE_KEY_PRESS_SET: case MODULE_KEY_JOY_CENTER:
                        mlpu_seek_mode = 0; mlpu_bar_draw(); break;
                    default: handled = 0; mlpu_seek_mode = 0; break;
                }
                if (handled) continue;
            }
            if (key == MODULE_KEY_PRESS_UP && !mlv_play_zoom && mlpu_total_frames)
            {
                mlpu_seek_mode = 1;
                if (!mlpu_bar_shown) mlpu_bar_show(); else mlpu_bar_draw();
                continue;
            }

            switch (key)
            {
                case MODULE_KEY_WHEEL_LEFT:  mlv_play_prev(); break;
                case MODULE_KEY_WHEEL_RIGHT: mlv_play_next(); break;
                case MODULE_KEY_TRASH:       mlv_play_delete_confirmed(); break;
                case MODULE_KEY_PRESS_SET:
                case MODULE_KEY_JOY_CENTER:
                    if (mlpu_bar_shown) { mlpu_bar_act(mlpu_bar_sel); if (!mlv_play_render_abort && !mlv_play_grid_req) mlpu_bar_draw(); }
                    else mlpu_bar_show();
                    break;
                case MODULE_KEY_Q:
                case MODULE_KEY_PICSTYLE:
                case MODULE_KEY_MENU:
                    if (mlpu_bar_shown) mlpu_bar_hide(); else mlpu_bar_show();
                    break;
                case MODULE_KEY_PRESS_LEFT:
                case MODULE_KEY_WHEEL_UP:
                    if (mlpu_bar_shown) { mlpu_btn_move(-1); mlpu_bar_draw(); }
                    else if (mlv_play_zoom) { mlv_play_zoom_x_pct = MAX(0, mlv_play_zoom_x_pct - 10); raw_twk_set_zoom(mlv_play_zoom, mlv_play_zoom_x_pct, mlv_play_zoom_y_pct); }
                    else mlpu_bar_show();
                    break;
                case MODULE_KEY_PRESS_RIGHT:
                case MODULE_KEY_WHEEL_DOWN:
                    if (mlpu_bar_shown) { mlpu_btn_move(1); mlpu_bar_draw(); }
                    else if (mlv_play_zoom) { mlv_play_zoom_x_pct = MIN(100, mlv_play_zoom_x_pct + 10); raw_twk_set_zoom(mlv_play_zoom, mlv_play_zoom_x_pct, mlv_play_zoom_y_pct); }
                    else mlpu_bar_show();
                    break;
                case MODULE_KEY_PRESS_UP:
                    mlv_play_zoom_y_pct = MAX(0, mlv_play_zoom_y_pct - 10);
                    raw_twk_set_zoom(mlv_play_zoom, mlv_play_zoom_x_pct, mlv_play_zoom_y_pct);
                    break;
                case MODULE_KEY_PRESS_DOWN:
                    mlv_play_zoom_y_pct = MIN(100, mlv_play_zoom_y_pct + 10);
                    raw_twk_set_zoom(mlv_play_zoom, mlv_play_zoom_x_pct, mlv_play_zoom_y_pct);
                    break;
                case MODULE_KEY_PRESS_ZOOMIN:
                    mlpu_bar_hide();
                    mlv_play_zoom = (mlv_play_zoom + 1) % 4;
                    raw_twk_set_zoom(mlv_play_zoom, mlv_play_zoom_x_pct, mlv_play_zoom_y_pct);
                    break;
                case MODULE_KEY_INFO:
                    mlv_play_info = mlv_play_info ? 0 : 2;
                    if (!mlv_play_info) { if (mlpu_info_shown) bmp_fill(COLOR_EMPTY, 0, 0, 720, mlpu_info_shown); mlpu_info_shown = 0; }
                    break;
            }
        }

        /* MLP10c: paused = the bar is always there, to browse clips */
        if (!mlpu_bar_shown && mlv_play_paused && !mlv_play_render_abort && !mlv_play_grid_req && !mlv_play_stopfile)
        {
            mlpu_bar_show();
            last_paused = mlv_play_paused;
        }
        if (!mlpu_bar_shown) { last_paused = -1; continue; }

        /* the labels changed (end of clip pauses, Color cycles...) */
        const char *mode = mlpu_image_mode();
        if (last_paused != (int) mlv_play_paused || last_exact != (int) mlv_play_exact_fps || !last_mode || strcmp(last_mode, mode))
        {
            last_paused = mlv_play_paused; last_exact = mlv_play_exact_fps; last_mode = mode;
            mlpu_bar_draw();
        }
        else if (get_ms_clock() - last_timeline > 500 && mlpu_cur_frame != mlpu_bar_drawn_frame)
        {
            last_timeline = get_ms_clock();
            mlpu_bar_draw_timeline();
        }

        /* MLP11b: the volume slider closes by itself */
        if (mlpu_vol_open && get_ms_clock() - mlpu_vol_t > 4000) mlpu_vol_close();

        /* hides itself while playing */
        if (!mlv_play_paused && get_ms_clock() - last_activity > 3000)
        {
            mlpu_bar_hide();
        }
    }
    mlpa_release();  /* OSD owns SoundDev, including when playback is aborted. */
    mlpu_bar_hide();
}

/* ---------------------------------------------------------------- grid view */

/* MLP9: thumbnails are made by a background task, on the CPU straight from the
 * raw frame (one 2x2 Bayer quad per thumbnail pixel; LJ92 clips through Canon's
 * decoder as in playback). No engine and no resizer: MLP8 hung in the grid. The
 * grid itself only draws and reads keys, so it never waits for a thumbnail.
 * Thumbnails are cached in ML/DATA/MLPTHUMB/<hash of the clip path>.THM. */

#define MLPU_TW     224     /* thumbnail size */
#define MLPU_TH     128
#define MLPU_HDR_H  40
#define MLPU_GX(c)  (12 + (c) * (MLPU_TW + 12))
#define MLPU_GY(r)  (MLPU_HDR_H + 14 + (r) * (MLPU_TH + 14))
#define MLPU_THM_MAGIC 0x324D4854   /* "THM2" */

struct mlpu_thumb
{
    char path[MAX_PATH];
    uint32_t file_size, timestamp;  /* from the playlist, to check the cache */
    volatile int info;              /* 0: not read, 1: length/size known */
    volatile int pic;               /* 0: not yet, 1: picture, -1: none possible */
    int drawn;                      /* what the grid shows: (info << 1) | (pic != 0) */
    uint32_t frames, fps1000;
    uint64_t bytes;
    uint8_t *img;                   /* MLPU_TW x MLPU_TH UYVY */
};

struct mlpu_thm_hdr
{
    uint32_t magic, file_size, timestamp, frames, fps1000, bytes_lo, bytes_hi, w, h;
};

static struct mlpu_thumb *mlpu_th = 0;      /* one per playlist entry while the grid is open */
static int mlpu_th_n = 0;
static volatile int mlpu_th_top = 0;        /* first visible entry (task works from here) */
static volatile int mlpu_th_quit = 0;
static volatile int mlpu_th_running = 0;
static volatile uint32_t mlpu_th_done = 0;  /* bumps when a thumbnail is ready */
static struct semaphore *mlpu_th_lock = 0;  /* held by the task while it uses an entry */

/* frame buffers of the task */
static void *mlpu_fbuf = 0, *mlpu_cbuf = 0;
static uint32_t mlpu_fbuf_size = 0, mlpu_cbuf_size = 0;
static struct memSuite *mlpu_csuite = 0;
static uint8_t mlpu_gamma[1024];

static void mlpu_log(const char *fmt, ...)
{
    char line[200];
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    FILE *f = FIO_CreateFileOrAppend("ML/LOGS/MLP.LOG");
    if (f) { FIO_WriteFile(f, line, MIN(len, (int) sizeof(line) - 1)); FIO_CloseFile(f); }
}

static void *mlpu_need(void **buf, uint32_t *have, uint32_t size)
{
    if (*buf && *have >= size) return *buf;
    if (*buf) fio_free(*buf);
    *buf = fio_malloc(size + 0x1000);
    *have = *buf ? size : 0;
    return *buf;
}

#define MLPU_ALIGN(p) ((void *)(((uintptr_t)(p) + 0xFFF) & ~0xFFF))

static void mlpu_task_free_buffers(void)
{
    if (mlpu_csuite) { DeleteMemorySuite(mlpu_csuite); mlpu_csuite = 0; }
    if (mlpu_cbuf) { fio_free(mlpu_cbuf); mlpu_cbuf = 0; mlpu_cbuf_size = 0; }
    if (mlpu_fbuf) { fio_free(mlpu_fbuf); mlpu_fbuf = 0; mlpu_fbuf_size = 0; }
}

/* chunk i of a clip: .MLV, .M00, .M01 ... */
static void mlpu_chunk_name(char *out, int len, const char *path, int i)
{
    snprintf(out, len, "%s", path);
    if (i == 0) return;
    int l = strlen(out);
    if (l < 3) return;
    snprintf(out + l - 2, 3, "%02d", i - 1);
}

static int mlpu_is_mlv(const char *path)
{
    int l = strlen(path);
    return l >= 4 && !strcmp(path + l - 3, "MLV");
}

/* length and size: MLVI header of every chunk (a few small reads) */
static void mlpu_read_info(struct mlpu_thumb *t)
{
    t->frames = 0; t->fps1000 = 0; t->bytes = 0;
    if (!mlpu_is_mlv(t->path)) { t->bytes = t->file_size; return; }
    char name[MAX_PATH];
    void *hb = fio_malloc(sizeof(mlv_file_hdr_t) + 64);
    if (!hb) return;
    for (int i = 0; i < 100 && !mlpu_th_quit; i++)
    {
        mlpu_chunk_name(name, sizeof(name), t->path, i);
        uint32_t size = 0;
        if (FIO_GetFileSize(name, &size)) break;
        t->bytes += size;
        FILE *f = FIO_OpenFile(name, O_RDONLY | O_SYNC);
        if (!f) break;
        mlv_file_hdr_t *h = UNCACHEABLE(hb);
        if (FIO_ReadFile(f, h, sizeof(*h)) == sizeof(*h) && !memcmp(h->fileMagic, "MLVI", 4))
        {
            t->frames += h->videoFrameCount;
            if (i == 0 && h->sourceFpsDenom) t->fps1000 = (uint32_t)((uint64_t) h->sourceFpsNom * 1000 / h->sourceFpsDenom);
        }
        FIO_CloseFile(f);
    }
    fio_free(hb);
}

/* pixel x of a row in ML's packed format (MSB first bit stream in 16-bit words) or 16-bit words */
static inline int mlpu_px(const uint16_t *row, int x, int bpp)
{
    if (bpp == 16) return row[x];
    uint32_t bit = (uint32_t) x * bpp;
    uint32_t k = bit >> 4;
    uint32_t v = ((uint32_t) row[k] << 16) | row[k + 1];
    return (v >> (32 - bpp - (bit & 15))) & ((1 << bpp) - 1);
}

static void mlpu_gamma_init(void)
{
    if (mlpu_gamma[1023]) return;
    /* roughly sRGB: square root with a little toe, 1024 linear steps -> 0..255 */
    for (int i = 0; i < 1024; i++)
    {
        int s = 0;
        while ((s + 1) * (s + 1) <= i * 1024) s++;          /* sqrt(i/1024) * 1024 */
        int v = s * 255 / 1024;
        mlpu_gamma[i] = MIN(v, 255);
    }
}

/* raw frame -> thumbnail picture, fitted and centred, aspect from RAWC */
static void mlpu_make_picture(uint8_t *img, const void *frame, int w, int h, int bpp, int black, int white, int ax, int ay)
{
    memset(img, 0, MLPU_TW * MLPU_TH * 2);
    for (int i = 0; i < MLPU_TW * MLPU_TH * 2; i += 2) img[i + 1] = 0x10;   /* Y black, chroma 0 */
    uint64_t pw = (uint64_t) w * ax, ph = (uint64_t) h * ay;
    int dw, dh;
    if (pw * MLPU_TH > ph * MLPU_TW) { dw = MLPU_TW; dh = (int)(ph * MLPU_TW / pw); }
    else { dh = MLPU_TH; dw = (int)(pw * MLPU_TH / ph); }
    dw &= ~1; dh = MAX(dh, 2); dw = MAX(dw, 2);
    int dx = ((MLPU_TW - dw) / 2) & ~1, dy = (MLPU_TH - dh) / 2;
    int range = MAX(white - black, 16);
    int pitch_words = (int)((uint32_t) w * bpp / 16);
    const uint16_t *base = frame;
    /* daylight white balance for Canon sensors, x256 */
    const int wr = 512, wb = 384;
    for (int y = 0; y < dh; y++)
    {
        int sy = ((y * h / dh) & ~1);
        sy = MIN(sy, h - 2);
        const uint16_t *r0 = base + sy * pitch_words;
        const uint16_t *r1 = r0 + pitch_words;
        uint8_t *o = img + ((dy + y) * MLPU_TW + dx) * 2;
        for (int x = 0; x < dw; x += 2)
        {
            int rgb[2][3];
            for (int k = 0; k < 2; k++)
            {
                int sx = (((x + k) * w / dw) & ~1);
                sx = MIN(sx, w - 2);
                int R = mlpu_px(r0, sx, bpp) - black;
                int G = ((mlpu_px(r0, sx + 1, bpp) + mlpu_px(r1, sx, bpp)) >> 1) - black;
                int B = mlpu_px(r1, sx + 1, bpp) - black;
                R = COERCE(R * wr / range * 4, 0, 1023);    /* (*1024 / range) with the gains */
                G = COERCE(G * 1024 / range, 0, 1023);
                B = COERCE(B * wb / range * 4, 0, 1023);
                rgb[k][0] = mlpu_gamma[R]; rgb[k][1] = mlpu_gamma[G]; rgb[k][2] = mlpu_gamma[B];
            }
            int Y0 = (66 * rgb[0][0] + 129 * rgb[0][1] + 25 * rgb[0][2] + 128) / 256 + 16;
            int Y1 = (66 * rgb[1][0] + 129 * rgb[1][1] + 25 * rgb[1][2] + 128) / 256 + 16;
            int r = (rgb[0][0] + rgb[1][0]) / 2, g = (rgb[0][1] + rgb[1][1]) / 2, b = (rgb[0][2] + rgb[1][2]) / 2;
            int U = (-38 * r - 74 * g + 112 * b) / 256;
            int V = (112 * r - 94 * g - 18 * b) / 256;
            o[0] = (uint8_t)(int8_t) COERCE(U, -127, 127);   /* the LCD buffer has signed chroma */
            o[1] = COERCE(Y0, 0, 255);
            o[2] = (uint8_t)(int8_t) COERCE(V, -127, 127);
            o[3] = COERCE(Y1, 0, 255);
            o += 4;
        }
    }
}

/* first video frame of the clip -> t->img; 1 if done */
static int mlpu_build_picture(struct mlpu_thumb *t, const char **why)
{
    *why = "not MLV";
    if (!mlpu_is_mlv(t->path)) return 0;
    int ok = 0;
    mlv_file_hdr_t fh;
    mlv_rawi_hdr_t rawi;
    memset(&rawi, 0, sizeof(rawi));
    int have_rawi = 0, ax = 1, ay = 1;
    uint32_t data_pos = 0, data_size = 0;
    void *hb = fio_malloc(sizeof(mlv_rawi_hdr_t) + sizeof(mlv_file_hdr_t) + 256);
    *why = "open";
    FILE *f = hb ? FIO_OpenFile(t->path, O_RDONLY | O_SYNC) : 0;
    if (!f) goto done;
    *why = "headers";
    if (FIO_ReadFile(f, hb, sizeof(fh)) != sizeof(fh)) goto done;
    memcpy(&fh, UNCACHEABLE(hb), sizeof(fh));
    if (memcmp(fh.fileMagic, "MLVI", 4)) goto done;
    uint32_t pos = fh.blockSize;
    for (int n = 0; n < 200 && !mlpu_th_quit; n++)
    {
        mlv_hdr_t h;
        FIO_SeekSkipFile(f, pos, SEEK_SET);
        if (FIO_ReadFile(f, hb, sizeof(mlv_rawi_hdr_t)) < (int) sizeof(h)) goto done;
        memcpy(&h, UNCACHEABLE(hb), sizeof(h));
        if (h.blockSize < sizeof(h)) goto done;
        if (!memcmp(h.blockType, "RAWI", 4))
        {
            memcpy(&rawi, UNCACHEABLE(hb), sizeof(rawi));
            have_rawi = 1;
        }
        else if (!memcmp(h.blockType, "RAWC", 4))
        {
            mlv_rawc_hdr_t c;
            memcpy(&c, UNCACHEABLE(hb), sizeof(c));
            int cx = c.binning_x + c.skipping_x, cy = c.binning_y + c.skipping_y;
            if (cx >= 1 && cy >= 1 && cx <= 8 && cy <= 8) { ax = cx; ay = cy; }
        }
        else if (!memcmp(h.blockType, "VIDF", 4))
        {
            mlv_vidf_hdr_t v;
            memcpy(&v, UNCACHEABLE(hb), sizeof(v));
            data_pos = pos + sizeof(v) + v.frameSpace;
            data_size = v.blockSize - sizeof(v) - v.frameSpace;
            break;
        }
        pos += h.blockSize;
    }
    *why = "no frame";
    if (!have_rawi || !data_pos || (fh.videoClass & 0x0F) != MLV_VIDEO_CLASS_RAW) goto done;

    int w = rawi.xRes, h = rawi.yRes, bpp = rawi.raw_info.bits_per_pixel;
    int black = rawi.raw_info.black_level, white = rawi.raw_info.white_level;
    *why = "size";
    if (w < 16 || h < 16 || w > 6000 || h > 4000 || (bpp != 10 && bpp != 12 && bpp != 14)) goto done;
    uint32_t frame_size = (uint32_t) w * h * bpp / 8;
    void *frame;
    *why = "memory";
    if (fh.videoClass & MLV_VIDEO_CLASS_FLAG_LJ92)
    {
        uint32_t csize = (frame_size + 0xFFF) & ~0xFFF;
        if (data_size > csize) { *why = "LJ92 size"; goto done; }
        if (mlpu_cbuf_size < csize && mlpu_csuite) { DeleteMemorySuite(mlpu_csuite); mlpu_csuite = 0; }
        if (!mlpu_need(&mlpu_cbuf, &mlpu_cbuf_size, csize)) goto done;
        if (!mlpu_csuite) mlpu_csuite = CreateMemorySuite(MLPU_ALIGN(mlpu_cbuf), mlpu_cbuf_size, 0);
        if (!mlpu_csuite) goto done;
        if (!mlpu_need(&mlpu_fbuf, &mlpu_fbuf_size, (uint32_t) w * h * 2)) goto done;
        *why = "read";
        FIO_SeekSkipFile(f, data_pos, SEEK_SET);
        if (FIO_ReadFile(f, MLPU_ALIGN(mlpu_cbuf), data_size) != (int) data_size) goto done;
        FIO_CloseFile(f); f = 0;
        *why = "decode";
        /* Canon's decoder shares registers with the engine: same lock as playback */
        int locked = mlp_hw_sem && take_semaphore(mlp_hw_sem, 2000) == 0;
        if (!locked) goto done;
        int r = lossless_decompress_raw(mlpu_csuite, MLPU_ALIGN(mlpu_fbuf), w, h, 16);
        give_semaphore(mlp_hw_sem);
        if (r < 0) goto done;
        black <<= (16 - bpp); white <<= (16 - bpp); bpp = 16;
        frame = UNCACHEABLE(MLPU_ALIGN(mlpu_fbuf));
    }
    else
    {
        if (data_size < frame_size) { *why = "short frame"; goto done; }
        if (!mlpu_need(&mlpu_fbuf, &mlpu_fbuf_size, frame_size + 0x100)) goto done;
        *why = "read";
        FIO_SeekSkipFile(f, data_pos, SEEK_SET);
        if (FIO_ReadFile(f, MLPU_ALIGN(mlpu_fbuf), frame_size) != (int) frame_size) goto done;
        frame = UNCACHEABLE(MLPU_ALIGN(mlpu_fbuf));
    }
    /* the card and the decoder wrote by DMA: the CPU reads the frame uncached */
    *why = "memory";
    if (!t->img) t->img = malloc(MLPU_TW * MLPU_TH * 2);
    if (!t->img) goto done;
    mlpu_make_picture(t->img, frame, w, h, bpp, black, white, ax, ay);
    ok = 1;
    *why = "made";

done:
    if (f) FIO_CloseFile(f);
    if (hb) fio_free(hb);
    return ok;
}

static int mlpu_cache_load(struct mlpu_thumb *t)
{
    char name[64];
    mlp_meta_path(name, sizeof(name), t->path, "MLPTHUMB", "THM");
    uint32_t size = 0;
    if (FIO_GetFileSize(name, &size) || size != sizeof(struct mlpu_thm_hdr) + MLPU_TW * MLPU_TH * 2) return 0;
    void *buf = fio_malloc(size + 64);
    if (!buf) return 0;
    int ok = 0;
    FILE *f = FIO_OpenFile(name, O_RDONLY | O_SYNC);
    if (f)
    {
        if (FIO_ReadFile(f, buf, size) == (int) size)
        {
            struct mlpu_thm_hdr hd;
            memcpy(&hd, UNCACHEABLE(buf), sizeof(hd));
            if (hd.magic == MLPU_THM_MAGIC && hd.file_size == t->file_size && hd.timestamp == t->timestamp && hd.w == MLPU_TW && hd.h == MLPU_TH)
            {
                if (!t->img) t->img = malloc(MLPU_TW * MLPU_TH * 2);
                if (t->img)
                {
                    memcpy(t->img, (uint8_t *) UNCACHEABLE(buf) + sizeof(hd), MLPU_TW * MLPU_TH * 2);
                    t->frames = hd.frames; t->fps1000 = hd.fps1000;
                    t->bytes = ((uint64_t) hd.bytes_hi << 32) | hd.bytes_lo;
                    ok = 1;
                }
            }
        }
        FIO_CloseFile(f);
    }
    fio_free(buf);
    return ok;
}

static void mlpu_cache_save(struct mlpu_thumb *t)
{
    char name[64];
    mlp_meta_path(name, sizeof(name), t->path, "MLPTHUMB", "THM");
    uint32_t size = sizeof(struct mlpu_thm_hdr) + MLPU_TW * MLPU_TH * 2;
    uint8_t *buf = fio_malloc(size + 64);
    if (!buf) return;
    struct mlpu_thm_hdr hd = { MLPU_THM_MAGIC, t->file_size, t->timestamp, t->frames, t->fps1000,
                               (uint32_t) t->bytes, (uint32_t)(t->bytes >> 32), MLPU_TW, MLPU_TH };
    memcpy(CACHEABLE(buf), &hd, sizeof(hd));
    memcpy((uint8_t *) CACHEABLE(buf) + sizeof(hd), t->img, MLPU_TW * MLPU_TH * 2);
    sync_caches();
    FILE *f = FIO_CreateFile(name);
    if (f)
    {
        FIO_WriteFile(f, buf, size);
        FIO_CloseFile(f);
    }
    fio_free(buf);
}

/* the next entry to work on: the visible page first, then the pages around it */
static int mlpu_th_next(void)
{
    int top = mlpu_th_top;
    /* MLP9b: the visible page completely first (info, then picture), then the pages around it */
    for (int pass = 0; pass < 2; pass++)
    {
        for (int d = 0; d < mlpu_th_n * 2 + 18; d++)
        {
            /* 0..8 visible, then alternately below and above */
            int k = d < 9 ? top + d : (((d - 9) & 1) ? top - 1 - (d - 9) / 2 : top + 9 + (d - 9) / 2);
            if (k < 0 || k >= mlpu_th_n) continue;
            struct mlpu_thumb *t = &mlpu_th[k];
            if (pass == 0 && d < 9 && (!t->info || !t->pic)) return k;
            if (pass == 1 && (!t->info || (!t->pic && d < 36))) return k;
        }
    }
    return -1;
}

/* MLP9d: one piece of thumbnail work (cache, clip info or picture), run by the grid between key polls.
 * 0: nothing left. (MLP9c ran this in its own task, which never started on the camera.) */
static int mlpu_th_step(void)
{
    int k = mlpu_th_next();
    if (k < 0) return 0;
    struct mlpu_thumb *t = &mlpu_th[k];
    if (!t->info)
    {
        if (mlpu_cache_load(t)) { t->info = 1; t->pic = 1; }
        else { mlpu_read_info(t); t->info = 1; }
    }
    else if (!t->pic)
    {
        const char *why = "";
        uint64_t t0 = get_us_clock();
        int ok = mlpu_build_picture(t, &why);
        t->pic = ok ? 1 : -1;
        if (ok) mlpu_cache_save(t);
        mlpu_log("  MLP9 thumb %s: %s in %d ms\n", mlpu_basename(t->path), why, (int)((get_us_clock() - t0) / 1000));
    }
    mlpu_th_done++;
    return 1;
}

static uint8_t *mlpu_vram(void)
{
    struct vram_info *v = get_yuv422_vram();
    if (!v || !v->vram || v->width != 720 || v->pitch != 1440 || v->height < 480) return 0;
    return v->vram;
}

static void mlpu_fmt_name(char *out, int len, const char *path)
{
    snprintf(out, len, "%s", mlpu_basename(path));
    char *dot = strrchr(out, '.');
    if (dot) *dot = 0;
}

static void mlpu_tile_draw(int col, int row, struct mlpu_thumb *t)
{
    int x = MLPU_GX(col), y = MLPU_GY(row);
    uint8_t *vr = mlpu_vram();
    if (vr)
    {
        for (int r = 0; r < MLPU_TH; r++)
        {
            uint8_t *dst = vr + (y + r) * 1440 + x * 2;
            if (t && t->pic == 1 && t->img)
                memcpy(dst, t->img + r * MLPU_TW * 2, MLPU_TW * 2);
            else
            {
                uint32_t *p = (uint32_t *) dst;
                for (int k = 0; k < MLPU_TW / 2; k++) p[k] = 0x30003000;   /* dark grey */
            }
        }
        sync_caches();
    }
    /* Only these rounded windows expose the real video plane. */
    bmp_fill(COLOR_BLACK, x, y, MLPU_TW, MLPU_TH);
    mlpu_card(COLOR_EMPTY, x, y, MLPU_TW, MLPU_TH);
    if (!t) return;
    char a[16] = "", b[16] = "";
    if (t->info && t->frames && t->fps1000) mlpu_fmt_time(a, sizeof(a), t->frames, t->fps1000);
    if (t->info && t->bytes) mlpu_fmt_size(b, sizeof(b), t->bytes);
    if (a[0])
    {
        mlpu_card(MLPU_SURFACE, x + 7, y + MLPU_TH - 22, 58, 17);
        bmp_printf(FONT(FONT_SMALL, COLOR_WHITE, MLPU_SURFACE) | FONT_ALIGN_CENTER,
                   x + 36, y + MLPU_TH - 19, "%s", a);
    }
    if (b[0])
    {
        mlpu_card(MLPU_SURFACE, x + MLPU_TW - 72, y + MLPU_TH - 22, 65, 17);
        bmp_printf(FONT(FONT_SMALL, COLOR_WHITE, MLPU_SURFACE) | FONT_ALIGN_CENTER,
                   x + MLPU_TW - 40, y + MLPU_TH - 19, "%s", b);
    }
    if (t->pic != 1)
    {
        char name[32];
        mlpu_fmt_name(name, sizeof(name), t->path);
        bmp_printf(FONT(FONT_MED, COLOR_GRAY(70), COLOR_BG) | FONT_ALIGN_CENTER, x + MLPU_TW / 2, y + 30, "%s", name);
        if (t->pic < 0) bmp_printf(FONT(FONT_SMALL, COLOR_GRAY(60), COLOR_BG) | FONT_ALIGN_CENTER, x + MLPU_TW / 2, y + 60, "no preview");
    }
    t->drawn = (t->info << 1) | (t->pic != 0);
}

static void mlpu_tile_frame(int col, int row, int color)
{
    int x = MLPU_GX(col), y = MLPU_GY(row);
    /* Draw the outline outside the thumbnail so badge repainting cannot cover it. */
    static const uint8_t inset[] = { 5, 3, 2, 1, 1 };
    for (int i = 0; i < 3; i++)
    {
        int pad = inset[i];
        bmp_fill(color, x - 3 + pad, y - 3 + i, MLPU_TW + 6 - 2 * pad, 1);
        bmp_fill(color, x - 3 + pad, y + MLPU_TH + 2 - i, MLPU_TW + 6 - 2 * pad, 1);
    }
    for (int i = 0; i < 2; i++)
    {
        int pad = inset[i + 3];
        bmp_fill(color, x - 3 + pad, y + i, 3 - pad, 1);
        bmp_fill(color, x + MLPU_TW, y + i, 3 - pad, 1);
        bmp_fill(color, x - 3 + pad, y + MLPU_TH - 1 - i, 3 - pad, 1);
        bmp_fill(color, x + MLPU_TW, y + MLPU_TH - 1 - i, 3 - pad, 1);
    }
    bmp_fill(color, x - 3, y + 2, 3, MLPU_TH - 4);
    bmp_fill(color, x + MLPU_TW, y + 2, 3, MLPU_TH - 4);
}

static void mlpu_grid_header(int sel, int n)
{
    mlpu_card(MLPU_SURFACE, 12, 2, 696, MLPU_HDR_H - 5);
    bmp_printf(FONT(FONT_MED, COLOR_WHITE, MLPU_SURFACE), 26, 7, "Clip library");
    if (n)
    {
        char name[64];
        mlpu_fmt_name(name, sizeof(name), mlpu_th[sel].path);
        mlpu_print_clipped(FONT(FONT_MED, COLOR_WHITE, MLPU_SURFACE) | FONT_ALIGN_CENTER, 386, 7, 330, name);
        bmp_printf(FONT(FONT_MONO_20, MLPU_MUTED, MLPU_SURFACE) | FONT_ALIGN_RIGHT, 694, 9, "%d / %d", sel + 1, n);
    }
}

static void mlpu_th_stop(void)
{
    mlpu_th_quit = 1;
    for (int i = 0; i < 300 && mlpu_th_running; i++) msleep(10);
}

/* 1: play *out; 0: leave the player */
static int mlpu_grid_run(char *out, int out_len)
{
    if (!mlpu_grid_queue) mlpu_grid_queue = (struct msg_queue *) msg_queue_create("mlp_grid_queue", 20);
    if (!mlpu_th_lock) mlpu_th_lock = create_named_semaphore("mlp_thumbs", SEM_CREATE_UNLOCKED);
    mlpu_log("MLP9 grid: queue %x lock %x task running %d, %d clips\n", mlpu_grid_queue, mlpu_th_lock, mlpu_th_running, mlv_playlist_entries);
    if (!mlpu_grid_queue || !mlpu_th_lock || mlpu_th_running) return 0;
    mlv_play_flush_queue(mlpu_grid_queue);   /* DryOS: a 0 timeout waits forever */

    int n = mlv_playlist_entries;
    if (n <= 0) return 0;
    mlpu_th = malloc(n * sizeof(struct mlpu_thumb));
    if (!mlpu_th) return 0;
    memset(mlpu_th, 0, n * sizeof(struct mlpu_thumb));
    for (int i = 0; i < n; i++)
    {
        snprintf(mlpu_th[i].path, sizeof(mlpu_th[i].path), "%s", mlv_playlist[i].fullPath);
        mlpu_th[i].file_size = mlv_playlist[i].fileSize;
        mlpu_th[i].timestamp = mlv_playlist[i].timestamp;
        mlpu_th[i].drawn = -1;
    }
    mlpu_th_n = n;

    /* take the screen from the render task */
    mlpu_grid_active = 1;
    for (int i = 0; i < 100 && !mlpu_render_parked && mlv_play_rendering; i++) msleep(20);
    mlpu_log("  MLP9 grid: render parked %d, rendering %d, gui_state %d, vram %x\n", mlpu_render_parked, mlv_play_rendering, gui_state, mlpu_vram());

    int sel = 0, top = 0, result = 0;
    for (int i = 0; i < n; i++)
    {
        if (!strcmp(mlpu_th[i].path, mlv_play_current_filename)) sel = i;
    }
    top = MAX(sel / 3 - 1, 0) * 3;
    mlpu_th_top = top;
    mlpu_th_quit = 0;
    mlpu_gamma_init();
    int work = 1;

    int full = 1, old_sel = sel;
    uint32_t seen_done = ~0;

    while (1)
    {
        if (gui_state != GUISTATE_PLAYMENU || ml_shutdown_requested || mlv_play_render_abort || !mlv_play_rendering)
        {
            mlpu_log("  MLP9 grid: left (gui_state %d, shutdown %d, abort %d, rendering %d)\n", gui_state, ml_shutdown_requested, mlv_play_render_abort, mlv_play_rendering);
            result = 0;
            break;
        }
        if (n <= 0) { result = 0; break; }
        sel = COERCE(sel, 0, n - 1);
        int rows = (n + 2) / 3;
        int srow = sel / 3;
        if (srow < top / 3) { top = srow * 3; full = 1; }
        if (srow > top / 3 + 2) { top = (srow - 2) * 3; full = 1; }
        top = COERCE(top, 0, MAX(rows - 3, 0) * 3);
        mlpu_th_top = top;

        if (full)
        {
            bmp_fill(COLOR_BLACK, 0, 0, 720, 480);
            bmp_printf(FONT(FONT_SMALL, MLPU_MUTED, COLOR_BLACK) | FONT_ALIGN_CENTER,
                       360, 463, "Tap or SET to open  /  Q to go back");
            uint8_t *vr = mlpu_vram();
            if (vr) { memset(vr, 0, 1440 * 480); sync_caches(); }
            for (int i = 0; i < n; i++) mlpu_th[i].drawn = -1;
            old_sel = -1;
            full = 0;
            seen_done = ~0;
        }
        /* tiles whose thumbnail arrived (or not drawn yet) */
        if (seen_done != mlpu_th_done)
        {
            seen_done = mlpu_th_done;
            for (int k = 0; k < 9 && top + k < n; k++)
            {
                struct mlpu_thumb *t = &mlpu_th[top + k];
                int now = (t->info << 1) | (t->pic != 0);
                if (t->drawn != now)
                {
                    mlpu_tile_draw(k % 3, k / 3, t);
                    if (top + k == sel) old_sel = -1;
                }
            }
        }
        if (old_sel != sel)
        {
            if (old_sel >= top && old_sel < top + 9) mlpu_tile_frame((old_sel - top) % 3, (old_sel - top) / 3, COLOR_BLACK);
            mlpu_tile_frame((sel - top) % 3, (sel - top) / 3, COLOR_ORANGE);
            mlpu_grid_header(sel, n);
            old_sel = sel;
        }

        uint32_t key;
        if (msg_queue_receive(mlpu_grid_queue, &key, work ? 10 : 100))
        {
            /* no key: make the next thumbnail (each step is short, keys stay responsive) */
            if (work) work = mlpu_th_step();
            continue;
        }

        int x, y, dy;
        if (key == MODULE_KEY_TOUCH_1_FINGER || key == MODULE_KEY_UNTOUCH_1_FINGER)
        {
            if (!mlpu_touch_key(key, &x, &y, &dy) || x < 0) continue;
            if (dy > 60 || dy < -60)
            {
                top = COERCE(top + (dy < 0 ? 9 : -9), 0, MAX(rows - 3, 0) * 3);
                sel = COERCE(top + (sel % 3), 0, n - 1);
                full = 1;
                continue;
            }
            for (int k = 0; k < 9; k++)
            {
                int c = k % 3, r = k / 3;
                if (x >= MLPU_GX(c) && x < MLPU_GX(c) + MLPU_TW && y >= MLPU_GY(r) && y < MLPU_GY(r) + MLPU_TH && top + k < n)
                {
                    snprintf(out, out_len, "%s", mlpu_th[top + k].path);
                    result = 1;
                }
            }
            if (result) break;
            continue;
        }

        switch (key)
        {
            case MODULE_KEY_PRESS_LEFT:  case MODULE_KEY_WHEEL_LEFT:  if (sel > 0) sel--; break;
            case MODULE_KEY_PRESS_RIGHT: case MODULE_KEY_WHEEL_RIGHT: if (sel < n - 1) sel++; break;
            case MODULE_KEY_PRESS_UP:    case MODULE_KEY_WHEEL_UP:    if (sel >= 3) sel -= 3; break;
            case MODULE_KEY_PRESS_DOWN:  case MODULE_KEY_WHEEL_DOWN:  if (sel + 3 < n) sel += 3; else if (sel / 3 < rows - 1) sel = n - 1; break;
            case MODULE_KEY_PRESS_SET:
            case MODULE_KEY_JOY_CENTER:
                snprintf(out, out_len, "%s", mlpu_th[sel].path);
                result = 1;
                break;
            case MODULE_KEY_Q:
            case MODULE_KEY_MENU:
            case MODULE_KEY_PICSTYLE:
                /* back to the clip that was playing */
                snprintf(out, out_len, "%s", mlv_play_current_filename);
                result = 1;
                break;
            case MODULE_KEY_TRASH:
            {
                char line[96], size[16];
                struct mlpu_thumb *t = &mlpu_th[sel];
                mlpu_fmt_size(size, sizeof(size), t->info ? t->bytes : t->file_size);
                snprintf(line, sizeof(line), "%s - %s", mlpu_basename(t->path), size);
                if (mlpu_confirm(mlpu_grid_queue, "Delete this clip?", line))
                {
                    /* the task must not use the entries while they move */
                    if (take_semaphore(mlpu_th_lock, 3000) == 0)
                    {
                        char path[MAX_PATH];
                        snprintf(path, sizeof(path), "%s", t->path);
                        mlv_play_show_dlg(0, "Deleting...");
                        int ok = mlv_play_delete_work(path);
                        mlv_play_show_dlg(ok ? 0 : 2000, ok ? 0 : "Delete failed.");
                        if (ok)
                        {
                            playlist_entry_t e;
                            snprintf(e.fullPath, sizeof(e.fullPath), "%s", path);
                            mlv_playlist_delete(e);
                            if (t->img) free(t->img);
                            memmove(&mlpu_th[sel], &mlpu_th[sel + 1], (n - sel - 1) * sizeof(struct mlpu_thumb));
                            n--;
                            mlpu_th_n = n;
                            if (!strcmp(path, mlv_play_current_filename)) strcpy(mlv_play_current_filename, "");
                        }
                        give_semaphore(mlpu_th_lock);
                    }
                }
                full = 1;
                break;
            }
        }
        if (result) break;
    }

    mlpu_task_free_buffers();
    mlpu_log("  MLP9 grid: closed, result %d, task still running %d, '%s'\n", result, mlpu_th_running, out);
    if (result && !strlen(out) && n > 0) snprintf(out, out_len, "%s", mlpu_th[COERCE(sel, 0, n - 1)].path);
    if (result && !strlen(out)) result = 0;
    if (!mlpu_th_running)
    {
        /* the task is gone: free its pictures */
        for (int i = 0; i < mlpu_th_n; i++) if (mlpu_th[i].img) free(mlpu_th[i].img);
        free(mlpu_th);
        mlpu_th = 0;
        mlpu_th_n = 0;
    }
    clrscr();
    uint8_t *vr = mlpu_vram();
    if (vr) { memset(vr, 0, 1440 * 480); sync_caches(); }
    mlpu_grid_active = 0;
    return result;
}

static void mlpu_thumbs_free(void)
{
    mlpu_th_stop();
}

#endif
