/**
 * Host (PC) test for the lvgl_ui module.
 *
 * Builds lvgl_menu.c, lvgl_port.c and LVGL for the host, against
 * small stubs of the ML headers (stub/) and a fake menu.c (below),
 * then drives the renderer through the same calls the real menu.c
 * makes, and saves the 8-bit ML screen buffer as PPM, using the
 * palette from src/bmp.c.
 *
 * This checks layout, palette use and redraw logic without a cam or
 * qemu.  It does not check anything ARM, cam or DryOS specific:
 * module loading, Thumb interworking, speed on a real CPU.
 */

#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#include <dryos.h>
#include <bmp.h>
#include <menu.h>
#include <module.h>
#include "../lvgl_prof.h"

#define SCREEN_W 720
#define SCREEN_H 480

// Animation timing, keep in sync with lvgl_menu.c
#define HELP_HOLD_MS 2500
#define HIGHLIGHT_MS 120

// Copy of indexed2rgbLUT[] from src/bmp.c, used to write the PPMs
static const uint32_t ml_lut[80] = {
    0x00000000, 0xffebebeb, 0xff000000, 0x00000000, 0xffa33800, // 0
    0xff20bbd9, 0xff009900, 0xff01ad01, 0xffea0001, 0xff0042d4, // 5
    0xffb9bb8c, 0xff1c237e, 0xffc80000, 0xff0000a8, 0xffc9009a, // 10
    0xffd1c000, 0xffe800e8, 0xffd95e4c, 0xff003e4b, 0xffe76d00, // 15
    0xffe800e8, 0xffe800e8, 0xffe800e8, 0xffe800e8, 0xffe800e8, // 20
    0xffe800e8, 0xffe800e8, 0xffe800e8, 0xffe800e8, 0xffe800e8, // 25
    0xffe800e8, 0xffe800e8, 0xffe800e8, 0xffe800e8, 0xffe800e8, // 30
    0xffe800e8, 0xffe800e8, 0xffe800e8, 0xff090909, 0xff121212, // 35
    0xff1b1b1b, 0xff242424, 0xff292929, 0xff2e2e2e, 0xff323232, // 40
    0xff373737, 0xff3b3b3b, 0xff404040, 0xff454545, 0xff494949, // 45
    0xff525252, 0xff5c5c5c, 0xff656565, 0xff6e6e6e, 0xff757575, // 50
    0xff777777, 0xff7c7c7c, 0xff818181, 0xff858585, 0xff8a8a8a, // 55
    0xff8e8e8e, 0xff939393, 0xff989898, 0xff9c9c9c, 0xffa1a1a1, // 60
    0xffa5a5a5, 0xffaaaaaa, 0xffafafaf, 0xffb3b3b3, 0xffb8b8b8, // 65
    0xffbcbcbc, 0xffc1c1c1, 0xffc6c6c6, 0xffcacaca, 0xffcfcfcf, // 70
    0xffd3d3d3, 0xffd8d8d8, 0xffdddddd, 0xffe1e1e1, 0xffe6e6e6  // 75
};

// The ML bitmap buffer: BMPPITCH wide, like the real one
static uint8_t vram[BMPPITCH * SCREEN_H];

// ---- stubs for core functions the module uses ----

// Canon's idle (back) buffer on Digic 4 / 5
static uint8_t vram_idle[BMPPITCH * SCREEN_H];

uint8_t *bmp_vram(void)
{
    return vram;
}

uint8_t *bmp_vram_real(void)
{
    return vram;
}

uint8_t *bmp_vram_idle(void)
{
    return vram_idle;
}

// Font slots as rbf_font.c keeps them: a glyph backend per slot (set
// by lvgl_font.c), widths, and the slot height (the RBF font's).
static const int slot_height[5] = { 12, 20, 23, 28, 32 };
static struct
{
    const struct font_glyph_backend *backend;
    void *data;
    uint8_t width[256];
} slots[5];

int font_set_glyph_backend(uint32_t fontspec, const struct font_glyph_backend *backend,
                           void *data, const uint8_t *widths)
{
    int id = FONT_ID(fontspec);
    if (id >= 5)
        return -1;
    slots[id].backend = backend;
    slots[id].data = data;
    if (widths != NULL)
        memcpy(slots[id].width, widths, 256);
    return 0;
}

// Like rbf_draw_string_simple(): one cell per character, no wrapping.
// Returns the width drawn.
static int draw_text(uint32_t fontspec, int x, int y, const char *s)
{
    int id = FONT_ID(fontspec);
    if (slots[id].backend == NULL)
        return 0;
    int x0 = x;
    for (; *s; s++)
    {
        uint8_t ch = *s;
        slots[id].backend->draw_glyph(slots[id].data, x, y, ch, slots[id].width[ch],
                                      slot_height[id], fontspec);
        x += slots[id].width[ch];
    }
    return x - x0;
}

// HOST_DOUBLE_BUFFERED=1 in the environment: menu.c says the cam
// double buffers (Digic 4 / 5), like DOUBLE_BUFFERING in menu.c
static int host_double_buffered = 0;

// HOST_LOW_RES=1: a ~320x240 LCD cam (CONFIG_LOW_RESOLUTION_DISPLAY,
// 1100D), the module picks a larger font
static int host_low_res = 0;

// >= 0: fake time for get_ms_clock(), to test time based behaviour
static int fake_ms = -1;

