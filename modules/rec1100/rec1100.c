/* rec1100: the 1100D's RAW video settings, in one menu.
 *
 * PROTOTYPE, LLM-written (Claude).  Design and the evidence for each
 * combination: doc/1100D/REC_PRESETS.md.
 *
 * Choose sensor mode ("Normal", 3x3, or "Crop", 1x1), aspect ratio and
 * format, and record:
 * the module sets mlv_lite (RAW video), crop_rec (Crop mode, Live picture
 * aspect) and the FPS override through the calls Lua's menu.set /
 * menu.get use; their own menus stay as they are.  The menu shows what
 * will be recorded: size, crop factor and data rate.
 *
 * 3x3: the whole sensor, read every third line and column; crop_rec cuts
 * Canon's raw window to the aspect ratio, so Canon's live view shows the
 * recorded picture (not at 29.97: framing preview).  1x1: Canon's x5
 * readout, columns cut by mlv_lite.
 * LiveView goes to x5 by itself (crop_rec applies its mode on the zoom
 * change), x10 is allowed for focusing, the zoom key in x10 goes back to
 * x5 (not to 1x), and a recording started in x10 starts in x5 (mlv_lite
 * would go to 1x).
 *
 * Only on the 1100D 1.0.5 (the sizes are its test results); elsewhere
 * the module does nothing. */

#include <module.h>
#include <dryos.h>
#include <menu.h>
#include <config.h>
#include <bmp.h>
#include <property.h>
#include <propvalues.h>
#include <raw.h>
#include "../raw_video/mlv_rec/mlv.h"
#include "../raw_video/mlv_rec/mlv_rec_interface.h"

extern void set_lv_zoom(int zoom);
extern int liveview_display_idle();

/* indexes in mlv_lite's and crop_rec's choice lists (mlv_lite.c,
 * crop_rec.c crop_choices_1100d) */
#define ASPECT_2_67_1       3
#define ASPECT_2_39_1       5
#define ASPECT_16_9         10
#define ASPECT_3_2          12
#define ASPECT_4_3          13
#define ASPECT_1_1          16      /* taller than every frame: the height is the frame's */
#define PREVIEW_REALTIME    1       /* Canon's live view */
#define PREVIEW_FRAMING     2
#define CROP_OFF            0
#define CROP_X5_FPS         1
#define CROP_X5_WIDE        2
#define LIVE_OFF            0       /* "Live picture aspect" in Crop mode's submenu */

#define SENSOR_3X3          0
#define SENSOR_1X1          1

/* sensor pixel pitch: 22.2 mm over 4272 columns */
#define PITCH_NM            5197
/* diagonal of a 36 x 24 mm frame */
#define FULL_FRAME_DIAG_UM  43267

/* what the card takes: 38 MB/s recorded without gaps, 43 did not (M10-1353) */
#define CARD_KB_S           38000

struct format
{
    int index;          /* "Data format" index */
    int bpp;
    int lossless;
    int bits;           /* per pixel in the file, about: lossless 9.17 at
                           14-bit, 5.12 at 10-bit, about 6.5 at 12-bit
                           (T3-M39, offline) */
};

static const char * const format_names[] =
{
    "14bit lossless", "12bit lossless", "10bit lossless",
    "14bit uncompressed", "12bit uncompressed", "10bit uncompressed",
};

/* the 1100D's "11...8-bit lossless" is always 10-bit (live_bpp) */
static const struct format formats[COUNT(format_names)] =
{
    { 3, 14, 1, 9 }, { 4, 12, 1, 7 }, { 5, 10, 1, 5 },
    { 0, 14, 0, 14 }, { 1, 12, 0, 12 }, { 2, 10, 0, 10 },
};
#define FORMAT_10BIT_LOSSLESS   2
#define FORMATS_LOSSLESS        3       /* uncompressed: + 3 */

struct aspect
{
    int live;           /* 3x3: "Live picture aspect" index */
    int w3, h3;         /* 3x3 size: crop_rec's window (crop_rec.c live1x_cfgs) */
    int w1;             /* 1x1 width, 716 lines */
    int crop1;          /* 1x1 "Crop mode" */
};

/* the last two are the whole width of an x5 readout, 1x1 only */
static const char * const aspect_names[] =
    { "4:3", "3:2", "16:9", "2.39:1", "2.76:1", "Full 3:1", "Wide 3.5:1" };
#define ASPECT_INDEX_16_9   2
#define ASPECT_INDEX_FULL   5
#define ASPECT_INDEX_WIDE   6
#define ASPECTS_3X3         5

