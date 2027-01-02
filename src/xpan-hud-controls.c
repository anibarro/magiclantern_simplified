/* XPan Live View HUD controls (see xpan-hud-controls.h).
 * The GUI handler only records events; xpan_hud_controls_step(), called from
 * ML's shoot_task, does the work. shoot_task looks for recorded input every
 * 10 ms, all clicks since the last pass become one request to Canon, and the
 * HUD shows the requested value at once (pending value, below), so turning
 * the dial fast never queues up and never waits for the camera.
 *
 * EOS M 2.0.2 dial (key logs v36-v41): Canon tells the MPU which GUI category
 * is active (FF0D76FC). In category 0 (plain Live View) the MPU applies the
 * dial to the exposure setting itself and only reports "a control was used"
 * (button 38 -> GUI 0x54), so the direction never reaches the camera's processor.
 * In any other category (menus, Q) it forwards the dial as button 13 with a
 * signed value, which Canon turns into GUI events 2 (left) / 3 (right).
 * Forcing another category made Canon's GUI oscillate (v41), so XPan stays in
 * category 0 and decodes the dial and LEFT from the raw MPU messages instead,
 * before Canon acts on them (mpu_input). RIGHT may arrive as 0x27 only.
 * Therefore:
 *   UP / DOWN (short press): selected value up / down, stopping at both ends
 *          of the range (drive, metering and mode go round). WB runs through
 *          the presets and then Kelvin 2500-10000. DOWN also feeds ML's
 *          long-press detector (long = ML menu), which swallows a short press
 *          outside its menu; so a DOWN released within 300 ms counts here.
 *   LEFT / RIGHT: previous / next field. Canon never sees LEFT's fake
 *          half-press; real half-presses are untouched.
 *   Mode : XPan allows Tv, Av and M only; any other mode is switched to M.
 *   INFO : 3:2 = XPan layout on/off; 65:24 = layout top/bottom.
 *   dial : selected value down / up, like DOWN / UP (clockwise = up).
 *          Canon's own exposure change is never applied.
 * With XPan > Debug info on, every key event (and the dial target value) is
 * logged to ML/LOGS/XPANKEYS.LOG.
 *   touch: tapping a HUD field only selects it; values change with UP/DOWN. Exception: tapping the
 *          already selected WB field steps the WB preset (touch point from Canon's touch
 *          state). A tap or drag on the picture moves the AF frame (XPan
 *          touch AF, mapped through the 65:24 row shift).
 *   Q/SET: short press (< 400 ms) cycles Canon's focus magnification
 *          1x -> 5x -> 10x -> 1x at the AF frame; held 500 ms opens Canon's
 *          Q screen as before (sent as a fake Q_SET).
 *   REC  : unused.
 * UP (Canon's drive dialog) is blocked. DOWN stays with ML (long press = menu).
 * Canon's GUI layer is kept off the screen while the HUD owns Live View. */
#include "dryos.h"
#include "lens.h"
#include "property.h"
#include "propvalues.h"
#include "menu.h"
#include "zebra.h"
#include "bmp.h"
#include "focus.h"
#include "shoot.h"
#include "gui-common.h"
#include "xpan-mode.h"
#include "cropmarks.h"
#include "xpan-hud-controls.h"
#include "xpan-hud-values.inc"
#include "patch.h"
#include "crop-mode-hack.h"
int xpan_movie_enabled(void);   /* cropmarks.c: XPan ON/OFF in movie mode */

extern int expo_override_active();
/* Provided by XPan (cropmarks.c / xpan-workflow.inc). */
void xpan_photo_capture_format_set(int quality);
void xpan_native_look_step_cube(int delta);
int xpan_native_look_wb_held(void);
int xpan_native_look_iso_held(void);

/* Left-to-right order of the HUD (the mode box sits top-left of the values). */
/* FOCUS is display-only: the EOS M ignores ML's PROP_AF_MODE requests (v20). */
static const int field_order[]={XPAN_HUD_MODE,XPAN_HUD_ISO,XPAN_HUD_APERTURE,XPAN_HUD_SHUTTER,
    XPAN_HUD_WB,XPAN_HUD_DRIVE,XPAN_HUD_METER,XPAN_HUD_FORMAT,XPAN_HUD_EV,XPAN_HUD_LUT};

static volatile int hud_field=XPAN_HUD_SHUTTER;
static volatile int select_request;           /* pending UP/DOWN moves */
static volatile int info_request;             /* pending INFO layout toggles */
void xpan_photo_info_toggle(void);            /* cropmarks.c */
int xpan_photo_hud_hit_center(int field);     /* xpan-photo-hud.inc */
static volatile int zoom_request;             /* short SET: next magnification */
static volatile int dbg_set_press,dbg_set_release,dbg_zoom_req,dbg_zoom_from,dbg_zoom_to;
static volatile int movie_set_ms;             /* movie mode Q/SET held since (ms) */
static volatile int crop_toggle_request;      /* short SET in movie: 1:1 crop on/off */
static volatile int set_down_ms;              /* Q/SET held since (ms); -1 = long press sent */
static volatile int wb_taps;                  /* taps on the selected WB field: next preset */
static volatile int wheel_clicks;             /* dial clicks for the HUD field, signed */
static volatile int value_request;           /* UP/DOWN value steps, signed */
/* Raw MPU input (mpu_recv_hook): set from Canon's MPU receive path. */
static volatile int hud_owns_lv;              /* HUD controls active (shoot_task) */
static volatile int mpu_btn38_ms,mpu_sw1_ms;  /* "control used" / half-press switch */
/* The MPU's own shutter (0), aperture (1) and exposure compensation (2). It
 * reports every change of them, so 'value' is exact once 'known'. */
#define MPU_DIALS 3
static volatile struct {
    int known,value;
    int moved,moved_ms;   /* by the dial: the camera's value has to go back */
    int ack,ack_ms;       /* ... was sent, its confirmation comes in 1-3 ms */
} mpu_dial[MPU_DIALS];
static volatile int mpu_btn13_ms;             /* a click sent with its direction */
/* "control used" and nothing else since: no new value and no key. After
 * MPU_BARE_MS it is a dial click at the end of the MPU's range. */
#define MPU_BARE_MS 40
static volatile int mpu_click_bare,mpu_blocked; /* the newest one; older ones */
static volatile int left_swallow,left_swallow_ms; /* dropping a LEFT press/release */
static volatile int right_press_ms;           /* last PRESS_RIGHT, to pair its release */
void xpan_photo_hud_force_redraw(void);       /* xpan-photo-hud.inc */
static volatile int dbg_wheel_raw,dbg_wheel_seen;
static volatile int dbg_touch_raw,dbg_touch_obj,dbg_touch_hit=-9;
int xpan_photo_hud_hit_test(int x, int y);    /* xpan-photo-hud.inc */
int xpan_photo_touch_af(int x, int y);        /* xpan-photo-hud.inc */
void xpan_photo_af_hide(int erase);           /* xpan-photo-hud.inc */
void xpan_photo_af_bring_inside(void);
int xpan_photo_af_source(void);
void xpan_photo_hud_refresh(void);            /* flexinfo.c */
/* Newest AF touch point, bit 31 set (y<<16 | x); older ones are skipped. */
static volatile uint32_t af_touch;
static int af_touch_ms;

/* The value just requested from Canon. The HUD shows it at once, and more
 * clicks continue from it while the camera is still applying it. */
static volatile int pending_field=-1,pending_target,pending_ms;
static int pending_from,pending_tries,half_stops,last_kelvin=5200;
int xpan_hud_controls_value(int field, int current)
{
    uint32_t old=cli();
    int v=pending_field==field ? pending_target:current;
    sei(old);
    return v;
}
int xpan_nominal_aperture_x10(int raw, int fallback)
{
    int f=xpan_nominal_aperture(raw);
    return f ? f:fallback;
}
/* Count an input event; the step function takes the counters with IRQs off. */
static void request_add(volatile int *counter, int n)
{
    uint32_t old=cli(); *counter+=n; sei(old);
}
/* Anything recorded for the next pass? shoot_task cuts its wait short. */
int xpan_hud_controls_input_pending(void)
{
    return select_request || info_request || zoom_request || crop_toggle_request || wheel_clicks ||
        value_request || wb_taps || mpu_blocked ||
        (mpu_click_bare && get_ms_clock()-mpu_btn38_ms>=MPU_BARE_MS) || (af_touch && get_ms_clock()-af_touch_ms>=60);
}

