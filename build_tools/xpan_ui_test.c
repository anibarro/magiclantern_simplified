/* Host test of the XPan controls and AF box (run by build_xpan.sh):
 *   src/xpan-hud-values.inc   what clicks and key presses do to each setting
 *   src/xpan-af-box.inc       finding, moving and erasing Canon's AF box
 *   src/xpan-canon-keep.inc   the saved copy of the user's Canon settings
 *   src/xpan-lut-list.inc     the LUT list and the choice for Live View
 *   src/xpan-lut-wb.inc       the LUT's white balance and ISO, and the user's after them
 * and a simulated 65:24 screen for the box. No camera is needed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#define MIN(a,b) ((a)<(b) ? (a):(b))
#define MAX(a,b) ((a)>(b) ? (a):(b))
#define ABS(a) ((a)<0 ? -(a):(a))
#define COERCE(x,lo,hi) MAX(MIN(x,hi),lo)
#define CONFIG_INT(name,var,value) int var=value
#include "../src/xpan-hud-values.inc"
#include "../src/xpan-af-box.inc"
#include "../src/xpan-canon-keep.inc"
#define XPAN_MAX_CUBES 64
#include "../src/xpan-lut-list.inc"
/* The camera for xpan-lut-wb.inc: takes a request when the clock moves on */
#include "xpan_sim_defs.inc"
enum { PROP_WB_MODE_LV,PROP_WB_MODE_PH,PROP_ISO };
#define MIN_ISO 72
#define MAX_ISO 128
static struct { unsigned wb_mode,kelvin,raw_picstyle,raw_iso; int8_t wbs_gm,wbs_ba; } lens_info,asked;
static int shooting_mode=SHOOTMODE_M,movie,clock_ms=1000,refuse_custom,asks,thirds=1,iso_max=128;
static int is_movie_mode(void) { return movie; }
static int get_ms_clock(void) { return clock_ms; }
static void prop_request_change(int p,const int *v,int n) { (void)n; if (p==PROP_ISO) { asks++; if (*v<=iso_max && (thirds || !(*v&7))) asked.raw_iso=*v; } if (p==PROP_WB_MODE_LV) { asks++; if (!refuse_custom || *v!=WB_CUSTOM) asked.wb_mode=*v; } }
static void lens_set_kelvin_value_only(int k) { asked.kelvin=k; }
static void lens_set_kelvin(int k) { asks++; asked.wb_mode=WB_KELVIN; asked.kelvin=k; }
static void lens_set_wbs_gm(int v) { asked.wbs_gm=v; }
static void lens_set_wbs_ba(int v) { asked.wbs_ba=v; }
#include "../src/xpan-lut-wb.inc"

static int failed;
#define CHECK(c) do { if (!(c)) { failed++; printf("FAILED line %d: %s\n",__LINE__,#c); } } while (0)

