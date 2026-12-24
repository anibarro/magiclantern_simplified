/* The XPan HUD controls against a simulated Canon (run by
 * xpan_host_tests.sh): it applies a requested setting after a delay, refuses
 * values its custom functions do not have, and can be busy with a photo.
 * xpan_controls_cut.inc is cut out of src/xpan-hud-controls.c. */
#include <stdio.h>
#include <stdint.h>
#include "xpan_sim_defs.inc"
#include "xpan-hud-controls.h"
#define MIN(a,b) ((a)<(b) ? (a):(b))
#define MAX(a,b) ((a)>(b) ? (a):(b))
#define ABS(a) ((a)<0 ? -(a):(a))
#define COERCE(x,lo,hi) MAX(MIN(x,hi),lo)
#define COUNT(x) ((int)(sizeof(x)/sizeof((x)[0])))
#define MAX_ISO 128
#define FASTEST_SHUTTER_SPEED_RAW 152
#define PICQ_LARGE_FINE 0x3010000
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
static void dial_resync(void) {}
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
    if (p==PROP_SHUTTER) lens_info.raw_shutter=v;
    if (p==PROP_APERTURE) lens_info.raw_aperture=v;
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

static void run(int ms) { for (int t=0;t<ms;t+=10) { canon(10); settle_pending(1); handle_values(1); xpan_photo_hud_refresh(); } }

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
    /* Not ours any more: input is dropped, not kept for later. */
    wheel_clicks=3; value_request=1; handle_values(0); CHECK(!wheel_clicks && !value_request);
    printf(failed ? "XPan controls against a simulated Canon: %d FAILED\n":"XPan controls against a simulated Canon: all checks passed\n",failed);
    return failed!=0;
}
