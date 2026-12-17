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

/* what is on screen (set by the render task) */
static volatile uint32_t mlpu_cur_frame = 0, mlpu_total_frames = 0, mlpu_fps1000 = 0;
static volatile uint32_t mlv_play_seek_req = 0;     /* 1 + position in 1/1000 of the clip */
static volatile uint32_t mlv_play_seek_gen = 0;
static volatile int mlpu_grid_active = 0;           /* grid view owns the screen and the engine */
static volatile int mlpu_render_parked = 0;
static volatile int mlv_play_grid_req = 0;
static int mlpu_info_shown = 0;                     /* info text is on screen (render task) */
static struct msg_queue *mlpu_grid_queue = 0;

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

/* ---------------------------------------------------------------- confirmation dialog */

#define MLPU_DLG_W 460
#define MLPU_DLG_H 170
#define MLPU_DLG_X ((720 - MLPU_DLG_W) / 2)
#define MLPU_DLG_Y ((480 - MLPU_DLG_H) / 2)

static void mlpu_dialog_draw(const char *title, const char *line, int choice)
{
    int x = MLPU_DLG_X, y = MLPU_DLG_Y;
    bmp_fill(COLOR_BLACK, x, y, MLPU_DLG_W, MLPU_DLG_H);
    bmp_draw_rect(COLOR_ORANGE, x, y, MLPU_DLG_W, MLPU_DLG_H);
    bmp_draw_rect(COLOR_ORANGE, x + 1, y + 1, MLPU_DLG_W - 2, MLPU_DLG_H - 2);
    bmp_printf(FONT(FONT_LARGE, COLOR_WHITE, COLOR_BLACK) | FONT_ALIGN_CENTER, 360, y + 14, "%s", title);
    bmp_printf(FONT(FONT_MED, COLOR_WHITE, COLOR_BLACK) | FONT_ALIGN_CENTER, 360, y + 60, "%s", line);
    int bw = 160, bh = 44, by = y + MLPU_DLG_H - bh - 14;
    int bx0 = 360 - bw - 20, bx1 = 360 + 20;
    bmp_fill(choice == 0 ? COLOR_WHITE : COLOR_GRAY(30), bx0, by, bw, bh);
    bmp_printf(FONT(FONT_MED, choice == 0 ? COLOR_BLACK : COLOR_WHITE, choice == 0 ? COLOR_WHITE : COLOR_GRAY(30)) | FONT_ALIGN_CENTER, bx0 + bw / 2, by + 10, "Cancel");
    bmp_fill(choice == 1 ? COLOR_RED : COLOR_GRAY(30), bx1, by, bw, bh);
    bmp_printf(FONT(FONT_MED, COLOR_WHITE, choice == 1 ? COLOR_RED : COLOR_GRAY(30)) | FONT_ALIGN_CENTER, bx1 + bw / 2, by + 10, "Delete");
}

/* blocks on the given key queue; 1 = confirmed */
static int mlpu_confirm(struct msg_queue *queue, const char *title, const char *line)
{
    int choice = 0;
    int result = -1;
    mlpu_dialog_draw(title, line, choice);
    for (int t = 0; t < 600 && result < 0; t++)    /* 60 s, then cancel */
    {
        uint32_t key;
        if (msg_queue_receive(queue, &key, 100)) { if (mlv_play_render_abort) break; continue; }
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
            case MODULE_KEY_Q: case MODULE_KEY_MENU: case MODULE_KEY_PICSTYLE: case MODULE_KEY_PLAY:
                result = 0; break;
        }
    }
    bmp_fill(COLOR_EMPTY, MLPU_DLG_X, MLPU_DLG_Y, MLPU_DLG_W, MLPU_DLG_H);
    return result == 1;
}

/* ---------------------------------------------------------------- control bar */

#define MLPU_BAR_H    84
#define MLPU_BAR_Y    (480 - MLPU_BAR_H)
#define MLPU_TL_Y     (MLPU_BAR_Y + 4)       /* timeline row: times and track */
#define MLPU_TL_X0    96
#define MLPU_TL_X1    624
#define MLPU_BTN_Y    (MLPU_BAR_Y + 36)
#define MLPU_BTN_H    (MLPU_BAR_H - 38)
#define MLPU_BTN_N    7     /* MLP8c: Grid hidden until it works (MLP8b hung in the grid) */
#define MLPU_BTN_W    (720 / MLPU_BTN_N)

enum { MLPU_B_PREV, MLPU_B_PAUSE, MLPU_B_NEXT, MLPU_B_COLOR, MLPU_B_ALL, MLPU_B_DEL, MLPU_B_EXIT, MLPU_B_GRID };

static int mlpu_bar_shown = 0;
static int mlpu_bar_sel = MLPU_B_PAUSE;
static uint32_t mlpu_bar_drawn_frame = 0xFFFFFFFF;