static const struct aspect aspects[COUNT(aspect_names)] =
{
    { 2, 1264, 948,  960, CROP_X5_FPS },
    { 1, 1424, 950, 1072, CROP_X5_FPS },
    { 3, 1424, 800, 1280, CROP_X5_FPS },
    { 4, 1424, 596, 1712, CROP_X5_FPS },
    { 5, 1424, 516, 1976, CROP_X5_FPS },
    { 0,    0,   0, 2160, CROP_X5_FPS },
    { 0,    0,   0, 2536, CROP_X5_WIDE },   /* 25 fps only, black screen */
};

/* what a choice sets and records */
struct rec_target
{
    int format;         /* index in formats[] */
    int res_index;      /* "Resolution" choice */
    int res_fine;       /* raw.res_x_fine */
    int aspect;         /* "Aspect ratio" index */
    int preview;        /* "Preview" index */
    int crop;           /* "Crop mode" index */
    int live;           /* "Live picture aspect" index */
    int width, height;
};

/* mlv_lite's widths (resolution_presets_x), the ones used here */
static const char * const res_names[] =
    { "640", "960", "1280", "1600", "1920", "2240" };
static const int res_widths[] = { 640, 960, 1280, 1600, 1920, 2240 };

static CONFIG_INT("rec1100.sensor", rec_sensor, SENSOR_3X3);
static CONFIG_INT("rec1100.ratio", rec_ratio, 1);
static CONFIG_INT("rec1100.depth", rec_depth, FORMAT_10BIT_LOSSLESS);
/* 1x1: ML's framing preview even where Canon's x5 view runs (mlv_lite) */
static CONFIG_INT("rec1100.framing", rec_framing, 0);

static int rec_cam_ok = 0;
static volatile int rec_apply_request = 0;
static volatile int rec_zoom_pending = 0;       /* once the menu is closed */
static volatile int rec_zoom_request = 0;       /* 0, or 5 */
static char rec_result[32] = "";

/* Canon's frame rate (Setup menu, Video system), in 1/1000 fps */
static int rec_fps_x1000()
{
    return video_mode_fps == 30 ? 29970 : 25000;
}

static const char * rec_fps_name()
{
    return video_mode_fps == 25 ? "25 fps" : video_mode_fps == 30 ? "29.97 fps" : "? fps";
}

/* the chosen aspect, as this mode and rate allow it */
static int rec_ratio_used(int fps)
{
    int ratio = COERCE(rec_ratio, 0, COUNT(aspects) - 1);
    if (rec_sensor != SENSOR_1X1)
    {
        return MIN(ratio, ASPECTS_3X3 - 1);
    }
    /* the x5 wide readout: 25 fps only (M10-1536) */
    return ratio == ASPECT_INDEX_WIDE && fps == 30 ? ASPECT_INDEX_FULL : ratio;
}

/* the format used.  Lossless only instead of uncompressed: the x5 wide
 * readout (not made for it), and 3x3 4:3 and 3:2 at 29.97, which would
 * need over 45 MB/s (1424x948 ended in Canon's Evf assert, M09-1316) */
static int rec_format_used(int fps)
{
    int f = COERCE(rec_depth, 0, COUNT(formats) - 1);
    if (!formats[f].lossless)
    {
        int ratio = rec_ratio_used(fps);
        if ((rec_sensor == SENSOR_1X1 && ratio == ASPECT_INDEX_WIDE)
            || (rec_sensor != SENSOR_1X1 && fps == 30 && ratio < ASPECT_INDEX_16_9))
        {
            f -= FORMATS_LOSSLESS;
        }
    }
    return f;
}

static void rec_set_width(struct rec_target * t, int width)
{
    t->res_index = 0;
    for (int i = 1; i < COUNT(res_widths); i++)
    {
        if (res_widths[i] <= width)
        {
            t->res_index = i;
        }
    }
    t->res_fine = width - res_widths[t->res_index];
}

/* the height mlv_lite records (calc_res_y): even, and uncompressed frames
 * a multiple of 16 bytes */
static int rec_height(int width, const struct format * f, int height)
{
    if (f->lossless)
    {
        return height & ~1;
    }
    switch (width * f->bpp / 8 % 8)
    {
        case 0:  return height & ~1;
        case 4:  return height & ~3;
        case 2:
        case 6:  return height & ~7;
        default: return height & ~15;
    }
}

