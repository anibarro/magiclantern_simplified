/* rec1100: the 1100D's working RAW video modes, in one menu.
 *
 * PROTOTYPE, LLM-written (Claude).  Design and the evidence for each
 * mode: doc/1100D/REC_PRESETS.md.
 *
 * Pick a mode and record: the module sets mlv_lite (RAW video), crop_rec
 * (Crop mode, Live full picture) and the FPS override through the calls
 * Lua's menu.set / menu.get use; their own menus stay as they are.
 * Only the modes that
 * work at Canon's current frame rate are listed.
 *
 * x5 modes: LiveView goes to x5 by itself (crop_rec applies its mode on
 * the zoom change), x10 is allowed for focusing, the zoom key in x10
 * goes back to x5 (not to 1x), and a recording started in x10 starts in
 * x5 (mlv_lite would go to 1x).
 *
 * Only on the 1100D 1.0.5 (the modes are its test results); elsewhere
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
#define FMT_10BIT           2       /* "10-bit" (uncompressed) */
#define FMT_LOSSLESS_8_11   5       /* "11...8-bit lossless": 10-bit on the 1100D (live_bpp) */
#define ASPECT_16_9         10
#define ASPECT_3_2          12
#define PREVIEW_REALTIME    1
#define PREVIEW_FRAMING     2
#define CROP_OFF            0
#define CROP_X5_FPS         1
#define CROP_X5_WIDE        2
#define LIVE_OFF            0       /* "Live full picture" in Crop mode's submenu */
#define LIVE_ON             1

/* frame rates a mode works at */
#define AT_25   1
#define AT_30   2

struct rec_mode
{
    const char *name;       /* the size it records, and the format */
    const char *help;
    int works_at;           /* AT_25 | AT_30 */
    int format;             /* "Data format" index */
    const char *res;        /* "Resolution" choice, set by name */
    int res_index;          /* its index in mlv_lite's list */
    int aspect;             /* "Aspect ratio" index */
    int preview;            /* "Preview" index */
    int crop;               /* "Crop mode" index */
    int fallback;           /* mode to use where this one does not work */
    int live;               /* "Live full picture" index */
};

/* T3-M71 (2026-12-09): 3056x716 (x5 wide) recorded garbage at 25 fps
 * (values below black, rows uneven) and does not start at 29.97: not
 * listed.  1424x800 uncompressed at 25: 341 frames, no gaps (M09-1514);
 * at 29.97 it would need 42.7 MB/s, not tried.  1424x948 uncompressed at 29.97 ended in Canon's Evf assert
 * twice (M09-1316, M09-1452), and lossless clips after it were broken:
 * 25 fps only.
 * 2536x716 (x5 wide) at 29.97: broken picture with short exposures
 * (M10-1536, 1/250), see x5_get_timing in crop_rec.c: 25 fps only. */
static const struct rec_mode modes[] =
{
    {
        "2160x716 / 10bit lossless",
        "1:1 crop (x5), continuous. Canon's colour view. x10 for focusing.",
        AT_25 | AT_30,
        FMT_LOSSLESS_8_11, "2240", 5, ASPECT_16_9, PREVIEW_FRAMING, CROP_X5_FPS, 0, LIVE_OFF,
    },
    {
        "1424x950 / 10bit lossless",
        "Whole picture, continuous. Canon's colour view.",
        AT_25,
        FMT_LOSSLESS_8_11, "1600", 3, ASPECT_3_2, PREVIEW_REALTIME, CROP_OFF, 6, LIVE_ON,
    },
    {
        "1424x948 / 10bit",
        "Whole picture, real-time preview. Clips of a few seconds.",
        AT_25,
        FMT_10BIT, "1600", 3, ASPECT_3_2, PREVIEW_REALTIME, CROP_OFF, 3, LIVE_OFF,
    },
    {
        "1280x720 / 10bit",
        "Real-time colour preview.",
        AT_25 | AT_30,
        FMT_10BIT, "1280", 2, ASPECT_16_9, PREVIEW_REALTIME, CROP_OFF, 3, LIVE_OFF,
    },
    /* added after the others: rec1100.mode keeps its meaning */
    {
        "1424x800 / 10bit",
        "Whole width, 16:9, real-time preview. 35.6 MB/s.",
        AT_25,
        FMT_10BIT, "1600", 3, ASPECT_16_9, PREVIEW_REALTIME, CROP_OFF, 3, LIVE_OFF,
    },
    {
        "2536x716 / 10bit lossless",
        "Wide 1:1 crop (x5). Framing preview; black while recording.",
        AT_25,
        FMT_LOSSLESS_8_11, "2560", 6, ASPECT_16_9, PREVIEW_FRAMING, CROP_X5_WIDE, 0, LIVE_OFF,
    },
    /* "Live full picture" is tried at 25 fps only */
    {
        "1424x950 / 10bit lossless",
        "Whole picture, continuous. Framing preview, not real-time.",
        AT_30,
        FMT_LOSSLESS_8_11, "1600", 3, ASPECT_3_2, PREVIEW_FRAMING, CROP_OFF, 6, LIVE_OFF,
    },
};