/* Touch point of a TOUCH event, LCD pixels. Method from the EOS M "slim GUI"
 * build (eosm_touch_get_xy): event->obj word 1 is a low-RAM pointer
 * (0x900000..0x9FFFFF) whose word 1 packs Y<<16 | X. Only aligned, valid-
 * looking addresses are dereferenced. Fallback: TOUCH_XY_RAW1 (consts.h). */
static int touch_valid(uint32_t v, int *x, int *y)
{
    int cx=v&0xffff,cy=(v>>16)&0xffff;
    if (!v || cx>=720 || cy>=480) return 0;
    *x=cx; *y=cy; return 1;
}
static int touch_point(struct event *event, int *x, int *y)
{
    uint32_t obj=(uint32_t)event->obj,w1=0,packed=0;
    if (obj && !(obj&0xF0000000) && !(obj&3)) w1=((volatile uint32_t *)obj)[1];
    if (w1>=0x00900000 && w1<0x00A00000 && !(w1&3)) packed=((volatile uint32_t *)w1)[1];
    dbg_touch_obj=(int)packed;
    dbg_touch_raw=(int)MEM(0x4D868);
    if (touch_valid(packed,x,y)) return 1;
    return touch_valid((uint32_t)dbg_touch_raw,x,y);
}

/* Diagnostics for XPan > Debug info (HUD test line; no file logging). */
static volatile int dbg_events,dbg_last,dbg_mask=-1,dbg_used,dbg_task_mask=-1,dbg_task_loops;
static volatile int dbg_ring[9],dbg_ring_pos;

int xpan_hud_controls_field(void) { return hud_field; }

static unsigned controls_block_mask(void)
{
    unsigned m=0;
    if (!lv) m|=1;
    if (gui_menu_shown()) m|=2;
    if (PLAY_OR_QR_MODE) m|=4;
    if (RECORDING) m|=8;
    if (!xpan_photo_ui_active()) m|=16;
    if (!xpan_photo_hud_is_enabled()) m|=32;
    if (gui_state!=GUISTATE_IDLE) m|=64;
    if (!LV_NON_PAUSED) m|=128;
    return m;
}
static int controls_active(void) { return !controls_block_mask(); }

/* A field is disabled when changing it has no effect in the current setup. */
int xpan_hud_controls_field_enabled(int field)
{
    int mode=shooting_mode;
    switch (field) {
        case XPAN_HUD_FOCUS: return 0;                      /* AF/MF not settable */
        case XPAN_HUD_APERTURE:                             /* no electronic aperture, or auto */
            return lens_info.lens_exists && (mode==SHOOTMODE_M || mode==SHOOTMODE_AV);
        case XPAN_HUD_SHUTTER: return mode==SHOOTMODE_M || mode==SHOOTMODE_TV;
        case XPAN_HUD_ISO: return !xpan_native_look_iso_held(); /* Use LUT ISO */
        case XPAN_HUD_WB: return !xpan_native_look_wb_held();   /* Use LUT WB */
        case XPAN_HUD_EV: return mode!=SHOOTMODE_M || !lens_info.raw_iso; /* M: Auto ISO only */
    }
    return 1;
}
static void select_step(int sign)
{
    int n=COUNT(field_order),i=0;
    while (i<n && field_order[i]!=hud_field) i++;
    if (i>=n) i=0;
    for (int k=0;k<n;k++) {
        i=(i+n+(sign ? sign:1))%n;
        if (xpan_hud_controls_field_enabled(field_order[i])) { hud_field=field_order[i]; return; }
        if (!sign) break;
    }
}

/* Words of a generic 0x54 event's obj; read only for an aligned pointer into
 * the EOS M's 512 MB RAM (cached or uncached alias). -1 if not readable. */
static int event_obj_word(struct event *event, int index)
{
    uint32_t obj=(uint32_t)event->obj,ram=obj&~0x40000000u;
    if ((obj&3) || ram<0x4000 || ram>=0x20000000u-64) return -1;
    return ((volatile int *)obj)[index];
}
static int target_value(unsigned target);
static int key_inner(struct event *event)
{
    if (event->param==GMT_OLC_INFO_CHANGED) return 1;   /* Canon status refresh */
    /* Any key or touch after "control used": that was its prefix, not the dial.
     * Canon's own GUI events (timers, status) say nothing about the dial. */
    if (!IS_FAKE(event) && ((event->param>=0 && event->param<=BGMT_UNPRESS_DOWN) ||
        event->param==BGMT_PRESS_HALFSHUTTER || event->param==BGMT_UNPRESS_HALFSHUTTER ||
        (event->param>=BGMT_TOUCH_1_FINGER && event->param<=BGMT_TOUCH_PINCH_STOP))) mpu_click_bare=0;
    /* Key log for XPan > Debug info only; slot 8 is a scratch slot otherwise. */
    int slot=8;
    if (xpan_photo_debug_enabled()) {
        dbg_events++; dbg_last=event->param;
        slot=dbg_ring_pos++&7;
        dbg_ring[slot]=(event->param&0xfff)|(IS_FAKE(event) ? 0x10000:0);
    }
    unsigned mask=controls_block_mask();
    dbg_mask=mask;
    /* INFO toggles the layout, so it must also work while the HUD is hidden. */
    if (event->param==BGMT_INFO && !IS_FAKE(event) && !(mask&~32u)) {
        request_add(&info_request,1); dbg_ring[slot]|=0x20000; return 0;
    }
    if (event->param==BGMT_WHEEL_LEFT || event->param==BGMT_WHEEL_RIGHT) dbg_wheel_raw++;
    /* Video LUT selector (xpan-photo-hud.inc): in movie mode only a tap on
     * the box is XPan's (and its move/release), also while recording; every
     * other touch stays Canon's. */
    if (is_movie_mode() && !IS_FAKE(event) &&
        (event->param==BGMT_TOUCH_1_FINGER || event->param==BGMT_TOUCH_MOVE || event->param==BGMT_UNTOUCH_1_FINGER)) {
        extern int xpan_movie_lut_visible(void);
        extern int xpan_movie_lut_hit(int x, int y);
        static int lut_touch;
        if (event->param==BGMT_TOUCH_1_FINGER) {
            int x,y,h=xpan_movie_lut_visible() && touch_point(event,&x,&y) ? xpan_movie_lut_hit(x,y) : 0;
            lut_touch=h!=0;
            if (h) { xpan_native_look_step_cube(h); return 0; }
            return 1;
        }
        if (lut_touch) { if (event->param==BGMT_UNTOUCH_1_FINGER) lut_touch=0; return 0; }
        return 1;
    }
    /* Movie mode, XPan ON, not recording: short Q/SET toggles Canon's 1:1
     * movie crop mode (1920x1080 from the sensor centre, ~3x). Held 500 ms
     * = Canon's Q screen. Same press/release handling as the photo zoom. */
    if (is_movie_mode() && xpan_movie_enabled() && lv && !RECORDING && !gui_menu_shown() &&
        !PLAY_OR_QR_MODE && gui_state==GUISTATE_IDLE && !IS_FAKE(event)) {
        if (event->param==BGMT_Q_SET || event->param==BGMT_PRESS_SET) {
            if (!movie_set_ms) movie_set_ms=get_ms_clock();
            return 0;
        }
        if (event->param==BGMT_UNPRESS_SET && movie_set_ms) {
            if (movie_set_ms>0 && get_ms_clock()-movie_set_ms<400) crop_toggle_request=1;
            movie_set_ms=0;
            return 1;
        }
    }
    /* EOS M Q/SET: Canon sends BGMT_Q_SET on press and BGMT_UNPRESS_SET on
     * release. ML's own long-press code (menu.c) starts on a real Q_SET and
     * misses a release that is swallowed, which opened the Q screen on every
     * press. XPan therefore takes the real press itself (livecomp pattern)
     * and always lets the release through. Works with the HUD hidden too. */
    if ((event->param==BGMT_Q_SET || event->param==BGMT_PRESS_SET) &&
        !IS_FAKE(event) && !(mask&~32u)) {
        if (!set_down_ms) set_down_ms=get_ms_clock();
        dbg_set_press++;
        dbg_ring[slot]|=0x20000;
        return 0;
    }
    if (event->param==BGMT_UNPRESS_SET && !IS_FAKE(event) && set_down_ms) {
        if (set_down_ms>0 && get_ms_clock()-set_down_ms<400) zoom_request=1;
        set_down_ms=0; dbg_set_release++;
        return 1;
    }
    if (mask) return 1;
    if (IS_FAKE(event)) return 1;
    /* Short DOWN: timed here, both events still go on to ML's long-press code. */
    static int down_ms;
    if (event->param==BGMT_PRESS_DOWN) { down_ms=get_ms_clock(); return 1; }
    if (event->param==BGMT_UNPRESS_DOWN) {
        if (down_ms>0 && get_ms_clock()-down_ms<300) { request_add(&value_request,-1); dbg_ring[slot]|=0x20000; }
        down_ms=0;
        return 1;
    }
    switch (event->param) {
        case BGMT_WHEEL_LEFT:
        case BGMT_WHEEL_RIGHT: {
            /* Known direction (dial forwarded outside plain Live View). */
            int sign=event->param==BGMT_WHEEL_RIGHT ? 1:-1;
            uint32_t old=cli(); wheel_clicks=COERCE(wheel_clicks+sign,-24,24); sei(old);
            dbg_wheel_seen++;
            break;
        }
        case BGMT_TOUCH_1_FINGER:
        case BGMT_TOUCH_MOVE:
        case BGMT_UNTOUCH_1_FINGER: {
            /* XPan owns every Live View touch: HUD taps only select fields;
             * picture taps (and drags) move the AF box through XPan's own
             * mapping. The step function sends the newest point to Canon. */
            static int touch_kind;                /* 0 none, 1 HUD, 2 picture */
            int x,y;
            if (event->param==BGMT_UNTOUCH_1_FINGER) { touch_kind=0; break; }
            if (event->param==BGMT_TOUCH_MOVE) {
                if (touch_kind==2 && touch_point(event,&x,&y)) af_touch=0x80000000u|(y<<16)|x;
                break;
            }
            if (!touch_point(event,&x,&y)) { dbg_touch_hit=-9; touch_kind=0; return 1; }
            int hit=xpan_photo_hud_hit_test(x,y);
            dbg_touch_hit=hit;
            if (hit==-1) { touch_kind=2; af_touch=0x80000000u|(y<<16)|x; break; }
            touch_kind=1;
            if (hit<0 || !xpan_hud_controls_field_enabled(hit)) break;
            /* Touch selects only; values change with UP/DOWN. Exception: a tap
             * on the already selected WB field steps the WB preset list
             * (UP/DOWN and the dial adjust Kelvin there). */
            if (hit==XPAN_HUD_WB && hit==hud_field) {
                uint32_t old=cli(); wb_taps=COERCE(wb_taps+1,0,8); sei(old);
                break;
            }
            hud_field=hit;
            break;
        }
        case BGMT_PRESS_UP:                       /* value up (also blocks */
            request_add(&value_request,1); break;               /* Canon's drive dialog) */
        case BGMT_UNPRESS_UP:
            break;
        case BGMT_PRESS_RIGHT:                    /* next field */
            right_press_ms=get_ms_clock(); request_add(&select_request,1);
            break;
        case BGMT_UNPRESS_RIGHT:
            /* Some RIGHT presses arrive as the release only. */
            if (get_ms_clock()-right_press_ms>500) request_add(&select_request,1);
            right_press_ms=0;
            break;
        default:
            return 1;
    }
    dbg_ring[slot]|=0x20000;
    return 0;
}