static void rec_get_target(struct rec_target * t, int fps)
{
    int ratio = rec_ratio_used(fps);
    const struct aspect * a = &aspects[ratio];

    t->format = rec_format_used(fps);
    const struct format * f = &formats[t->format];
    t->aspect = ASPECT_1_1;

    if (rec_sensor == SENSOR_1X1)
    {
        t->width = a->w1;
        t->height = rec_height(a->w1, f, 716);
        rec_set_width(t, a->w1);
        t->preview = PREVIEW_FRAMING;
        t->crop = a->crop1;
        t->live = LIVE_OFF;
        return;
    }

    t->preview = PREVIEW_REALTIME;
    t->crop = CROP_OFF;
    t->live = a->live;
    t->width = a->w3;
    t->height = rec_height(a->w3, f, a->h3);
    rec_set_width(t, 1600);     /* mlv_lite clamps to the frame */

    /* crop_rec refuses its cut windows at 29.97 (T3-M102): mlv_lite cuts
     * Canon's whole window instead, with its framing preview.  It has no
     * 2.76:1; 2.67:1 is the nearest */
    if (fps == 30)
    {
        static const int aspect30[ASPECTS_3X3] =
            { ASPECT_4_3, ASPECT_3_2, ASPECT_16_9, ASPECT_2_39_1, ASPECT_2_67_1 };
        t->live = LIVE_OFF;
        t->preview = PREVIEW_FRAMING;
        t->aspect = aspect30[ratio];
        rec_set_width(t, a->w3);
        if (ratio == ASPECTS_3X3 - 1)
        {
            t->height = rec_height(a->w3, f, a->w3 * 3 / 8 + 1);
        }
    }

    /* 1424x800 uncompressed at 29.97 would need 42.7 MB/s even at 10-bit:
     * 1280x720 of Canon's own window, as tested (M09-1450) */
    if (!f->lossless && fps == 30 && ratio == ASPECT_INDEX_16_9)
    {
        t->live = LIVE_OFF;
        t->aspect = ASPECT_16_9;
        t->width = 1280;
        t->height = 720;
        rec_set_width(t, 1280);
    }
}

/* about, in kB/s (1000 bytes) */
static int rec_data_rate(const struct rec_target * t)
{
    int kb_per_frame = t->width * t->height / 100 * formats[t->format].bits / 80;
    return kb_per_frame * (rec_fps_x1000() / 10) / 100;
}

static uint32_t rec_isqrt(uint32_t v)
{
    uint32_t r = 0;
    for (uint32_t bit = 1u << 15; bit; bit >>= 1)
    {
        if ((r + bit) * (r + bit) <= v)
        {
            r += bit;
        }
    }
    return r;
}

/* against a 36 x 24 mm frame, by the diagonal, x100 */
static int rec_crop_factor(const struct rec_target * t)
{
    int step = rec_sensor == SENSOR_1X1 ? 1 : 3;
    uint32_t w = t->width  * step * PITCH_NM / 1000;     /* um */
    uint32_t h = t->height * step * PITCH_NM / 1000;
    return FULL_FRAME_DIAG_UM * 100 / MAX(rec_isqrt(w * w + h * h), 1);
}

static int rec_get(const char *menu, const char *entry)
{
    return menu_get_value_from_script(menu, entry);
}

/* the current settings are the ones the choice sets at this rate.  Index
 * reads only (no menu_sem: called from the menu's update) */
static int rec_matches(int fps)
{
    struct rec_target t;
    rec_get_target(&t, fps);
    return rec_get("Movie", "RAW video") == 1
        && rec_get("Movie", "FPS override") == 0
        && rec_get("RAW video", "Data format") == formats[t.format].index
        && rec_get("RAW video", "Aspect ratio") == t.aspect
        && rec_get("RAW video", "Preview") == t.preview
        && rec_get("RAW video", "Resolution") == t.res_index
        && get_config_var("raw.res_x_fine") == t.res_fine
        && rec_get("Movie", "Crop mode") == t.crop
        && rec_get("Crop mode", "Live picture aspect") == t.live
        && (t.crop == CROP_OFF || rec_get("Crop mode", "Exact frame rate") == 1);
}

/* the x5 guard is on while crop_rec has an x5 mode and RAW video is on */
static int rec_x5_guard()
{
    return rec_cam_ok && lv && is_movie_mode()
        && rec_get("Movie", "RAW video") == 1
        && rec_get("Movie", "Crop mode") > CROP_OFF;
}

/* Runs in rec_task: the script setters take menu_sem, so never from a
 * menu callback.  Returns 0, or the entry that could not be set. */
