/* The XPan HUD on the desktop (run by build_xpan_tests.sh): the real
 * src/xpan-photo-hud.inc, screen geometry, value tables and fonts, on a
 * simulated screen and a simulated Canon back buffer with an AF box in it.
 *   xpan_hud_sim FONTS_DIR            checks only
 *   xpan_hud_sim FONTS_DIR OUT_DIR    also writes the screens as .ppm files
 * xpan_sim_*.inc are cut out of property.h, lens.c, flexinfo.c and cropmarks.c. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include "xpan_sim_defs.inc"
#include "xpan-mode.h"
#include "xpan-hud-controls.h"
#undef MIN
#undef MAX
#undef ABS
#undef COERCE
#undef COUNT
#define MIN(a,b) ((a)<(b) ? (a):(b))
#define MAX(a,b) ((a)>(b) ? (a):(b))
#define ABS(a) ((a)<0 ? -(a):(a))
#define COERCE(x,lo,hi) MAX(MIN(x,hi),lo)
#define COUNT(x) ((int)(sizeof(x)/sizeof((x)[0])))
#define BMPPITCH 960
static int failed,strip_rows;
#define CHECK(c) do { if (!(c)) { failed++; printf("FAILED line %d: %s\n",__LINE__,#c); } } while (0)

/* --- colours, fonts and drawing, as in bmp.h / rbf_font.c --- */
enum { COLOR_EMPTY=0,COLOR_WHITE=1,COLOR_BLACK=2,COLOR_TRANSPARENT_BLACK=3,COLOR_CYAN=5,COLOR_GREEN1=6,COLOR_GREEN2=7,
    COLOR_RED=8,COLOR_YELLOW=15,COLOR_ORANGE=0x13 };
#define COLOR_GRAY(p) (38+(p)*41/100)
#define NO_BG_ERASE 0xff
enum { FONT_SMALL=1<<16,FONT_MONO_20=2<<16,FONT_MED=3<<16,FONT_MED_LARGE=4<<16,FONT_LARGE=5<<16 };
#define FONT(f,fg,bg) (((f)&0xff0000)|((bg)<<8)|(fg))
#define SYM_F_SLASH "\x81"
#define SYM_1_SLASH "\x82"
struct rbf { int magic1,magic2; char name[64]; int size,points,height,maxw,first,last,u4,wmap,cmap,descent,intline; };
static struct rbf *fh[6];
#define FD(f) ((const uint8_t *)fh[f])
static uint8_t real_[480*BMPPITCH],idle_[480*BMPPITCH],before[480*BMPPITCH],*private_;
static int to_idle;
static uint8_t *bmp_vram_real(void) { return real_; }
static uint8_t *bmp_vram_idle(void) { return idle_; }
static void bmp_draw_to_idle(int v) { to_idle=v; }
static void bmp_draw_to_private(uint8_t *o) { private_=o; }
static uint8_t *bmp_vram(void) { return private_ ? private_ : to_idle ? idle_:real_; }
static void bmp_fill(int c, int x, int y, int w, int h)
{
    if (w<=0 || h<=0) return;
    CHECK(x>=0 && x+w<=720 && y>=0 && y+h<=(private_ ? strip_rows:480));
    for (int j=0;j<h;j++) memset(bmp_vram()+(y+j)*BMPPITCH+x,c,w);
}
static void bmp_draw_rect(int c, int x, int y, int w, int h)
{ bmp_fill(c,x,y,w,1); bmp_fill(c,x,y+h-1,w,1); bmp_fill(c,x,y,1,h); bmp_fill(c,x+w-1,y,1,h); }
#define fontspec_height(f) (fh[(f)>>16]->height)
static int cw(int f, int ch) { return FD(f>>16)[fh[f>>16]->wmap+(ch&255)-fh[f>>16]->first]; }
static int bmp_string_width(int f, const char *s) { int w=0; f&=0xff0000; while (*s) w+=cw(f,*s++); return w; }
static int bmp_strlen_clipped(int f, const char *s, int maxw)
{ int n=0,w=0; while (s[n] && (w+=cw(f&0xff0000,s[n]))<=maxw) n++; return n; }
static void bmp_printf(int spec, int x, int y, const char *fmt, ...)
{
    char s[256]; va_list a; va_start(a,fmt); vsnprintf(s,sizeof(s),fmt,a); va_end(a);
    int f=spec&0xff0000,k=f>>16,bg=(spec>>8)&255,fg=spec&255,width=8*fh[k]->size/fh[k]->height;
    for (char *c=s;*c;c++) {
        const uint8_t *d=FD(k)+fh[k]->cmap+((*c&255)-fh[k]->first)*fh[k]->size;
        int w=cw(f,*c);
        if (bg!=NO_BG_ERASE) bmp_fill(bg,x,y,w,fh[k]->height);
        for (int j=0;j<fh[k]->height;j++) for (int i=0;i<w && i<width;i++)
            if (d[j*width/8+i/8]&(1<<(i%8))) bmp_fill(fg,x+i,y+j,1,1);
        x+=w;
    }
}
#define BMP_LOCK(x) { x }