static void test_values(void)
{
    /* 1/125 (112): thirds are 115, 117, 120; halves 116, 120 */
    CHECK(xpan_ev_step(112,1,0,16,152)==115); CHECK(xpan_ev_step(112,3,0,16,152)==120);
    CHECK(xpan_ev_step(112,-1,0,16,152)==109); CHECK(xpan_ev_step(112,1,1,16,152)==116);
    /* both ends stop, from any click count */
    CHECK(xpan_ev_step(152,1,0,16,152)==152); CHECK(xpan_ev_step(149,20,0,16,152)==152);
    CHECK(xpan_ev_step(16,-1,0,16,152)==16); CHECK(xpan_ev_step(24,-24,0,16,152)==16);
    /* a lens whose limits are not Canon steps (f/3.5 = 38, f/22 = 81) */
    CHECK(xpan_ev_step(40,-1,0,38,81)==38); CHECK(xpan_ev_step(38,-1,0,38,81)==38);
    CHECK(xpan_ev_step(80,1,0,38,81)==81); CHECK(xpan_ev_step(38,1,0,38,81)==40);
    /* every value reached is one Canon knows, and going back works */
    for (int half=0;half<2;half++)
        for (int v=16;v<152;v=xpan_ev_step(v,1,half,16,152)) {
            int up=xpan_ev_step(v,1,half,16,152);
            CHECK(up>v && (xpan_ev_valid(up,half))); CHECK(xpan_ev_step(up,-1,half,16,152)==v);
        }
    /* compensation, symmetric around zero */
    CHECK(xpan_ev_step(0,1,0,-24,24)==3); CHECK(xpan_ev_step(0,-1,0,-24,24)==-3);
    CHECK(xpan_ev_step(-3,-1,0,-24,24)==-5); CHECK(xpan_ev_step(-3,2,0,-24,24)==3);
    CHECK(xpan_ev_step(24,1,0,-24,24)==24); CHECK(xpan_ev_step(-24,-9,0,-24,24)==-24);
    /* ISO: AUTO below 100, full stops, no wrap */
    CHECK(xpan_iso_step(0,1,128)==72); CHECK(xpan_iso_step(72,-1,128)==0); CHECK(xpan_iso_step(0,-3,128)==0);
    CHECK(xpan_iso_step(72,1,128)==80); CHECK(xpan_iso_step(128,1,128)==128); CHECK(xpan_iso_step(72,30,128)==128);
    CHECK(xpan_iso_step(75,1,128)==80); CHECK(xpan_iso_step(75,-1,128)==72);
    /* WB: presets 0..6, then Kelvin; nothing wraps */
    int p=0,k=0;
    xpan_wb_step(&p,&k,-1,7,5200); CHECK(p==0);
    xpan_wb_step(&p,&k,7,7,5200); CHECK(p==7 && k==5200);
    xpan_wb_step(&p,&k,1,7,5200); CHECK(p==7 && k==5300);
    xpan_wb_step(&p,&k,-2,7,5200); CHECK(k==5100);
    xpan_wb_step(&p,&k,-26,7,5200); CHECK(p==7 && k==2500);
    xpan_wb_step(&p,&k,-1,7,5200); CHECK(p==6 && k==0);
    p=7;k=7000; xpan_wb_step(&p,&k,1,7,5200); CHECK(k==7500);
    xpan_wb_step(&p,&k,-1,7,5200); CHECK(k==7000); xpan_wb_step(&p,&k,-1,7,5200); CHECK(k==6900);
    xpan_wb_step(&p,&k,50,7,5200); CHECK(p==7 && k==10000);
    p=6;k=0; xpan_wb_step(&p,&k,1,7,1800); CHECK(k==2500);
    /* lists go round */
    static const int list[]={3,4,1,5};
    CHECK(xpan_cycle(list,4,5,1)==3); CHECK(xpan_cycle(list,4,3,-1)==5);
    CHECK(xpan_cycle(list,4,3,-9)==5); CHECK(xpan_cycle(list,4,77,1)==3);
    /* dial direction, alone and while a request is on its way */
    /* f-numbers as on Canon's screen */
    static const struct { int raw,f; } n[]={{32,28},{37,35},{40,40},{43,45},{45,50},{48,56},{51,63},{53,71},
        {56,80},{59,90},{61,100},{64,110},{67,130},{69,140},{72,160},{75,180},{77,200},{80,220}};
    for (unsigned i=0;i<sizeof(n)/sizeof(n[0]);i++) CHECK(xpan_nominal_aperture(n[i].raw)==n[i].f);
    CHECK(xpan_nominal_aperture(120)==0);
}