static const char * rec_apply(const struct rec_target *t)
{
    if (menu_set_value_from_script("Movie", "RAW video", 1) != 1)
        return "RAW video";
    if (menu_set_value_from_script("RAW video", "Data format",
            formats[t->format].index) != 1)
        return "Data format";
    if (menu_set_str_value_from_script("RAW video", "Resolution",
            (char *) res_names[t->res_index], INT_MIN) != 1)
        return "Resolution";
    /* mlv_lite's width step has no menu entry; after Resolution, which
     * clears it */
    set_config_var("raw.res_x_fine", t->res_fine);
    if (menu_set_value_from_script("RAW video", "Aspect ratio", t->aspect) != 1)
        return "Aspect ratio";
    if (menu_set_value_from_script("RAW video", "Preview", t->preview) != 1)
        return "Preview";
    if (menu_set_str_value_from_script("Movie", "FPS override", "OFF", INT_MIN) != 1)
        return "FPS override";
    if (menu_set_value_from_script("Movie", "Crop mode", t->crop) != 1)
        return "Crop mode";
    if (menu_set_value_from_script("Crop mode", "Live picture aspect", t->live) != 1)
        return "Live picture aspect";
    if (t->crop != CROP_OFF
        && menu_set_value_from_script("Crop mode", "Exact frame rate", 1) != 1)
        return "Exact frame rate";
    return NULL;
}

/* zoom changes are what make crop_rec apply its mode (PROP_LV_DISPSIZE):
 * an x5 mode chosen while in x5 goes through 1x once */
static void rec_apply_zoom(const struct rec_target *t)
{
    if (!lv || RECORDING)
    {
        return;
    }
    if (t->crop != CROP_OFF)
    {
        if (lv_dispsize != 1)
        {
            set_lv_zoom(1);
            msleep(500);
        }
        set_lv_zoom(5);
    }
    else if (lv_dispsize != 1)
    {
        set_lv_zoom(1);
    }
}

static void rec_do_apply()
{
    struct rec_target t;
    int fps = video_mode_fps;
    rec_get_target(&t, fps);
    const char *bad = rec_apply(&t);
    if (bad)
    {
        snprintf(rec_result, sizeof(rec_result), "%s not set", bad);
        return;
    }
    rec_result[0] = 0;
    rec_zoom_pending = 1;
}

static void rec_task()
{
    int one_x_since = 0;
    int last_check = 0;
    int seen_fps = 0;       /* Canon's frame rate, last looked at */
    TASK_LOOP
    {
        msleep(100);

        /* settings at once, so the menu shows them applied; the zoom
         * change once the menu is closed */
        if (rec_apply_request && !RECORDING)
        {
            rec_apply_request = 0;
            rec_do_apply();
            continue;
        }

        if (rec_zoom_pending && !gui_menu_shown())
        {
            struct rec_target z;
            rec_zoom_pending = 0;
            rec_get_target(&z, video_mode_fps);
            rec_apply_zoom(&z);
            continue;
        }

        if (RECORDING || gui_menu_shown() || !lv || !liveview_display_idle())
        {
            one_x_since = 0;
            continue;
        }

        /* the settings saved are the other frame rate's (Canon's video
         * system changed, maybe with a power cycle in between), and the
         * choice means other ones at this rate: set them, without
         * asking.  Full-size uncompressed at 29.97 crashed Canon's Evf */
        int t = get_ms_clock();
        if (t - last_check > 1000)
        {
            last_check = t;
            int fps = video_mode_fps;
            if (fps != seen_fps)
            {
                seen_fps = fps;
                if (!rec_matches(fps) && rec_matches(fps == 30 ? 25 : 30))
                {
                    rec_do_apply();
                    continue;
                }
            }
        }

        if (!rec_x5_guard())
        {
            one_x_since = 0;
            continue;
        }

        if (rec_zoom_request == 5)
        {
            rec_zoom_request = 0;
            set_lv_zoom(5);
            continue;
        }

        /* back to x5 after half a second in 1x (LiveView entered, or the
         * zoom key cycled past x10) */
        if (lv_dispsize == 1)
        {
            if (!one_x_since)
            {
                one_x_since = t;
            }
            else if (t - one_x_since > 500)
            {
                set_lv_zoom(5);
                one_x_since = 0;
            }
        }
        else
        {
            one_x_since = 0;
        }
    }
}