/* Debug info: the last Canon UI states seen (gui_state/GUI mode/overlay
 * mode), recorded on every change by the step function. */
static volatile int dbg_state_ring[6],dbg_state_pos,dbg_state_last=-1;
static void record_ui_state(void)
{
    if (!xpan_photo_debug_enabled()) return;
    int v=((gui_state&0xff)<<16)|((CURRENT_GUI_MODE&0xff)<<8)|(LV_OVERLAYS_MODE&0xff);
    if (v==dbg_state_last) return;
    dbg_state_last=v; dbg_state_ring[dbg_state_pos++%6]=v|0x1000000;
}
void xpan_hud_controls_events(char *buf, int size)
{
    int n=0; buf[0]=0;
    for (int i=6;i>0 && n<size-12;i--) {
        int v=dbg_state_ring[(dbg_state_pos-i+60)%6];
        if (!v) continue;
        n+=snprintf(buf+n,size-n,"%d/%d/%d ",(v>>16)&0xff,(v>>8)&0xff,v&0xff);
    }
}
void xpan_hud_controls_debug(char *buf, int size)
{
    /* AF: C = Canon's own box, X = drawn by XPan, - = none */
    snprintf(buf,size,"AF%c K%d M%x S%d/%d Z%d %x>%x U%d W%d/%d h%d","-CX"[COERCE(xpan_photo_af_source(),0,2)],dbg_events,dbg_mask,
        dbg_set_press,dbg_set_release,dbg_zoom_req,dbg_zoom_from,dbg_zoom_to,dbg_used,
        dbg_wheel_raw,dbg_wheel_seen,dbg_touch_hit);
}

static void set_wb_mode(int mode)
{
    prop_request_change(PROP_WB_MODE_LV,&mode,4);
    prop_request_change(PROP_WB_MODE_PH,&mode,4);
}
static const int wb_presets[]={WB_AUTO,WB_SUNNY,WB_SHADE,WB_CLOUDY,WB_TUNGSTEN,WB_FLUORESCENT,WB_FLASH};
static const int drive_modes[]={DRIVE_SINGLE,DRIVE_CONTINUOUS,DRIVE_SELFTIMER_2SEC,
    DRIVE_SELFTIMER_REMOTE,DRIVE_SELFTIMER_CONTINUOUS};
static const int meter_modes[]={3,4,1,5};   /* evaluative, partial, spot, center */
static const int photo_modes[]={SHOOTMODE_TV,SHOOTMODE_AV,SHOOTMODE_M};

/* The camera's value of a field, in the units of pending_target. White
 * balance is one number: the preset, or the Kelvin value. */
static int field_current(int field)
{
    switch (field) {
        case XPAN_HUD_ISO: return lens_info.raw_iso;
        case XPAN_HUD_APERTURE: return lens_info.raw_aperture;
        case XPAN_HUD_SHUTTER: return lens_info.raw_shutter;
        case XPAN_HUD_EV: return lens_info.ae;
        case XPAN_HUD_WB: return lens_info.wb_mode==WB_KELVIN ? (int)lens_info.kelvin:(int)lens_info.wb_mode;
        case XPAN_HUD_DRIVE: return drive_mode;
        case XPAN_HUD_METER: return metering_mode;
        case XPAN_HUD_MODE: return shooting_mode;
        case XPAN_HUD_FORMAT: return pic_quality;
    }
    return 0;
}
/* Where 'clicks' lead from 'base'; base itself = already at the end. */
static int field_target(int field, int base, int clicks)
{
    switch (field) {
        case XPAN_HUD_ISO: return xpan_iso_step(base,clicks,MAX_ISO);
        case XPAN_HUD_APERTURE:
            if (!base || lens_info.raw_aperture_min>=lens_info.raw_aperture_max) return base;
            return xpan_ev_step(base,clicks,half_stops,lens_info.raw_aperture_min,lens_info.raw_aperture_max);
        case XPAN_HUD_SHUTTER:   /* 30 s .. 1/4000 */
            return base ? xpan_ev_step(base,clicks,half_stops,16,FASTEST_SHUTTER_SPEED_RAW):base;
        case XPAN_HUD_EV: return xpan_ev_step(base,clicks,half_stops,-24,24);   /* +-3 EV on EOS M */
        case XPAN_HUD_WB: {
            int n=COUNT(wb_presets),i=0,k=0;
            if (base>=1000) { i=n; k=base; }
            else while (i<n && wb_presets[i]!=base) i++;
            if (i==n && !k) return WB_AUTO;                    /* Custom WB and others */
            xpan_wb_step(&i,&k,clicks,n,last_kelvin);
            return i<n ? wb_presets[i]:k;
        }
        case XPAN_HUD_DRIVE: return xpan_cycle(drive_modes,COUNT(drive_modes),base,clicks);
        case XPAN_HUD_METER: return xpan_cycle(meter_modes,COUNT(meter_modes),base,clicks);
        case XPAN_HUD_MODE: return xpan_cycle(photo_modes,COUNT(photo_modes),base,clicks);
        case XPAN_HUD_FORMAT:    /* XPan's two formats: JPEG and RAW+JPEG */
            if (!(clicks&1)) return base;
            return (base&0x60000)==0x60000 ? PICQ_LARGE_FINE:PICQ_RAW_JPG_LARGE_FINE;
    }
    return base;
}
static int exposure_property(int field)
{
    return field==XPAN_HUD_ISO ? PROP_ISO : field==XPAN_HUD_APERTURE ? PROP_APERTURE :
        field==XPAN_HUD_SHUTTER ? PROP_SHUTTER : field==XPAN_HUD_EV ? PROP_AE : 0;
}
/* ML's acknowledged setters: slower (they wait and retry), used when Canon
 * did not take the quick request, and with ML's exposure override. */