/* the order the menu lists them in: by size */
static const int modes_order[] = { 5, 0, 1, 6, 2, 4, 3 };

/* the chosen mode, an index in modes[] */
static CONFIG_INT("rec1100.mode", rec_mode_id, 0);

/* the list the menu shows: the modes that work at the current rate */
static const char *rec_choices[COUNT(modes)];
static int rec_list[COUNT(modes)];
static int rec_list_len = 0;
static int rec_list_fps = -1;
static int rec_mode_pos = 0;        /* the menu's index in rec_list */

static int rec_cam_ok = 0;
static volatile int rec_apply_request = 0;
static volatile int rec_zoom_request = 0;       /* 0, or 5 */
static char rec_result[32] = "";

/* Canon's frame rate (Setup menu, Video system) */
static int rec_fps_bit()
{
    return video_mode_fps == 25 ? AT_25 : video_mode_fps == 30 ? AT_30 : 0;
}

static const char * rec_fps_name()
{
    return video_mode_fps == 25 ? "25 fps" : video_mode_fps == 30 ? "29.97 fps" : "? fps";
}

static int rec_works_now(int id)
{
    /* rate not known yet (no movie mode property): list everything */
    int f = rec_fps_bit();
    return !f || (modes[id].works_at & f);
}

/* a chosen mode that does not work at this rate becomes its fallback */
static int rec_usable_id(int id)
{
    id = COERCE(id, 0, COUNT(modes) - 1);
    return rec_works_now(id) ? id : modes[id].fallback;
}

static void rec_build_list()
{
    if (rec_list_fps == video_mode_fps && rec_list_len)
    {
        return;
    }
    rec_list_len = 0;
    for (int k = 0; k < COUNT(modes_order); k++)
    {
        int i = modes_order[k];
        if (rec_works_now(i))
        {
            rec_list[rec_list_len] = i;
            rec_choices[rec_list_len] = modes[i].name;
            rec_list_len++;
        }
    }
    rec_list_fps = video_mode_fps;
}

static int rec_get(const char *menu, const char *entry)
{
    return menu_get_value_from_script(menu, entry);
}

/* the mode the current settings match, or -1.  Index reads only (no
 * menu_sem: called from the menu's update).  mlv_lite's fine width step
 * (raw.res_x_fine) has no menu entry of its own and is not seen. */