/* --- the camera --- */
static int clock_ms=1000;
static int get_ms_clock(void) { return clock_ms; }
static struct { int raw_iso,iso,iso_auto,raw_shutter,raw_aperture,aperture,ae,wb_mode,kelvin,focal_len,lens_exists,job_state; } lens_info;
static struct { int x0,y0,x_ex,y_ex; } os={0,0,720,480};
int lv_dispsize=1,lv_af_system=1,shooting_mode=SHOOTMODE_M,shooting_mode_custom,xpan_photo_enabled_=1;
static int af_mode,drive_mode=0,metering_mode=3,xpan_pic_quality_valid=1,battery_level_bars=2;
static unsigned pic_quality=PICQ_RAW_JPG_LARGE_FINE;
static int ax=2196,ay=1356,half_pressed,focus_ok,pending_field=-1,pending_value,af_requests;
#define AW 800
#define AH 520
#define SW 5184
#define SH 3456
static int get_afframe_rect(int *x, int *y, int *w, int *h, int *W, int *H) { *x=ax;*y=ay;*w=AW;*h=AH;*W=SW;*H=SH; return 1; }
static int set_lv_afframe_center(int x, int y)
{ ax=COERCE(x-AW/2,500,SW-AW); ay=COERCE(y-AH/2,500,SH-AH); af_requests++; return 1; }
static int is_manual_focus(void) { return 0; }
static int get_halfshutter_pressed(void) { return half_pressed; }
static int get_focus_confirmation(void) { return focus_ok; }
static int is_movie_mode(void) { return 0; }
static int is_bulb_mode(void) { return 0; }
static int gui_menu_shown(void) { return 0; }
#define lv 1
#define PLAY_OR_QR_MODE 0
#define GUISTATE_IDLE 0
static int gui_state;
int canon_gui_front_buffer_disabled() { return 1; }
static int panoramic=1,hud_on=1,grid,loading,xpan_frame_align,free_memory=8<<20;
static const char *blocked;
int xpan_photo_is_panoramic(void) { return panoramic; }
int xpan_photo_hud_is_enabled(void) { return hud_on; }
int xpan_photo_ui_active(void) { return 1; }
int xpan_photo_grid_mode(void) { return grid; }
int xpan_photo_theme_color(void) { return COLOR_ORANGE; }
static int wb_held,iso_held;
int xpan_native_look_iso_held(void) { return iso_held; }
int xpan_native_look_wb_held(void) { return wb_held; }
int xpan_native_look_loading(void) { return loading; }
const char *xpan_native_look_blocked(void) { return blocked; }
int xpan_film_grain_enabled(void) { return 1; }
int xpan_photo_debug_enabled(void) { return 0; }
int xpan_photo_status_time_enabled(void) { return 1; }
int xpan_photo_status_space_enabled(void) { return 1; }
unsigned xpan_photo_manual_focal_mm(void) { return 0; }
unsigned xpan_photo_manual_aperture_x10(void) { return 0; }
int xpan_movie_enabled(void) { return 0; }
int xpan_native_look_movie_lut_shown(void) { return 0; }
void xpan_native_look_hud_label(char *n, unsigned ns, char *s, unsigned ss) { snprintf(n,ns,"PORTRA 400"); snprintf(s,ss,"100%%"); }
static int selected=XPAN_HUD_SHUTTER;
int xpan_hud_controls_field(void) { return selected; }
int xpan_hud_controls_field_enabled(int f) { return f!=XPAN_HUD_FOCUS && !(f==XPAN_HUD_WB && wb_held) && !(f==XPAN_HUD_ISO && iso_held); }
void xpan_hud_controls_debug(char *b, int n) { snprintf(b,n,"-"); }
void xpan_hud_controls_events(char *b, int n) { snprintf(b,n,"-"); }
int xpan_hud_controls_value(int f, int v) { return f==pending_field ? pending_value:v; }
#include "xpan-hud-values.inc"
int xpan_nominal_aperture_x10(int raw, int fallback) { int f=xpan_nominal_aperture(raw); return f ? f:fallback; }
static const char *get_shootmode_name_short(int m) { (void)m; return "?"; }
enum { INFO_STRING_FOCUSMODE };
static unsigned info_get_string(char *b, unsigned n, unsigned t) { (void)t; snprintf(b,n,"AF"); return 0; }
struct tm { int tm_hour,tm_min; };
static void LoadCalendarFromRTC(struct tm *t) { t->tm_hour=10; t->tm_min=24; }
static void *get_shooting_card(void) { return 0; }
static int get_free_space_32k(void *c) { (void)c; return 29*32768+20000; }
typedef int info_elem_t;
static uint32_t cli(void) { return 0; }
static void sei(uint32_t o) { (void)o; }
void *_AllocateMemory(size_t n) { strip_rows=n/BMPPITCH-4; return memset(malloc(n),0x55,n); }
void _FreeMemory(void *p) { free(p); }
int GetFreeMemForAllocateMemory() { return free_memory; }
int GetMaxRegionForAllocateMemory() { return free_memory; }
#include "xpan_sim_cut.inc"
#include "xpan-photo-hud.inc"

