/* GPL-2.0-or-later. Live Composite / Live Bulb controller: menu, start/stop
 * keys and the worker task. The capture itself (full-sensor x5 readout, CPU merge, LCD
 * preview, DNG) is fullres-lv.c. AI-assisted implementation
 * (OpenAI Codex LCM1-LCM14, Anthropic Claude LCM15 onwards).
 *
 * Mode: Live Composite keeps the brightest value of each pixel (moving
 * lights accumulate, the static scene stays at one frame's exposure); Live
 * Bulb adds the frames, like one bulb exposure of frames x shutter that the
 * LCD shows building up.
 *
 * Exposure: the shutter is the length of each frame (menu); ISO and aperture
 * are Canon's own Movie M settings and stay fixed for the whole session.
 *
 * Base frame first (Live Composite option): the first SET takes the base
 * frame, the second starts the composite (fullres-lv.c base_wait).
 *
 * While a session runs, SET (or Q) stops it; every other key is held, so
 * Canon never acts on a key in the full-res x5 mode. Settings are changed
 * before a session with the normal Canon and ML controls; "Preview only"
 * shows one frame with them. Global Draw may be on: it is switched off for
 * the session and restored afterwards.
 */
#include "dryos.h"
#include "module.h"
#include "menu.h"
#include "lens.h"
#include "gui-common.h"
#include "propvalues.h"
#include "notify_box.h"
#include "config.h"
#include "bmp.h"
#include "livecomp-lv.h"
#include "camera-profile.h"
#include "fullres-lv.h"
#include "fullres-regs.h"

static volatile unsigned requested,attempted,running,stop_requested;
/* LCM56: set by the worker itself. task_create() returns ((x<<16)|id)<<1,
 * which can be negative as an int: LCM55 then reported "Worker failed"
 * and cleared running while the session ran, so SET went to Canon (zoom
 * box) and a second SET started a second session. */
static volatile unsigned worker_alive;
static unsigned create_ms;
static unsigned menu_added;
static CONFIG_INT("livecomp.enabled",enabled,0);
/* Mode: LC_MODE_COMPOSITE (0, maximum) or LC_MODE_BULB (1, sum). */
static CONFIG_INT("livecomp.mode",live_mode,LC_MODE_COMPOSITE);
/* Shutter: index into lc_frr_timing (fullres-regs.h). */
/* New key in LCM72 (0.5 to 1.5 s added: old indices are invalid). */
static CONFIG_INT("livecomp.shutter2",shutter,LC_FRR_FPS_DEFAULT);
static CONFIG_INT("livecomp.frames",frame_limit,0);
/* Preview only: one frame with the current settings on the LCD, not saved. */
static CONFIG_INT("livecomp.preview",preview_only,0);
/* Debug: LOG/CSV diagnostics next to the DNG. OFF: no log files at all. */
static CONFIG_INT("livecomp.debug",debug,0);
/* Dark frame (LCM58): Live Bulb ends with one frame with the lens covered. */
static CONFIG_INT("livecomp.dark",dark_frame,0);
/* Save unprocessed (LCM59): also the DNG before in-camera noise reduction. */
static CONFIG_INT("livecomp.orig",save_orig,0);
/* File format (LCM67): DNG, DNG + MLV, MLV (LC_FORMAT_*). */
static CONFIG_INT("livecomp.format",file_format,LC_FORMAT_DNG);
/* Base frame first (LCM69, Live Composite): SET takes the base frame, SET
 * again starts the composite. */
static CONFIG_INT("livecomp.base",base_first,0);
/* On-screen info while running (LCM69): battery, temperature, time, frames. */
static CONFIG_INT("livecomp.show.battery",show_battery,1);
static CONFIG_INT("livecomp.show.temp",show_temp,1);
static CONFIG_INT("livecomp.show.time",show_time,1);
static CONFIG_INT("livecomp.show.frames",show_frames,1);
/* Hardware merge (LCM72): the image pipeline merges, ~0.12 s per frame. */
static CONFIG_INT("livecomp.hw",hw_merge,1);
/* Stop on low battery (LCM71): stop and save at the last (red) level. */
static CONFIG_INT("livecomp.battery.stop",battery_stop,1);

#ifdef LC_HWX
/* Research build: hardware-merge lab instead of a session. Not saved. */
static int hw_lab;
#endif

