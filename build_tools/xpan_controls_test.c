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
static volatile int select_request,hud_owns_lv=1,mpu_btn38_ms,mpu_sw1_ms;
static volatile int mpu_click_bare,mpu_blocked,left_swallow,left_swallow_ms;
static void blocked_click_log(int clicks, int sign, int d, int v) { (void)clicks; (void)sign; (void)d; (void)v; }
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
static void canon_tells(int id, int v);
static void apply_property(int p, int v)
{
    if (!takes(p,v)) return;
    if (p==PROP_ISO) lens_info.raw_iso=v;
    if (p==PROP_SHUTTER) { lens_info.raw_shutter=v; canon_tells(5,v); }
    if (p==PROP_APERTURE) { lens_info.raw_aperture=v; canon_tells(6,v); }
    if (p==PROP_AE) { lens_info.ae=v; canon_tells(8,v); }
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
static int wb_held,iso_held;
int xpan_native_look_iso_held(void) { return iso_held; }
int xpan_native_look_wb_held(void) { return wb_held; }
int xpan_hud_controls_field_enabled(int f) { return f!=XPAN_HUD_FOCUS && !(f==XPAN_HUD_WB && wb_held) && !(f==XPAN_HUD_ISO && iso_held); }
static void mpu_send_value(int id, int value);
#include "xpan_controls_cut.inc"
static void xpan_photo_hud_refresh(void) { redraws++; shown=xpan_hud_controls_value(hud_field,field_current(hud_field)); }

/* The MPU as in the camera's key log of 2027-01-02: reports each value the
 * dial moves, confirms each value sent to it (1 ms later), and repeats them
 * in status messages. What XPan does not drop, Canon applies. */
static int mpu_value[9]={0,0,0,0,0,112,59,0,0},on_ae,leaked,status_at[3],status_n;
static void canon_gets(int id, int v)
{
    int *c=id==5 ? &lens_info.raw_shutter : id==6 ? &lens_info.raw_aperture : &lens_info.ae;
    /* Values Canon has asked for itself are no leak. */
    if (*c!=v && !(queue[id==5 ? PROP_SHUTTER : id==6 ? PROP_APERTURE:PROP_AE].at)) { leaked++; *c=v; }
}
static int message(int cls, int id, int v)
{
    uint8_t b[5]={5,cls,id,v,0};
    int drop=mpu_input(b,5,now_ms);
    if (drop!=1 && cls==1 && (id==5 || id==6 || id==8)) canon_gets(id,id==8 ? (int8_t)v:v);
    return drop;
}
static void status(int mask)
{
    static const uint8_t size[7]={2,6,5,4,4,0,7};
    uint8_t b[40]={0,0x0a,8,mask,0}; int n=5,av=0,tv=0,ae=0;
    for (int i=0;i<7;i++) if (mask&(1<<i)) {
        memset(b+n,0x11*i,size[i]);
        if (i==1) { tv=n+5; b[tv]=mpu_value[5]; }
        if (i==2) { av=n+4; b[av]=mpu_value[6]; }
        if (i==6) { ae=n+2; b[ae]=mpu_value[8]; }
        n+=size[i];
    }
    b[0]=++n; uint8_t before[40]; memcpy(before,b,sizeof(b));
    mpu_input(b,n,now_ms);
    for (int i=0;i<40;i++) CHECK(b[i]==before[i] || i==tv || i==av || i==ae);
    if (tv) canon_gets(5,b[tv]);
    if (av) canon_gets(6,b[av]);
    if (ae) canon_gets(8,(int8_t)b[ae]);
}
static void mpu_send_value(int id, int value) { mpu_value[id]=value; message(1,id,value); }
static void canon_tells(int id, int v) { mpu_value[id]=v; now_ms+=5; message(1,id,v); }
static void mpu_set(int tv, int av, int ae)
{
    lens_info.raw_shutter=mpu_value[5]=tv; lens_info.raw_aperture=mpu_value[6]=av; lens_info.ae=mpu_value[8]=ae;
    memset((void *)mpu_dial,0,sizeof(mpu_dial)); wheel_clicks=0;
}
/* One click. 'quiet': "control used" not sent again (two clicks at once). */
static int dial_id(void) { return on_ae ? 8 : shooting_mode==SHOOTMODE_AV || wheel_target==XPAN_WHEEL_APERTURE ? 6:5; }
static void wheel_click(int sign, int echo, int quiet)
{
    int id=dial_id(),was=mpu_value[id],v=was;
    int lo=id==6 ? lens_info.raw_aperture_min : id==5 ? 16:-24, hi=id==6 ? lens_info.raw_aperture_max : id==5 ? 152:24;
    do v+=sign; while (v>lo && v<hi && !xpan_ev_valid(v,0));
    v=COERCE(v,lo,hi); mpu_value[id]=v;
    if (!quiet) message(0x06,0x26,1);
    if (v!=was || echo) message(0x01,id,v);
    status_at[status_n++%3]=now_ms+20;
}
static void wheel(int sign, int echo) { wheel_click(sign,echo,0); }
static void mpu_statuses(void)
{
    /* All combinations of fields seen in the log. */
    static const uint8_t masks[]={1,2,4,5,9,12,13,16,17,21,24,25,26,27,28,29,64,65,67,68,71,73,88,91}; static int m;
    for (int i=0;i<3;i++) if (status_at[i] && now_ms>=status_at[i]) { status_at[i]=0; status(5); status(masks[m++%COUNT(masks)]); }
}
static void run(int ms) { for (int t=0;t<ms;t+=10) { canon(10); mpu_statuses(); settle_pending(1); take_blocked_clicks(1); handle_values(1); xpan_photo_hud_refresh(); } }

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
    /* The film's ISO: the dial leaves it alone too. */
    hud_field=XPAN_HUD_ISO; lens_info.raw_iso=91; iso_held=1; wheel_clicks=1; run(300); CHECK(lens_info.raw_iso==91);
    iso_held=0; wheel_clicks=1; run(300); CHECK(lens_info.raw_iso==96); hud_field=XPAN_HUD_WB;
    /* The LUT's white balance: the dial leaves it alone, and it does not become the last Kelvin value. */
    lens_info.wb_mode=WB_KELVIN; lens_info.kelvin=4300; run(100);
    wb_held=1; lens_info.kelvin=5500; wheel_clicks=1; run(300); CHECK(lens_info.kelvin==5500);
    wb_held=0; lens_info.wb_mode=WB_FLASH; wheel_clicks=1; run(300); CHECK(lens_info.wb_mode==WB_KELVIN && lens_info.kelvin==4300);
    lens_info.wb_mode=WB_AUTO; lens_info.kelvin=5200; run(100);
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
        mpu_set(tv[c/2%3],av[c/2%3],0);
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
    /* Every field, slow and fast, with the dial on shutter, aperture or
     * compensation, XPan quick or busy: each click counts in its direction,
     * and no value of the MPU's reaches Canon. */
    lens_info.raw_aperture_min=37; lens_info.raw_aperture_max=80;
    for (int c=0;c<3*5*3;c++) {
        static const int steps[]={1,1,1,-1,-1,-1,-1,1,-1,1,1,-1},pause[]={10,30,70,120,400},busy[]={0,90,300};
        int on=c%3,ms=pause[c/3%5],wait=busy[c/15],s=0;
        shooting_mode=on==0 ? SHOOTMODE_TV:SHOOTMODE_AV; on_ae=on==2; wheel_target=on==0 ? XPAN_WHEEL_SHUTTER : on==1 ? XPAN_WHEEL_APERTURE:XPAN_WHEEL_COMPENSATION;
        run(2000); mpu_set(112,56,0); leaked=0; hud_field=XPAN_HUD_LUT; looks=0;
        for (unsigned i=0;i<COUNT(steps);i++) {
            wheel_click(steps[i],0,0); s+=steps[i];
            if (i%4==1) { now_ms+=1; wheel_click(steps[i],0,1); s+=steps[i]; }     /* two at once */
            if (wait) for (int t=0;t<ms;t+=10) { canon(10); mpu_statuses(); if (i%(wait/30)==0) { settle_pending(1); take_blocked_clicks(1); handle_values(1); } }
            else run(ms);
        }
        run(500); CHECK(looks==s);
        hud_field=XPAN_HUD_ISO; lens_info.raw_iso=96;
        for (int k=0;k<3;k++) { wheel(1,0); run(ms); } for (int k=0;k<4;k++) { wheel(-1,0); run(ms); } run(500); CHECK(lens_info.raw_iso==88);
        hud_field=XPAN_HUD_WB; lens_info.wb_mode=WB_SHADE; run(20); wheel(1,0); run(ms); wheel(-1,0); run(ms); wheel(-1,0); run(900); CHECK(lens_info.wb_mode==WB_SUNNY);
        CHECK(!leaked && lens_info.raw_shutter==112 && lens_info.raw_aperture==56 && lens_info.ae==0);
        CHECK(mpu_value[5]==112 && mpu_value[6]==56 && mpu_value[8]==0);
        /* The values themselves. */
        static const int field[]={XPAN_HUD_SHUTTER,XPAN_HUD_APERTURE,XPAN_HUD_EV};
        for (int k=0;k<3;k++) {
            hud_field=field[k]; int was=field_current(hud_field);
            for (int n=0;n<3;n++) { wheel(1,0); run(ms); } run(600); CHECK(field_current(hud_field)==was+8);
            for (int n=0;n<6;n++) { wheel(-1,0); run(ms); } run(600); CHECK(field_current(hud_field)==was-8);
            for (int n=0;n<3;n++) { wheel(1,0); run(ms); } run(600); CHECK(field_current(hud_field)==was);
        }
        CHECK(lens_info.raw_shutter==112 && lens_info.raw_aperture==56 && lens_info.ae==0 && !leaked);
    }
    /* Lens wide open: left sends no value. Fast, from there and back. */
    shooting_mode=SHOOTMODE_AV; on_ae=0; wheel_target=XPAN_WHEEL_APERTURE;
    for (int c=0;c<4;c++) {
        int ms=c&1 ? 30:200; run(2000); mpu_set(112,37,0); leaked=0; hud_field=XPAN_HUD_LUT; looks=0;
        for (int k=0;k<5;k++) { wheel(-1,c/2); run(ms); } run(200); CHECK(looks==-5);
        for (int k=0;k<7;k++) { wheel(1,c/2); run(ms); } run(200); CHECK(looks==2);
        for (int k=0;k<4;k++) { wheel(-1,c/2); run(ms); } run(200); CHECK(looks==-2);
        CHECK(!leaked && lens_info.raw_aperture==37 && mpu_value[6]==37);
    }
    /* Parts of that log, message by message: f/7.1 (51), f/4.5 (40) and
     * f/6.3 (48) set, ISO selected, the wheel turned fast. {ms, class, id, value}. */
    {
        static const int log[][4]={
            {0,6,0x26,1},{0,1,6,53},{17,0,6,51},{17,1,6,51},{20,10,0x1d,0},{156,6,0x26,1},{156,1,6,53},{218,0,6,51},{218,1,6,51},{219,10,0x15,0},{-1,51,2,0},
            {0,6,0x26,1},{0,1,6,43},{29,0,6,40},{29,1,6,40},{35,6,0x26,1},{36,1,6,43},{37,1,6,45},{70,10,5,0},{-1,40,3,0},
            {0,6,0x26,1},{1,1,6,64},{48,6,0x26,1},{48,1,6,67},{280,6,0x26,1},{280,1,6,64},{320,0,6,48},{321,1,6,48},{334,6,0x26,1},{334,1,6,45},
            {372,10,5,0},{381,6,0x26,1},{381,1,6,43},{465,6,0x26,1},{465,1,6,40},{471,10,13,0},{571,6,0x26,1},{572,1,6,37},{637,6,0x26,1},{637,1,6,37},{-1,48,-4,0}};
        static const int camera[]={51,40,48}; int n=0,start=now_ms+3000;
        hud_field=XPAN_HUD_ISO; now_ms=start; mpu_set(112,camera[0],0); leaked=0;
        for (unsigned i=0;i<COUNT(log);i++) {
            const int *e=log[i];
            if (e[0]<0) {
                now_ms+=50; take_blocked_clicks(1);      /* the last one: wide open */
                CHECK(wheel_clicks==e[2] && lens_info.raw_aperture==e[1] && !leaked);
                start=now_ms=now_ms+3000; if (++n<3) mpu_set(112,camera[n],0);
                if (n==2) { message(6,0x26,1); message(1,6,61); start=now_ms=now_ms+30; wheel_clicks=0; }   /* under way */
                mpu_click_bare=mpu_blocked=0;
                continue;
            }
            now_ms=start+e[0];
            if (e[1]==0) { mpu_dial[1].ack=e[3]+1000; mpu_dial[1].ack_ms=now_ms; mpu_dial[1].moved=0; }     /* XPan's correction */
            else if (e[1]==10) status(e[2]);
            else { if (e[1]==1) mpu_value[6]=e[3]; message(e[1],e[2],e[3]); }
        }
    }
    /* The click the MPU sent with its direction (06 0D) counts once. */
    run(2000); mpu_set(112,37,0); wheel_clicks=0; message(6,0x0d,1); now_ms+=29; message(6,0x26,1); now_ms+=100; take_blocked_clicks(1); CHECK(!wheel_clicks);
    /* Canon's own changes pass: another aperture after zooming. */
    run(2000); message(1,6,53); CHECK(lens_info.raw_aperture==53 && !wheel_clicks); leaked=0;
    /* Aperture itself: stays at its end. */
    shooting_mode=SHOOTMODE_AV; wheel_target=0; hud_field=XPAN_HUD_APERTURE; mpu_set(112,37,0);
    wheel(-1,0); run(300); CHECK(lens_info.raw_aperture==37); wheel(1,0); run(300); CHECK(lens_info.raw_aperture==40);
    wheel(-1,0); run(300); CHECK(lens_info.raw_aperture==37);
    /* Not ours any more: input is dropped, not kept for later. */
    wheel_clicks=3; value_request=1; handle_values(0); CHECK(!wheel_clicks && !value_request);
    printf(failed ? "XPan controls against a simulated Canon: %d FAILED\n":"XPan controls against a simulated Canon: all checks passed\n",failed);
    return failed!=0;
}