static void test_keep(void)
{
    previous_base.style=0x82; previous_base.colour=2; previous_base.htp=1; previous_base.chromatism=1;
    previous_base.alo[0]=3; previous_base.alo[1]=1; previous_base.alo[2]=1;
    previous_base.contrast=-4; previous_base.saturation=2; previous_base.tone=4;
    previous_base.saved=previous_base.neutral_saved=1; previous_aspect=7; aspect_saved=1;
    workflow_keep_canon();
    CHECK(canon_kept_a>0);
    memset(&previous_base,0,sizeof(previous_base)); previous_aspect=0; aspect_saved=0;   /* power cycle */
    workflow_recall_canon();
    CHECK(previous_base.saved && previous_base.neutral_saved && previous_base.style==0x82 && previous_base.colour==2 &&
        previous_base.htp==1 && previous_base.chromatism==1 && previous_base.alo[0]==3 && previous_base.alo[1]==1 &&
        previous_base.alo[2]==1 && previous_base.contrast==-4 && previous_base.saturation==2 && previous_base.tone==4);
    CHECK(aspect_saved && previous_aspect==7);
    /* given back: nothing is kept */
    memset(&previous_base,0,sizeof(previous_base)); aspect_saved=0;
    workflow_keep_canon(); CHECK(!canon_kept_a && !canon_kept_b && !canon_kept_c);
    workflow_recall_canon(); CHECK(!previous_base.saved && !aspect_saved);
    /* a damaged config file is ignored */
    canon_kept_a=0x1ff01; workflow_recall_canon(); CHECK(!previous_base.saved);
    canon_kept_a=-1; workflow_recall_canon(); CHECK(!previous_base.saved && !aspect_saved);
}