/* In an x5 mode the zoom key in x10 goes to x5, not to 1x. */
static unsigned int rec_keypress_cbr(unsigned int key)
{
    if (key == MODULE_KEY_PRESS_ZOOMIN && lv_dispsize == 10
        && !RECORDING && rec_x5_guard())
    {
        rec_zoom_request = 5;
        return 0;
    }
    return 1;
}

/* mlv_lite, raw_rec_task, before it allocates buffers or touches
 * LiveView, and before it marks the recording as started (set_lv_zoom
 * refuses while RECORDING): mlv_lite takes x10 as focusing and goes to
 * 1x, which in an x5 mode would leave the 1:1 crop. */
static void rec_preparing_cbr(uint32_t event, void *ctx, mlv_hdr_t *hdr)
{
    if (rec_x5_guard() && lv_dispsize != 5)
    {
        set_lv_zoom(5);
        for (int i = 0; i < 30 && lv_dispsize != 5; i++)
        {
            msleep(100);
        }
        /* crop_rec's x5 setup and raw.c's new geometry: a few frames */
        msleep(1000);
    }
}

/* a change applies by itself */
static MENU_SELECT_FUNC(rec_choice_select)
{
    int * value = priv;
    int count = value == &rec_depth ? COUNT(formats)
        : value == &rec_ratio
            ? (rec_sensor == SENSOR_1X1 ? COUNT(aspects) : ASPECTS_3X3)
            : 2;
    *value = MOD(MIN(*value, count - 1) + delta, count);
    /* the full-width aspects are 1x1 only */
    if (value == &rec_sensor && rec_sensor == SENSOR_3X3)
    {
        rec_ratio = MIN(rec_ratio, ASPECTS_3X3 - 1);
    }
    rec_apply_request = 1;
}

static MENU_UPDATE_FUNC(rec_ratio_update)
{
    entry->max = (rec_sensor == SENSOR_1X1 ? COUNT(aspects) : ASPECTS_3X3) - 1;
    if (rec_sensor != SENSOR_1X1 && video_mode_fps == 30)
    {
        MENU_SET_WARNING(MENU_WARN_ADVICE,
            "29.97 fps: grey framing preview, no live view.");
    }
    if (rec_sensor == SENSOR_1X1 && rec_ratio == ASPECT_INDEX_WIDE)
    {
        MENU_SET_WARNING(MENU_WARN_ADVICE, video_mode_fps == 30
            ? "Wide is 25 fps only: recording Full."
            : "Black screen while recording. Exposure 1/250 or longer.");
    }
}

static MENU_SELECT_FUNC(rec_framing_select)
{
    if (rec_sensor == SENSOR_1X1)
    {
        rec_framing = !rec_framing;
    }
}

static MENU_UPDATE_FUNC(rec_framing_update)
{
    if (rec_sensor != SENSOR_1X1)
    {
        MENU_SET_ENABLED(0);
        MENU_SET_WARNING(MENU_WARN_NOT_WORKING, "For Crop mode only.");
    }
    else if (!rec_framing && aspects[rec_ratio_used(video_mode_fps)].w1 < 1712)
    {
        MENU_SET_WARNING(MENU_WARN_ADVICE,
            "16:9 and squarer always show the framing preview.");
    }
}

static MENU_SELECT_FUNC(rec_apply_select)
{
    rec_apply_request = 1;
}

static MENU_UPDATE_FUNC(rec_main_update)
{
    if (!rec_cam_ok)
    {
        return;
    }
    struct rec_target t;
    rec_get_target(&t, video_mode_fps);
    MENU_SET_VALUE("%dx%d, %s", t.width, t.height, rec_fps_name());
}

static MENU_UPDATE_FUNC(rec_format_update)
{
    if (rec_format_used(video_mode_fps) != rec_depth)
    {
        MENU_SET_WARNING(MENU_WARN_ADVICE,
            "This size records lossless: see Recorded as.");
    }
}

static MENU_UPDATE_FUNC(rec_size_update)
{
    struct rec_target t;
    rec_get_target(&t, video_mode_fps);
    MENU_SET_VALUE("%dx%d", t.width, t.height);
}

/* its own row: size and format in one do not fit the value column */
static MENU_UPDATE_FUNC(rec_as_update)
{
    struct rec_target t;
    rec_get_target(&t, video_mode_fps);
    MENU_SET_VALUE("%s", format_names[t.format]);
}

static MENU_UPDATE_FUNC(rec_crop_update)
{
    struct rec_target t;
    rec_get_target(&t, video_mode_fps);
    int c = rec_crop_factor(&t);
    MENU_SET_VALUE("%d.%02dx", c / 100, c % 100);
}