static int exposure_set_acknowledged(int field, int v)
{
    switch (field) {
        case XPAN_HUD_ISO: return lens_set_rawiso(v);
        case XPAN_HUD_APERTURE: return lens_set_rawaperture(v);
        case XPAN_HUD_SHUTTER: return lens_set_rawshutter(v);
        case XPAN_HUD_EV: return lens_set_ae(v);
    }
    return 0;
}
static void field_request(int field, int v)
{
    int property=exposure_property(field);
    if (property) {
#ifdef FEATURE_EXPO_OVERRIDE
        extern int bv_auto;
        if ((bv_auto || expo_override_active()) && field!=XPAN_HUD_EV) { exposure_set_acknowledged(field,v); return; }
#endif
        prop_request_change(property,&v,4);
        return;
    }
    switch (field) {
        case XPAN_HUD_WB: if (v>=1000) lens_set_kelvin(v); else set_wb_mode(v); break;
        /* len 0: property.c uses Canon's own length */
        case XPAN_HUD_DRIVE: prop_request_change(PROP_DRIVE,&v,0); break;
        case XPAN_HUD_METER: prop_request_change(PROP_METERING_MODE,&v,0); break;
        case XPAN_HUD_FORMAT: xpan_photo_capture_format_set(v); break;
        case XPAN_HUD_MODE: set_shooting_mode(v); break;
    }
}
static void pending_set(int field, int target)
{
    uint32_t old=cli();
    pending_field=field; pending_target=target; pending_ms=get_ms_clock();
    sei(old);
    pending_from=field_current(field); pending_tries=0;
}
static void change_value(int field, int clicks)
{
    if (!clicks || !xpan_hud_controls_field_enabled(field)) return;
    if (field==XPAN_HUD_LUT) {
        for (int i=0;i<ABS(clicks) && i<8;i++) xpan_native_look_step_cube(clicks>0 ? 1:-1);
        return;
    }
    if (field==XPAN_HUD_FORMAT && xpan_pic_quality_valid!=1) return;
    int base=xpan_hud_controls_value(field,field_current(field));
    int target=field_target(field,base,clicks);
    if (target==base) return;
    pending_set(field,target);
    xpan_photo_hud_refresh();                 /* show it before asking for it */
    field_request(field,target);
    dbg_used++;
}
/* Tap on the selected WB field: next preset, then the last Kelvin value. */
static void tap_white_balance(int taps)
{
    int base=xpan_hud_controls_value(XPAN_HUD_WB,field_current(XPAN_HUD_WB)),n=COUNT(wb_presets),i=0;
    if (base>=1000) i=n; else while (i<n && wb_presets[i]!=base) i++;
    i=(i+taps)%(n+1);
    int target=i<n ? wb_presets[i]:COERCE(last_kelvin,XPAN_KELVIN_LO,XPAN_KELVIN_HI);
    if (target==base) return;
    pending_set(XPAN_HUD_WB,target); field_request(XPAN_HUD_WB,target);
}
/* Drop the pending value once Canon has it, or put things right if it does
 * not take it: one try with ML's acknowledged setter (the only place that
 * waits for Canon, a few tenths of a second), then one step of the other
 * increments (1/2 stop custom function), then Canon's value stands. */
static void settle_pending(int active)
{
    if (!active) { uint32_t old=cli(); pending_field=-1; sei(old); return; }
    if (lens_info.job_state) return;          /* after the photo */
    /* The increments Canon uses, from the values it has taken itself. */
    int m=shooting_mode,tv=m==SHOOTMODE_M || m==SHOOTMODE_TV ? lens_info.raw_shutter&7:0;
    if (tv==4) half_stops=1; else if (tv==3 || tv==5) half_stops=0;
    if (lens_info.wb_mode==WB_KELVIN && lens_info.kelvin>=XPAN_KELVIN_LO && !xpan_native_look_wb_held()) last_kelvin=lens_info.kelvin;
    int field=pending_field,target=pending_target,now=get_ms_clock();
    if (field<0) return;
    int current=field_current(field);
    if (current!=target) {
        int limit=field==XPAN_HUD_MODE ? 2000 : field==XPAN_HUD_FORMAT ? 1300 : field==XPAN_HUD_WB ? 700 : 450;
        if (now-pending_ms<limit) return;
        if (exposure_property(field) && !pending_tries++) {
            if (!exposure_set_acknowledged(field,target) && field!=XPAN_HUD_ISO &&
                field_current(field)==pending_from) {   /* not moved at all: other increments? */
                half_stops=!half_stops;
                int other=field_target(field,current,target>current ? 1:-1);
                if (other==target || !exposure_set_acknowledged(field,other)) half_stops=!half_stops;
            }
        }
    }
    uint32_t old=cli(); pending_field=-1; sei(old);
}

/* While the XPan HUD owns Live View, stop Canon's GUI from reaching the
 * screen (same mechanism ML uses for its menu and crop_rec uses in x5), so
 * Canon's focus/exposure bars and shortcut dialogs cannot paint over the HUD.
 * Restored as soon as the HUD stops owning the screen (menu, Q, playback). */
static int front_disabled_by_hud;
static void keep_canon_gui_hidden(unsigned mask)
{
    dbg_task_mask=mask; dbg_task_loops++;
    int want=!mask;
    if (want && !canon_gui_front_buffer_disabled()) {
        get_yuv422_vram();
        canon_gui_disable_front_buffer();
        clrscr();
        xpan_photo_af_hide(0); xpan_photo_hud_force_redraw();
        front_disabled_by_hud=1;
    } else if (!want && front_disabled_by_hud) {
        front_disabled_by_hud=0;
        xpan_photo_af_hide(!gui_menu_shown());
        /* ML's own menu manages the buffer while it is open. */
        if (!gui_menu_shown() && canon_gui_front_buffer_disabled()) canon_gui_enable_front_buffer(0);
    }
}

/* Canon's dial target (shutter, aperture, ISO or compensation), read from
 * Canon's state at 0x517A0. */
static int target_value(unsigned target)
{
    switch (target) {
        case XPAN_WHEEL_SHUTTER: return lens_info.raw_shutter;
        case XPAN_WHEEL_APERTURE: return lens_info.raw_aperture;
        case XPAN_WHEEL_ISO: return lens_info.raw_iso;
        case XPAN_WHEEL_COMPENSATION: return lens_info.ae;
    }
    return 0;
}
/* Key log (XPan > Debug info): the GUI task only fills this RAM ring;
 * shoot_task appends it to ML/LOGS/XPANKEYS.LOG about once a second. */
struct key_log_entry {
    uint32_t ms;
    int type,param,arg,result; /* result: 1 = to Canon/ML, 0 = consumed; -1 = target change */
    int obj,obj0,obj1,obj2;    /* raw obj pointer and its first words */
    uint16_t mask;
    int8_t field,fake;
    uint8_t target;
    int16_t value;
};
#define KEY_LOG_SIZE 1024
/* 44 kB, so only while Debug info is used: allocated by key_log_flush() and
 * kept (the hooks below may be writing). Until then nothing is logged. */
