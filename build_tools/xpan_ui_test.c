/* Host test of the XPan controls and AF box (run by build_xpan.sh):
 *   src/xpan-hud-values.inc   what clicks and key presses do to each setting
 *   src/xpan-af-box.inc       finding, moving and erasing Canon's AF box
 *   src/xpan-canon-keep.inc   the saved copy of the user's Canon settings
 * and a simulated 65:24 screen for the box. No camera is needed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#define MIN(a,b) ((a)<(b) ? (a):(b))
#define MAX(a,b) ((a)>(b) ? (a):(b))
#define ABS(a) ((a)<0 ? -(a):(a))
#define COERCE(x,lo,hi) MAX(MIN(x,hi),lo)
#define CONFIG_INT(name,var,value) int var=value
#include "../src/xpan-hud-values.inc"
#include "../src/xpan-af-box.inc"
#include "../src/xpan-canon-keep.inc"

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
    CHECK(xpan_dial_sign(115,112,112)==1); CHECK(xpan_dial_sign(109,112,112)==-1); CHECK(xpan_dial_sign(112,112,112)==0);
    CHECK(xpan_dial_sign(117,112,115)==1); CHECK(xpan_dial_sign(115,112,115)==1); CHECK(xpan_dial_sign(112,112,115)==-1);
    CHECK(xpan_dial_sign(107,112,109)==-1); CHECK(xpan_dial_sign(112,112,109)==1);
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
    test_values(); test_keep(); test_box();
    printf(failed ? "XPan controls and AF box: %d FAILED\n":"XPan controls and AF box: all checks passed\n",failed);
    return failed!=0;
}
