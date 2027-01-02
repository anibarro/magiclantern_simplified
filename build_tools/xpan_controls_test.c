/* The XPan HUD controls against a simulated Canon (run by
 * xpan_host_tests.sh): it applies a requested setting after a delay, refuses
 * values its custom functions do not have, and can be busy with a photo.
 * The wheel is tested from the messages of a simulated button controller
 * (MPU) that stops at the ends of the shutter and aperture ranges.
 * xpan_controls_cut.inc is cut out of src/xpan-hud-controls.c. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "xpan_sim_defs.inc"
#include "xpan-mode.h"
#include "xpan-hud-controls.h"
#define MIN(a,b) ((a)<(b) ? (a):(b))
#define MAX(a,b) ((a)>(b) ? (a):(b))
#define ABS(a) ((a)<0 ? -(a):(a))
#define COERCE(x,lo,hi) MAX(MIN(x,hi),lo)
#define COUNT(x) ((int)(sizeof(x)/sizeof((x)[0])))
#define MAX_ISO 128
#define FASTEST_SHUTTER_SPEED_RAW 152
#define PICQ_LARGE_FINE 0x3010000
#define MPU_BARE_MS 40
#include "xpan-hud-values.inc"
static int failed;
#define CHECK(c) do { if (!(c)) { failed++; printf("FAILED line %d: %s\n",__LINE__,#c); } } while (0)
static uint32_t cli(void) { return 0; }
static void sei(uint32_t o) { (void)o; }

static int now_ms=1000;
static int get_ms_clock(void) { return now_ms; }
static struct { int raw_iso,raw_shutter,raw_aperture,raw_aperture_min,raw_aperture_max,ae,wb_mode,kelvin,lens_exists,job_state; } lens_info=
    {72,112,59,32,80,0,WB_AUTO,5200,1,0};
static int drive_mode,metering_mode=3,shooting_mode=SHOOTMODE_M,pic_quality=PICQ_LARGE_FINE,xpan_pic_quality_valid=1;
static int icu_uilock,sensor_cleaning,ml_shutdown_requested,dbg_used,hud_field;
static volatile int wheel_clicks,value_request,wb_taps;
static int expo_override_active(void) { return 0; }
static volatile int select_request,hud_owns_lv=1,mpu_btn38_ms,mpu_sw1_ms,mpu_dial_armed,mpu_dial_drop_ms;
static volatile int mpu_click_bare,mpu_blocked,left_swallow,left_swallow_ms,dial_resync_id;
static volatile int mpu_dial_id;
static void blocked_click_log(int clicks, int sign, int av) { (void)clicks; (void)sign; (void)av; }
static int mpu_av_min,mpu_av_max;                /* 0 = as the lens says */
static int mpu_tv,mpu_av;                        /* the MPU's copies */
static struct xpan_dial dial_tv,dial_av;
/* The MPU takes the camera's value only mpu_deaf ms after a click. */
static int mpu_deaf,clicked_ms,half_shutter;
static int get_halfshutter_pressed(void) { return half_shutter; }
static void mpu_send_dial(int id, int value)
{
    if (now_ms-clicked_ms<mpu_deaf) return;
    if (id==5) mpu_tv=value; else mpu_av=value;
}
static void request_add(volatile int *c, int n) { *c+=n; }
static unsigned wheel_target;
unsigned xpan_photo_wheel_targets(void) { return wheel_target; }
static int shown,redraws,looks,requests,waited;
enum { PROP_ISO=1,PROP_SHUTTER,PROP_APERTURE,PROP_AE,PROP_WB_MODE_LV,PROP_WB_MODE_PH,PROP_DRIVE,PROP_METERING_MODE };