static void wb_camera(int mode,int kelvin,int gm,int ba)
{
    lens_info.wb_mode=mode; lens_info.kelvin=kelvin; lens_info.wbs_gm=gm; lens_info.wbs_ba=ba; lens_info.raw_picstyle=0x84; asked=lens_info;
}
static int wb_is(unsigned mode,unsigned kelvin,int gm,int ba)
{
    return lens_info.wb_mode==mode && lens_info.kelvin==kelvin && lens_info.wbs_gm==gm && lens_info.wbs_ba==ba;
}
static void wb_worker(int kelvin,int passes)
{
    while (passes--) { workflow_white_balance(kelvin); clock_ms+=100; lens_info=asked; }
}
static void test_white_balance(void)
{
    static const int modes[]={WB_AUTO,WB_SUNNY,WB_SHADE,WB_TUNGSTEN,WB_CUSTOM,WB_KELVIN};
    for (unsigned i=0;i<sizeof(modes)/sizeof(*modes);i++) {
        wb_camera(modes[i],4300,-9,3); wb_worker(0,3); CHECK(wb_is(modes[i],4300,-9,3) && !canon_kept_d);
        asks=0; wb_worker(5500,20); CHECK(wb_is(WB_KELVIN,5500,0,0) && asks==1 && xpan_native_look_wb_held());
        /* changed in Canon's menu: set again */
        asked.wb_mode=WB_SUNNY; lens_info=asked; wb_worker(5500,8); CHECK(wb_is(WB_KELVIN,5500,0,0));
        wb_worker(3200,8); CHECK(wb_is(WB_KELVIN,3200,0,0));
        /* switched off and on again in between: the user's setting is not forgotten */
        CHECK(canon_kept_d>0); memset(&previous_wb,0,sizeof(previous_wb)); lut_wb=0; workflow_recall_canon();
        wb_worker(3200,3);
        /* A+ shows its own Auto: neither saved nor put right */
        shooting_mode=SHOOTMODE_M+20; unsigned was=lens_info.wb_mode; lens_info.wb_mode=asked.wb_mode=WB_AUTO; wb_worker(0,9);
        CHECK(previous_wb.saved && lens_info.wb_mode==WB_AUTO); shooting_mode=SHOOTMODE_M; lens_info.wb_mode=asked.wb_mode=was;
        asks=0; wb_worker(0,9); CHECK(wb_is(modes[i],4300,-9,3) && asks==1 && !canon_kept_d && !xpan_native_look_wb_held());
        /* from then on it is the user's again */
        asked.wb_mode=WB_CLOUDY; lens_info=asked; wb_worker(0,9); CHECK(lens_info.wb_mode==WB_CLOUDY);
    }
    /* Canon refuses the old setting: given up, the user can choose again */
    wb_camera(WB_CUSTOM,5200,0,0); wb_worker(5500,5); refuse_custom=1; wb_worker(0,60); CHECK(!previous_wb.saved && !canon_kept_d);
    refuse_custom=0;
    /* a damaged config file is ignored */
    canon_kept_d=1|(7<<1)|(5200<<5)|(9<<19)|(9<<24); workflow_recall_canon(); CHECK(!previous_wb.saved);
    canon_kept_d=1|(0<<1)|(900<<5); workflow_recall_canon(); CHECK(!previous_wb.saved);
    canon_kept_d=-1; workflow_recall_canon(); CHECK(!previous_wb.saved); canon_kept_d=0;
}
static void iso_worker(int iso,int passes)
{
    while (passes--) { workflow_iso(iso); clock_ms+=100; lens_info=asked; }
}
static void test_iso(void)
{
    /* film speeds and the camera's codes, in 1/3 and in full stops */
    static const struct { int iso,code,full; } c[]={{6,72,72},{50,72,72},{64,72,72},{100,72,72},{125,75,72},{160,77,80},{200,80,80},
        {320,85,88},{400,88,88},{500,91,88},{800,96,96},{1000,99,96},{1600,104,104},{3200,112,112},{12800,128,128},{25600,128,128}};
    for (unsigned i=0;i<sizeof(c)/sizeof(*c);i++)
        CHECK(workflow_iso_code(c[i].iso,0)==c[i].code && workflow_iso_code(c[i].iso,1)==c[i].full);
    for (int user=0;user<=104;user=user ? user+32:72) for (thirds=0;thirds<2;thirds++) {
        wb_camera(WB_AUTO,5200,0,0); lens_info.raw_iso=user; asked=lens_info;
        iso_worker(0,3); CHECK((int)lens_info.raw_iso==user && !canon_kept_e);
        asks=0; iso_worker(3200,20); CHECK(lens_info.raw_iso==112 && asks==1 && xpan_native_look_iso_held());
        /* a speed between full stops, whether Canon takes it or not */
        iso_worker(500,60); CHECK(lens_info.raw_iso==(thirds ? 91u:88u));
        asked.raw_iso=80; lens_info=asked; iso_worker(500,8); CHECK(lens_info.raw_iso==(thirds ? 91u:88u));
        asks=0; iso_worker(500,60); CHECK(!asks);
        /* power cycle */
        CHECK(canon_kept_e>0); memset(&previous_iso,0,sizeof(previous_iso)); lut_iso=0; workflow_recall_canon();
        iso_worker(400,9); CHECK(lens_info.raw_iso==88);
        shooting_mode=SHOOTMODE_M+20; iso_worker(0,9); CHECK(previous_iso.saved); shooting_mode=SHOOTMODE_M;
        iso_worker(0,9); CHECK((int)lens_info.raw_iso==user && !canon_kept_e && !xpan_native_look_iso_held());
        asked.raw_iso=96; lens_info=asked; iso_worker(0,9); CHECK(lens_info.raw_iso==96);
    }
    thirds=1;
    /* The user's ISO is not there in movie mode: it comes back in photo mode,
     * and meanwhile the movie's can be changed. */
    lens_info.raw_iso=128; asked=lens_info; iso_worker(400,5); movie=1; iso_max=112; iso_worker(400,5); iso_worker(0,60);
    CHECK(previous_iso.saved && canon_kept_e); asked.raw_iso=80; lens_info=asked; iso_worker(0,60); CHECK(lens_info.raw_iso==80);
    movie=0; iso_max=128; iso_worker(0,9); CHECK(lens_info.raw_iso==128 && !previous_iso.saved && !canon_kept_e);
    /* refused in photo mode too: given up */
    iso_worker(400,5); iso_max=112; iso_worker(0,60); CHECK(!previous_iso.saved && !canon_kept_e); iso_max=128;
    canon_kept_e=1|(40<<1); workflow_recall_canon(); CHECK(!previous_iso.saved);
    canon_kept_e=-1; workflow_recall_canon(); CHECK(!previous_iso.saved); canon_kept_e=0;
}
static const char *title_of(const char *alias,const char *text)
{
    cube_count=1; cube_index=0; cube_titles[0][0]=0; strcpy(cube_names[0],alias);
    if (cube_title_next()!=0) return "not asked";
    cube_read_title(0,text,strlen(text)); CHECK(cube_title_next()<0);
    const char *t=cube_title(alias); return t ? t:"";
}
static void test_titles(void)
{
    CHECK(!strcmp(title_of("KODAK2~1.CUB","TITLE \"Kodak 2383\"\nLUT_3D_SIZE 17\n"),"Kodak 2383"));
    CHECK(!strcmp(title_of("FUJIFI~12.CUB","# a\r\n#\r\nTITLE \"Fujifilm 3513\"\r\n"),"Fujifilm 3513"));
    CHECK(!strcmp(title_of("AB2C~1.CUB","TITLE \"a.b 2c\"\n"),"a.b 2c"));
    /* another title, none, one cut off or too long: the alias stays */
    static const char *const no[]={"TITLE \"Generated by Resolve\"\n","TITLE \"Kodak\"\n","TITLE \"\"\n","TITLE \"Kodak 2383","TITLE \"","TITLE","",
        "LUT_3D_SIZE 17\n0 0 0","TITLE \"Kodak 2383 and a very long description\"\n","TITLE \"Kodak\t2383\"\n"};
    for (unsigned i=0;i<sizeof(no)/sizeof(*no);i++) CHECK(!*title_of("KODAK2~1.CUB",no[i]));
    /* names the card gives in full need no TITLE */
    CHECK(!*title_of("Kodak 2383.cube","TITLE \"Kodak 2383\"\n")); CHECK(!*title_of("KODAK.CUB","TITLE \"Kodak\"\n"));
    /* "# NAME:" wins over both, in any file */
    static const char *const names[]={"# NAME: Portra 400\n","TITLE \"PTR 400\"\n# WB: 5500 K\r\n  #name =  Portra 400 \t\r\n0 0 0\n","#NAME:Portra 400\n# NAME: other\n",
        "# name of the film\n# NAMED: x\n# NAME:\n# NAME:  \r\n\n\n# Name:Portra 400\n"};
    for (unsigned i=0;i<sizeof(names)/sizeof(*names);i++) {
        CHECK(!strcmp(title_of("PTR400.cube",names[i]),"Portra 400")); CHECK(!strcmp(title_of("PTR400~1.CUB",names[i]),"Portra 400"));
    }
    static const char *const none[]={"# NAME: Portra 4","# NAME","#","# NAM\n","NAME: Portra\n","# NAME Portra\n","0 0 0 # NAME: a\n","\n\n"};
    for (unsigned i=0;i<sizeof(none)/sizeof(*none);i++) CHECK(!*title_of("PTR400.cube",none[i]));
    CHECK(!strcmp(title_of("A.cube","# NAME: 0123456789012345678901234567890123456789\n"),"0123456789012345678901234567890"));
    cube_count=0; memset(cube_titles,0,sizeof(cube_titles));
}
static void test_lut_list(void)
{
    CHECK(cube_step(0,3,1)==0 && !cube_live_reach());
    cube_count=7; for (int i=0;i<7;i++) sprintf(cube_names[i],"L%d~1.CUB",i);
    /* nothing picked: all of them, round both ends */
    CHECK(cube_step(6,1,1)==0 && cube_step(0,-1,1)==6 && cube_step(2,-10,0)==6 && cube_live_reach()==7);
    cube_live[1]=cube_live[4]=1;
    CHECK(cube_step(1,1,1)==4 && cube_step(4,1,1)==1 && cube_step(1,-1,1)==4 && cube_step(1,1,0)==2);
    CHECK(cube_step(2,1,1)==4 && cube_step(2,-1,1)==1 && cube_step(5,1,1)==1 && cube_step(1,2,1)==1 && cube_step(0,64,1)==4);
    cube_index=1; CHECK(cube_live_reach()==2); cube_index=0; CHECK(cube_live_reach()==3);
    /* saved and read back; other files on the card, other line ends, a file that is gone */
    char text[256]; unsigned n=cube_live_text(text,sizeof(text)); CHECK(n==18 && !memcmp(text,"L1~1.CUB\nL4~1.CUB\n",18));
    strcpy(cube_names[1],"NEW.cube"); cube_live_parse(text,n); CHECK(cube_live_picked()==1 && cube_live[4]);
    cube_live_parse("gone.cube\r\nNEW.cube\r\n\r\nL4",25); CHECK(cube_live_picked()==1 && cube_live[1]);
    cube_index=1; CHECK(cube_live_reach()==1 && cube_step(1,1,1)==1);
    cube_live_parse("",0); CHECK(!cube_live_picked() && cube_live_reach()==7);
    /* a full list fits the buffer */
    static char full[MAX_CUBES*CUBE_NAME_BYTES]; cube_count=MAX_CUBES;
    for (int i=0;i<MAX_CUBES;i++) { memset(cube_names[i],'a'+i%26,47); cube_names[i][47]=0; cube_live[i]=1; }
    CHECK(cube_live_text(full,sizeof(full))==sizeof(full));
}
#define PITCH 960
static uint8_t canon[480*PITCH],screen[480*PITCH],before[480*PITCH];
static void rect(uint8_t *b, int x, int y, int w, int h, int c)
{
    for (int j=0;j<h;j++) memset(b+(y+j)*PITCH+x,c,w);
}
/* A Canon-like box: 2 px outline with a shadow. */
static void canon_box(int x, int y, int w, int h, int c)
{
    rect(canon,x+1,y+1,w,2,2); rect(canon,x+1,y+h-1,w,2,2); rect(canon,x+1,y+1,2,h,2); rect(canon,x+w-1,y+1,2,h,2);
    rect(canon,x,y,w,2,c); rect(canon,x,y+h-2,w,2,c); rect(canon,x,y,2,h,c); rect(canon,x+w-2,y,2,h,c);
}
static int moved_ok(int shift, int y0, int y1)
{
    for (int y=y0;y<y1;y++) if (memcmp(screen+y*PITCH,canon+(y-shift)*PITCH,720)) return 0;
    return 1;
}
static void test_box(void)
{
    static struct xpan_box a,b,none;
    /* 65:24, picture at the top: Canon's rows 107..372 are shown at 0..265 */
    const int shift=-107,top=0,bottom=266;
    struct xpan_box_area r={300,190,420,270},from={269,164,451,296};
    CHECK(xpan_box_harvest(&a,canon,PITCH,&from,&r,shift,top,bottom)==0);      /* nothing drawn yet */
    canon_box(300,190,120,80,1);
    CHECK(xpan_box_harvest(&a,canon,PITCH,&from,&r,shift,top,bottom)==1);
    xpan_box_paint(&a,screen,PITCH);
    CHECK(moved_ok(shift,0,266)); CHECK(xpan_box_intact(&a,screen,PITCH));
    /* turns green in place: only colours change, nothing is erased */
    canon_box(300,190,120,80,6);
    CHECK(xpan_box_harvest(&b,canon,PITCH,&from,&r,shift,top,bottom)==1);
    CHECK(!xpan_box_same(&a,&b)); CHECK(xpan_box_erase(&a,&b,screen,PITCH)==0);
    xpan_box_paint(&b,screen,PITCH); CHECK(moved_ok(shift,0,266));
    /* Canon has moved the box in the property, not yet on its layer */
    struct xpan_box_area r2={360,220,480,300},from2={329,194,511,326};
    CHECK(xpan_box_harvest(&a,canon,PITCH,&from2,&r2,shift,top,bottom)==0);
    /* now it has: the old box goes, other pixels stay */
    memset(canon,0,sizeof(canon)); canon_box(360,220,120,80,1);
    CHECK(xpan_box_harvest(&a,canon,PITCH,&from2,&r2,shift,top,bottom)==1);
    CHECK(xpan_box_erase(&b,&a,screen,PITCH)>0); xpan_box_paint(&a,screen,PITCH);
    CHECK(moved_ok(shift,0,266));
    screen[(220+shift)*PITCH+400]=9; CHECK(!xpan_box_intact(&a,screen,PITCH));  /* painted over */
    xpan_box_erase(&a,&none,screen,PITCH); CHECK(screen[(220+shift)*PITCH+400]==9);
    screen[(220+shift)*PITCH+400]=0; memcpy(before,canon,sizeof(before));
    { int left=0; for (unsigned i=0;i<sizeof(screen);i++) left+=screen[i]!=0; CHECK(!left); }
    /* partly above the picture: clipped, never drawn outside it */
    memset(canon,0,sizeof(canon)); canon_box(300,80,120,80,1);
    struct xpan_box_area r3={300,80,420,160},from3={269,54,451,186};
    CHECK(xpan_box_harvest(&a,canon,PITCH,&from3,&r3,shift,top,bottom)==1);
    for (int i=0;i<a.runs;i++) CHECK(a.run[i].y>=top && a.run[i].y<bottom);
    /* Canon's grid is left out, the box is kept */
    memset(canon,0,sizeof(canon)); rect(canon,240,0,1,480,40); rect(canon,480,0,1,480,40); rect(canon,0,240,720,1,40);
    canon_box(420,200,120,80,1);
    struct xpan_box_area r4={420,200,540,280},from4={389,174,571,306},all={0,107,720,373};
    CHECK(xpan_box_harvest(&a,canon,PITCH,&from4,&r4,shift,top,bottom)==1);
    for (int i=0;i<a.runs;i++) CHECK(a.run[i].x>=420 && a.run[i].x+a.run[i].len<=542);
    CHECK(xpan_box_harvest(&a,canon,PITCH,&all,NULL,shift,top,bottom)==1);
    for (int i=0;i<a.runs;i++) CHECK(a.run[i].x>=420);
    /* multi-point AF: nine small boxes over the whole picture */
    memset(canon,0,sizeof(canon)); memset(screen,0,sizeof(screen));
    for (int j=0;j<3;j++) for (int i=0;i<3;i++) canon_box(180+i*130,130+j*75,56,42,6);
    CHECK(xpan_box_harvest(&a,canon,PITCH,&all,NULL,shift,top,bottom)==1);
    xpan_box_paint(&a,screen,PITCH); CHECK(moved_ok(shift,0,266));
    /* a menu or a dialog left in the layer is not a box */
    memset(canon,0,sizeof(canon)); rect(canon,100,60,500,300,2);
    CHECK(xpan_box_harvest(&a,canon,PITCH,&from,&r,shift,top,bottom)==-1 && !a.runs);
    CHECK(xpan_box_harvest(&a,canon,PITCH,&all,NULL,shift,top,bottom)==-1);
    /* the drawn frame: inside its limits, sorted, and erases completely */
    memset(screen,0,sizeof(screen));
    for (int y=-60;y<300;y+=7) {
        xpan_box_make(&a,300,y,120,80,1,2,top,bottom);
        for (int i=0;i<a.runs;i++) {
            CHECK(a.run[i].y>=top && a.run[i].y<bottom);
            if (i) CHECK(a.run[i].y>a.run[i-1].y || (a.run[i].y==a.run[i-1].y && a.run[i].x>=a.run[i-1].x+a.run[i-1].len));
        }
        xpan_box_erase(&b,&a,screen,PITCH); xpan_box_paint(&a,screen,PITCH); b=a;
        int count=0; for (unsigned i=0;i<sizeof(screen);i++) count+=screen[i]!=0;
        CHECK(count==a.pixels);
    }
    xpan_box_erase(&b,&none,screen,PITCH);
    { int left=0; for (unsigned i=0;i<sizeof(screen);i++) left+=screen[i]!=0; CHECK(!left); }
    /* random noise never overruns the lists */
    srand(1);
    for (int t=0;t<200;t++) {
        for (unsigned i=0;i<sizeof(canon);i++) canon[i]=rand()%(2+t%9) ? 0:1+rand()%80;
        xpan_box_harvest(&a,canon,PITCH,&all,NULL,shift,top,bottom);
        CHECK(a.runs<=XPAN_BOX_RUNS && a.pixels<=XPAN_BOX_PIXELS);
        for (int i=0;i<a.runs;i++) CHECK(a.run[i].y<480 && a.run[i].x+a.run[i].len<=720);
    }
}

int main(void)
{
    test_values(); test_keep(); test_white_balance(); test_iso(); test_titles(); test_lut_list(); test_box();
    printf(failed ? "XPan controls and AF box: %d FAILED\n":"XPan controls and AF box: all checks passed\n",failed);
    return failed!=0;
}