static const unsigned frame_limits[]={0,30,60,120,240};   /* 0 = no limit */
static unsigned trigger_ms;
static const char *status;   /* last result; NULL = show the setup hint */
static int bulb(void) { return live_mode==(int)LC_MODE_BULB; }
static const char *mode_name(void) { return bulb() ? "Live Bulb":"Live Composite"; }

int livecomp_lv_busy(void) { return requested || attempted; }
int livecomp_lv_running(void) { return running; }
/* A counter (LCM58): the dark-frame countdown skips on a further press. */
static void stop(unsigned kind) { (void)kind;if (stop_requested<1000u) stop_requested++; }
void livecomp_lv_shutdown(void) { stop(3); }
/* Only an intentional Q/SET in idle Movie Live View starts a session. Menu,
 * playback, recording and normal shutter operation are never start triggers. */
static int trigger_ready(void)
{
    return enabled && !attempted && !running && !requested &&
        !ml_shutdown_requested && !gui_menu_shown() && gui_state==livecomp_camera.gui_idle &&
        lv && !LV_PAUSED && is_movie_mode() && lv_dispsize==1 &&
        !RECORDING && !lens_info.job_state && !get_halfshutter_pressed();
}
static int session_key(unsigned code);
int livecomp_lv_key(unsigned code)
{
    if (!running) return session_key(code);
    const int pass=session_key(code);
    livecomp_frlv_key_log(code,preview_only,(unsigned)pass);
    return pass;
}
static int session_key(unsigned code)
{
    int trigger=code==MODULE_KEY_PRESS_SET || code==MODULE_KEY_Q;
    if (!running) {
        if (trigger && trigger_ready()) {
            requested=1;trigger_ms=get_ms_clock();
            status=preview_only ? "Starting the preview":bulb() ? "Starting the bulb":"Starting the composite";
            return 0;
        }
        if (requested && (trigger || code==MODULE_KEY_UNPRESS_SET)) return 0;
        return 1;
    }
    /* A single physical Q/SET may produce multiple GUI events: ignore the
     * ones within 500 ms of the press that started the session. */
    if (trigger) {
        if (get_ms_clock()-trigger_ms>=500) stop(1);
        return 0;
    }
    /* Unmapped/internal events must continue to the core. */
    return code==0 || (int)code<0;
}
unsigned livecomp_lv_vsync(unsigned context)
{
    (void)context;
    livecomp_frlv_vsync();
    return CBR_RET_CONTINUE;
}
static void run(void *unused)
{
    (void)unused;
    worker_alive=1;
    const unsigned limit=frame_limits[frame_limit>=0 && frame_limit<(int)COUNT(frame_limits) ? frame_limit:0];
    struct lc_frlv_options o={(unsigned)shutter,limit,(unsigned)preview_only,(unsigned)debug,
        bulb() ? LC_MODE_BULB:LC_MODE_COMPOSITE,(unsigned)dark_frame,(unsigned)save_orig,(unsigned)file_format,
        (unsigned)base_first,(show_battery ? LC_INFO_BATTERY:0u)|(show_temp ? LC_INFO_TEMP:0u)|
        (show_time ? LC_INFO_TIME:0u)|(show_frames ? LC_INFO_FRAMES:0u),(unsigned)battery_stop,(unsigned)hw_merge
#ifdef LC_HWX
        ,hw_lab ? 12u:0u   /* labs 1 to 11 (LCX8 to LCX17) are answered */
#endif
        };
#ifdef LC_HWX
    if (hw_lab) { o.preview_only=o.dark_frame=o.save_orig=o.base_first=0;o.debug=1;o.mode=LC_MODE_COMPOSITE;o.format=LC_FORMAT_DNG; }
#endif
    /* Global Draw would draw over the LCD composite: off for the session,
     * then back to the user's setting. */
    /* A message still on screen would call redraw() when it expires and
     * bring Canon's overlay back during the session: close it now. */
    NotifyBoxHide();msleep(100);
    const int gd=get_config_var("global.draw");
    if (gd&1) { set_config_var("global.draw",gd&~1);msleep(300);clrscr(); }
    unsigned unsafe=livecomp_frlv_run(get_ml_card(),&o,&stop_requested,&status);
    if (gd&1) set_config_var("global.draw",gd);
    NotifyBox(5000,"%s",status);
    /* Uncertain DMA ownership: buffers stay allocated, no new session. */
    if (unsafe) { requested=0;attempted=1;running=0;return; }
    stop_requested=requested=0;
    attempted=0;running=0;
}