static MENU_UPDATE_FUNC(rec_rate_update)
{
    struct rec_target t;
    rec_get_target(&t, video_mode_fps);
    int kb = rec_data_rate(&t);
    MENU_SET_VALUE("%s%d.%d MB/s%s",
        formats[t.format].lossless ? "~" : "", kb / 1000, kb % 1000 / 100,
        kb > CARD_KB_S ? ", short" : "");
}

static MENU_UPDATE_FUNC(rec_apply_update)
{
    if (rec_result[0])
    {
        MENU_SET_VALUE("%s", rec_result);
    }
    else
    {
        MENU_SET_VALUE("%s",
            rec_matches(video_mode_fps) ? "applied" : "press SET to apply");
    }
}

static struct menu_entry rec_menu[] =
{
    {
        .name = "1100D recording",
        .update = rec_main_update,
        .select = menu_open_submenu,
        .help = "Mode, aspect ratio and format; shows what gets recorded.",
        .help2 = "Sets RAW video, Crop mode and FPS override for you.",
        .depends_on = DEP_MOVIE_MODE,
        .submenu_width = 720,
        .children = (struct menu_entry[])
        {
            {
                .name = "Mode",
                .priv = &rec_sensor,
                .max = 1,
                .choices = CHOICES("Normal", "Crop"),
                .select = rec_choice_select,
                .help = "Normal: whole sensor. Crop: x5 sensor crop, sharper.",
            },
            {
                .name = "Aspect ratio",
                .priv = &rec_ratio,
                .max = COUNT(aspects) - 1,
                .choices = CHOICES("4:3", "3:2", "16:9", "2.39:1", "2.76:1",
                                   "Full 3:1", "Wide 3.5:1"),
                .select = rec_choice_select,
                .update = rec_ratio_update,
                .help = "Shape of the picture. Full and Wide: all of x5's width.",
            },
            {
                .name = "Format",
                .priv = &rec_depth,
                .max = COUNT(formats) - 1,
                .choices = CHOICES("14bit lossless", "12bit lossless",
                                   "10bit lossless", "14bit uncompressed",
                                   "12bit uncompressed", "10bit uncompressed"),
                .select = rec_choice_select,
                .update = rec_format_update,
                .help = "Lossless: smaller files. Uncompressed: larger.",
            },
            {
                .name = "Keep framing preview",
                .priv = &rec_framing,
                .max = 1,
                .select = rec_framing_select,
                .update = rec_framing_update,
                .help = "Crop recording: grey preview of the exact frame.",
                .help2 = "OFF: Canon's colour view, on 2.39:1 and wider only.",
            },
            {
                .name = "Records",
                .update = rec_size_update,
                .icon_type = IT_TEXT,
            },
            {
                .name = "Recorded as",
                .update = rec_as_update,
                .icon_type = IT_TEXT,
            },
            {
                .name = "Crop factor",
                .update = rec_crop_update,
                .icon_type = IT_TEXT,
            },
            {
                .name = "Data rate",
                .update = rec_rate_update,
                .icon_type = IT_TEXT,
            },
            {
                .name = "Settings",
                .select = rec_apply_select,
                .update = rec_apply_update,
                .help = "Choices apply by themselves. SET applies them again,",
                .help2 = "after a change in the RAW video or Crop mode menus.",
            },
            MENU_EOL,
        },
    },
};

static unsigned int rec_init()
{
    rec_cam_ok = is_camera("1100D", "1.0.5");
    if (!rec_cam_ok)
    {
        return 0;
    }
    menu_add("Movie", rec_menu, COUNT(rec_menu));
    mlv_rec_register_cbr(MLV_REC_EVENT_PREPARING, rec_preparing_cbr, NULL);
    task_create("rec1100", 0x1e, 0x1000, rec_task, 0);
    return 0;
}

static unsigned int rec_deinit()
{
    return 0;
}

MODULE_INFO_START()
    MODULE_INIT(rec_init)
    MODULE_DEINIT(rec_deinit)
MODULE_INFO_END()

MODULE_CBRS_START()
    MODULE_CBR(CBR_KEYPRESS, rec_keypress_cbr, 0)
MODULE_CBRS_END()

MODULE_CONFIGS_START()
    MODULE_CONFIG(rec_sensor)
    MODULE_CONFIG(rec_ratio)
    MODULE_CONFIG(rec_depth)
    MODULE_CONFIG(rec_framing)
MODULE_CONFIGS_END()