static void mlpu_btn_label(int b, const char **name, char *sub, int sub_len)
{
    sub[0] = 0;
    switch (b)
    {
        case MLPU_B_PREV:  *name = "Prev"; break;
        case MLPU_B_PAUSE: *name = mlv_play_paused ? "Play" : "Pause"; break;
        case MLPU_B_NEXT:  *name = "Next"; break;
        case MLPU_B_COLOR: *name = "Color"; mlv_play_osd_quality(sub, sub_len, 0); break;
        case MLPU_B_ALL:   *name = mlv_play_exact_fps ? "Exact" : "All"; snprintf(sub, sub_len, "%s", mlv_play_exact_fps ? "real time" : "every frame"); break;
        case MLPU_B_DEL:   *name = "Del"; break;
        case MLPU_B_GRID:  *name = "Grid"; break;
        default:           *name = "Exit"; break;
    }
}

static void mlpu_bar_draw_timeline(void)
{
    char t0[16], t1[16];
    uint32_t total = mlpu_total_frames, cur = MIN(mlpu_cur_frame, total);
    mlpu_fmt_time(t0, sizeof(t0), cur, mlpu_fps1000);
    mlpu_fmt_time(t1, sizeof(t1), total, mlpu_fps1000);
    bmp_fill(COLOR_BG, 0, MLPU_BAR_Y, 720, 34);
    bmp_printf(FONT(FONT_MED, COLOR_WHITE, COLOR_BG), 10, MLPU_TL_Y, "%s", t0);
    bmp_printf(FONT(FONT_MED, COLOR_WHITE, COLOR_BG) | FONT_ALIGN_RIGHT, 710, MLPU_TL_Y, "%s", t1);
    int ty = MLPU_TL_Y + 11, tw = MLPU_TL_X1 - MLPU_TL_X0;
    bmp_fill(COLOR_GRAY(40), MLPU_TL_X0, ty, tw, 6);
    int px = total ? (int)((uint64_t) tw * cur / total) : 0;
    if (px > 0) bmp_fill(COLOR_WHITE, MLPU_TL_X0, ty, px, 6);
    bmp_fill(COLOR_ORANGE, MLPU_TL_X0 + px - 4, ty - 5, 8, 16);
    mlpu_bar_drawn_frame = cur;
}

static void mlpu_bar_draw(void)
{
    mlpu_bar_draw_timeline();
    bmp_fill(COLOR_BG, 0, MLPU_BTN_Y - 2, 720, 480 - MLPU_BTN_Y + 2);
    for (int b = 0; b < MLPU_BTN_N; b++)
    {
        const char *name; char sub[32];
        mlpu_btn_label(b, &name, sub, sizeof(sub));
        int x = b * MLPU_BTN_W;
        int bg = (b == mlpu_bar_sel) ? COLOR_BLUE : COLOR_BG;
        int fg = (b == MLPU_B_DEL) ? COLOR_RED : COLOR_WHITE;
        if (b == mlpu_bar_sel) bmp_fill(COLOR_BLUE, x + 2, MLPU_BTN_Y, MLPU_BTN_W - 4, MLPU_BTN_H);
        bmp_printf(FONT(FONT_MED, fg, bg) | FONT_ALIGN_CENTER, x + MLPU_BTN_W / 2, MLPU_BTN_Y + (sub[0] ? 2 : 10), "%s", name);
        if (sub[0])
        {
            bmp_printf(FONT(FONT_SMALL, COLOR_WHITE, bg) | FONT_ALIGN_CENTER, x + MLPU_BTN_W / 2, MLPU_BTN_Y + 28, "%s", sub);
        }
    }
}