static int rec_current_mode()
{
    if (rec_get("Movie", "RAW video") != 1 || rec_get("Movie", "FPS override") != 0)
    {
        return -1;
    }
    int format = rec_get("RAW video", "Data format");
    int aspect = rec_get("RAW video", "Aspect ratio");
    int preview = rec_get("RAW video", "Preview");
    int res = rec_get("RAW video", "Resolution");
    int crop = rec_get("Movie", "Crop mode");
    int exact = rec_get("Crop mode", "Exact frame rate");
    int live = rec_get("Crop mode", "Live full picture");

    for (int i = 0; i < COUNT(modes); i++)
    {
        const struct rec_mode *m = &modes[i];
        if (format == m->format && aspect == m->aspect && preview == m->preview
            && crop == m->crop && (crop == CROP_OFF || exact == 1)
            && res == m->res_index && live == m->live)
        {
            return i;
        }
    }
    return -1;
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
static const char * rec_apply(const struct rec_mode *m)
{
    if (menu_set_value_from_script("Movie", "RAW video", 1) != 1)
        return "RAW video";
    if (menu_set_value_from_script("RAW video", "Data format", m->format) != 1)
        return "Data format";
    if (menu_set_str_value_from_script("RAW video", "Resolution", (char *) m->res, INT_MIN) != 1)
        return "Resolution";
    if (menu_set_value_from_script("RAW video", "Aspect ratio", m->aspect) != 1)
        return "Aspect ratio";
    if (menu_set_value_from_script("RAW video", "Preview", m->preview) != 1)
        return "Preview";
    if (menu_set_str_value_from_script("Movie", "FPS override", "OFF", INT_MIN) != 1)
        return "FPS override";
    if (menu_set_value_from_script("Movie", "Crop mode", m->crop) != 1)
        return "Crop mode";
    if (menu_set_value_from_script("Crop mode", "Live full picture", m->live) != 1)
        return "Live full picture";
    if (m->crop != CROP_OFF
        && menu_set_value_from_script("Crop mode", "Exact frame rate", 1) != 1)
        return "Exact frame rate";
    return NULL;
}

/* zoom changes are what make crop_rec apply its mode (PROP_LV_DISPSIZE):
 * an x5 mode chosen while in x5 goes through 1x once */
static void rec_apply_zoom(const struct rec_mode *m)
{
    if (!lv || RECORDING)
    {
        return;
    }
    if (m->crop != CROP_OFF)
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
    rec_mode_id = rec_usable_id(rec_mode_id);
    const struct rec_mode *m = &modes[rec_mode_id];
    const char *bad = rec_apply(m);
    if (bad)
    {
        snprintf(rec_result, sizeof(rec_result), "%s not set", bad);
        return;
    }
    rec_result[0] = 0;
    rec_apply_zoom(m);
}

static void rec_task()
{
    int one_x_since = 0;
    int last_check = 0;
    TASK_LOOP
    {
        msleep(100);

        if (rec_apply_request)
        {
            /* applied once the menu is closed (the zoom needs it); a
             * mode changed several times is applied once */
            if (gui_menu_shown())
            {
                continue;
            }
            rec_apply_request = 0;
            rec_do_apply();
            continue;
        }

        if (RECORDING || gui_menu_shown() || !lv || !liveview_display_idle())
        {
            one_x_since = 0;
            continue;
        }

        /* Canon's frame rate changed to one where the active mode does
         * not work: its fallback, without asking */
        int t = get_ms_clock();
        if (t - last_check > 1000)
        {
            last_check = t;
            int cur = rec_current_mode();
            if (cur >= 0 && !rec_works_now(cur))
            {
                rec_mode_id = cur;
                rec_do_apply();
                continue;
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

/* the menu's position follows the chosen mode */
static void rec_sync_pos()
{
    rec_build_list();
    int id = rec_usable_id(rec_mode_id);
    rec_mode_pos = 0;
    for (int i = 0; i < rec_list_len; i++)
    {
        if (rec_list[i] == id)
        {
            rec_mode_pos = i;
        }
    }
}

static MENU_SELECT_FUNC(rec_mode_select)
{
    rec_sync_pos();
    if (rec_list_len == 0)
    {
        return;
    }
    rec_mode_pos = MOD(rec_mode_pos + delta, rec_list_len);
    rec_mode_id = rec_list[rec_mode_pos];
    rec_apply_request = 1;
}

static MENU_SELECT_FUNC(rec_apply_select)
{
    rec_apply_request = 1;
}

static MENU_UPDATE_FUNC(rec_mode_update)
{
    rec_sync_pos();
    entry->max = MAX(rec_list_len - 1, 0);
    /* the default value was drawn from rec_mode_pos before this sync */
    if (rec_list_len)
    {
        MENU_SET_VALUE("%s", rec_choices[rec_mode_pos]);
    }
    MENU_SET_HELP("%s", modes[rec_usable_id(rec_mode_id)].help);
    MENU_SET_WARNING(MENU_WARN_INFO, "Modes for %s (Canon menu: Video system).", rec_fps_name());
}

static MENU_UPDATE_FUNC(rec_main_update)
{
    if (!rec_cam_ok)
    {
        return;
    }
    MENU_SET_VALUE("%s", rec_fps_name());
}

static MENU_UPDATE_FUNC(rec_apply_update)
{
    if (rec_result[0])
    {
        MENU_SET_VALUE("%s", rec_result);
    }
    else if (rec_current_mode() != rec_usable_id(rec_mode_id))
    {
        MENU_SET_VALUE("settings changed");
    }
}

static struct menu_entry rec_menu[] =
{
    {
        .name = "1100D recording",
        .update = rec_main_update,
        .select = menu_open_submenu,
        .help = "Pick a mode and record. Shows Canon's frame rate.",
        .help2 = "Sets RAW video, Crop mode and FPS override for you.",
        .depends_on = DEP_MOVIE_MODE,
        .submenu_width = 720,
        .children = (struct menu_entry[])
        {
            {
                .name = "Mode",
                .priv = &rec_mode_pos,
                .max = COUNT(modes) - 1,
                .choices = rec_choices,
                .select = rec_mode_select,
                .update = rec_mode_update,
            },
            {
                .name = "Apply",
                .select = rec_apply_select,
                .update = rec_apply_update,
                .help = "Set the mode again, after a change in RAW video or Crop mode.",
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
    rec_build_list();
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
    MODULE_CONFIG(rec_mode_id)
MODULE_CONFIGS_END()