static struct key_log_entry * volatile key_log;
static volatile unsigned key_log_head;
static unsigned key_log_written;
/* A new entry with the state of the controls at this moment. */
static void key_log_begin(struct key_log_entry *e, int type)
{
    unsigned target=xpan_photo_wheel_targets();
    memset(e,0,sizeof(*e));
    e->ms=get_ms_clock(); e->type=type; e->mask=controls_block_mask(); e->field=hud_field;
    e->target=target; e->value=target_value(target);
}
static void key_log_put(const struct key_log_entry *e)
{
    uint32_t old=cli();
    if (key_log) { key_log[key_log_head%KEY_LOG_SIZE]=*e; key_log_head++; }
    sei(old);
}
int xpan_hud_controls_key(struct event *event)
{
    /* Canon's frequent status refresh (0x69) would flood the log. */
    if (!xpan_photo_debug_enabled() || event->param==GMT_OLC_INFO_CHANGED) return key_inner(event);
    /* The entry records the state before the handler and its decision. */
    struct key_log_entry entry,*e=&entry;
    key_log_begin(e,event->type);
    e->param=event->param; e->arg=event->arg; e->fake=IS_FAKE(event) ? 1:0;
    e->obj=(int)event->obj; e->obj0=event_obj_word(event,0);
    e->obj1=event_obj_word(event,1); e->obj2=event_obj_word(event,2);
    e->result=key_inner(event);
    key_log_put(&entry);
    return entry.result;
}
/* Non-button GUI events (type != 0), logged only; Canon always gets them.
 * Canon's frequent LV refresh (type 2, 0x36) is left out. */
void xpan_hud_controls_log_other(struct event *event)
{
    if (!xpan_photo_debug_enabled() || (event->type==2 && event->param==0x36)) return;
    struct key_log_entry entry;
    key_log_begin(&entry,event->type);
    entry.param=event->param; entry.arg=event->arg;
    entry.obj=(int)event->obj; entry.obj0=event_obj_word(event,0);
    entry.obj1=event_obj_word(event,1); entry.obj2=event_obj_word(event,2);
    entry.result=1;
    key_log_put(&entry);
}
/* Canon's physical-button dispatcher (EOS M 2.0.2 ROM, FF0CC564): r0 = MPU
 * button id, r1 = value (signed byte for dials). It turns buttons into the
 * GUI events ML sees (dial id 13: 2/3, id 38: 0x54...). Debug only: log
 * every call as "BTN id value" to see what the Live View dial sends. */
#define BUTTON_DISPATCH 0xFF0CC564u
#define BUTTON_DISPATCH_INSTR 0xE92D47FCu
static int button_hook_state;          /* 0 not tried, 1 installed, -1 failed */
static void button_dispatch_hook(uint32_t *regs, uint32_t *stack, uint32_t pc)
{
    if (pc!=BUTTON_DISPATCH || !xpan_photo_debug_enabled()) return;
    struct key_log_entry entry;
    key_log_begin(&entry,9);
    entry.param=(int)regs[0]; entry.arg=(int)regs[1];
    key_log_put(&entry);
}
static void button_hook_install(void)
{
    if (button_hook_state || !xpan_photo_debug_enabled()) return;
    button_hook_state=-1;
    if (*(volatile uint32_t *)BUTTON_DISPATCH!=BUTTON_DISPATCH_INSTR) return;
    int error=patch_hook_function(BUTTON_DISPATCH,BUTTON_DISPATCH_INSTR,button_dispatch_hook,
            "XPan button dispatch log");
    if (!error) button_hook_state=1;
    struct key_log_entry entry;
    key_log_begin(&entry,11);
    entry.param=button_hook_state; entry.arg=error;
    key_log_put(&entry);
}
/* Canon's "send to MPU" routine (RAM 0x38C4; the ROM debug command send_mpu
 * calls it as (class, id, data_len, data)). Debug only, log-only: record
 * every message so the one that makes the MPU forward the dial can be found.
 * Its first instruction is read at run time (code copied to RAM at boot). */
#define MPU_SEND 0x38C4u
static int mpu_hook_state;             /* 0 not tried, 1 installed, -1 failed */
static uint32_t mpu_hook_instr;
static void mpu_send_hook(uint32_t *regs, uint32_t *stack, uint32_t pc)
{
    if (pc!=MPU_SEND || !xpan_photo_debug_enabled()) return;
    /* Periodic Live View status (several per second) would bury the keys. */
    int msg=((regs[0]&0xff)<<8)|(regs[1]&0xff);
    if (msg==0x0917 || msg==0x033b || msg==0x091a) return;
    struct key_log_entry entry;
    memset(&entry,0,sizeof(entry));
    entry.ms=get_ms_clock(); entry.type=6;
    entry.param=(int)(((regs[0]&0xff)<<8)|(regs[1]&0xff)); entry.arg=(int)regs[2];
    entry.obj=(int)regs[3]; entry.obj0=entry.obj1=entry.obj2=0;
    uint32_t data=regs[3]; int len=(int)regs[2];
    if (data && (data&~0x40000000u)<0x20000000u && len>0) {
        uint8_t bytes[12]={0};
        for (int i=0;i<len && i<12;i++) bytes[i]=((volatile uint8_t *)data)[i];
        entry.obj0=(bytes[0]<<24)|(bytes[1]<<16)|(bytes[2]<<8)|bytes[3];
        entry.obj1=(bytes[4]<<24)|(bytes[5]<<16)|(bytes[6]<<8)|bytes[7];
        entry.obj2=(bytes[8]<<24)|(bytes[9]<<16)|(bytes[10]<<8)|bytes[11];
    }
    key_log_put(&entry);
}
static void mpu_hook_install(void)
{
    if (mpu_hook_state || !xpan_photo_debug_enabled()) return;
    mpu_hook_state=-1;
    mpu_hook_instr=*(volatile uint32_t *)MPU_SEND;
    int error=-1;
    /* Only a plain register push (STMFD SP!) is safe to relocate. */
    if ((mpu_hook_instr&0xFFFF0000u)==0xE92D0000u) {
        error=patch_hook_function(MPU_SEND,mpu_hook_instr,mpu_send_hook,"XPan MPU send log");
        if (!error) mpu_hook_state=1;
    }
    struct key_log_entry entry;
    memset(&entry,0,sizeof(entry));
    entry.ms=get_ms_clock(); entry.type=5; entry.param=mpu_hook_state;
    entry.arg=error; entry.obj=(int)mpu_hook_instr;
    key_log_put(&entry);
}
/* Messages from the MPU (buttons, dial, properties), Debug info only.
 * InitializeIntercom (RAM 0x380C, ROM FFA6CD9C) stores Canon's receive
 * handler mpu_recv (RAM 0x36A0, ROM FFA6CC30) at 0x4C5BC+0x14; every MPU
 * message goes through that pointer as buf = [len, class, id, data...].
 * The pointer is swapped for a logger that calls the original, only while it
 * still holds Canon's handler, so no Canon code is patched. */
#define MPU_RECV_CBR 0x4C5D0u
#define MPU_RECV_ORIGINAL 0x36A0u
static int mpu_recv_state;             /* 0 not tried, 1 installed, -1 not found */
static int (*mpu_recv_original)(uint8_t *buf, int a1, int a2, int a3);
/* Decode the HUD controls from raw MPU input while the HUD owns Live View
 * (key logs v42-v43). Returns 1 to drop the message before Canon sees it.
 *   dial : 06 26 01 ("control used"), then within 4 ms 01 05 xx (shutter),
 *          01 06 xx (aperture) or 01 08 xx (compensation, signed; RIGHT is
 *          also Canon's Av+- key and moves the dial over to it) with the
 *          value the MPU moved it to, one 1/3 or 1/2 stop per click. Turned
 *          fast, two values can follow one 06 26 01. The direction is how the
 *          value moved since the MPU's last one (not compared with the
 *          camera's value: several clicks can come before that is put back).
 *          Canon never gets these messages, so its exposure stays;
 *          shoot_task sends the camera's value back to the MPU, which
 *          confirms it with the same message. At the end of the range no new
 *          value comes, see take_blocked_clicks().
 *   LEFT : 06 26 01, 09 0C 01, 05 00 ... 05 0B, 09 0C 00: Canon would turn
 *          this into a half-press/release. A real half-press always sends
 *          the half-press switch 09 06 (with 09 18 E8) just before 09 0C 01,
 *          so 09 0C 01 without it is LEFT, and that press/release is dropped.
 *   RIGHT: 06 1A 00 (release only), left to Canon (GUI 0x27, see key_inner).
 *   status: 0A 08 [mask] 00 fields... reports the moved values again, up to
 *          some 100 ms later, and Canon takes them from there too. For 1.5 s
 *          after a click the moved one is rewritten to the camera's value.
 *          Fields by mask bit: 0 = 2 bytes, 1 = 6 (last: shutter), 2 = 5
 *          (last: aperture), 3 = 4 (last: ISO), 4 = 4, 6 = 7 (third:
 *          compensation); 5 was never seen. This fits every length in the
 *          key log of 2027-01-02 (23 masks).
 * Canon's mpu_recv only dispatches to its handlers, so a dropped message
 * leaves no state behind. */