/* --- Canon's layer --- */
static int canon_colour=1;
static void canon_fill(int x, int y, int w, int h, int c)
{ for (int j=0;j<h;j++) if (y+j>=0 && y+j<480) memset(idle_+(y+j)*BMPPITCH+x,c,w); }
static void canon_box(void)
{
    int x=ax*720/SW,y=ay*480/SH,w=AW*720/SW,h=AH*480/SH;
    for (int s=1;s>=0;s--) {
        int c=s ? 2:canon_colour;
        canon_fill(x+s,y+s,w,2,c); canon_fill(x+s,y+h-2+s,w,2,c); canon_fill(x+s,y+s,2,h,c); canon_fill(x+w-2+s,y+s,2,h,c);
    }
}
static void canon_draw(void) { memset(idle_,0,sizeof(idle_)); canon_box(); }
static void frame(int ms) { clock_ms+=ms; xpan_photo_render_hud(NULL); xpan_photo_af_update(); }

/* --- picture of the screen --- */
static void rgb(int c, double *p)       /* p: the photo behind, blended for the transparent colours */
{
    static const unsigned char t[16][3]={{0,0,0},{235,235,235},{8,8,8},{0,0,0},{0,0,0},{60,170,220},{60,220,60},{40,200,60},
        {220,30,30},{0,0,0},{0,0,0},{0,0,200},{0,0,0},{0,0,0},{0,0,0},{230,210,40}};
    if (c==0) return;
    if (c==3) { for (int i=0;i<3;i++) p[i]*=0.42; return; }
    if (c==0x13) { p[0]=240;p[1]=120;p[2]=25; return; }
    if (c>=38 && c<80) { p[0]=p[1]=p[2]=(c-38)*255/41; return; }
    for (int i=0;i<3;i++) p[i]=t[c&15][i];
}
static void photo(int x, int y, double *p)      /* dusk over hills, in Canon's 3:2 rows */
{
    double h=y/480.0,u=x/720.0; int s=(int)(u*4000);
    double ridge=0.50+0.05*((s*7919%997)/997.0*0.06+((x/97)%2 ? (x%97)/97.0:1-(x%97)/97.0));
    double near=0.62+0.07*((x/211)%2 ? 1-(x%211)/211.0:(x%211)/211.0);
    if (h>near) { p[0]=34+20*(h-near); p[1]=44+26*(h-near); p[2]=40; }
    else if (h>ridge) { p[0]=78; p[1]=84; p[2]=108; }
    else { p[0]=120+190*h; p[1]=130+95*h; p[2]=175-60*h; }
    double dx=(x-470),dy=(y-222); if (dx*dx+dy*dy<20*20) { p[0]=255;p[1]=225;p[2]=170; }
}
static void shot(const char *dir, const char *name)
{
    if (!dir) return;
    char f[512]; snprintf(f,sizeof(f),"%s/%s.ppm",dir,name);
    FILE *o=fopen(f,"wb"); if (!o) { perror(f); exit(1); }
    int fx,fy,fw,fh2,sx,sy,sw,sh;
    xpan_photo_get_liveview_frame_rect(&fx,&fy,&fw,&fh2); xpan_photo_get_preview_rect(720,480,&sx,&sy,&sw,&sh);
    fprintf(o,"P6 720 480 255\n");
    for (int y=0;y<480;y++) for (int x=0;x<720;x++) {
        double p[3]={0,0,0};
        if (y>=fy && y<fy+fh2) photo(x,y-fy+sy,p);
        rgb(real_[y*BMPPITCH+x],p);
        for (int i=0;i<3;i++) fputc(COERCE((int)p[i],0,255),o);
    }
    fclose(o);
}