/* --- Canon: the newest request for each property, applied after 'delay' --- */
static int delay=120,half_only,refuse;
static struct { int at,value; } queue[8];
static int takes(int p, int v)
{
    if (refuse) return 0;
    if (p==PROP_SHUTTER || p==PROP_APERTURE || p==PROP_AE) { int r=ABS(v)&7; return half_only ? r==0||r==4 : r==0||r==3||r==5; }
    return 1;
}
static void apply_property(int p, int v)
{
    if (!takes(p,v)) return;
    if (p==PROP_ISO) lens_info.raw_iso=v;
    if (p==PROP_SHUTTER) lens_info.raw_shutter=mpu_tv=v;   /* Canon tells the MPU */
    if (p==PROP_APERTURE) lens_info.raw_aperture=mpu_av=v;
    if (p==PROP_AE) lens_info.ae=v;
    if (p==PROP_WB_MODE_LV) lens_info.wb_mode=v;
    if (p==PROP_DRIVE) drive_mode=v;
    if (p==PROP_METERING_MODE) metering_mode=v;
}
static void prop_request_change(int p, const void *v, int n) { (void)n; requests++; queue[p].value=*(const int *)v; queue[p].at=now_ms+delay; }
static void canon(int ms)
{
    now_ms+=ms;
    for (int p=1;p<8;p++) if (queue[p].at && now_ms>=queue[p].at) { queue[p].at=0; apply_property(p,queue[p].value); }
}
static int acknowledged(int p, int v) { waited++; canon(200); if (!takes(p,v)) return 0; apply_property(p,v); return 1; }
static int lens_set_rawiso(int v) { return acknowledged(PROP_ISO,v); }
static int lens_set_rawshutter(int v) { return acknowledged(PROP_SHUTTER,v); }
static int lens_set_rawaperture(int v) { return acknowledged(PROP_APERTURE,v); }
static int lens_set_ae(int v) { return acknowledged(PROP_AE,v); }
static void lens_set_kelvin(int k) { lens_info.kelvin=k; lens_info.wb_mode=WB_KELVIN; }
static void set_shooting_mode(int m) { shooting_mode=m; }
static void xpan_photo_capture_format_set(int q) { pic_quality=q; }
static void xpan_native_look_step_cube(int s) { looks+=s; }
static void xpan_photo_hud_refresh(void);
int xpan_hud_controls_field_enabled(int f) { return f!=XPAN_HUD_FOCUS; }
#include "xpan_controls_cut.inc"
static void xpan_photo_hud_refresh(void) { redraws++; shown=xpan_hud_controls_value(hud_field,field_current(hud_field)); }

static int mpu_input(uint8_t *buf, int len, int now);
static void message(int cls, int id, int v) { uint8_t b[5]={5,cls,id,v,0}; mpu_input(b,5,now_ms); }
/* One click of the wheel, as the MPU reports it. 'echo': at the end of the
 * range it repeats the value, instead of sending none (not known which). */
static void wheel(int sign, int echo)
{
    int av=shooting_mode==SHOOTMODE_AV || wheel_target==XPAN_WHEEL_APERTURE;
    int *v=av ? &mpu_av:&mpu_tv, was=*v; clicked_ms=now_ms;
    *v=av ? COERCE(was+3*sign,mpu_av_min ? mpu_av_min:lens_info.raw_aperture_min,mpu_av_max ? mpu_av_max:lens_info.raw_aperture_max) : COERCE(was+3*sign,16,152);
    message(0x06,0x26,1);
    if (*v!=was || echo) message(0x01,av ? 6:5,*v);
}
static void run(int ms) { for (int t=0;t<ms;t+=10) { canon(10); settle_pending(1); take_blocked_clicks(1); handle_values(1); xpan_photo_hud_refresh(); } }