static int dial_camera_value(int d)
{
    return d==0 ? lens_info.raw_shutter : d==1 ? lens_info.raw_aperture : lens_info.ae;
}
/* ... or the one XPan has just requested from Canon. */
static int dial_wanted_value(int d)
{
    return xpan_hud_controls_value(d==0 ? XPAN_HUD_SHUTTER : d==1 ? XPAN_HUD_APERTURE : XPAN_HUD_EV,dial_camera_value(d));
}
static int mpu_status_pin_field(uint8_t *byte, int d, int now)
{
    int v=d==2 ? (int8_t)*byte:*byte,cur=dial_camera_value(d);
    if (!mpu_dial[d].moved_ms || now-mpu_dial[d].moved_ms>=1500) return 0;
    if (v==cur || v==dial_wanted_value(d) || (!cur && d!=2)) return 0;
    *byte=cur; return 1;
}
static int mpu_status_pin(uint8_t *buf, int len, int now)
{
    static const uint8_t size[7]={2,6,5,4,4,0,7};
    static const struct { uint8_t bit,at,dial; } value[]={{1,5,0},{2,4,1},{6,2,2}};
    int changed=0;
    if (len<5) return 0;
    for (unsigned i=0;i<COUNT(value);i++) {
        int bit=value[i].bit,off=5;
        if (!(buf[3]&(1<<bit)) || (bit>5 && (buf[3]&0x20))) continue;
        for (int b=0;b<bit;b++) if (buf[3]&(1<<b)) off+=size[b];
        if (off+size[bit]<=len) changed|=mpu_status_pin_field(buf+off+value[i].at,value[i].dial,now);
    }
    return changed;
}
/* A shutter, aperture or compensation value from the MPU: returns 1 if the
 * dial moved it. */
static int mpu_dial_input(int d, int v, int now)
{
    int since=now-mpu_btn38_ms,last=mpu_dial[d].known ? mpu_dial[d].value:dial_camera_value(d);
    mpu_dial[d].known=1;
    /* The confirmation of XPan's own value, or of Canon's (the HUD's request;
     * a click's own message comes right after "control used"). */
    int ack=mpu_dial[d].ack && v==mpu_dial[d].ack-1000 && now-mpu_dial[d].ack_ms<=30;
    if (ack) mpu_dial[d].ack=0;
    else if (since>4 && v==dial_wanted_value(d)) ack=1;
    mpu_dial[d].value=v;
    if (ack || since>20 || !hud_owns_lv || (d!=2 && !dial_camera_value(d))) return 0;
    /* At the end of the range the moved value can come again: not for Canon. */
    if (v==last) return v!=dial_camera_value(d) && v!=dial_wanted_value(d);
    mpu_click_bare=0;
    uint32_t old=cli();
    wheel_clicks=COERCE(wheel_clicks+(v>last ? 1:-1),-24,24);
    mpu_dial[d].moved=1; mpu_dial[d].moved_ms=now ? now:1;
    sei(old);
    return 1;
}
static int mpu_input(uint8_t *buf, int len, int now)
{
    if (len<3) return 0;
    int cls=buf[1],id=buf[2],v=len>=4 ? buf[3]:-1;
    if (cls==0x06 && id==0x26) {
        if (mpu_click_bare) mpu_blocked++;   /* fast clicks */
        mpu_btn38_ms=now;
        /* Seen once: 06 0D xx, the click with its direction (Canon makes the
         * GUI's wheel event of it), then a 06 26 01 without a value. */
        mpu_click_bare=hud_owns_lv && now-mpu_btn13_ms>MPU_BARE_MS;
    } else if (cls==0x05 || cls==0x06 || (cls==0x09 && (id==0x06 || id==0x0c || id==0x18)))
        mpu_click_bare=0;                    /* a key or the shutter button */
    if (cls==0x06 && id==0x0d) mpu_btn13_ms=now;
    if (cls==0x09 && id==0x06) mpu_sw1_ms=now;
    if (left_swallow && now-left_swallow_ms>3000) left_swallow=0;   /* safety */
    if (left_swallow) {
        if ((cls==0x05 && (id==0x00 || id==0x0b)) || (cls==0x09 && id==0x0c && v==1)) return 1;
        if (cls==0x09 && id==0x0c && v==0) { left_swallow=0; return 1; }
    }
    /* Followed outside the HUD too, to know where the MPU stands. */
    if (cls==0x01 && v>=0 && (id==0x05 || id==0x06 || id==0x08))
        return mpu_dial_input(id==0x05 ? 0 : id==0x06 ? 1:2,id==0x08 ? (int8_t)v:v,now);
    if (!hud_owns_lv) return 0;
    /* 2 = passed on, rewritten (logged as PINNED). */
    if (cls==0x0a && id==0x08 && mpu_status_pin(buf,len,now)) return 2;
    if (cls==0x09 && id==0x0c && v==1 && now-mpu_btn38_ms<=20 && now-mpu_sw1_ms>30) {
        left_swallow=1; left_swallow_ms=now;
        request_add(&select_request,-1);
        return 1;
    }
    return 0;
}
static int mpu_recv_hook(uint8_t *buf, int a1, int a2, int a3)
{
    if (!buf || (((uint32_t)buf)&~0x40000000u)>=0x20000000u) return mpu_recv_original(buf,a1,a2,a3);
    int len=buf[0],now=get_ms_clock();
    int drop=mpu_input(buf,len,now);
    if (xpan_photo_debug_enabled()) {
        struct key_log_entry entry;
        memset(&entry,0,sizeof(entry));
        uint8_t bytes[12]={0};
        for (int i=0;i<len-1 && i<12;i++) bytes[i]=buf[i+1];
        entry.ms=now; entry.type=10; entry.arg=len; entry.param=drop;
        entry.obj0=(bytes[0]<<24)|(bytes[1]<<16)|(bytes[2]<<8)|bytes[3];
        entry.obj1=(bytes[4]<<24)|(bytes[5]<<16)|(bytes[6]<<8)|bytes[7];
        entry.obj2=(bytes[8]<<24)|(bytes[9]<<16)|(bytes[10]<<8)|bytes[11];
        key_log_put(&entry);
    }
    if (drop==1) return 0;
    return mpu_recv_original(buf,a1,a2,a3);
}
/* The message Canon itself sends for these values (class 01, 2 bytes). */
static void mpu_send_value(int id, int value)
{
    static uint8_t data[2];
    int (*send)(int,int,int,const void *)=(int (*)(int,int,int,const void *))MPU_SEND;
    data[0]=value; data[1]=0;                /* compensation: signed byte */
    send(0x01,id,2,data);
}
/* Put the camera's values back into the MPU after dial clicks. Without delay:
 * the MPU would expose with its own. */
static void dial_resync(void)
{
    for (int d=0;d<MPU_DIALS;d++) {
        if (!mpu_dial[d].moved) continue;
        int v=dial_wanted_value(d);
        uint32_t old=cli();
        mpu_dial[d].moved=0;
        int send=mpu_dial[d].value!=v && (v || d==2);
        if (send) { mpu_dial[d].ack=v+1000; mpu_dial[d].ack_ms=get_ms_clock(); }
        sei(old);
        if (send) mpu_send_value(d==0 ? 5 : d==1 ? 6:8,v);
    }
}
/* Installed while the XPan photo UI is active: the HUD controls need it. */
static void mpu_recv_install(void)
{
    if (mpu_recv_state || !xpan_photo_ui_active()) return;
    volatile uint32_t *cbr=(volatile uint32_t *)MPU_RECV_CBR;
    mpu_recv_state=-1;
    if (*cbr!=MPU_RECV_ORIGINAL) return;
    mpu_recv_original=(int (*)(uint8_t *,int,int,int))MPU_RECV_ORIGINAL;
    *cbr=(uint32_t)mpu_recv_hook;
    mpu_recv_state=1;
}

/* Diagnostics (Debug info): who erases the HUD, and is the AF frame known?
 * Sample three HUD-band pixels on screen; log each change of them and of
 * the AF-frame inputs. A HUD pixel turning empty also forces a HUD redraw. */