static MENU_SELECT_FUNC(toggle_enabled)
{
    (void)priv;(void)delta;
    enabled=!enabled;
    if (!enabled) { requested=0;if (running) stop(1); }
}
static MENU_UPDATE_FUNC(update_lv)
{
    MENU_SET_NAME("%s",mode_name());
    MENU_SET_HELP("%s",running ? (bulb() ? "SET stops (and saves the bulb exposure).":"SET stops (and saves the composite)."):
        attempted ? "Capture ownership uncertain. Reboot required.":
        enabled ? "Armed. Close the menu, then press SET. DNG: DCIM/LIVE.":
        "Enable, close the menu, then press SET. Normal photos never start a session.");
    /* Sessions need Movie mode (the full-res x5 readout is a movie-mode
     * Live View); in photo mode the module stays inert (SET is Canon's). */
    if (!is_movie_mode() && !running)
        MENU_SET_WARNING(MENU_WARN_NOT_WORKING,"Switch the camera to Movie mode to use %s.",mode_name());
}
static MENU_UPDATE_FUNC(update_shutter)
{
    const unsigned iso=lens_info.raw_iso ? (unsigned)raw2iso(lens_info.raw_iso):0;
    if (iso) MENU_SET_RINFO("ISO %d f/%d.%d",iso,lens_info.aperture/10,lens_info.aperture%10);
    else MENU_SET_RINFO("Auto ISO!");
    MENU_SET_HELP("%s",bulb() ? "Length of each frame, no gaps. Bulb total = frames x shutter.":
        "Length of each frame, no gaps. The LCD shows the composite after every frame.");
    if (!iso) MENU_SET_WARNING(MENU_WARN_ADVICE,"Auto ISO: set a fixed ISO on the camera (Movie M).");
    /* Without the hardware merge: LCM65/66 camera, adding a frame takes
     * 2.00-2.04 s, the maximum ~1.5 s. */
    else if (!hw_merge && lc_frr_timing[shutter>=0 && shutter<(int)LC_FRR_FPS_CHOICES ? shutter:(int)LC_FRR_FPS_DEFAULT].period_ms<(bulb() ? 2500u:2000u))
        MENU_SET_WARNING(MENU_WARN_ADVICE,"Hardware merge is OFF: %s s is used.",bulb() ? "2.5":"2");
    else if (shutter>=(int)LC_FRR_TESTED && lc_frr_timing[shutter].period_ms!=10000u) MENU_SET_WARNING(MENU_WARN_ADVICE,"This shutter is not yet tested on the camera.");
}
static MENU_UPDATE_FUNC(update_mode)
{
    MENU_SET_HELP("%s",bulb() ? "Live Bulb: frames add up like one long bulb exposure, built up on the LCD.":
        "Live Composite: only brighter light is added (trails); the scene keeps one frame's exposure.");
    if (bulb()) MENU_SET_WARNING(MENU_WARN_ADVICE,"Expose for the total time (frames x shutter).");
}
static MENU_UPDATE_FUNC(update_frames)
{
    const unsigned n=frame_limits[frame_limit>=0 && frame_limit<(int)COUNT(frame_limits) ? frame_limit:0];
    const unsigned ms=lc_frr_timing[shutter>=0 && shutter<(int)LC_FRR_FPS_CHOICES ? shutter:(int)LC_FRR_FPS_DEFAULT].period_ms;
    if (bulb() && n) {
        const unsigned s=n*ms/1000u;
        if (s>=60) MENU_SET_RINFO("= %dm%02ds bulb",s/60,s%60);
        else MENU_SET_RINFO("= %ds bulb",s);
    }
    MENU_SET_HELP("%s",bulb() ? "Stop and save after this many frames (total = frames x shutter). SET stops earlier.":
        "Stop and save automatically after this many frames. SET stops earlier.");
}
static MENU_UPDATE_FUNC(update_preview)
{
    if (preview_only) MENU_SET_WARNING(MENU_WARN_ADVICE,"Preview only: SET shows one frame, no composite is recorded.");
}
static MENU_UPDATE_FUNC(update_dark)
{
    if (dark_frame) MENU_SET_WARNING(MENU_WARN_ADVICE,"%s",bulb() ? "At the end: cover the lens when asked; dark frames take as long as the bulb.":
        "At the end: cover the lens when asked; one dark frame (one shutter).");
}
static MENU_UPDATE_FUNC(update_orig)
{
    if (save_orig) MENU_SET_WARNING(MENU_WARN_ADVICE,"%s",bulb() ? "LVBRnnnn.DNG: no in-camera correction; LVDKnnnn.DNG: dark frames (sum).":
        "With Dark frame: LVCRnnnn.DNG unprocessed, LVCKnnnn.DNG the dark frame.");
}
static MENU_UPDATE_FUNC(update_format)
{
    if (file_format) MENU_SET_WARNING(MENU_WARN_ADVICE,"%s",file_format==(int)LC_FORMAT_MLV ?
        "MLV only: open LVxxnnnn.MLV with MLV App or mlv_dump (one frame).":
        "Both files: the MLV first, then the DNG (save times: Debug ON).");
}
static MENU_UPDATE_FUNC(update_base)
{
    if (!base_first) return;
    if (bulb()) MENU_SET_WARNING(MENU_WARN_NOT_WORKING,"Live Composite only: Live Bulb starts with the first SET.");
    else if (preview_only) MENU_SET_WARNING(MENU_WARN_NOT_WORKING,"Not with Preview only.");
    else MENU_SET_WARNING(MENU_WARN_ADVICE,"SET: base frame. When BASE READY shows, SET starts the composite.");
}
static MENU_UPDATE_FUNC(update_battery_stop)
{
    if (!battery_stop) MENU_SET_WARNING(MENU_WARN_ADVICE,"OFF: if the battery dies before the save, nothing is saved.");
}
static MENU_UPDATE_FUNC(update_show_frames)
{
    if (bulb()) MENU_SET_WARNING(MENU_WARN_NOT_WORKING,"Live Composite only (Live Bulb always shows frames and time).");
}
static MENU_UPDATE_FUNC(update_status)
{
    if (!running && !attempted && !is_movie_mode()) {
        MENU_SET_VALUE("Needs Movie mode");
        MENU_SET_HELP("%s","Switch the camera to Movie mode (video); the module is inactive in photo mode.");
        MENU_SET_WARNING(MENU_WARN_NOT_WORKING,"Switch the camera to Movie mode.");
        return;
    }
    MENU_SET_VALUE("%s",running ? "Running":attempted ? "Reboot":requested ? "Starting":enabled ? "Armed":"Off");
    MENU_SET_HELP("%s",status ? status:"Movie M, fixed ISO/WB, x1 view, ML FPS override OFF.");
}
static struct menu_entry lv_children[]={
    {.name="Mode",.priv=&live_mode,.max=1,.update=update_mode,
     .choices=CHOICES("Live Composite","Live Bulb"),
     .help="Live Composite: brightest pixels. Live Bulb: frames add up (one long exposure).",
     .help2="Both show the result on the LCD after every frame and save a RAW DNG."},
    {.name="Shutter",.priv=&shutter,.max=LC_FRR_FPS_CHOICES-1,.update=update_shutter,
     .choices=CHOICES("0.5 s","0.8 s","1 s","1.5 s","2 s","2.5 s","3 s","4 s","5 s","6 s","8 s","10 s","13 s","15 s",
                      "20 s","25 s","30 s","40 s","50 s","60 s"),
     .help2="ISO and aperture: set them on the camera (Movie M); they stay fixed."},
    {.name="Base frame first",.priv=&base_first,.max=1,.update=update_base,
     .help="ON: SET takes the base frame; SET again starts the composite.",
     .help2="It waits at 3 fps: the composite starts ~1 shutter after SET. Composite only."},
    {.name="Preview only",.priv=&preview_only,.max=1,.update=update_preview,
     .help="ON: SET shows one frame with the current shutter/ISO/aperture.",
     .help2="Nothing is saved. Adjust, then turn it OFF for the composite."},
    {.name="Frame limit",.priv=&frame_limit,.max=COUNT(frame_limits)-1,.update=update_frames,
     .choices=CHOICES("No limit","30 frames","60 frames","120 frames","240 frames"),
     .help="Stop and save automatically after this many frames. SET stops earlier.",
     .help2="SET during the first frame: a single-frame bulb (SET stops after it)."},
    {.name="Dark frame",.priv=&dark_frame,.max=1,.update=update_dark,
     .help="After the last frame, cover the lens. Bulb: as many dark frames;",
     .help2="Composite: one. Subtracted like long exposure NR. SET skips/stops."},
    {.name="Save unprocessed",.priv=&save_orig,.max=1,.update=update_orig,
     .help="Also save the DNG without in-camera noise reduction (LVBR/LVCR)",
     .help2="and the dark frames (LVDK/LVCK, Dark frame ON). Slower: extra card writes."},
    {.name="File format",.priv=&file_format,.max=2,.update=update_format,
     .choices=CHOICES("DNG","DNG + MLV","MLV"),
     .help="DNG opens anywhere. MLV: no byte swap, written straight from memory.",
     .help2="LVBR/LVDK extra files stay DNG. Debug ON: save times on the message and LOG."},
    {.name="Hardware merge",.priv=&hw_merge,.max=1,
     .help="ON: the image processor merges each frame (0.12 s). Needed below 2 s.",
     .help2="OFF: the CPU merges (~1.5-2 s): shutter 2 s or longer, Bulb 2.5 s."},
    {.name="Stop on low battery",.priv=&battery_stop,.max=1,.update=update_battery_stop,
     .help="ON: at the last (red) battery level, stop and save while there is power.",
     .help2="OFF: keep going until SET or the frame limit (use with external power)."},
    {.name="Show battery",.priv=&show_battery,.max=1,
     .help="While running: battery level (full / half / LOW) under the status line."},
    {.name="Show temperature",.priv=&show_temp,.max=1,
     .help="While running: camera (sensor area) temperature under the status line."},
    {.name="Show time",.priv=&show_time,.max=1,
     .help="While running: time since the composite or bulb started (hh:mm:ss)."},
    {.name="Show frames",.priv=&show_frames,.max=1,.update=update_show_frames,
     .help="While running: Live Composite frame count on the status line."},
#ifdef LC_HWX
    {.name="HW merge lab",.priv=&hw_lab,.max=1,
     .choices=CHOICES("OFF","L: test + composite"),
     .help="Research: SET runs the hardware-merge tests instead of a session (~4 min).",
     .help2="Log: DCIM/LIVE/LVHWLA12. If it says reboot: take the battery out."},
#endif
    {.name="Debug",.priv=&debug,.max=1,
     .help="ON: write diagnostic LOG/CSV files next to the DNG (DCIM/LIVE).",
     .help2="OFF: no log files; only the composite DNG is saved."},
    {.name="Status",.update=update_status,
     .help="SET: start (or preview). SET again: stop and save."},
    MENU_EOL
};
static struct menu_entry lv_menu[]={
    {.name="Live Composite",.priv=&enabled,.max=1,.select=toggle_enabled,.update=update_lv,
     .help="Live Composite (brightest pixels) or Live Bulb (added light), into a RAW DNG.",
     .submenu_width=700,
     .children=lv_children}
};
void livecomp_lv_poll(struct card_info *card)
{
    if (!menu_added) { menu_add("Shoot",lv_menu,COUNT(lv_menu));menu_added=1; }
    if (!enabled || ml_shutdown_requested) { requested=0;return; }
    if (requested && !attempted && card && !gui_menu_shown() &&
        gui_state==livecomp_camera.gui_idle && lv && !LV_PAUSED && !lens_info.job_state) {
        attempted=running=1;requested=0;worker_alive=0;create_ms=get_ms_clock();
        task_create("lvcomposite",0x1e,0x4000,run,0);
    }
    else if (running && !worker_alive && get_ms_clock()-create_ms>3000) {
        status="Worker failed; retry";attempted=running=0;
    }
}
MODULE_CONFIGS_START()
    MODULE_CONFIG(enabled)
    MODULE_CONFIG(live_mode)
    MODULE_CONFIG(shutter)
    MODULE_CONFIG(frame_limit)
    MODULE_CONFIG(preview_only)
    MODULE_CONFIG(debug)
    MODULE_CONFIG(dark_frame)
    MODULE_CONFIG(save_orig)
    MODULE_CONFIG(file_format)
    MODULE_CONFIG(base_first)
    MODULE_CONFIG(show_battery)
    MODULE_CONFIG(show_temp)
    MODULE_CONFIG(show_time)
    MODULE_CONFIG(show_frames)
    MODULE_CONFIG(battery_stop)
    MODULE_CONFIG(hw_merge)
MODULE_CONFIGS_END()