/* Canon's box is on the screen, 'shift' rows down, and nothing else is on the
 * visible picture. */
static int box_shown(int shift, int top, int bottom)
{
    for (int y=top;y<bottom;y++)
        if (y-shift<0 || y-shift>=480 || memcmp(real_+y*BMPPITCH,idle_+(y-shift)*BMPPITCH,720)) return 0;
    return 1;
}
static int empty_rows(int top, int bottom)
{ for (int y=top;y<bottom;y++) for (int x=0;x<720;x++) if (real_[y*BMPPITCH+x]) return 0; return 1; }

int main(int argc, char **argv)
{
    static const char *files[]={0,"term12","term20","argnor23","argnor28","argnor32"};
    const char *out=argc>2 ? argv[2]:NULL;
    if (argc<2) { printf("usage: xpan_hud_sim FONTS_DIR [OUT_DIR]\n"); return 2; }
    for (int i=1;i<6;i++) {
        char p[512]; snprintf(p,sizeof(p),"%s/%s.rbf",argv[1],files[i]);
        FILE *f=fopen(p,"rb"); if (!f) { perror(p); return 2; }
        fseek(f,0,SEEK_END); long n=ftell(f); rewind(f);
        fh[i]=malloc(n); if (fread(fh[i],1,n,f)!=(size_t)n) return 2;
        fclose(f);
    }
    lens_info.raw_iso=80; lens_info.iso=200; lens_info.raw_shutter=112; lens_info.raw_aperture=59; lens_info.aperture=87;
    lens_info.ae=-3; lens_info.wb_mode=WB_SUNNY; lens_info.focal_len=22; lens_info.lens_exists=1;
    static const struct { const char *name; int hud_y,shift,top,bottom; } layout[]={
        {"65x24_top",266,-107,0,266},{"65x24_bottom",0,107,214,480},{"65x24_split",266,-47,60,326}};
    int from[]={0,1,2,1,0,2,0};
    for (unsigned k=0;k<sizeof(from)/sizeof(from[0]);k++) {
        int i=from[k];
        xpan_frame_align=i; canon_draw(); memcpy(before,idle_,sizeof(idle_));
        frame(20);
        CHECK(xpan_photo_get_hud_y()==layout[i].hud_y);
        CHECK(xpan_photo_af_source()==1);
        CHECK(box_shown(layout[i].shift,layout[i].top,layout[i].bottom));
        CHECK(!memcmp(before,idle_,sizeof(idle_)));                      /* Canon's buffer is only read */
        CHECK(real_[(i==1 ? 100:400)*BMPPITCH+3]==COLOR_BLACK);          /* the panel is there */
        if (k<3) shot(out,layout[i].name);
        /* touch targets are where the fields are drawn */
        int vy=layout[i].hud_y;
        CHECK(xpan_photo_hud_hit_test(40,vy+100)==XPAN_HUD_ISO); CHECK(xpan_photo_hud_hit_test(330,vy+100)==XPAN_HUD_SHUTTER);
        CHECK(xpan_photo_hud_hit_test(100,vy+190)==XPAN_HUD_LUT); CHECK(xpan_photo_hud_hit_test(600,vy+190)==XPAN_HUD_EV);
        CHECK(xpan_photo_hud_hit_test(360,layout[i].top+130)==-1);
        CHECK(xpan_photo_hud_hit_test(xpan_photo_hud_hit_center(XPAN_HUD_MODE),i==2 ? 30:vy+30)==XPAN_HUD_MODE);
        /* touch AF: the box goes where the finger is, and stays in the picture */
        for (int t=0;t<5;t++) {
            int x=150+t*100,y=layout[i].top+(t*66),h=AH*480/SH;
            CHECK(xpan_photo_touch_af(x,y)); canon_draw(); frame(20);
            CHECK(box_shown(layout[i].shift,layout[i].top,layout[i].bottom));
            int cy=ay*480/SH+h/2+layout[i].shift;
            CHECK(cy-h/2>=layout[i].top && cy+h/2<=layout[i].bottom);
            if (y>layout[i].top+h/2+3 && y<layout[i].bottom-h/2-3) CHECK(ABS(cy-y)<=2);
        }
        CHECK(!xpan_photo_touch_af(360,layout[i].hud_y+100));
        ax=2196; ay=1356;
    }
    /* Focus confirmed: Canon turns its box green, ours follows at once. */
    xpan_frame_align=0; canon_draw(); frame(20); canon_colour=6; canon_draw(); frame(20);
    CHECK(box_shown(-107,0,266)); canon_colour=1;
    /* Canon erases before redrawing: no flicker, then the new place. */
    canon_colour=COLOR_YELLOW;           /* so that XPan's own box would be noticed */
    canon_draw(); frame(20); memcpy(before,real_,sizeof(real_)); memset(idle_,0,sizeof(idle_));
    frame(50); CHECK(!memcmp(before,real_,sizeof(real_))); canon_colour=1;
    /* Something else painted over the box is repaired. */
    canon_draw(); frame(20); memset(real_+100*BMPPITCH,0,30*BMPPITCH); frame(50); CHECK(box_shown(-107,0,266));
    /* ML's menu left the layer full: a drawn box meanwhile, Canon's again
     * once the layer is clean and Canon has been asked to redraw. */
    memset(idle_,2,sizeof(idle_)); xpan_photo_af_hide(1); frame(20); CHECK(xpan_photo_af_source()==2);
    shot(out,"af_fallback");
    af_requests=0;
    int back=0;
    for (int t=0;t<100 && !back;t++) { int n=af_requests; frame(50); if (af_requests!=n) canon_box(); back=xpan_photo_af_source()==1; }
    CHECK(back && af_requests<=2); canon_draw(); frame(20); CHECK(box_shown(-107,0,266));
    /* Grid under the box, and repaired behind it when the box moves. */
    grid=1; frame(700); shot(out,"grid");
    memcpy(before,real_,sizeof(real_)); int sx=ax,sy=ay;
    ax=1500; ay=1500; canon_draw(); frame(700); ax=sx; ay=sy; canon_draw(); frame(700); CHECK(!memcmp(before,real_,sizeof(real_)));
    /* LUT loading box, and the picture comes back untouched. */
    loading=1; frame(700); frame(700); shot(out,"loading");
    CHECK(real_[133*BMPPITCH+241]!=COLOR_GRAY(80) && real_[110*BMPPITCH+240]==COLOR_TRANSPARENT_BLACK); loading=0; frame(700); CHECK(!memcmp(before,real_,sizeof(real_)));
    grid=0; frame(20); CHECK(box_shown(-107,0,266));
    /* Magnified: no box, and the HUD says so. */
    lv_dispsize=5; frame(20); CHECK(empty_rows(0,266)); shot(out,"zoom"); lv_dispsize=1; frame(20); CHECK(box_shown(-107,0,266));
    /* A value just asked for is shown before the camera has it. */
    memcpy(before,real_,sizeof(real_)); pending_field=XPAN_HUD_SHUTTER; pending_value=120; frame(10);
    CHECK(memcmp(before,real_,sizeof(real_))); shot(out,"pending"); pending_field=-1; frame(10);
    CHECK(!memcmp(before,real_,sizeof(real_)));
    /* 3:2, with the HUD and without it, and back. */
    panoramic=0; memset(real_,0,sizeof(real_)); xpan_photo_af_hide(0); xpan_photo_hud_force_redraw(); frame(20);
    CHECK(box_shown(0,0,266)); shot(out,"3x2_top");
    hud_on=0; frame(20); CHECK(box_shown(0,0,480)); shot(out,"3x2_clean"); hud_on=1; frame(20); CHECK(box_shown(0,0,266));
    panoramic=1; hud_on=0; frame(20); CHECK(empty_rows(266,480)); CHECK(box_shown(-107,0,266)); hud_on=1;
    /* AUTO modes, long values. */
    shooting_mode=SHOOTMODE_AV; lens_info.raw_iso=0; lens_info.iso=0; lens_info.iso_auto=6400; lens_info.wb_mode=WB_KELVIN;
    lens_info.kelvin=10000; lens_info.raw_aperture=80; selected=XPAN_HUD_APERTURE; frame(20); shot(out,"av_auto_iso");
    shooting_mode=SHOOTMODE_M; lens_info.raw_shutter=16; lens_info.raw_iso=128; lens_info.iso=12800; frame(20); shot(out,"m_long");
    /* Use LUT WB: the cell says whose white balance it is, at once. */
    memcpy(before,real_,sizeof(real_)); wb_held=1; lens_info.kelvin=5500; frame(10);
    CHECK(memcmp(before,real_,sizeof(real_))); shot(out,"lut_wb");
    memcpy(before,real_,sizeof(real_)); iso_held=1; lens_info.raw_iso=91; lens_info.iso=500; frame(10);
    CHECK(memcmp(before,real_,sizeof(real_))); shot(out,"lut_wb_iso"); wb_held=iso_held=0;
    /* Without memory for the strip: the old way still works. */
    xpan_ui_memory(0); free_memory=100000; clock_ms+=5000; canon_draw(); frame(20); frame(700);
    CHECK(xpan_photo_af_source()==2); CHECK(real_[400*BMPPITCH+3]==COLOR_BLACK); shot(out,"no_memory");
    xpan_ui_memory(0);
    printf(failed ? "XPan HUD simulation: %d FAILED\n":"XPan HUD simulation: all checks passed\n",failed);
    return failed!=0;
}