int xpan_photo_get_hud_y(void);              /* cropmarks.c */
int get_afframe_rect(int *x, int *y, int *w, int *h, int *W, int *H);
void xpan_native_capture_diag(char *buf, int size);   /* xpan-native-look.c */
static void hud_watch(unsigned mask)
{
    if (!xpan_photo_debug_enabled() || mask || !lv) return;
    uint8_t *real=bmp_vram_real();
    int y=xpan_photo_get_hud_y();
    if (!real || y<0 || y+XPAN_PHOTO_HUD_HEIGHT>480) return;
    int p0=real[(xpan_photo_get_hud_top_y()+2)*BMPPITCH+360],p1=real[(y+100)*BMPPITCH+700],p2=real[(y+200)*BMPPITCH+20];
    int px=(p0<<16)|(p1<<8)|p2;
    int ax=0,ay=0,aw=0,ah=0,W=0,H=0;
    int af=get_afframe_rect(&ax,&ay,&aw,&ah,&W,&H)|(is_manual_focus()?2:0)|(lens_info.lens_exists?4:0);
    static int last_px=-1,last_af=-1,last_ax=-1;
    if (px!=last_px || af!=last_af || ax!=last_ax) {
        struct key_log_entry entry;
        memset(&entry,0,sizeof(entry));
        entry.ms=get_ms_clock(); entry.type=2; entry.param=px; entry.arg=af;
        entry.obj=ax; entry.obj0=ay; entry.obj1=aw; entry.obj2=ah; entry.field=CURRENT_GUI_MODE;
        key_log_put(&entry);
        if (last_px>=0 && (!p0 || !p1 || !p2)) xpan_photo_hud_force_redraw();
        last_px=px; last_af=af; last_ax=ax;
    }
}
static void key_log_flush(void)
{
    static int tried;
    if (!key_log && !tried && xpan_photo_debug_enabled()) {
        tried=1;
        key_log=malloc(KEY_LOG_SIZE*sizeof(struct key_log_entry));
    }
    button_hook_install();
    mpu_hook_install();
    mpu_recv_install();
    static int last_ms,last_target=-1,last_value;
    if (!xpan_photo_debug_enabled() || !key_log) { key_log_written=key_log_head; return; }
    /* Canon's dial target value, logged whenever it changes. */
    unsigned target=xpan_photo_wheel_targets();
    int value=target_value(target);
    if ((int)target!=last_target || value!=last_value) {
        struct key_log_entry entry;
        key_log_begin(&entry,0);
        entry.param=-1;
        key_log_put(&entry);
        last_target=target; last_value=value;
    }
    static int last_dispsize=-1;
    if (lv_dispsize!=last_dispsize) {
        struct key_log_entry entry;
        key_log_begin(&entry,8);
        entry.param=lv_dispsize;
        key_log_put(&entry);
        last_dispsize=lv_dispsize;
    }
    unsigned head=key_log_head;
    /* Capture path state (xpan-native-look.c), logged when it changes. */
    static char last_diag[240];
    char diag[240];
    xpan_native_capture_diag(diag,sizeof(diag));
    int diag_changed=strcmp(diag,last_diag)!=0;
    if ((head==key_log_written && !diag_changed) || get_ms_clock()-last_ms<1000) return;
    last_ms=get_ms_clock();
    FILE *f=FIO_CreateFileOrAppend("ML/LOGS/XPANKEYS.LOG");
    if (!f) return;
    char line[300];
    if (diag_changed) {
        int n=snprintf(line,sizeof(line),"%8d CAPTURE %s\n",(int)get_ms_clock(),diag);
        if (n>0) FIO_WriteFile(f,line,MIN(n,(int)sizeof(line)-1));
        memcpy(last_diag,diag,sizeof(last_diag));
    }
    if (head-key_log_written>KEY_LOG_SIZE) {
        int n=snprintf(line,sizeof(line),"--- %d entries lost\n",(int)(head-key_log_written-KEY_LOG_SIZE));
        FIO_WriteFile(f,line,n);
        key_log_written=head-KEY_LOG_SIZE;
    }
    for (;key_log_written!=head;key_log_written++) {
        const struct key_log_entry *e=&key_log[key_log_written%KEY_LOG_SIZE];
        int n=e->type==10
            ? snprintf(line,sizeof(line),"%8d MPU RECV len %d: %08x %08x %08x%s\n",
                (int)e->ms,e->arg,e->obj0,e->obj1,e->obj2,e->param==1 ? " DROPPED":e->param==2 ? " PINNED":"")
            : e->type==12
            ? snprintf(line,sizeof(line),"%8d CLICK %d without a value: %d (%s at %d) field %d\n",
                (int)e->ms,e->param,e->arg,e->obj==0 ? "Tv":e->obj==1 ? "Av":"Ev",e->obj0,e->field)
            : e->type==2
            ? snprintf(line,sizeof(line),"%8d HUDWATCH px %06x af %d (1 rect,2 MF,4 lens) rect %d,%d %dx%d guimode %d\n",
                (int)e->ms,e->param,e->arg,e->obj,e->obj0,e->obj1,e->obj2,e->field)
            : e->type==7
            ? snprintf(line,sizeof(line),"%8d ZOOM stage %d (0 start,1 direct,2 pre,3 retry) req %x now %x gui_state %d guimode %d rec %d\n",
                (int)e->ms,e->param,e->arg,e->obj,e->obj0,e->obj1,e->obj2)
            : e->type==8
            ? snprintf(line,sizeof(line),"%8d DISPSIZE now %x\n",(int)e->ms,e->param)
            : e->type==5
            ? snprintf(line,sizeof(line),"%8d MPU HOOK state %d error %x instr %08x\n",
                (int)e->ms,e->param,e->arg,e->obj)
            : e->type==6
            ? snprintf(line,sizeof(line),"%8d MPU SEND class %02x id %02x len %d data %08x %08x %08x\n",
                (int)e->ms,(e->param>>8)&0xff,e->param&0xff,e->arg,e->obj0,e->obj1,e->obj2)
            : e->type==11
            ? snprintf(line,sizeof(line),"%8d BUTTON HOOK state %d error %x\n",(int)e->ms,e->param,e->arg)
            : e->type==9
            ? snprintf(line,sizeof(line),"%8d BTN id %d value %d (0x%x) field %d target %x value %d\n",
                (int)e->ms,e->param,(int)(signed char)e->arg,e->arg,e->field,e->target,e->value)
            : e->param==-1
            ? snprintf(line,sizeof(line),"%8d TARGET %x value %d field %d mask %x\n",
                (int)e->ms,e->target,e->value,e->field,e->mask)
            : snprintf(line,sizeof(line),"%8d t%d ev %3x arg %x obj %x [%x %x %x] fake %d mask %x field %d target %x value %d -> %s\n",
                (int)e->ms,e->type,e->param,e->arg,e->obj,e->obj0,e->obj1,e->obj2,e->fake,e->mask,e->field,e->target,e->value,
                e->result ? "pass":"CONSUMED");
        if (n>0) FIO_WriteFile(f,line,MIN(n,(int)sizeof(line)-1));
    }
    FIO_CloseFile(f);
}

static void blocked_click_log(int clicks, int sign, int dial, int value)
{
    if (!xpan_photo_debug_enabled()) return;
    struct key_log_entry entry;
    key_log_begin(&entry,12);
    entry.param=clicks; entry.arg=sign; entry.obj=dial; entry.obj0=value;
    key_log_put(&entry);
}
/* Dial clicks without a value (README-XPAN-MPU.md): with the lens wide open
 * in Av the MPU cannot go lower and only says "control used". The end it
 * stands at gives the direction. */
static void take_blocked_clicks(int active)
{
    uint32_t old=cli();
    if (mpu_click_bare && get_ms_clock()-mpu_btn38_ms>=MPU_BARE_MS) { mpu_click_bare=0; mpu_blocked++; }
    int clicks=mpu_blocked; mpu_blocked=0;
    sei(old);
    if (!clicks || !active) return;
    /* What the dial moves, from Canon's own state; else by the mode. */
    unsigned target=xpan_photo_wheel_targets();
    int d=target==XPAN_WHEEL_COMPENSATION ? 2 : target==XPAN_WHEEL_APERTURE ? 1 : target==XPAN_WHEEL_SHUTTER ? 0 :
        shooting_mode==SHOOTMODE_AV;
    int v=mpu_dial[d].known ? mpu_dial[d].value:dial_camera_value(d);
    int sign=d==2 ? xpan_dial_blocked_sign(v,-24,24) : !v ? 0 :
        d==1 ? xpan_dial_blocked_sign(v,lens_info.raw_aperture_min,lens_info.raw_aperture_max)
             : xpan_dial_blocked_sign(v,16,FASTEST_SHUTTER_SPEED_RAW);
    blocked_click_log(clicks,sign,d,v);
    old=cli(); wheel_clicks=COERCE(wheel_clicks+sign*clicks,-24,24); sei(old);
}
/* UP/DOWN presses and dial clicks (decoded from raw MPU input, or forwarded
 * with a direction as GUI events 2/3) on the selected field, clockwise = up.
 * All that arrived since the last pass count as one change. The MPU's copy of
 * its dial target is put back first. A change that comes while Canon is busy
 * is put off for up to a second, without holding this task. */