int get_ms_clock(void)
{
    if (fake_ms >= 0)
        return fake_ms;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

#ifdef LVGL_UI_PROFILE
// lvgl_prof.c's view of other tasks: there are none here
#include <tskmon.h>
int tskmon_update_loads(taskload_t *task_loads)
{
    memset(task_loads, 0, TSKMON_MAX_TASKS * sizeof(*task_loads));
    return 0;
}

int get_current_task_id(void)
{
    return 1;
}

const char *get_task_name_from_id(int id)
{
    return "?";
}
#endif

uint64_t get_us_clock(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

// The module's stats log goes to <out dir>/LVGL_UI.LOG
static const char *out_dir = ".";

FILE *FIO_CreateFileOrAppend(const char *name)
{
    char path[512];
    const char *base = strrchr(name, '/');
    snprintf(path, sizeof(path), "%s/%s", out_dir, base ? base + 1 : name);
    return fopen(path, "ab");
}

int FIO_WriteFile(FILE *stream, const void *ptr, size_t count)
{
    return fwrite(ptr, 1, count, stream);
}

void FIO_CloseFile(FILE *stream)
{
    fclose(stream);
}

struct semaphore { int count; };
static struct semaphore host_sem;

struct semaphore *create_named_semaphore(const char *name, int initial)
{
    (void)name;
    host_sem.count = initial;
    return &host_sem;
}

int take_semaphore(struct semaphore *sem, int timeout)
{
    (void)timeout;
    if (sem->count != 1)
    {
        printf("FAIL: semaphore taken twice\n");
        exit(1);
    }
    sem->count = 0;
    return 0;
}

int give_semaphore(struct semaphore *sem)
{
    sem->count = 1;
    return 0;
}

static int asserts_seen = 0;

void DryosDebugMsg(int class, int level, const char *fmt, ...)
{
    (void)class;
    (void)level;
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    if (strstr(fmt, "assert"))
        asserts_seen++;
}

// ---- fake menu.c ----

// What a real update() callback would put in menu_display_info
struct fake_info
{
    const char *value;
    int enabled;
    int warning_level;
    const char *warning;
    const char *rinfo;
    int custom_drawing;
    const struct menu_text_page *page; // with CUSTOM_DRAW_THIS_MENU
    int choice;          // current index into entry->choices
};

static struct menu_renderer *renderer = NULL;
static struct menu_view_state view;

int menu_renderer_register(struct menu_renderer *r)
{
    renderer = r;
    return 0;
}

void menu_renderer_unregister(struct menu_renderer *r)
{
    if (renderer == r)
        renderer = NULL;
}

void menu_get_view_state(struct menu_view_state *state)
{
    *state = view;
}

int menu_entry_is_visible(struct menu_entry *entry)
{
    return !entry->shidden;
}

void menu_get_entry_display_info(struct menu_entry *entry,
                                 struct menu_display_info *info)
{
    // Like menu.c: static buffers, overwritten by the next call
    static char name[MENU_MAX_NAME_LEN];
    static char value[MENU_MAX_VALUE_LEN];
    static char help[MENU_MAX_HELP_LEN];
    static char warning[MENU_MAX_WARNING_LEN];
    static char rinfo[MENU_MAX_RINFO_LEN];
    struct fake_info *f = entry->priv;

    memset(info, 0, sizeof(*info));
    info->name = name;
    info->value = value;
    info->help = help;
    info->warning = warning;
    info->rinfo = rinfo;
    snprintf(rinfo, sizeof(rinfo), "%s", f && f->rinfo ? f->rinfo : "");
    snprintf(name, sizeof(name), "%s", entry->name);
    snprintf(value, sizeof(value), "%s", f && f->value ? f->value : "");
    help[0] = '\0'; // only MENU_SET_HELP() fills this
    snprintf(warning, sizeof(warning), "%s", f && f->warning ? f->warning : "");
    info->enabled = f ? f->enabled : 0;
    info->warning_level = f ? f->warning_level : MENU_WARN_NONE;
    info->custom_drawing = f ? f->custom_drawing : CUSTOM_DRAW_DISABLE;
    info->page = f ? f->page : NULL;
}

// Simplified: the real one also picks per-choice lines and lists
// choices, which needs more of menu.c than we fake here.
void menu_get_entry_help(struct menu_entry *entry,
                         struct menu_display_info *info,
                         char *help1, char *help2)
{
    snprintf(help1, MENU_MAX_HELP_LEN, "%s", entry->help ? entry->help : "");
    snprintf(help2, MENU_MAX_HELP_LEN, "%s", entry->help2 ? entry->help2 : "");
}

// Simplified: only entries with a choices[] list
int menu_get_entry_choices(struct menu_entry *entry, int *selected)
{
    struct fake_info *f = entry->priv;
    if (entry->choices == NULL || f == NULL)
        return 0;
    *selected = f->choice;
    return entry->max - entry->min + 1;
}

void menu_get_choice_string(struct menu_entry *entry, int index, char *buf, int len)
{
    snprintf(buf, len, "%s", entry->choices[index]);
}

// ---- a menu tree that looks like ML's ----

#define MAX_ENTRIES 24

struct fake_menu
{
    struct menu menu;
    struct menu_entry entries[MAX_ENTRIES];
    struct fake_info infos[MAX_ENTRIES];
    int n;
};

static struct fake_menu menus[16];
static int n_menus = 0;

static struct fake_menu *add_menu(const char *name, int submenu)
{
    struct fake_menu *m = &menus[n_menus++];
    m->menu.name = name;
    m->menu.icon = submenu ? ICON_ML_SUBMENU : 0;
    if (!submenu)
    {
        // link top level menus, like menu_add() does
        for (int i = n_menus - 2; i >= 0; i--)
        {
            if (menus[i].menu.icon != ICON_ML_SUBMENU)
            {
                menus[i].menu.next = &m->menu;
                m->menu.prev = &menus[i].menu;
                break;
            }
        }
    }
    return m;
}

static struct menu_entry *add_entry(struct fake_menu *m, const char *name,
                                    const char *value, int enabled,
                                    const char *help)
{
    int i = m->n++;
    struct menu_entry *e = &m->entries[i];
    e->name = name;
    e->help = help;
    e->priv = &m->infos[i];
    e->parent_menu = &m->menu;
    m->infos[i].value = value;
    m->infos[i].enabled = enabled;
    if (i == 0)
        m->menu.children = e;
    else
    {
        m->entries[i - 1].next = e;
        e->prev = &m->entries[i - 1];
    }
    return e;
}

static void select_entry(struct fake_menu *m, int index)
{
    for (int i = 0; i < m->n; i++)
        m->entries[i].selected = (i == index);
}

static struct fake_menu *m_audio, *m_expo, *m_overlay, *m_movie, *m_shoot;
static struct fake_menu *m_focus, *m_display, *m_prefs, *m_debug, *m_modules;
static struct fake_menu *m_help, *m_empty, *m_sub_zebras, *m_file_man;
static struct fake_menu *m_sub_about;

// Like a module's About page (module.c): longer than the screen
static const struct menu_text_page about_page = {
    .title = "Dual ISO",
    .body = "Dynamic range improvement by using two ISOs in one picture. "
            "Half of the sensor lines are read at one ISO, the other half "
            "at another one, so the bright parts of the scene come from "
            "the low ISO lines and the dark ones from the high ISO lines.\n\n"
            "The pictures must be post-processed on a computer: the lines "
            "are interpolated and blended back into one image, with a "
            "wider dynamic range than either ISO alone gives.  Fine detail "
            "and aliasing suffer a little, mostly in the highlights and "
            "deep shadows, where only half of the lines carry information.\n\n"
            "Works for photos and for raw video.  Set the second ISO in "
            "the submenu; the difference between the two decides the "
            "extra range.  Two stops are a safe start, more needs care "
            "with the transition between the two exposures.",
    .footer = "Author: example\nLicense: GPL\n"
              "Built on 2026-11-30 by host_test.",
};

static void build_menus(void)
{
    m_audio = add_menu("Audio", 0);
    add_entry(m_audio, "Analog Gain", "0 dB", 0, "Gain applied to both inputs in analog domain.");
    add_entry(m_audio, "Headphone Mon.", "OFF", 0, "Monitoring via A/V connector.");

    m_expo = add_menu("Expo", 0);
    add_entry(m_expo, "WhiteBalance", "Auto", 0, "Adjust Kelvin white balance and GM/BA WBShift.");
    add_entry(m_expo, "ISO", "Auto", 0, "Adjust and fine-tune ISO.");
    add_entry(m_expo, "Shutter", "1/50, 216 deg", 1,
              "Length of each frame, no gaps. The LCD shows the composite after every frame.");
    m_expo->entries[2].help2 = "ISO and aperture: set them on the camera (Movie M); they stay fixed.";
    m_expo->infos[2].rinfo = "ISO 100 f/5.6"; // seen wrapping on a cam
    add_entry(m_expo, "Aperture", "f/2.8", 1, "Adjust aperture.");
    m_expo->infos[3].rinfo = "Av3.0";

    m_overlay = add_menu("Overlay", 0);
    struct menu_entry *e;
    e = add_entry(m_overlay, "Global Draw", "Allow, cfg 1", 1, "Enable/disable ML overlay graphics.");
    e->help2 = "Press INFO to switch between overlay presets.";
    e = add_entry(m_overlay, "Zebras", "Luma, 5..95%", 1, "Zebra stripes: show overexposed or underexposed areas.");
    e->children = (struct menu_entry *)1; // has a submenu
    e = add_entry(m_overlay, "Focus Peak", "OFF", 0, "Show which parts of the image are in focus.");
    e->children = (struct menu_entry *)1;
    e = add_entry(m_overlay, "Magic Zoom", "", 0, "Zoom box for checking focus.");
    e->children = (struct menu_entry *)1;
    e = add_entry(m_overlay, "Cropmarks", "OFF", 0, "Cropmarks or custom grids for framing.");
    m_overlay->infos[4].warning_level = MENU_WARN_ADVICE;
    m_overlay->infos[4].warning = "No cropmarks found on card: ML/CROPMKS";
    e = add_entry(m_overlay, "Ghost image", "OFF", 0, "Shows a transparent overlay of a previous image.");
    e = add_entry(m_overlay, "Spotmeter", "45" SYM_DEGREE " 12" SYM_MICRO "s " SYM_TIMES "2 " SYM_WARNING, 1, "Exposure aid: display brightness from a small spot.");
    e = add_entry(m_overlay, "False color", "OFF", 0, "Exposure aid: each brightness level is color-coded.");
    m_overlay->infos[7].warning_level = MENU_WARN_NOT_WORKING;
    m_overlay->infos[7].warning = "This feature only works in LiveView.";
    e = add_entry(m_overlay, "Histogram", "RAW RGB, Log", 1, "Exposure aid: shows the distribution of brightness levels.");
    e = add_entry(m_overlay, "Waveform", "OFF", 0, "Exposure aid: useful for checking overall brightness.");
    e = add_entry(m_overlay, "Vectorscope", "OFF", 0, "Shows color distribution as U-V plot.");
    (void)e;

    m_movie = add_menu("Movie", 0);
    add_entry(m_movie, "RAW video", "ON, 1920x1080", 1, "Record 14-bit RAW video.");
    add_entry(m_movie, "Bit Rate", "CBR 1.0x", 0, "Change H.264 bitrate.");
    add_entry(m_movie, "FPS override", "OFF", 0, "Changes FPS.");

    m_shoot = add_menu("Shoot", 0);
    add_entry(m_shoot, "Advanced Bracket", "OFF", 0, "Exposure bracketing.");
    add_entry(m_shoot, "Intervalometer", "OFF", 0, "Take pictures at fixed intervals.");

    m_focus = add_menu("Focus", 0);
    add_entry(m_focus, "Trap Focus", "OFF", 0, "Takes a picture when the subject comes into focus.");

    m_display = add_menu("Display", 0);
    add_entry(m_display, "LV brightness", "Normal", 0, "LiveView display brightness.");

    m_prefs = add_menu("Prefs", 0);
    add_entry(m_prefs, "Config files", "", 0, "Config auto save, manual save, restore defaults...");

    m_debug = add_menu("Debug", 0);
    static char names[20][32];
    static char values[20][16];
    for (int i = 0; i < 20; i++)
    {
        snprintf(names[i], sizeof(names[i]), "Debug option %d", i + 1);
        snprintf(values[i], sizeof(values[i]), "%d", i * 37);
        add_entry(m_debug, names[i], values[i], i % 3 == 0, "A long list, to check scrolling.");
    }
    // a long choices list, to check the pick list window
    static char fps_names[25][8];
    static const char *fps_choices[25];
    for (int i = 0; i < 25; i++)
    {
        snprintf(fps_names[i], sizeof(fps_names[i]), "%d fps", i + 1);
        fps_choices[i] = fps_names[i];
    }
    m_debug->entries[4].choices = fps_choices;
    m_debug->entries[4].max = 24;
    m_debug->infos[4].choice = 17;
    m_debug->infos[4].value = "18 fps";

    m_modules = add_menu("Modules", 0);
    add_entry(m_modules, "mlv_lite", "Loaded", 1, "Module mlv_lite: 14-bit RAW video recorder.");

    m_help = add_menu("Help", 0);
    add_entry(m_help, "About Magic Lantern", "", 0, "Version info.");

    // empty top level menu: must not appear as a tab
    m_empty = add_menu("Empty", 0);
    e = add_entry(m_empty, "hidden", "", 0, "");
    e->shidden = 1;

    m_sub_zebras = add_menu("Zebras", 1);
    e = add_entry(m_sub_zebras, "Color space", "Luma", 0, "Luma: zebras are computed from Y channel only.");
    static const char *zebra_spaces[] = { "Luma", "RGB", "Luma Fast" };
    e->choices = zebra_spaces;
    e->max = 2;
    add_entry(m_sub_zebras, "Underexposure", "5%", 1, "Underexposure threshold.");
    add_entry(m_sub_zebras, "Overexposure", "95%", 1, "Overexposure threshold.");
    add_entry(m_sub_zebras, "When recording", "Show", 0, "You can hide zebras when recording.");

    m_sub_about = add_menu("Module", 1); // as in module.c
    add_entry(m_sub_about, "Module info", "", 0, "");
    m_sub_about->infos[0].custom_drawing = CUSTOM_DRAW_THIS_MENU;
    m_sub_about->infos[0].page = &about_page;

    m_file_man = add_menu("File Manager", 0);
    add_entry(m_file_man, "A:/DCIM", "", 0, "");
    m_file_man->infos[0].custom_drawing = CUSTOM_DRAW_THIS_MENU;

    for (int i = 0; i < n_menus; i++)
        select_entry(&menus[i], 0);
}

static void set_view(struct fake_menu *selected, struct fake_menu *submenu,
                     int edit_mode)
{
    for (int i = 0; i < n_menus; i++)
        menus[i].menu.selected = (&menus[i] == selected);
    memset(&view, 0, sizeof(view));
    view.double_buffered = host_double_buffered;
    view.low_res_display = host_low_res;
    view.root = &menus[0].menu;
    view.selected_menu = &selected->menu;
    view.submenu = submenu ? &submenu->menu : NULL;
    view.submenu_level = submenu ? 1 : 0;
    view.edit_mode = edit_mode;
}

// ---- checks and output ----

static int failures = 0;

static void save_ppm(const char *dir, const char *name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    if (f == NULL)
    {
        printf("FAIL: can't write %s\n", path);
        failures++;
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", SCREEN_W, SCREEN_H);
    for (int y = 0; y < SCREEN_H; y++)
    {
        for (int x = 0; x < SCREEN_W; x++)
        {
            uint8_t i = vram[y * BMPPITCH + x];
            uint32_t c = i < COUNT(ml_lut) ? ml_lut[i] : 0xffe800e8;
            fputc((c >> 16) & 0xff, f);
            fputc((c >> 8) & 0xff, f);
            fputc(c & 0xff, f);
        }
    }
    fclose(f);
}

// Every pixel must be an index that is stable on all cams; see
// ml_palette[] in lvgl_port.c for which those are.
// allow_transparent: index 0 (LiveView showing through) is fine too
static void check_palette_ex(const char *name, int allow_transparent)
{
    int bad = 0;
    int first_bad = -1;
    for (int y = 0; y < SCREEN_H; y++)
    {
        for (int x = 0; x < SCREEN_W; x++)
        {
            uint8_t i = vram[y * BMPPITCH + x];
            int ok = (i == 1 || i == 2 || (i >= 4 && i <= 0x13 && i != 0x10)
                      || (i >= 0x26 && i <= 0x4f) || (allow_transparent && i == 0));
            if (!ok)
            {
                if (first_bad < 0)
                    first_bad = i;
                bad++;
            }
        }
    }
    if (bad)
    {
        printf("FAIL: %s: %d pixels with unstable palette index (first 0x%02x)\n",
               name, bad, first_bad);
        failures++;
    }
    // the area beyond 720 in each line must never be touched
    for (int y = 0; y < SCREEN_H; y++)
    {
        for (int x = SCREEN_W; x < BMPPITCH; x++)
        {
            if (vram[y * BMPPITCH + x] != 0xee)
            {
                printf("FAIL: %s: wrote outside 720 px at %d,%d\n", name, x, y);
                failures++;
                return;
            }
        }
    }
}

static void check_palette(const char *name)
{
    check_palette_ex(name, 0);
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static uint8_t prev_vram[sizeof(vram)];

// One frame, as menu_redraw_do() would ask for it.  Returns the
// renderer's return value: 0 = drawn by LVGL, non-zero = classic.
static int frame(const char *dir, const char *name, int full_redraw,
                 int expect_rc)
{
    memcpy(prev_vram, vram, sizeof(vram));
    double t0 = now_ms();
    int rc = renderer->redraw(full_redraw);
    double t1 = now_ms();

    int changed = 0;
    for (size_t i = 0; i < sizeof(vram); i++)
        changed += (vram[i] != prev_vram[i]);

    printf("%-22s rc=%d full=%d  %7.3f ms  %6d px changed\n",
           name, rc, full_redraw, t1 - t0, changed);
    if (rc != expect_rc)
    {
        printf("FAIL: %s: rc %d, expected %d\n", name, rc, expect_rc);
        failures++;
    }
    if (rc == 0)
    {
        // transparent: only with LiveView behind the menu
        check_palette_ex(name, view.lv_transparent_mode);
        save_ppm(dir, name);
    }
    return rc;
}

// An animation frame, as menu_redraw_task calls it when the wait
// from frame_delay() runs out with no redraw pending
// What LVGL marks for redrawing (lv_inv_area(), wrapped by the
// Makefile), and how much it renders, to see what invalidates more than
// what changes.  trace_inv: print each area; inv_px: their total.
static int trace_inv = 0;
static long inv_px = 0;
struct inv_area { int32_t x1, y1, x2, y2; }; // lv_area_t
void __real_lv_inv_area(void *disp, const struct inv_area *area);
void __wrap_lv_inv_area(void *disp, const struct inv_area *area)
{
    if (area != NULL)
    {
        int w = area->x2 - area->x1 + 1;
        int h = area->y2 - area->y1 + 1;
        inv_px += (long)w * h;
        if (trace_inv)
            printf("    inv %3d,%3d %3dx%3d\n", (int)area->x1, (int)area->y1, w, h);
    }
    __real_lv_inv_area(disp, area);
}

static void anim_frame(const char *dir, const char *name)
{
    memcpy(prev_vram, vram, sizeof(vram));
    double t0 = now_ms();
    int next = renderer->animate();
    double t1 = now_ms();
    int changed = 0;
    for (size_t i = 0; i < sizeof(vram); i++)
        changed += (vram[i] != prev_vram[i]);
    printf("%-22s anim, next %4d ms  %7.3f ms  %6d px changed\n",
           name, next, t1 - t0, changed);
    check_palette(name);
    save_ppm(dir, name);
}

extern host_module_info_t host_module_info;

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    out_dir = dir;
    const char *db = getenv("HOST_DOUBLE_BUFFERED");
    host_double_buffered = (db != NULL && db[0] == '1');
    const char *lr = getenv("HOST_LOW_RES");
    host_low_res = (lr != NULL && lr[0] == '1');

    // 0xee marks "never written"; it's not a valid index for us
    memset(vram, 0xee, sizeof(vram));

    build_menus();
    if (host_module_info.init() != 0 || renderer == NULL)
    {
        printf("FAIL: module init\n");
        return 1;
    }

    // menu_open(): open, then the first frame is a full redraw
    renderer->open();

    set_view(m_overlay, NULL, 0);
    frame(dir, "01_overlay", 1, 0);
#ifdef LVGL_UI_PROFILE
    // what a full redraw costs (every menu open), without the first
    // time setup
    {
        char prof_buf[600];
        lvgl_prof_format(prof_buf, sizeof(prof_buf)); // clears
        double t0 = now_ms();
        for (int i = 0; i < 50; i++)
            renderer->redraw(1);
        double t1 = now_ms();
        lvgl_prof_format(prof_buf, sizeof(prof_buf));
        printf("full redraw x50: %.3f ms\n%s\n", t1 - t0, prof_buf);
    }
#endif
    // same state again: nothing should change
    frame(dir, "02_overlay_again", 0, 0);

    select_entry(m_overlay, 1);
    frame(dir, "03_overlay_down", 0, 0);

    select_entry(m_overlay, 4);
    frame(dir, "04_overlay_advice", 0, 0);

    select_entry(m_overlay, 7);
    frame(dir, "05_overlay_not_working", 0, 0);

    // audio meters cover the bottom: warning moves to line 1
    view.audio_meters = 1;
    frame(dir, "05b_audio_meters", 0, 0);
    view.audio_meters = 0;

    select_entry(m_overlay, 2);
    set_view(m_overlay, NULL, 1);
    frame(dir, "06_overlay_edit", 0, 0);

    set_view(m_overlay, m_sub_zebras, 0);
    select_entry(m_sub_zebras, 1);
    frame(dir, "07_submenu", 0, 0);

    set_view(m_overlay, m_sub_zebras, 1);
    frame(dir, "08_submenu_edit", 0, 0);

    set_view(m_debug, NULL, 0);
    select_entry(m_debug, 0);
    frame(dir, "09_debug_top", 0, 0);
    select_entry(m_debug, 12);
    frame(dir, "10_debug_scrolled", 0, 0);
    select_entry(m_debug, 19);
    frame(dir, "11_debug_bottom", 0, 0);

    set_view(m_help, NULL, 0);
    frame(dir, "12_last_tab", 0, 0);

    set_view(m_audio, NULL, 0);
    frame(dir, "13_first_tab", 0, 0);

    // long help (wraps to 2 lines) + help2, long rinfo; seen on a cam
    set_view(m_expo, NULL, 0);
    select_entry(m_expo, 2);
    frame(dir, "13b_long_help_rinfo", 0, 0);
    view.audio_meters = 1;
    frame(dir, "13c_long_help_meters", 0, 0);
    view.audio_meters = 0;

    // help scrolling: the help + help2 above don't fit in 3 lines
    // once there's a warning too; check the scroll position over time
    m_expo->infos[2].warning_level = MENU_WARN_NOT_WORKING;
    m_expo->infos[2].warning = "Shutter speed is automatic - cannot adjust manually.";
    fake_ms = 100000;
    frame(dir, "13d_help_scroll_0s", 0, 0);     // text changed: top
    if (renderer->frame_delay() <= 0)
    {
        printf("FAIL: help scroll: no animation frame requested\n");
        failures++;
    }
    fake_ms += HELP_HOLD_MS + 500;
    anim_frame(dir, "13e_help_scroll_mid");     // part way down
    fake_ms += 10000;
    anim_frame(dir, "13f_help_scroll_bottom");  // held at the bottom
    m_expo->infos[2].warning_level = MENU_WARN_NONE;
    m_expo->infos[2].warning = NULL;

    // selection bar slides between rows, then animations stop
    select_entry(m_expo, 0);
    frame(dir, "13f2_fits_again", 0, 0);
    select_entry(m_expo, 1);
    frame(dir, "13f3_slide_start", 0, 0);
    fake_ms += HIGHLIGHT_MS / 2;
    anim_frame(dir, "13f4_slide_mid");
    fake_ms += HIGHLIGHT_MS;
    anim_frame(dir, "13f5_slide_end");
    if (renderer->frame_delay() > 0)
    {
        printf("FAIL: still asking for frames with nothing animating\n");
        failures++;
    }
    fake_ms = -1;
    select_entry(m_expo, 0);

    // pick lists in edit mode: short one, and a long one (windowed)
    set_view(m_overlay, m_sub_zebras, 1);
    select_entry(m_sub_zebras, 0);
    frame(dir, "13g_pick_short", 0, 0);
    set_view(m_debug, NULL, 1);
    select_entry(m_debug, 4);
    frame(dir, "13h_pick_long", 0, 0);
    set_view(m_debug, NULL, 0);
    frame(dir, "13i_pick_closed", 0, 0);
    select_entry(m_debug, 0);
    select_entry(m_sub_zebras, 1);

    // custom drawn menu: must hand the frame to classic
    set_view(m_file_man, NULL, 0);
    frame(dir, "14_file_man", 0, 1);

    // a page of text (module About page): drawn by us, the body scrolls
    // like the help, the footer stays at the bottom
    set_view(m_modules, m_sub_about, 0);
    fake_ms = 200000;
    frame(dir, "14b_about_page", 0, 0);
    if (renderer->frame_delay() <= 0)
    {
        printf("FAIL: about page: the long body doesn't scroll\n");
        failures++;
    }
    fake_ms += HELP_HOLD_MS + 4000;
    anim_frame(dir, "14c_about_scrolled");
    set_view(m_modules, NULL, 0);
    frame(dir, "14d_page_closed", 0, 0);
    if (renderer->frame_delay() > 0)
    {
        printf("FAIL: page closed, but still asking for frames\n");
        failures++;
    }
#ifdef LVGL_UI_PROFILE
    // what one scroll step of the page costs (1 px steps at 25 px/s)
    {
        set_view(m_modules, m_sub_about, 0);
        fake_ms = 400000;
        renderer->redraw(0);
        fake_ms += HELP_HOLD_MS + 200;
        renderer->animate();
        char prof_buf[600];
        lvgl_prof_format(prof_buf, sizeof(prof_buf)); // clears
        inv_px = 0;
        double t0 = now_ms();
        for (int i = 0; i < 20; i++)
        {
            fake_ms += 40;
            renderer->animate();
        }
        double t1 = now_ms();
        lvgl_prof_format(prof_buf, sizeof(prof_buf));
        printf("about page scroll, 20 frames: %.3f ms, %ld px invalidated\n%s\n",
               t1 - t0, inv_px, prof_buf);
        set_view(m_modules, NULL, 0);
        renderer->redraw(0);
    }
#endif
    fake_ms = -1;

    // LiveView transparent mode (ISO, WB...): only the selected entry,
    // as a card; the rest is transparent and left to others (zebras,
    // the histogram, ML's bars)
    set_view(m_expo, NULL, 0);
    select_entry(m_expo, 1);
    view.lv_transparent_mode = 1;
    frame(dir, "14e_lv_transparent", 0, 0);
    {
        // the card: rows with something drawn in the middle column
        int card_top = -1, card_bottom = -1, drawn = 0;
        for (int y = 0; y < SCREEN_H; y++)
        {
            for (int x = 0; x < SCREEN_W; x++)
                drawn += vram[y * BMPPITCH + x] != 0;
            if (vram[y * BMPPITCH + SCREEN_W / 2] != 0)
            {
                if (card_top < 0)
                    card_top = y;
                card_bottom = y;
            }
        }
        if (card_top < 0 || drawn > SCREEN_W * 2 * 40)
        {
            printf("FAIL: lv transparent: %d px drawn, card %d..%d\n",
                   drawn, card_top, card_bottom);
            failures++;
        }
        else
        {
            // others draw: zebras elsewhere must stay, scribbles over
            // the card must be undone
            static uint8_t card[sizeof(vram)];
            memcpy(card, vram, sizeof(vram));
            int zebra_y = card_bottom + 100;
            for (int y = zebra_y; y < zebra_y + 10; y++)
                memset(vram + y * BMPPITCH, 0x05, SCREEN_W);
            memcpy(card + zebra_y * BMPPITCH, vram + zebra_y * BMPPITCH, 10 * BMPPITCH);
            for (int y = card_top; y <= card_bottom; y++)
                memset(vram + y * BMPPITCH + 20, 0x05, SCREEN_W - 40);
            renderer->redraw(0);
            if (memcmp(card, vram, sizeof(vram)) != 0)
            {
                printf("FAIL: lv transparent: others' drawing wiped, or the card not restored\n");
                failures++;
            }
        }
    }
    m_expo->infos[1].warning_level = MENU_WARN_ADVICE;
    m_expo->infos[1].warning = "Auto ISO in movie mode: set a maximum in Canon menu.";
    frame(dir, "14f_lv_warning", 0, 0);
    m_expo->infos[1].warning_level = MENU_WARN_NONE;
    m_expo->infos[1].warning = NULL;
    view.lv_transparent_mode = 0;
    select_entry(m_expo, 0);
    frame(dir, "14g_lv_closed", 0, 0);
    for (int y = 0; y < SCREEN_H; y++)
    {
        if (memchr(vram + y * BMPPITCH, 0, SCREEN_W) != NULL)
        {
            printf("FAIL: lv transparent closed, still transparent at y %d\n", y);
            failures++;
            break;
        }
    }

    // The first-run warning: a page over the whole screen, no tabs; the
    // first key dismisses it and the menu comes back as it was
    {
        static uint8_t menu_vram[sizeof(vram)];
        memcpy(menu_vram, vram, sizeof(vram));
        static const struct menu_text_page first_run = {
            "Magic Lantern",
            "This is a development snapshot for testing purposes.\n\n"
            "Please report all bugs at www.magiclantern.fm.\n\n"
            "Be careful using it for production work.\n\n"
            "Enjoy!\n\n"
            "(Press any camera button to enter ML settings)",
            "Magic Lantern version: host_test\nGit commit: 0000000\n"
            "Built on 2026-11-30 by host_test.",
        };
        view.page = &first_run;
        frame(dir, "14h_first_run", 0, 0);
        if (memcmp(vram, menu_vram, 40 * BMPPITCH) == 0)
        {
            printf("FAIL: first run page: the tabs are still there\n");
            failures++;
        }
        view.page = NULL;
        frame(dir, "14i_first_run_dismissed", 0, 0);
        if (memcmp(vram, menu_vram, sizeof(vram)) != 0)
        {
            printf("FAIL: first run page dismissed: the menu isn't as before\n");
            failures++;
        }
    }

    // classic drew in between, so core asks for a full redraw
    memset(vram, 0x26, SCREEN_W); // scribble, like classic would
    set_view(m_expo, NULL, 0);
    frame(dir, "15_after_classic", 1, 0);

    // Others draw on the screen behind our back (ML's audio meters, other
    // code drawing while the menu is open).  A menu redraw must notice
    // and restore our frame, even with nothing changed in the menu:
    // double buffered by copying it again, otherwise by redrawing it.
    {
        memcpy(prev_vram, vram, sizeof(vram));
        for (int y = 456; y < 480; y++)
            memset(vram + y * BMPPITCH, 0x05, SCREEN_W); // "meters"
        for (int y = 100; y < 150; y++)
            memset(vram + y * BMPPITCH, 0x02, SCREEN_W); // "clear"
        renderer->redraw(0);
        if (memcmp(prev_vram, vram, sizeof(vram)) != 0)
        {
            printf("FAIL: pixels drawn over the menu not wiped by a redraw\n");
            failures++;
        }

        // Audio meters: their rows are theirs while shown (not wiped),
        // and ours again, redrawn, once they go
        view.audio_meters = 1;
        renderer->redraw(0); // layout changes for the meters
        memcpy(prev_vram, vram, sizeof(vram));
        for (int y = 456; y < 480; y++)
            memset(vram + y * BMPPITCH, 0x05, SCREEN_W);
        renderer->redraw(0);
        if (vram[470 * BMPPITCH + 100] != 0x05)
        {
            printf("FAIL: audio meters wiped while shown\n");
            failures++;
        }
        view.audio_meters = 0;
        renderer->redraw(0);
        if (vram[470 * BMPPITCH + 100] == 0x05)
        {
            printf("FAIL: audio meter rows not redrawn after the meters went\n");
            failures++;
        }
    }

    // help and junkie modes are not handled yet
    view.help_active = 1;
    frame(dir, "16_help", 0, 1);
    view.help_active = 0;

    // Timing: one step down, the most common redraw
    double t0 = now_ms();
    int n = 200;
    for (int i = 0; i < n; i++)
    {
        select_entry(m_overlay, i % 9);
        set_view(m_overlay, NULL, 0);
        renderer->redraw(0);
    }
    double t_step = (now_ms() - t0) / n;
    t0 = now_ms();
    for (int i = 0; i < n; i++)
        renderer->redraw(1);
    double t_full = (now_ms() - t0) / n;
    printf("host timing: step %.3f ms, full redraw %.3f ms\n", t_step, t_full);

    // What one key press invalidates, once nothing animates any more
    {
        set_view(m_overlay, NULL, 0);
        select_entry(m_overlay, 0);
        fake_ms = 300000;
        renderer->redraw(0);
        for (int i = 0; i < 20; i++)
        {
            fake_ms += 100;
            renderer->animate();
        }
        printf("invalidated by one step down:\n");
        trace_inv = 1;
        inv_px = 0;
        select_entry(m_overlay, 1);
        renderer->redraw(0);
        printf("  redraw: %ld px invalidated\n", inv_px);
        for (int i = 0; i < 8 && renderer->frame_delay() > 0; i++)
        {
            inv_px = 0;
            fake_ms += 30;
            renderer->animate();
            printf("  anim frame %d: %ld px invalidated\n", i, inv_px);
        }
        trace_inv = 0;
        fake_ms = -1;
        select_entry(m_overlay, 0);
    }

    // close / reopen, like leaving and entering the ML menu
    renderer->close();
    renderer->open();
    set_view(m_overlay, NULL, 0);
    frame(dir, "17_reopened", 1, 0);
    renderer->close();


    // close() appends one stats line per menu session
    char log_path[512];
    snprintf(log_path, sizeof(log_path), "%s/LVGL_UI.LOG", dir);
    FILE *log = fopen(log_path, "r");
    if (log == NULL)
    {
        printf("FAIL: no stats log written\n");
        failures++;
    }
    else
    {
        char line[1200];
        while (fgets(line, sizeof(line), log))
        {
            printf("log: %s", line);
            // the draw types cut out of the module (lvgl_trim.c) and
            // blends outside palette space must never be needed
            if (!strstr(line, "unused draws 0,") || !strstr(line, "l8 unhandled 0,"))
            {
                printf("FAIL: a cut draw type or an unhandled blend was used\n");
                failures++;
            }
        }
        fclose(log);
    }

    if (asserts_seen)
    {
        printf("FAIL: %d LVGL asserts\n", asserts_seen);
        failures++;
    }
    // ML's own text through the LVGL font backend (lvgl_font.c): the
    // three proportional slots, plain / no background / shadow, over a
    // gray background and over "LiveView" (transparent, index 0)
    for (int i = 2; i <= 4; i++)
    {
        if (slots[i].backend == NULL)
        {
            printf("FAIL: font slot %d not drawn by the LVGL backend\n", i);
            failures++;
        }
    }
    for (int yy = 0; yy < SCREEN_H; yy++)       // gray, then "LiveView"
        memset(vram + yy * BMPPITCH, yy < 300 ? 0x30 : 0x00, SCREEN_W);
    const char *sample = "1/50 f/2.8 12" SYM_DEGREE " 5" SYM_MICRO "s " SYM_PLUSMINUS "1 "
                         SYM_INFTY " 2" SYM_TIMES " " SYM_COPYRIGHT " " SYM_THIN_FBOX " " SYM_WARNING;
    int y = 10;
    int widths[5] = { 0 };
    for (int i = 2; i <= 4; i++)
    {
        uint32_t fs = FONT_DYN(i, COLOR_WHITE, COLOR_BLACK);
        widths[i] = draw_text(fs, 10, y, sample);
        y += slot_height[i] + 6;
        draw_text(FONT_DYN(i, 0x0F, NO_BG_ERASE), 10, y, "No background: yellow, gjpqy");
        y += slot_height[i] + 6;
    }
    y = 310;
    for (int i = 2; i <= 4; i++)
    {
        draw_text(SHADOW_FONT(FONT_DYN(i, COLOR_WHITE, COLOR_BLACK)), 10, y, "Shadow over LiveView: 1/50 ISO 800");
        y += slot_height[i] + 8;
    }
    printf("ml text widths: %d / %d / %d px\n", widths[2], widths[3], widths[4]);
    if (!(widths[2] < widths[3] && widths[3] < widths[4]))
    {
        printf("FAIL: font slots should grow with their size\n");
        failures++;
    }
    check_palette_ex("18_ml_text", 1);
    save_ppm(dir, "18_ml_text");

    host_module_info.deinit();
    if (renderer != NULL)
    {
        printf("FAIL: renderer still registered after deinit\n");
        failures++;
    }
    if (slots[2].backend != NULL)
    {
        printf("FAIL: font backend still installed after deinit\n");
        failures++;
    }

    printf(failures ? "FAILED (%d)\n" : "PASS\n", failures);
    return failures ? 1 : 0;
}