int main(void)
{
    /* One click: on the screen at once, in the camera a moment later. */
    hud_field=XPAN_HUD_SHUTTER; wheel_clicks=1; run(10);
    CHECK(shown==115); CHECK(lens_info.raw_shutter==112); run(200); CHECK(lens_info.raw_shutter==115 && pending_field<0);
    /* 12 fast clicks: nothing lost, nothing shown backwards, few requests. */
    requests=0; int last=0;
    for (int i=0;i<12;i++) { wheel_clicks++; run(20); CHECK(shown>last); last=shown; }
    CHECK(shown==147); run(700); CHECK(lens_info.raw_shutter==147); CHECK(shown==147); CHECK(requests<=12 && !waited);
    /* A burst between two passes is one request. */
    requests=0; wheel_clicks=-12; run(10); CHECK(requests==1); run(600); CHECK(lens_info.raw_shutter==115);
    /* The ends: stops, and asks Canon for nothing. */
    wheel_clicks=24; run(700); CHECK(lens_info.raw_shutter==152); requests=0; wheel_clicks=5; run(700);
    CHECK(lens_info.raw_shutter==152 && !requests);
    hud_field=XPAN_HUD_APERTURE; wheel_clicks=-24; run(700); CHECK(lens_info.raw_aperture==32);
    wheel_clicks=1; run(700); CHECK(lens_info.raw_aperture==35);
    /* Canon set to 1/2 stops: found out with the first click, then no waits. */
    half_only=1; lens_info.raw_shutter=112; hud_field=XPAN_HUD_SHUTTER; waited=0; wheel_clicks=1; run(1200);
    CHECK(lens_info.raw_shutter==116 && half_stops==1); waited=0; wheel_clicks=2; run(700); CHECK(lens_info.raw_shutter==124 && !waited);
    half_only=0; lens_info.raw_shutter=115; run(20); CHECK(!half_stops);
    /* Canon refuses: the HUD goes back to the truth and stays usable. */
    refuse=1; wheel_clicks=1; run(10); CHECK(shown==117); run(1500); CHECK(shown==115 && pending_field<0 && !half_stops);
    refuse=0; wheel_clicks=1; run(700); CHECK(lens_info.raw_shutter==117);
    /* While a photo is taken: waits, does not block; dropped if it is long. */
    lens_info.job_state=1; requests=0; waited=0; wheel_clicks=1; run(300); CHECK(!requests && wheel_clicks==1);
    lens_info.job_state=0; run(300); CHECK(lens_info.raw_shutter==120 && !waited);
    lens_info.job_state=1; wheel_clicks=1; run(1500); lens_info.job_state=0; run(500); CHECK(lens_info.raw_shutter==120 && !wheel_clicks);
    /* The menu opens before Canon answered. */
    wheel_clicks=1; run(10); settle_pending(0); CHECK(pending_field<0); run(600);
    /* Compensation through zero, UP/DOWN keys. */
    hud_field=XPAN_HUD_EV; value_request=-1; run(300); CHECK(lens_info.ae==-3); value_request=2; run(300); CHECK(lens_info.ae==3);
    /* White balance: presets, Kelvin and back without touch; taps go round. */
    hud_field=XPAN_HUD_WB; wheel_clicks=1; run(300); CHECK(lens_info.wb_mode==WB_SUNNY);
    wheel_clicks=6; run(900); CHECK(lens_info.wb_mode==WB_KELVIN); int k=lens_info.kelvin;
    wheel_clicks=1; run(900); CHECK(lens_info.kelvin==k+100); wheel_clicks=-24; run(900); wheel_clicks=-24; run(900);
    CHECK(lens_info.wb_mode!=WB_KELVIN); lens_info.wb_mode=WB_FLASH; wb_taps=1; run(900); CHECK(lens_info.wb_mode==WB_KELVIN);
    wb_taps=1; run(900); CHECK(lens_info.wb_mode==WB_AUTO);
    lens_info.wb_mode=WB_CUSTOM; wheel_clicks=1; run(900); CHECK(lens_info.wb_mode==WB_AUTO);
    /* The rest. */
    hud_field=XPAN_HUD_DRIVE; wheel_clicks=1; run(300); CHECK(drive_mode==DRIVE_CONTINUOUS);
    hud_field=XPAN_HUD_FORMAT; wheel_clicks=1; run(300); CHECK(pic_quality==PICQ_RAW_JPG_LARGE_FINE); wheel_clicks=1; run(300); CHECK(pic_quality==PICQ_LARGE_FINE);
    hud_field=XPAN_HUD_MODE; wheel_clicks=1; run(300); CHECK(shooting_mode==SHOOTMODE_TV);
    hud_field=XPAN_HUD_LUT; wheel_clicks=3; run(20); CHECK(looks==3);
    hud_field=XPAN_HUD_ISO; wheel_clicks=-24; run(900); CHECK(lens_info.raw_iso==0); wheel_clicks=24; run(900); CHECK(lens_info.raw_iso==128);
    /* The wheel: every field in both directions, also with the shutter or
     * aperture the MPU moves at the end of its range. */
    wb_taps=0; lens_info.raw_aperture_min=37; lens_info.raw_aperture_max=72;
    for (int c=0;c<3*3*2;c++) {
        static const int av[]={37,56,72},tv[]={16,112,152};
        shooting_mode=c/6==0 ? SHOOTMODE_AV:SHOOTMODE_M; wheel_target=c/6==2 ? XPAN_WHEEL_APERTURE : c/6==1 ? XPAN_WHEEL_SHUTTER:0;
        lens_info.raw_aperture=mpu_av=av[c/2%3]; lens_info.raw_shutter=mpu_tv=tv[c/2%3];
        int a=lens_info.raw_aperture,s=lens_info.raw_shutter;
        hud_field=XPAN_HUD_ISO; lens_info.raw_iso=96;
        wheel(-1,c&1); run(300); CHECK(lens_info.raw_iso==88); wheel(1,c&1); run(300); CHECK(lens_info.raw_iso==96);
        for (int i=0;i<4;i++) { wheel(-1,c&1); run(30); } run(400); CHECK(lens_info.raw_iso==0);
        for (int i=0;i<4;i++) { wheel(1,c&1); run(30); } run(400); CHECK(lens_info.raw_iso==96);
        hud_field=XPAN_HUD_WB; lens_info.wb_mode=WB_SUNNY; wheel(-1,c&1); run(300); CHECK(lens_info.wb_mode==WB_AUTO);
        wheel(1,c&1); run(300); CHECK(lens_info.wb_mode==WB_SUNNY);
        hud_field=XPAN_HUD_LUT; looks=0; wheel(-1,c&1); run(300); CHECK(looks==-1); wheel(1,c&1); run(300); CHECK(looks==0);
        CHECK(lens_info.raw_aperture==a && lens_info.raw_shutter==s);
        /* Other controls say "control used" too: LEFT, half-press, a button, a tap. */
        lens_info.raw_iso=96; hud_field=XPAN_HUD_ISO; select_request=0;
        message(6,0x26,1); message(9,0x0c,1); run(300); message(5,0x0b,0); message(9,0x0c,0); CHECK(select_request==-1);
        message(6,0x26,1); message(9,0x18,0xe8); message(9,6,0); message(9,0x0c,1); run(300); CHECK(select_request==-1);
        message(6,0x26,1); message(6,0x1a,0); run(300);
        message(6,0x26,1); mpu_click_bare=0; run(300);   /* key_inner() on the GUI event */
        CHECK(lens_info.raw_iso==96 && !wheel_clicks);
    }
    /* M, the dial moves the aperture, Canon's selection cannot be read. Live
     * View messages in between (class 09, not a key) do not matter. */
    shooting_mode=SHOOTMODE_M; hud_field=XPAN_HUD_ISO; lens_info.raw_aperture=mpu_av=37; lens_info.raw_shutter=mpu_tv=112;
    for (int last=0;last<=6;last+=last ? 1:5) {
        mpu_dial_id=last; lens_info.raw_iso=96; message(6,0x26,1); message(9,0x2e,1); run(300); CHECK(lens_info.raw_iso==88);
    }
    /* Both at an end: the one the dial moved last. */
    lens_info.raw_shutter=mpu_tv=152; mpu_dial_id=6; message(6,0x26,1); run(300); CHECK(lens_info.raw_iso==80);
    mpu_dial_id=5; message(6,0x26,1); run(300); CHECK(lens_info.raw_iso==88);
    lens_info.raw_shutter=mpu_tv=112;
    /* Reported from the camera (v1.15): left did nothing for ISO, compensation
     * and WB after right, while shutter and aperture worked. Every field, slow
     * and fast, whether the MPU takes the camera's value at once, only some
     * time after a click, or never. */
    static const int deaf[]={0,25,55,1000000}, steps[]={1,1,1,-1,-1,-1,-1,1,-1,1,1,-1,1,1,1,1,-1,-1,-1,-1}, pause[]={10,30,70,120,400};
    for (int c=0;c<4*5*2*2;c++) {
        mpu_deaf=deaf[c%4]; int ms=pause[c/4%5], av=c/20%2;
        shooting_mode=av ? SHOOTMODE_AV:SHOOTMODE_TV; wheel_target=0; half_only=half_stops=c/40;
        lens_info.raw_aperture=mpu_av=56; lens_info.raw_shutter=mpu_tv=112; lens_info.raw_iso=96; lens_info.ae=0; drive_mode=DRIVE_SINGLE;
        memset(&dial_tv,0,sizeof(dial_tv)); memset(&dial_av,0,sizeof(dial_av)); run(500);
        hud_field=XPAN_HUD_LUT; looks=0; int sum=0;
        for (unsigned i=0;i<COUNT(steps);i++) { wheel(steps[i],0); run(ms); sum+=steps[i]; CHECK(looks==sum); }
        hud_field=XPAN_HUD_ISO; for (int k=0;k<2;k++) { wheel(1,0); run(ms); } wheel(-1,0); run(ms); wheel(-1,0); run(500); CHECK(lens_info.raw_iso==96);
        wheel(-1,0); run(500); CHECK(lens_info.raw_iso==88); wheel(1,0); run(500); CHECK(lens_info.raw_iso==96);
        hud_field=XPAN_HUD_EV; for (int k=0;k<3;k++) { wheel(1,0); run(ms); } for (int k=0;k<4;k++) { wheel(-1,0); run(ms); } run(500); CHECK(lens_info.ae==(half_only ? -4:-3));
        hud_field=XPAN_HUD_WB; lens_info.wb_mode=WB_SHADE; run(20); wheel(1,0); run(ms); wheel(-1,0); run(ms); wheel(-1,0); run(900); CHECK(lens_info.wb_mode==WB_SUNNY);
        /* The camera's exposure did not move, and the MPU is back on it. */
        CHECK(lens_info.raw_aperture==56 && lens_info.raw_shutter==112);
        if (mpu_deaf<100) CHECK(mpu_av==56 && mpu_tv==112);
        /* Shutter / aperture themselves, then ISO again. */
        hud_field=av ? XPAN_HUD_APERTURE:XPAN_HUD_SHUTTER; int *v=av ? &lens_info.raw_aperture:&lens_info.raw_shutter,was=*v;
        wheel(1,0); run(500); CHECK(*v>was); wheel(-1,0); run(500); CHECK(*v==was); wheel(-1,0); run(500); CHECK(*v<was);
        hud_field=XPAN_HUD_ISO; lens_info.raw_iso=96; wheel(-1,0); run(500); CHECK(lens_info.raw_iso==88); wheel(1,0); run(500); CHECK(lens_info.raw_iso==96);
    }
    half_only=half_stops=mpu_deaf=0;
    /* A half-press right after a click: the MPU gets the camera's value now. */
    shooting_mode=SHOOTMODE_AV; lens_info.raw_aperture=mpu_av=56; run(20); wheel(1,0); CHECK(mpu_av==59); half_shutter=1; run(10); CHECK(mpu_av==56); half_shutter=0; run(500);
    /* Aperture itself: stays at its end. */
    shooting_mode=SHOOTMODE_AV; wheel_target=0; hud_field=XPAN_HUD_APERTURE; lens_info.raw_aperture=mpu_av=37;
    wheel(-1,0); run(300); CHECK(lens_info.raw_aperture==37); wheel(1,0); run(300); CHECK(lens_info.raw_aperture==40);
    wheel(-1,0); run(300); CHECK(lens_info.raw_aperture==37);
    /* Not ours any more: input is dropped, not kept for later. */
    wheel_clicks=3; value_request=1; handle_values(0); CHECK(!wheel_clicks && !value_request);
    printf(failed ? "XPan controls against a simulated Canon: %d FAILED\n":"XPan controls against a simulated Canon: all checks passed\n",failed);
    return failed!=0;
}