static void handle_values(int active)
{
    static int waiting_since;
    dial_resync();
    if (!active) { uint32_t old=cli(); wheel_clicks=0; value_request=0; wb_taps=0; sei(old); waiting_since=0; return; }
    if (!wheel_clicks && !value_request && !wb_taps) { waiting_since=0; return; }
    int now=get_ms_clock();
    if (!waiting_since) waiting_since=now ? now:1;
    int taking=lens_info.job_state || sensor_cleaning || ml_shutdown_requested;
    if ((taking && now-waiting_since<1000) || ((icu_uilock&0xff) && now-waiting_since<300)) return;
    waiting_since=0;
    uint32_t old=cli();
    int clicks=wheel_clicks+value_request,taps=wb_taps;
    wheel_clicks=0; value_request=0; wb_taps=0;
    sei(old);
    if (taking) return;                       /* a photo is on its way: drop them */
    if (taps) tap_white_balance(taps);
    change_value(hud_field,clicks);
}
/* The newest touch point only, and not faster than Canon follows. */
static void handle_af_touch(int active)
{
    if (!af_touch || (active && get_ms_clock()-af_touch_ms<60)) return;
    uint32_t old=cli(); uint32_t t=af_touch; af_touch=0; sei(old);
    if (!active) return;
    af_touch_ms=get_ms_clock();
    xpan_photo_touch_af(t&0xffff,(t>>16)&0x7fff);
}

/* Canon's INFO display modes (changed while XPan was off) must not survive
 * into XPan: return Canon to its clean overlay mode (EOS M state 3) with ML
 * INFO presses. At most 6 presses per episode, so an unexpected state can
 * never make XPan cycle the display forever. */
void xpan_photo_hud_force_redraw(void);   /* xpan-photo-hud.inc */
static void keep_clean_display(unsigned mask)
{
    /* Canon's own erase of its previous display mode cannot reach the screen
     * while its GUI layer is hidden, so its icons would stay frozen there:
     * on every overlay-mode change, clear and redraw ML's layer. */
    static int last_mode=-1;
    int mode=LV_OVERLAYS_MODE;
    if (mode!=last_mode) {
        if (last_mode>=0 && lv && !mask && canon_gui_front_buffer_disabled()) {
            clrscr(); redraw(); xpan_photo_hud_force_redraw();
        }
        last_mode=mode;
    }
    static int tries,last_ms;
    if (!lv || mask || LV_OVERLAYS_MODE==3) { if (LV_OVERLAYS_MODE==3 || !lv) tries=0; return; }
    if (tries>=6 || get_halfshutter_pressed() || lens_info.job_state || get_ms_clock()-last_ms<500) return;
    tries++; last_ms=get_ms_clock();
    fake_simple_button(BGMT_INFO);
}

/* XPan needs a predictable exposure and Canon's look settings unlocked:
 * Tv, Av or M. Anything else (P, Creative Auto, scene modes) is switched to M
 * while XPan is ON. Three quick tries, then one every 10 s for as long as the
 * mode is wrong; the A+ dial position never gets here (XPan is off there). */
static void keep_manual_mode(void)
{
    static int tries,last_ms;
    int m=shooting_mode;
    if (m==SHOOTMODE_M || m==SHOOTMODE_AV || m==SHOOTMODE_TV) { tries=0; return; }
    if (lens_info.job_state || get_ms_clock()-last_ms<(tries<3 ? 1500:10000)) return;
    tries++; last_ms=get_ms_clock();
    if (m==SHOOTMODE_P) { set_shooting_mode(SHOOTMODE_M); return; }
    int target=SHOOTMODE_M;
    prop_request_change_wait(PROP_SHOOTING_MODE,&target,4,1000);
}

/* Leaving the XPan photo UI (movie mode, XPan off, green Auto): the HUD
 * bitmap is not redrawn any more, so clear it once. */
static void clear_hud_on_exit(void)
{
    static int was_active;
    int active=xpan_photo_ui_active();
    if (was_active && !active && lv && !gui_menu_shown()) { clrscr(); redraw(); }
    was_active=active;
}

/* Next Canon magnification at the AF frame: 1x -> 5x -> 10x -> 1x.
 * PROP_LV_DISPSIZE must be on the EOS M write allow-list (property.c). */
static void zoom_log(int stage, int requested)
{
    if (!xpan_photo_debug_enabled()) return;
    struct key_log_entry entry,*e=&entry;
    key_log_begin(e,7);
    e->param=stage; e->arg=requested; e->obj=lv_dispsize;
    e->obj0=gui_state; e->obj1=CURRENT_GUI_MODE; e->obj2=RECORDING;
    key_log_put(e);
}
static void xpan_zoom_step(void)
{
    int from=lv_dispsize;
    zoom_log(0,from);
    int to=from==1 ? 5 : from==5 ? 10 : 1;
    dbg_zoom_req++; dbg_zoom_from=from;
    if (!lv || RECORDING) { dbg_zoom_to=-1; return; }
    prop_request_change_wait(PROP_LV_DISPSIZE,&to,4,1000);
    zoom_log(1,to);
    dbg_zoom_to=lv_dispsize;
}

/* Called from ML's shoot_task loop: every 50 ms, or within 10 ms of input. */
void xpan_hud_controls_step(void)
{
    record_ui_state();
    clear_hud_on_exit();
    unsigned mask=controls_block_mask();
    /* Canon's GUI stays hidden in XPan Live View even with the layout off. */
    keep_canon_gui_hidden(mask&~32u);
    uint32_t old=cli(); int moves=select_request,infos=info_request; select_request=0; info_request=0; sei(old);
    if (!(mask&~32u) && (infos&1)) xpan_photo_info_toggle();
    if (!(mask&~32u)) keep_manual_mode();
    keep_clean_display(mask&~32u);
    settle_pending(!(mask&~32u));
    if (!xpan_hud_controls_field_enabled(hud_field)) select_step(1);
    if (!mask) while (moves) { select_step(moves>0 ? 1:-1); moves+=moves>0 ? -1:1; }
    /* Movie: 1:1 crop toggle and long Q/SET. */
    old=cli(); int crop_toggle=crop_toggle_request; crop_toggle_request=0;
    int movie_long=movie_set_ms>0 && get_ms_clock()-movie_set_ms>=500;
    if (movie_long) movie_set_ms=-1;
    sei(old);
    if (movie_long) fake_simple_button(BGMT_Q_SET);
    if (crop_toggle && is_movie_mode() && !RECORDING) {
        if (!is_crop_hack_supported()) NotifyBox(2000,"1:1 crop: 1080p only, not while recording");
        else if (video_mode_crop) { movie_crop_hack_disable(); NotifyBox(1500,"1:1 crop OFF"); }
        else { movie_crop_hack_enable(); NotifyBox(1500,"1:1 crop ON (1920x1080)"); }
    }
    old=cli(); int zoom=zoom_request; zoom_request=0;
    int long_set=set_down_ms>0 && get_ms_clock()-set_down_ms>=500;
    if (long_set) set_down_ms=-1;
    sei(old);
    if (zoom && !(mask&~32u)) xpan_zoom_step();
    /* Held Q/SET: Canon's Q screen. menu.c ignores fake events, so this
     * reaches Canon directly. */
    if (long_set) fake_simple_button(BGMT_Q_SET);
    hud_watch(mask);
    hud_owns_lv=!mask;                    /* mpu_input decodes the controls */
    mpu_recv_install();
    take_blocked_clicks(!mask);
    handle_values(!mask);
    handle_af_touch(!mask);
    if (mask&16) xpan_photo_hud_refresh();    /* XPan off or movie mode: frees its buffers */
    if (!(mask&~32u)) {
        xpan_photo_af_bring_inside();
        xpan_photo_hud_refresh();         /* HUD and AF box; skips identical frames */
    }
    key_log_flush();
}