static void mlpu_bar_hide(void)
{
    if (!mlpu_bar_shown) return;
    mlpu_bar_shown = 0;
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
    switch (b)
    {
        case MLPU_B_PREV:  mlv_play_prev(); break;
        case MLPU_B_PAUSE: mlv_play_paused = !mlv_play_paused; break;
        case MLPU_B_NEXT:  mlv_play_next(); break;
        case MLPU_B_COLOR: mlv_play_osd_quality(NULL, 0, 1); break;
        case MLPU_B_ALL:   mlv_play_exact_fps = !mlv_play_exact_fps; break;
        case MLPU_B_DEL:   mlv_play_delete_confirmed(); break;
        case MLPU_B_GRID:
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
    if (y < MLPU_BAR_Y) return 0;
    if (y < MLPU_BTN_Y - 2)
    {
        if (x >= MLPU_TL_X0 - 16 && x < MLPU_TL_X1 + 16 && mlpu_total_frames)
        {
            int pm = COERCE((x - MLPU_TL_X0) * 1000 / (MLPU_TL_X1 - MLPU_TL_X0), 0, 999);
            mlv_play_seek_req = 1 + pm;
            mlpu_cur_frame = (uint64_t) mlpu_total_frames * pm / 1000;
        }
        return 1;
    }
    int b = COERCE(x / MLPU_BTN_W, 0, MLPU_BTN_N - 1);
    mlpu_bar_sel = b;
    mlpu_bar_act(b);
    return 1;
}

/* the OSD task: keys and touch while a clip plays */
static void mlpu_osd_task(void *priv)
{
    mlpu_bar_shown = 0;
    mlpu_bar_sel = MLPU_B_PAUSE;
    mlv_play_paused = 0;
    uint32_t last_activity = get_ms_clock();
    uint32_t last_timeline = 0;
    int last_paused = -1, last_exact = -1, last_engine = -1;

    TASK_LOOP
    {
        uint32_t key;
        int got = !msg_queue_receive(mlv_play_queue_osd, &key, 100);
        if (mlv_play_render_abort) break;

        if (mlpu_grid_active)
        {
            /* the grid view reads the keys itself */
            if (got && mlpu_grid_queue) msg_queue_post(mlpu_grid_queue, key);
            mlpu_bar_shown = 0;
            continue;
        }

        if (got && key)
        {
            last_activity = get_ms_clock();
            int x, y, dy;
            if (key == MODULE_KEY_TOUCH_1_FINGER || key == MODULE_KEY_UNTOUCH_1_FINGER)
            {
                if (mlpu_touch_key(key, &x, &y, &dy))
                {
                    if (mlpu_bar_shown && x >= 0 && mlpu_bar_tap(x, y))
                    {
                        if (!mlv_play_render_abort && !mlv_play_grid_req) mlpu_bar_draw();
                    }
                    else if (mlpu_bar_shown && x < 0)
                    {
                        /* no coordinates: a tap only toggles the bar */
                        mlpu_bar_hide();
                    }
                    else if (mlpu_bar_shown)
                    {
                        mlpu_bar_hide();
                    }
                    else
                    {
                        mlpu_bar_show();
                    }
                }
                continue;
            }

            switch (key)
            {
                case MODULE_KEY_WHEEL_LEFT:  mlv_play_prev(); break;
                case MODULE_KEY_WHEEL_RIGHT: mlv_play_next(); break;
                case MODULE_KEY_TRASH:       mlv_play_delete_confirmed(); break;
                case MODULE_KEY_PLAY:
                    mlv_play_paused = !mlv_play_paused;
                    if (!mlpu_bar_shown) mlpu_bar_show();
                    break;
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
                    if (mlpu_bar_shown) { mlpu_bar_sel = MAX(mlpu_bar_sel - 1, 0); mlpu_bar_draw(); }
                    else if (mlv_play_zoom) { mlv_play_zoom_x_pct = MAX(0, mlv_play_zoom_x_pct - 10); raw_twk_set_zoom(mlv_play_zoom, mlv_play_zoom_x_pct, mlv_play_zoom_y_pct); }
                    else mlpu_bar_show();
                    break;
                case MODULE_KEY_PRESS_RIGHT:
                case MODULE_KEY_WHEEL_DOWN:
                    if (mlpu_bar_shown) { mlpu_bar_sel = MIN(mlpu_bar_sel + 1, MLPU_BTN_N - 1); mlpu_bar_draw(); }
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
                    if (!mlv_play_info) { bmp_fill(COLOR_EMPTY, 0, 0, 720, 3 * font_med.height); mlpu_info_shown = 0; }
                    break;
            }
        }

        if (!mlpu_bar_shown) { last_paused = -1; continue; }

        /* the labels changed (end of clip pauses, Color cycles...) */
        if (last_paused != (int) mlv_play_paused || last_exact != (int) mlv_play_exact_fps || last_engine != (int)(mlv_play_engine * 2 + mlv_play_hw_resize))
        {
            last_paused = mlv_play_paused; last_exact = mlv_play_exact_fps; last_engine = mlv_play_engine * 2 + mlv_play_hw_resize;
            mlpu_bar_draw();
        }
        else if (get_ms_clock() - last_timeline > 500 && mlpu_cur_frame != mlpu_bar_drawn_frame)
        {
            last_timeline = get_ms_clock();
            mlpu_bar_draw_timeline();
        }

        /* hides itself while playing */
        if (!mlv_play_paused && get_ms_clock() - last_activity > 3000)
        {
            mlpu_bar_hide();
        }
    }
    mlpu_bar_hide();
}

/* ---------------------------------------------------------------- grid view */

#define MLPU_TW     224     /* thumbnail size (multiple of 16 for the resizer) */
#define MLPU_TH     128
#define MLPU_HDR_H  40
#define MLPU_GX(c)  (12 + (c) * (MLPU_TW + 12))
#define MLPU_GY(r)  (MLPU_HDR_H + 14 + (r) * (MLPU_TH + 14))

struct mlpu_thumb
{
    char path[MAX_PATH];
    int state;              /* 0: nothing yet, 1: info, 2: picture, -1: no picture */
    uint32_t frames, fps1000;
    uint64_t bytes;
    void *raw;
    uint8_t *img;           /* MLPU_TW x MLPU_TH UYVY, uncached */
};

static struct mlpu_thumb *mlpu_thumbs = 0;
static int mlpu_thumbs_n = 0, mlpu_thumbs_alloc = 0;

/* working buffers for one frame */
static void *mlpu_fbuf = 0, *mlpu_cbuf = 0;
static uint32_t mlpu_fbuf_size = 0, mlpu_cbuf_size = 0;
static struct memSuite *mlpu_csuite = 0;

static void mlpu_grid_free_work(void)
{
    if (mlpu_csuite) { DeleteMemorySuite(mlpu_csuite); mlpu_csuite = 0; }
    if (mlpu_cbuf) { fio_free(mlpu_cbuf); mlpu_cbuf = 0; mlpu_cbuf_size = 0; }
    if (mlpu_fbuf) { fio_free(mlpu_fbuf); mlpu_fbuf = 0; mlpu_fbuf_size = 0; }
}

static void mlpu_thumbs_free(void)
{
    for (int i = 0; i < mlpu_thumbs_n; i++)
    {
        if (mlpu_thumbs[i].raw) fio_free(mlpu_thumbs[i].raw);
    }
    if (mlpu_thumbs) free(mlpu_thumbs);
    mlpu_thumbs = 0;
    mlpu_thumbs_n = mlpu_thumbs_alloc = 0;
    mlpu_grid_free_work();
}

static struct mlpu_thumb *mlpu_thumb_get(const char *path)
{
    for (int i = 0; i < mlpu_thumbs_n; i++)
    {
        if (!strcmp(mlpu_thumbs[i].path, path)) return &mlpu_thumbs[i];
    }
    if (mlpu_thumbs_n == mlpu_thumbs_alloc)
    {
        int n = mlpu_thumbs_alloc ? mlpu_thumbs_alloc * 2 : 64;
        struct mlpu_thumb *t = malloc(n * sizeof(*t));
        if (!t) return 0;
        if (mlpu_thumbs) { memcpy(t, mlpu_thumbs, mlpu_thumbs_n * sizeof(*t)); free(mlpu_thumbs); }
        mlpu_thumbs = t;
        mlpu_thumbs_alloc = n;
    }
    struct mlpu_thumb *t = &mlpu_thumbs[mlpu_thumbs_n++];
    memset(t, 0, sizeof(*t));
    snprintf(t->path, sizeof(t->path), "%s", path);
    return t;
}

static void mlpu_thumb_forget(const char *path)
{
    for (int i = 0; i < mlpu_thumbs_n; i++)
    {
        if (!strcmp(mlpu_thumbs[i].path, path))
        {
            if (mlpu_thumbs[i].raw) fio_free(mlpu_thumbs[i].raw);
            memmove(&mlpu_thumbs[i], &mlpu_thumbs[i + 1], (mlpu_thumbs_n - i - 1) * sizeof(mlpu_thumbs[0]));
            mlpu_thumbs_n--;
            return;
        }
    }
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

/* length and size: MLVI header of every chunk (a few small reads) */
static void mlpu_thumb_info(struct mlpu_thumb *t)
{
    if (t->state) return;
    t->state = 1;
    int l = strlen(t->path);
    if (l < 4 || strcmp(t->path + l - 3, "MLV")) return;
    char name[MAX_PATH];
    for (int i = 0; i < 100; i++)
    {
        mlpu_chunk_name(name, sizeof(name), t->path, i);
        uint32_t size = 0;
        if (FIO_GetFileSize(name, &size)) break;
        t->bytes += size;
        FILE *f = FIO_OpenFile(name, O_RDONLY | O_SYNC);
        if (!f) break;
        mlv_file_hdr_t h;
        if (FIO_ReadFile(f, &h, sizeof(h)) == sizeof(h) && !memcmp(h.fileMagic, "MLVI", 4))
        {
            t->frames += h.videoFrameCount;
            if (i == 0 && h.sourceFpsDenom) t->fps1000 = (uint32_t)((uint64_t) h.sourceFpsNom * 1000 / h.sourceFpsDenom);
        }
        FIO_CloseFile(f);
    }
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

/* MLP8b: one log line per thumbnail, written to MLP.LOG when the grid closes */
static char mlpu_glog[3072];
static int mlpu_glog_len = 0;

static void mlpu_glog_add(const char *name, const char *step, int w, int h, int bpp, int lj92, int r, uint32_t us)
{
    if (mlpu_glog_len > (int) sizeof(mlpu_glog) - 160) return;
    mlpu_glog_len += snprintf(mlpu_glog + mlpu_glog_len, sizeof(mlpu_glog) - mlpu_glog_len,
        "  MLP8 thumb %s: %s | %dx%d %d-bit%s r=%d | %d ms | engine ok %d job %d ms valid %dx%d out %dx%d | rsz ok %d n %d err %d\n",
        name, step, w, h, bpp, lj92 ? " LJ92" : "", r, us / 1000, mlpe.ok, mlpe.t_job / 1000, mlpe.valid_w, mlpe.valid_h,
        mlpe.out_w, mlpe.out_h, mlpr.ok, mlpr.n, mlpr.errors);
}

static void mlpu_glog_write(void)
{
    if (!mlpu_glog_len) return;
    FILE *f = FIO_CreateFileOrAppend("ML/LOGS/MLP.LOG");
    if (f)
    {
        FIO_WriteFile(f, "MLP8 grid\n", 10);
        FIO_WriteFile(f, mlpu_glog, mlpu_glog_len);
        FIO_CloseFile(f);
    }
    mlpu_glog_len = 0;
}

/* first frame -> engine -> resizer -> t->img; 1 if done */
static int mlpu_thumb_picture(struct mlpu_thumb *t)
{
    if (t->state == 2 || t->state == -1) return t->state == 2;
    t->state = -1;
    int l = strlen(t->path);
    if (l < 4 || strcmp(t->path + l - 3, "MLV")) return 0;

    const char *step = "open";
    int w = 0, h = 0, bpp = 0, lj92 = 0, r = 0;
    uint64_t t0 = get_us_clock();
    FILE *f = FIO_OpenFile(t->path, O_RDONLY | O_SYNC);
    if (!f) goto done;
    step = "headers";
    mlv_file_hdr_t fh;
    mlv_rawi_hdr_t rawi;
    int have_rawi = 0, ax = 1, ay = 1, ok = 0;
    uint32_t data_pos = 0, data_size = 0;
    if (FIO_ReadFile(f, &fh, sizeof(fh)) != sizeof(fh) || memcmp(fh.fileMagic, "MLVI", 4)) goto done;
    uint32_t pos = fh.blockSize;
    for (int n = 0; n < 200; n++)
    {
        mlv_hdr_t h;
        FIO_SeekSkipFile(f, pos, SEEK_SET);
        if (FIO_ReadFile(f, &h, sizeof(h)) != sizeof(h) || h.blockSize < sizeof(h)) goto done;
        if (!memcmp(h.blockType, "RAWI", 4))
        {
            FIO_SeekSkipFile(f, pos, SEEK_SET);
            if (FIO_ReadFile(f, &rawi, sizeof(rawi)) != sizeof(rawi)) goto done;
            have_rawi = 1;
        }
        else if (!memcmp(h.blockType, "RAWC", 4))
        {
            mlv_rawc_hdr_t c;
            FIO_SeekSkipFile(f, pos, SEEK_SET);
            if (FIO_ReadFile(f, &c, sizeof(c)) == sizeof(c))
            {
                int cx = c.binning_x + c.skipping_x, cy = c.binning_y + c.skipping_y;
                if (cx >= 1 && cy >= 1 && cx <= 8 && cy <= 8) { ax = cx; ay = cy; }
            }
        }
        else if (!memcmp(h.blockType, "VIDF", 4))
        {
            mlv_vidf_hdr_t v;
            FIO_SeekSkipFile(f, pos, SEEK_SET);
            if (FIO_ReadFile(f, &v, sizeof(v)) != sizeof(v)) goto done;
            data_pos = pos + sizeof(v) + v.frameSpace;
            data_size = v.blockSize - sizeof(v) - v.frameSpace;
            break;
        }
        pos += h.blockSize;
    }
    if (!have_rawi || !data_pos) goto done;
    if ((fh.videoClass & 0x0F) != MLV_VIDEO_CLASS_RAW) goto done;

    w = rawi.xRes; h = rawi.yRes; bpp = rawi.raw_info.bits_per_pixel;
    int black = rawi.raw_info.black_level, white = rawi.raw_info.white_level;
    step = "size";
    if (w < 64 || h < 32 || w > 6000 || h > 4000 || (w % 8)) goto done;
    uint32_t frame_size = (uint32_t) w * h * bpp / 8;
    lj92 = !!(fh.videoClass & MLV_VIDEO_CLASS_FLAG_LJ92);
    void *frame;
    step = "read";

    if (lj92)
    {
        uint32_t csize = (frame_size + 0xFFF) & ~0xFFF;
        if (data_size > csize) goto done;
        if (mlpu_cbuf_size < csize)
        {
            if (mlpu_csuite) { DeleteMemorySuite(mlpu_csuite); mlpu_csuite = 0; }
        }
        if (!mlpu_need(&mlpu_cbuf, &mlpu_cbuf_size, csize)) goto done;
        if (!mlpu_csuite) mlpu_csuite = CreateMemorySuite(MLPU_ALIGN(mlpu_cbuf), mlpu_cbuf_size, 0);
        if (!mlpu_csuite) goto done;
        if (!mlpu_need(&mlpu_fbuf, &mlpu_fbuf_size, (uint32_t) w * h * 2)) goto done;
        FIO_SeekSkipFile(f, data_pos, SEEK_SET);
        if (FIO_ReadFile(f, MLPU_ALIGN(mlpu_cbuf), data_size) != (int) data_size) goto done;
        int out_bpp = 16;
        if (bpp == 14 && (!mlpe_needs_gain(black, white) || mlpe_hw_gain_ready(black, white))) out_bpp = 14;
        step = "decode";
        int locked = mlp_hw_sem && take_semaphore(mlp_hw_sem, 1000) == 0;
        r = lossless_decompress_raw(mlpu_csuite, MLPU_ALIGN(mlpu_fbuf), w, h, out_bpp);
        if (locked) give_semaphore(mlp_hw_sem);
        if (r < 0) goto done;
        if (out_bpp == 16)
        {
            black <<= (16 - bpp); white <<= (16 - bpp);
        }
        bpp = out_bpp;
        frame = MLPU_ALIGN(mlpu_fbuf);
    }
    else
    {
        if (data_size < frame_size) goto done;
        if (!mlpu_need(&mlpu_fbuf, &mlpu_fbuf_size, frame_size + 0x100)) goto done;
        FIO_SeekSkipFile(f, data_pos, SEEK_SET);
        if (FIO_ReadFile(f, MLPU_ALIGN(mlpu_fbuf), frame_size) != (int) frame_size) goto done;
        frame = MLPU_ALIGN(mlpu_fbuf);
    }
    FIO_CloseFile(f);
    f = 0;

    step = "engine";
    if (!mlpe_develop(frame, w, h, bpp, black, white)) goto done;
    step = "memory";
    if (!t->raw) t->raw = fio_malloc(MLPU_TW * MLPU_TH * 2 + 64);
    if (!t->raw) goto done;
    /* MLP8b: uncached: the resizer writes by DMA, a cached copy would read back the zeros (black tiles) */
    t->img = UNCACHEABLE((uint8_t *)(((uintptr_t) t->raw + 63) & ~63));
    memset(t->img, 0, MLPU_TW * MLPU_TH * 2);

    /* picture fitted into the tile, aspect kept (sensor binning from RAWC) */
    int d = mlpe.dec == 2 ? 2 : 1;
    int sw = MIN(mlpe.valid_w, mlpe.out_w), sh = MIN(mlpe.valid_h, mlpe.out_h);
    sw = MIN(sw, w / d) & ~1; sh = MIN(sh, h / d);
    uint64_t pw = (uint64_t) sw * d * ax, ph = (uint64_t) sh * d * ay;
    int dw, dh;
    if (pw * MLPU_TH > ph * MLPU_TW) { dw = MLPU_TW; dh = (int)(ph * MLPU_TW / pw); }
    else { dh = MLPU_TH; dw = (int)(pw * MLPU_TH / ph); }
    dw &= ~15; dh &= ~1;
    step = "resize";
    if (dw < 32 || dh < 16) goto done;
    int dx = ((MLPU_TW - dw) / 2) & ~15, dy = ((MLPU_TH - dh) / 2) & ~1;
    if (!mlpr_resize(mlpe.out, mlpe.out_pitch / 2, sw, sh, t->img + (dy * MLPU_TW + dx) * 2, MLPU_TW, dw, dh)) goto done;
    t->state = 2;
    ok = 1;
    step = "ok";

done:
    if (f) FIO_CloseFile(f);
    mlpu_glog_add(mlpu_basename(t->path), step, w, h, bpp, lj92, r, (uint32_t)(get_us_clock() - t0));
    return ok;
}

static uint8_t *mlpu_vram(void)
{
    struct vram_info *v = get_yuv422_vram();
    if (!v || !v->vram || v->width != 720 || v->pitch != 1440 || v->height < 480) return 0;
    return v->vram;
}

static void mlpu_tile_picture(int col, int row, struct mlpu_thumb *t)
{
    uint8_t *vr = mlpu_vram();
    if (!vr) return;
    int x = MLPU_GX(col), y = MLPU_GY(row);
    for (int r = 0; r < MLPU_TH; r++)
    {
        uint8_t *dst = vr + (y + r) * 1440 + x * 2;
        if (t && t->state == 2)
            memcpy(dst, t->img + r * MLPU_TW * 2, MLPU_TW * 2);
        else
        {
            /* dark grey placeholder (UYVY: chroma 0 = neutral, signed) */
            uint32_t *p = (uint32_t *) dst;
            for (int k = 0; k < MLPU_TW / 2; k++) p[k] = 0x30003000;
        }
    }
    sync_caches();
}

static void mlpu_tile_text(int col, int row, struct mlpu_thumb *t)
{
    int x = MLPU_GX(col), y = MLPU_GY(row);
    char a[16], b[16];
    if (t && t->state && t->frames) mlpu_fmt_time(a, sizeof(a), t->frames, t->fps1000); else a[0] = 0;
    if (t && t->state && t->bytes) mlpu_fmt_size(b, sizeof(b), t->bytes); else b[0] = 0;
    int fh = fontspec_height(FONT_MED);
    if (a[0]) bmp_printf(FONT(FONT_MED, COLOR_WHITE, COLOR_BG), x + 4, y + MLPU_TH - fh - 2, "%s", a);
    if (b[0]) bmp_printf(FONT(FONT_MED, COLOR_WHITE, COLOR_BG) | FONT_ALIGN_RIGHT, x + MLPU_TW - 4, y + MLPU_TH - fh - 2, "%s", b);
    if (t && t->state == -1)
        bmp_printf(FONT(FONT_MED, COLOR_GRAY(60), COLOR_BG) | FONT_ALIGN_CENTER, x + MLPU_TW / 2, y + 8, "no preview");
}

static void mlpu_tile_frame(int col, int row, int color)
{
    int x = MLPU_GX(col), y = MLPU_GY(row);
    for (int k = 2; k <= 4; k++)
        bmp_draw_rect(color, x - k, y - k, MLPU_TW + 2 * k - 1, MLPU_TH + 2 * k - 1);
}

static void mlpu_grid_header(int sel)
{
    bmp_fill(COLOR_BLACK, 0, 0, 720, MLPU_HDR_H);
    bmp_printf(FONT(FONT_MED, COLOR_ORANGE, COLOR_BLACK), 12, 8, "Clips");
    if (mlv_playlist_entries)
    {
        char name[64];
        snprintf(name, sizeof(name), "%s", mlpu_basename(mlv_playlist[sel].fullPath));
        char *dot = strrchr(name, '.');
        if (dot) *dot = 0;
        bmp_printf(FONT(FONT_MED, COLOR_WHITE, COLOR_BLACK) | FONT_ALIGN_CENTER, 360, 8, "%s", name);
        bmp_printf(FONT(FONT_MED, COLOR_WHITE, COLOR_BLACK) | FONT_ALIGN_RIGHT, 708, 8, "%d / %d", sel + 1, mlv_playlist_entries);
    }
}

/* 1: play *out; 0: leave the player */
static int mlpu_grid_run(char *out, int out_len)
{
    if (!mlpu_grid_queue) mlpu_grid_queue = (struct msg_queue *) msg_queue_create("mlp_grid_queue", 20);
    if (!mlpu_grid_queue) return 0;
    { uint32_t k; while (!msg_queue_receive(mlpu_grid_queue, &k, 0)); }

    /* take the screen and the engine from the render task */
    mlpu_grid_active = 1;
    for (int i = 0; i < 100 && !mlpu_render_parked && mlv_play_rendering; i++) msleep(20);

    /* failures here must not switch the engine off for playback */
    uint32_t bad_direct_before = mlpe.bad_direct;

    int sel = 0, top = 0, result = 0;
    for (uint32_t i = 0; i < mlv_playlist_entries; i++)
    {
        if (!strcmp(mlv_playlist[i].fullPath, mlv_play_current_filename)) sel = i;
    }
    int dirty = 2;          /* 2: whole page, 1: selection only */
    int old_sel = sel;

    while (1)
    {
        if (gui_state != GUISTATE_PLAYMENU || ml_shutdown_requested || mlv_play_render_abort || !mlv_play_rendering) { result = 0; break; }
        int n = mlv_playlist_entries;
        if (n <= 0) { result = 0; break; }
        sel = COERCE(sel, 0, n - 1);
        int rows = (n + 2) / 3;
        int srow = sel / 3;
        if (srow < top) { top = srow; dirty = 2; }
        if (srow > top + 2) { top = srow - 2; dirty = 2; }
        top = COERCE(top, 0, MAX(rows - 3, 0));

        if (dirty == 2)
        {
            clrscr();
            uint8_t *vr = mlpu_vram();
            if (vr) { memset(vr, 0, 1440 * 480); sync_caches(); }
            mlpu_grid_header(sel);
            for (int k = 0; k < 9; k++)
            {
                int i = top * 3 + k;
                if (i >= n) break;
                struct mlpu_thumb *t = mlpu_thumb_get(mlv_playlist[i].fullPath);
                if (t) mlpu_thumb_info(t);
                mlpu_tile_picture(k % 3, k / 3, t);
                mlpu_tile_text(k % 3, k / 3, t);
            }
            mlpu_tile_frame((sel - top * 3) % 3, (sel - top * 3) / 3, COLOR_ORANGE);
        }
        else if (dirty == 1)
        {
            int ok_ = old_sel - top * 3;
            if (ok_ >= 0 && ok_ < 9) mlpu_tile_frame(ok_ % 3, ok_ / 3, COLOR_EMPTY);
            mlpu_tile_frame((sel - top * 3) % 3, (sel - top * 3) / 3, COLOR_ORANGE);
            mlpu_grid_header(sel);
        }
        dirty = 0;
        old_sel = sel;

        /* at most 27 pictures in memory (~1.5 MB): forget those far from this page */
        {
            int pics = 0;
            for (int i = 0; i < mlpu_thumbs_n; i++) pics += (mlpu_thumbs[i].state == 2);
            for (int i = 0; i < mlpu_thumbs_n && pics > 27; i++)
            {
                struct mlpu_thumb *t = &mlpu_thumbs[i];
                if (t->state != 2) continue;
                int near = 0;
                for (int k = MAX(top * 3 - 9, 0); k < MIN(top * 3 + 18, n); k++)
                {
                    if (!strcmp(mlv_playlist[k].fullPath, t->path)) { near = 1; break; }
                }
                if (near) continue;
                fio_free(t->raw); t->raw = 0; t->img = 0; t->state = 1;
                pics--;
            }
        }

        /* one missing picture per pass, keys in between */
        int pending = 0;
        uint32_t qn = 0;
        msg_queue_count(mlpu_grid_queue, &qn);
        if (!qn)
        {
            for (int k = 0; k < 9; k++)
            {
                int i = top * 3 + k;
                if (i >= n) break;
                struct mlpu_thumb *t = mlpu_thumb_get(mlv_playlist[i].fullPath);
                if (t && t->state != 2 && t->state != -1)
                {
                    mlpu_thumb_picture(t);
                    mlpu_tile_picture(k % 3, k / 3, t);
                    mlpu_tile_text(k % 3, k / 3, t);
                    if (i == sel) mlpu_tile_frame(k % 3, k / 3, COLOR_ORANGE);
                    pending = 1;
                    break;
                }
            }
        }

        uint32_t key;
        if (msg_queue_receive(mlpu_grid_queue, &key, pending ? 0 : 200)) continue;

        int x, y, dy;
        if (key == MODULE_KEY_TOUCH_1_FINGER || key == MODULE_KEY_UNTOUCH_1_FINGER)
        {
            if (!mlpu_touch_key(key, &x, &y, &dy) || x < 0) continue;
            if (dy > 60 || dy < -60)
            {
                /* swipe: scroll a page */
                int step = dy < 0 ? 3 : -3;
                top = COERCE(top + step, 0, MAX(rows - 3, 0));
                sel = COERCE(top * 3 + (sel % 3), 0, n - 1);
                dirty = 2;
                continue;
            }
            for (int k = 0; k < 9; k++)
            {
                int c = k % 3, r = k / 3;
                if (x >= MLPU_GX(c) && x < MLPU_GX(c) + MLPU_TW && y >= MLPU_GY(r) && y < MLPU_GY(r) + MLPU_TH)
                {
                    int i = top * 3 + k;
                    if (i < n)
                    {
                        snprintf(out, out_len, "%s", mlv_playlist[i].fullPath);
                        result = 1;
                    }
                }
            }
            if (result) break;
            continue;
        }

        switch (key)
        {
            case MODULE_KEY_PRESS_LEFT:  case MODULE_KEY_WHEEL_LEFT:  if (sel > 0) { sel--; dirty = 1; } break;
            case MODULE_KEY_PRESS_RIGHT: case MODULE_KEY_WHEEL_RIGHT: if (sel < n - 1) { sel++; dirty = 1; } break;
            case MODULE_KEY_PRESS_UP:    case MODULE_KEY_WHEEL_UP:    if (sel >= 3) { sel -= 3; dirty = 1; } break;
            case MODULE_KEY_PRESS_DOWN:  case MODULE_KEY_WHEEL_DOWN:  if (sel + 3 < n) { sel += 3; dirty = 1; } else if (sel / 3 < rows - 1) { sel = n - 1; dirty = 1; } break;
            case MODULE_KEY_PRESS_SET:
            case MODULE_KEY_JOY_CENTER:
            case MODULE_KEY_PLAY:
                snprintf(out, out_len, "%s", mlv_playlist[sel].fullPath);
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
                struct mlpu_thumb *t = mlpu_thumb_get(mlv_playlist[sel].fullPath);
                if (t) mlpu_thumb_info(t);
                mlpu_fmt_size(size, sizeof(size), t ? t->bytes : mlv_playlist[sel].fileSize);
                snprintf(line, sizeof(line), "%s - %s", mlpu_basename(mlv_playlist[sel].fullPath), size);
                if (mlpu_confirm(mlpu_grid_queue, "Delete this clip?", line))
                {
                    playlist_entry_t e = mlv_playlist[sel];
                    mlv_play_show_dlg(0, "Deleting...");
                    int ok = mlv_play_delete_work(e.fullPath);
                    mlv_play_show_dlg(ok ? 0 : 2000, ok ? 0 : "Delete failed.");
                    if (ok)
                    {
                        mlv_playlist_delete(e);
                        mlpu_thumb_forget(e.fullPath);
                        if (!strcmp(e.fullPath, mlv_play_current_filename)) strcpy(mlv_play_current_filename, "");
                    }
                }
                dirty = 2;
                break;
            }
        }
        if (result) break;
    }

    if (result && !strlen(out) && mlv_playlist_entries) snprintf(out, out_len, "%s", mlv_playlist[COERCE(sel, 0, (int) mlv_playlist_entries - 1)].fullPath);
    if (result && !strlen(out)) result = 0;
    clrscr();
    uint8_t *vr = mlpu_vram();
    if (vr) { memset(vr, 0, 1440 * 480); sync_caches(); }
    mlpu_grid_free_work();
    mlpe.bad_direct = bad_direct_before;
    if (mlpe.ok < 0) { mlpe.ok = 0; mlpe_timeouts = 0; }
    if (mlpr.ok < 0) mlpr.ok = 0;
    mlpu_glog_write();
    mlpu_grid_active = 0;
    return result;
}

#endif
