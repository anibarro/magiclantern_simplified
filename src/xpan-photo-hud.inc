/* Included by flexinfo.c. All coordinates are 720x480 LCD pixels. The panel is
 * composed in a private buffer and copied to the screen in one go, so it never
 * flickers and Canon's back buffer stays Canon's (its AF box is read there). */
#include "xpan-af-box.inc"
#ifdef CONFIG_XPAN
/* What the HUD shows for a setting: the value just asked for while Canon is
 * still applying it (xpan-hud-controls.c), else the camera's. */
int xpan_hud_controls_value(int field, int current);
#define XPAN_HUD_VALUE(field,current) xpan_hud_controls_value(field,(int)(current))
int xpan_nominal_aperture_x10(int raw, int fallback);
#else
#define XPAN_HUD_VALUE(field,current) ((int)(current))
#define xpan_nominal_aperture_x10(raw,fallback) (fallback)
#endif
static int xpan_hud_background = COLOR_BLACK;
/* The workflow log reads these counters outside the display task. */
static volatile unsigned xpan_hud_render_calls, xpan_hud_last_clipped;
static volatile int xpan_hud_last_y = -1, xpan_hud_last_top_y = -1;

/* Screen rows the HUD occupies: the 214-row panel, or in Split the top bar
 * plus the panel without its first row. Returns the number of bands. */
static int xpan_hud_rows(int y, int top_y, int band[2][2])
{
    if (top_y==y) { band[0][0]=y; band[0][1]=XPAN_PHOTO_HUD_HEIGHT; return 1; }
    band[0][0]=top_y; band[0][1]=XPAN_PHOTO_SPLIT_BAR;
    band[1][0]=y+XPAN_PHOTO_SPLIT_BAR; band[1][1]=XPAN_PHOTO_HUD_HEIGHT-XPAN_PHOTO_SPLIT_BAR;
    return 2;
}

void xpan_photo_hud_debug_snapshot(unsigned *draw_calls, int *last_y, unsigned *clipped)
{
    if (draw_calls) *draw_calls = xpan_hud_render_calls;
    if (last_y) *last_y = xpan_hud_last_y;
    if (clipped) *clipped = xpan_hud_last_clipped;
}

static int xpan_hud_text(int x, int y, int width, int height,
    int preferred, int color, const char *text)
{
    /* Fit actual proportional glyph widths, then ellipsize inside this cell.
     * Large exposure values may step down to20px; labels stay12px. */
    static const int fonts[]={FONT_LARGE,FONT_MED_LARGE,FONT_MED,FONT_MONO_20};
    int bold=preferred!=FONT_SMALL;
    width-=bold; /* Reserve the extra stroke pixel inside the same cell. */
    int font=preferred;
    if (preferred!=FONT_SMALL)
        for (unsigned i=0;i<COUNT(fonts);i++)
            if (fontspec_height(fonts[i])<=fontspec_height(preferred)) {
                font=fonts[i];
                if (bmp_string_width(font,text)<=width) break;
            }
    char clipped[96];
    snprintf(clipped,sizeof(clipped),"%s",text);
    if (bmp_string_width(font,clipped)>width) {
        int n=bmp_strlen_clipped(font,clipped,MAX(0,width-bmp_string_width(font,"...")));
        n=COERCE(n,0,(int)sizeof(clipped)-4);
        strcpy(clipped+n,"...");
    }
    int baseline=y+MAX(0,(height-fontspec_height(font))/2);
    /* Transparent bitmap pixels expose Live View; clear the cell to erase old text. */
    if (xpan_hud_background==COLOR_TRANSPARENT_BLACK)
        bmp_fill(COLOR_TRANSPARENT_BLACK,x,y,width,height);
    bmp_printf(FONT(font,color,xpan_hud_background),x,baseline,"%s",clipped);
    /* Local one-pixel weight gives the draft's bolder hierarchy without
     * replacing fonts used by Canon or the rest of the ML menu. */
    if (bold) bmp_printf(FONT(font,color,NO_BG_ERASE),x+1,baseline,"%s",clipped);
    return bmp_string_width(font,clipped)+bold;
}

static void __attribute__((unused)) xpan_hud_dotted_line(int x, int y, int width, int color)
{
    /* Width follows the fitted value, including its bold stroke. */
    for (int dot=0;dot<width;dot+=5) bmp_fill(color,x+dot,y,MIN(2,width-dot),1);
}

/* Field edited by the rear wheel (INFO/REC cycles it): solid 2px underline. */
#ifdef CONFIG_XPAN
#define XPAN_HUD_SELECTED(field) (xpan_hud_controls_field()==(field))
/* Disabled (no effect in this setup): drawn in grey and not selectable. */
#define XPAN_HUD_ENABLED(field) xpan_hud_controls_field_enabled(field)
int xpan_native_look_loading(void);
int xpan_native_look_wb_held(void);
int xpan_native_look_iso_held(void);
const char *xpan_native_look_blocked(void);
#else
#define XPAN_HUD_SELECTED(field) 0
#define XPAN_HUD_ENABLED(field) 1
#endif
/* Set after ML's layer was cleared: the next HUD frame is drawn in full. */
static volatile int xpan_hud_force;
void xpan_photo_hud_force_redraw(void) { xpan_hud_force=1; }

static void xpan_hud_select_line(int x, int y, int width, int color)
{
    bmp_fill(color,x,y,MAX(width,12),2);
}

/* Touch targets, recorded by the last HUD draw (LCD pixels). */
#ifdef CONFIG_XPAN
static struct xpan_hud_target { short x,y,w,h; } xpan_hud_hit[XPAN_HUD_FIELDS],xpan_hud_hit_new[XPAN_HUD_FIELDS];
static volatile int xpan_hud_hit_valid;
static void xpan_hud_hit_set(int field, int x, int y, int w, int h)
{
    xpan_hud_hit_new[field]=(struct xpan_hud_target){x,y,w,h};
}
/* Field under an LCD point, -2 inside the HUD band but on no field, -1 outside. */
int xpan_photo_hud_hit_test(int x, int y)
{
    if (!xpan_hud_hit_valid || xpan_hud_last_y<0) return -1;
    int band[2][2],in=0;
    for (int b=xpan_hud_rows(xpan_hud_last_y,xpan_hud_last_top_y,band);b--;)
        if (y>=band[b][0] && y<band[b][0]+band[b][1]) in=1;
    if (!in) return -1;
    for (int f=0;f<XPAN_HUD_FIELDS;f++)
        if (xpan_hud_hit[f].w && x>=xpan_hud_hit[f].x && x<xpan_hud_hit[f].x+xpan_hud_hit[f].w &&
            y>=xpan_hud_hit[f].y && y<xpan_hud_hit[f].y+xpan_hud_hit[f].h) return f;
    return -2;
}
int xpan_photo_hud_hit_center(int field)
{
    if (field<0 || field>=XPAN_HUD_FIELDS) return 360;
    return xpan_hud_hit[field].x+xpan_hud_hit[field].w/2;
}
#define XPAN_HUD_HIT(f,x,y,w,h) xpan_hud_hit_set(f,x,y,w,h)
#else
#define XPAN_HUD_HIT(f,x,y,w,h) do {} while (0)
#endif

#ifdef CONFIG_XPAN
int xpan_film_grain_enabled(void);
/* Film grain ON: a tiny fixed speckle, no text. */
static void xpan_hud_grain_icon(int x, int y)
{
    static const unsigned char dots[][2]={{1,1},{6,0},{11,2},{3,5},{9,6},{0,9},{6,10},{12,9},{3,13},{10,13}};
    for (unsigned i=0;i<COUNT(dots);i++) bmp_fill(COLOR_WHITE,x+dots[i][0],y+dots[i][1],2,2);
}
#endif

static const char *xpan_hud_drive(int mode)
{
    switch (mode) {
        case DRIVE_SINGLE:return "SINGLE";
        case DRIVE_CONTINUOUS:return "BURST";
        case DRIVE_SELFTIMER_REMOTE:return "10s";
        case DRIVE_SELFTIMER_2SEC:return "2s";
        case DRIVE_SELFTIMER_CONTINUOUS:return "TIMER+";
        default:return "OTHER";
    }
}

static const char *xpan_hud_metering(int mode)
{
    /* Canon's mode values (also documented in libgphoto2's Canon table).
     * Unknown modes are explicit rather than falsely labeled evaluative. */
    switch (mode) {
        case 0: case 5:return "CENTER";
        case 1:return "SPOT";
        case 2:return "AVERAGE";
        case 3:return "EVAL";
        case 4:return "PARTIAL";
        default:return "--";
    }
}

/* XPan logo, 125x46 px: traced from extras/UI ideas/xpanlogo.jpg (orange
 * coverage above 30% after an area downscale), so the X keeps its hollow
 * diagonal, separate arms and the underline running under PAN. One bit per
 * pixel, bit x%32 of word x/32; drawn as horizontal runs. */
#define XPAN_LOGO_W 125
#define XPAN_LOGO_H 46
static const uint32_t xpan_logo_bits[XPAN_LOGO_H][4]={
        {0x0003fffe,0x00000000,0x00000000,0x00000000},
        {0x0003fffe,0x00000000,0x00000000,0x00000000},
        {0x0007fffe,0x00000000,0x00000000,0x00000000},
        {0x0007001c,0x00000000,0x00000000,0x00000000},
        {0x000f0038,0x00000000,0x00000000,0x00000000},
        {0x000e0078,0x00000000,0x00000000,0x00000000},
        {0x001e0070,0x00000000,0x00000000,0x00000000},
        {0x001c00f0,0x00000000,0x00000000,0x00000000},
        {0x003800e0,0x00000000,0x00000000,0x00000000},
        {0x007801e0,0x00000000,0x00000000,0x00000000},
        {0x007001c0,0x00000000,0x00000000,0x00000000},
        {0xf0f003c0,0xffffff1f,0x0000f000,0x1c00000f},
        {0xf8e00780,0xffffff0f,0x0001f003,0x1c00001f},
        {0x3de00700,0xe0000707,0x0003f807,0x1c00003f},
        {0x9fc00f00,0x00000707,0x0003b80f,0x1c00007f},
        {0xdfc00e00,0x00000703,0x0007bc0e,0x1c0000f7},
        {0xef801e00,0x00000701,0x00071c1e,0x1c0001e7},
        {0xe7801c00,0x00000701,0x000f1e1e,0x1c0003c7},
        {0xf3003c00,0x00000700,0x000e0e1e,0x1c000787},
        {0x7a003800,0x00000700,0x001e0f1e,0x1c000f07},
        {0x3c007800,0x00000700,0x001c070e,0x1c001e07},
        {0x3c007000,0x00000700,0x003c078f,0x1c003c07},
        {0x3c00f000,0x80000700,0x00380387,0x1c007807},
        {0x3800e000,0xffffff00,0x007801c7,0x1c00f007},
        {0x7801c000,0xffffff00,0x007001c1,0x1c01e007},
        {0x7001c000,0x7fffff00,0x00f001e0,0x1c03c007},
        {0xf003c000,0x00000700,0x00e000e0,0x1c078007},
        {0xe001e000,0x00000700,0x01e000f0,0x1c0f0007},
        {0xc004e000,0x00000701,0x01fffff0,0x1c1e0007},
        {0xc00ef000,0x00000701,0x03fffff8,0x1c3c0007},
        {0x800e7800,0x00000703,0x03fffff8,0x1c780007},
        {0x801f3c00,0x00000707,0x0700001c,0x1cf00007},
        {0x001fbc00,0x00000707,0x0700001c,0x1de00007},
        {0x003f9e00,0x0000070f,0x0e00000e,0x1fc00007},
        {0x0039cf00,0x0000070e,0x1e00000e,0x1f800007},
        {0x0071e780,0x0000071e,0x1c000007,0x1f000007},
        {0x0070f380,0x8000071c,0x3c000007,0x1e000007},
        {0x00e073c0,0x80000738,0x38000003,0x1c000007},
        {0x01e079e0,0x00000000,0x00000000,0x00000000},
        {0x01c03cf0,0x00000000,0x00000000,0x00000000},
        {0x03c01e70,0x00000000,0x00000000,0x00000000},
        {0x03800e78,0x00000000,0x00000000,0x00000000},
        {0x07800f3c,0x00000000,0x00000000,0x00000000},
        {0xff0007fe,0xffffffff,0xffffffff,0x1fffffff},
        {0xff0003fe,0xffffffff,0xffffffff,0x1fffffff},
        {0xfe0001ff,0xffffffff,0xffffffff,0x1fffffff},
};

static void xpan_hud_logo(int y, int color)
{
    if (xpan_hud_background==COLOR_TRANSPARENT_BLACK)
        bmp_fill(COLOR_TRANSPARENT_BLACK,8,y,542,50);
    for (int row=0;row<XPAN_LOGO_H;row++)
        for (int x=0;x<XPAN_LOGO_W;) {
            if (!(xpan_logo_bits[row][x>>5]>>(x&31)&1)) { x++; continue; }
            int start=x;
            while (x<XPAN_LOGO_W && (xpan_logo_bits[row][x>>5]>>(x&31)&1)) x++;
            bmp_fill(color,10+start,y+2+row,x-start,1);
        }
}

static void xpan_hud_battery(int x, int y)
{
    /* EOS M reports three coarse levels, not a reliable percentage. */
    int level=COERCE(battery_level_bars,0,2);
    int color=level==0 ? COLOR_RED:level==1 ? COLOR_YELLOW:COLOR_GREEN2;
    bmp_draw_rect(COLOR_WHITE,x,y+12,43,23);
    bmp_draw_rect(COLOR_WHITE,x+1,y+13,41,21);
    bmp_fill(COLOR_WHITE,x+44,y+19,4,10);
    bmp_fill(color,x+5,y+17,12*(level+1),14);
}

static const char *xpan_hud_photo_mode(int mode)
{
    /* A/S are the compact aperture/shutter-priority labels requested for
     * this UI (Canon calls these Av/Tv). Read the mode; never change it. */
    switch (mode) {
        case SHOOTMODE_M:return "M";
        case SHOOTMODE_AV:return "A";
        case SHOOTMODE_TV:return "S";
        case SHOOTMODE_P:return "P";
        default:return get_shootmode_name_short(shooting_mode_custom);
    }
}

static void xpan_hud_exposure_scale(int y, int color)
{
    /* Show compensation, not an inferred spot-meter measurement. Keep its
     * number signed and move the marker to the edge for values beyond3EV. */
    static const char tenth[8]={0,1,3,3,5,7,8,9};   /* 1/3 = 0.3, 2/3 = 0.7, as Canon */
    static const char pixel[8]={0,4,8,12,18,24,28,32};   /* 36 px per EV: on the ticks */
    int ec=XPAN_HUD_VALUE(XPAN_HUD_EV,lens_info.ae), tenths=(ABS(ec)>>3)*10+tenth[ABS(ec)&7];
    char value[24];
    snprintf(value,sizeof(value),"%s%d.%d EV",ec<0 ? "-":ec>0 ? "+":"",tenths/10,tenths%10);
    /* Center the white value on the zero tick, including the bold stroke. */
    int value_width=bmp_string_width(FONT_MED,value)+1;
    xpan_hud_text(596-value_width/2,y+140,value_width,25,FONT_MED,
        XPAN_HUD_ENABLED(XPAN_HUD_EV) ? COLOR_WHITE:COLOR_GRAY(45),value);
    if (XPAN_HUD_SELECTED(XPAN_HUD_EV))
        xpan_hud_select_line(596-value_width/2,y+166,value_width,color);
    XPAN_HUD_HIT(XPAN_HUD_EV,480,y+136,230,XPAN_PHOTO_HUD_HEIGHT-136);
    for (int step=-9;step<=9;step++) {
        int x=596+step*12;
        bmp_fill(step==0 ? color:COLOR_GRAY(55),x,y+190,1,step%3 ? 3:5);
        if (!(step%3)) {
            char tick[5];snprintf(tick,sizeof(tick),"%s%d",step>0?"+":"",step/3);
            /* Center each actual glyph advance on its own major tick. A
             * fixed left margin shifts the one-character zero off-center. */
            int width=bmp_string_width(FONT_SMALL,tick);
            xpan_hud_text(x-width/2,y+173,width,12,FONT_SMALL,step==0?color:COLOR_GRAY(65),tick);
        }
    }
    int offset=MIN((ABS(ec)>>3)*36+pixel[ABS(ec)&7],108), marker=596+(ec<0 ? -offset:offset);
    /* A larger upward triangle sits below the ticks, with a clear gap. */
    for (int row=0;row<10;row++) bmp_fill(color,marker-row,y+198+row,row*2+1,1);
}

/* AF box. Canon's GUI layer is hidden while the HUD owns Live View, and Canon
 * places its box in 3:2 coordinates; XPan shows Canon's own box moved with the
 * picture (xpan-af-box.inc). Only when Canon has not drawn one, XPan draws
 * the same kind of frame from PROP_LV_AFFRAME. */
extern int lv_dispsize;   /* propvalues.h: 1, 5 or 10 (magnified Live View) */
extern int lv_af_system;  /* propvalues.h: 1 single, 2 face+tracking, 3 multi */
int xpan_photo_get_preview_rect(int width, int height, int *x, int *y, int *crop_width, int *crop_height);
int xpan_photo_get_liveview_frame_rect(int *x, int *y, int *crop_width, int *crop_height);
int canon_gui_front_buffer_disabled();

static uint8_t *xpan_layer_block,*xpan_layer;         /* HUD compose buffer */
static struct xpan_box *xpan_box_block,*xpan_box_shown,*xpan_box_next;   /* two, swapped */
/* The panel's rows, plus two spare ones on each side. */
#define XPAN_LAYER_BYTES ((XPAN_PHOTO_HUD_HEIGHT+4)*BMPPITCH)
extern void *_AllocateMemory(size_t size);
extern void _FreeMemory(void *ptr);
int GetFreeMemForAllocateMemory();
int GetMaxRegionForAllocateMemory();
/* Allocated on first use and kept until XPan is switched off or movie mode
 * starts. The compose buffer comes straight from Canon's general pool, and
 * only when plenty stays free there: plain malloc may take shooting memory,
 * which Canon needs whole (see mem.c). Without the buffer the HUD still
 * works, through Canon's idle buffer as before, and XPan draws the AF box. */
static int xpan_ui_memory(int want)
{
    static int retry_ms;
    if (!want) {
        if (!xpan_layer_block && !xpan_box_block) return 0;
        BMP_LOCK(
            if (xpan_layer_block) _FreeMemory(xpan_layer_block);
            if (xpan_box_block) free(xpan_box_block);
            xpan_layer_block=NULL; xpan_layer=NULL;
            xpan_box_block=NULL; xpan_box_shown=NULL; xpan_box_next=NULL;
        )
        retry_ms=0;
        return 0;
    }
    if (xpan_box_shown && xpan_layer) return 1;
    if (retry_ms && get_ms_clock()-retry_ms<3000) return xpan_box_shown!=NULL;
    retry_ms=get_ms_clock();
    if (!xpan_box_shown) {
        struct xpan_box *b=malloc(2*sizeof(struct xpan_box));
        if (b) { xpan_box_clear(b); xpan_box_clear(b+1); xpan_box_block=b; xpan_box_next=b+1; xpan_box_shown=b; }
    }
    if (!xpan_layer && GetFreeMemForAllocateMemory()>XPAN_LAYER_BYTES+1024*1024 &&
        GetMaxRegionForAllocateMemory()>XPAN_LAYER_BYTES+4096) {
        xpan_layer_block=_AllocateMemory(XPAN_LAYER_BYTES);
        if (xpan_layer_block) xpan_layer=xpan_layer_block+2*BMPPITCH;
    }
    return xpan_box_shown!=NULL;
}

/* Rows of the visible picture, and how far they are from Canon's 3:2 rows. */
static int xpan_af_picture(int hud_y, int *top, int *bottom, int *shift)
{
    *top=0; *bottom=480; *shift=0;
    if (xpan_photo_is_panoramic()) {
        int sx,sy,sw,sh,fx,fy,fw,fh;
        if (!xpan_photo_get_preview_rect(os.x_ex,os.y_ex,&sx,&sy,&sw,&sh) ||
            !xpan_photo_get_liveview_frame_rect(&fx,&fy,&fw,&fh)) return 0;
        *shift=fy-sy; *top=os.y0+fy; *bottom=*top+fh;   /* same shift as the pixels */
    } else if (xpan_photo_hud_is_enabled()) {
        /* 3:2: keep the box off the HUD panel. */
        if (hud_y<=0) *top=XPAN_PHOTO_HUD_HEIGHT; else *bottom=hud_y;
    }
    return 1;
}
/* Canon's AF box in LCD pixels, 3:2 position. */
static int xpan_af_canon_rect(struct xpan_box_area *r)
{
    int ax,ay,aw,ah,W,H;
    if (!lens_info.lens_exists || is_manual_focus() || lv_dispsize!=1 || os.x_ex<=0 || os.y_ex<=0) return 0;
    if (!get_afframe_rect(&ax,&ay,&aw,&ah,&W,&H)) return 0;
    r->x0=os.x0+ax*os.x_ex/W; r->y0=os.y0+ay*os.y_ex/H;
    r->x1=r->x0+MAX(aw*os.x_ex/W,16); r->y1=r->y0+MAX(ah*os.y_ex/H,16);
    return 1;
}
/* An LCD row -> the row the AF box may be centred on, so that the whole box
 * stays inside the visible picture. */
static int xpan_af_keep_inside(int y, int height, int top, int bottom)
{
    int half=height/2+3;
    if (bottom-top<=2*half) return (top+bottom)/2;
    return COERCE(y,top+half,bottom-half);
}
/* XPan touch AF: an LCD point in the visible picture -> AF box centre. In
 * 65:24 the picture is Canon's middle rows shifted to the aligned frame, so
 * the touch row is shifted back. Returns 0 when the point is outside the
 * picture or AF is not in use. */
int xpan_photo_touch_af(int x, int y)
{
    struct xpan_box_area r;
    int top,bottom,shift,ax,ay,aw,ah,W,H;
    if (!xpan_af_canon_rect(&r) || !get_afframe_rect(&ax,&ay,&aw,&ah,&W,&H)) return 0;
    if (!xpan_af_picture(xpan_photo_get_hud_y(),&top,&bottom,&shift) || y<top || y>=bottom) return 0;
    y=xpan_af_keep_inside(y,r.y1-r.y0,top,bottom)-shift;
    set_lv_afframe_center((x-os.x0)*W/os.x_ex,(y-os.y0)*H/os.y_ex);
    return 1;
}

static int xpan_af_source;                /* 0 none, 1 Canon's box, 2 XPan's */
static int xpan_af_canon_works;           /* Canon's box was lifted at least once */
static int xpan_af_canon_ms,xpan_af_solid_ms,xpan_af_scrubs,xpan_af_nudges,xpan_af_since_ms;
static void xpan_grid_restore(void);
#ifdef CONFIG_XPAN
static int xpan_loading_covers(const struct xpan_box *b);
#else
#define xpan_loading_covers(b) 0
#endif
int xpan_photo_af_source(void) { return xpan_af_source; }

/* Take the box off the screen (erase=0: the screen is not ours any more). */
void xpan_photo_af_hide(int erase)
{
    BMP_LOCK(
        uint8_t *screen=bmp_vram_real();
        if (xpan_box_shown) {
            xpan_box_clear(xpan_box_next);
            if (erase && screen && xpan_box_erase(xpan_box_shown,xpan_box_next,screen,BMPPITCH)) xpan_grid_restore();
            xpan_box_clear(xpan_box_shown);
        }
    )
    xpan_af_source=0; xpan_af_scrubs=0; xpan_af_nudges=0; xpan_af_solid_ms=0; xpan_af_since_ms=0;
}

/* Find the box for this moment in xpan_box_next. Returns 0 to leave the
 * screen as it is (Canon is between erasing and redrawing its box). */
static int xpan_af_find(void)
{
    struct xpan_box_area r,from;
    int top,bottom,shift,now=get_ms_clock();
    xpan_box_clear(xpan_box_next);
    if (!xpan_af_canon_rect(&r) || !xpan_af_picture(xpan_photo_get_hud_y(),&top,&bottom,&shift))
    { xpan_af_source=0; return 1; }
    /* One box: look around it. Face tracking and multi-point AF draw boxes
     * anywhere, so look at the whole picture. */
    int single=lv_af_system!=2 && lv_af_system!=3;
    if (single) {
        int mx=16+(r.x1-r.x0)/8,my=16+(r.y1-r.y0)/8;
        from.x0=r.x0-mx; from.x1=r.x1+mx; from.y0=r.y0-my; from.y1=r.y1+my;
    } else {
        static int scan_ms;              /* a big area: ten times a second is plenty */
        if (xpan_af_source==1 && now-scan_ms<100) return 0;
        scan_ms=now;
        from.x0=0; from.x1=720; from.y0=top-shift; from.y1=bottom-shift;
    }
    uint8_t *canon=xpan_layer && canon_gui_front_buffer_disabled() ? bmp_vram_idle():NULL;
    int got=canon ? xpan_box_harvest(xpan_box_next,canon,BMPPITCH,&from,single ? &r:NULL,shift,top,bottom):0;
    if (got>0) {
        xpan_af_source=1; xpan_af_canon_works=1; xpan_af_canon_ms=now; xpan_af_solid_ms=0;
        return 1;
    }
    if (xpan_af_source==1 && now-xpan_af_canon_ms<400) return 0;
    if (got<0) {
        /* Not a box: usually what ML's menu left in this buffer. When it
         * stays, wipe it here (nobody sees it) so Canon's box can come back. */
        if (!xpan_af_solid_ms) xpan_af_solid_ms=now;
        if (now-xpan_af_solid_ms>=700 && xpan_af_scrubs<4) {
            for (int y=MAX(from.y0,0);y<MIN(from.y1,480);y++)
                memset(canon+y*BMPPITCH+MAX(from.x0,0),0,MIN(from.x1,720)-MAX(from.x0,0));
            xpan_af_scrubs++; xpan_af_solid_ms=0; xpan_af_since_ms=now;
        }
    } else xpan_af_solid_ms=0;
    if (!single && xpan_af_canon_works) { xpan_af_source=0; return 1; }   /* Canon shows none either */
    int focused=get_halfshutter_pressed() && get_focus_confirmation();
    xpan_box_make(xpan_box_next,r.x0,r.y0+shift,r.x1-r.x0,r.y1-r.y0,
        focused ? COLOR_GREEN1:COLOR_WHITE,COLOR_BLACK,top,bottom);
    if (xpan_af_source!=2) { xpan_af_source=2; if (!xpan_af_since_ms) xpan_af_since_ms=now; }
    /* Ask Canon to draw its box again by setting it where it already is. */
    if (single && canon && xpan_af_nudges<2 && now-xpan_af_since_ms>=1200 &&
        !get_halfshutter_pressed() && !lens_info.job_state) {
        int ax,ay,aw,ah,W,H;
        xpan_af_nudges++; xpan_af_since_ms=now;
        if (get_afframe_rect(&ax,&ay,&aw,&ah,&W,&H)) set_lv_afframe_center(ax+aw/2,ay+ah/2);
    }
    return 1;
}
/* Called on every pass of the HUD controls while XPan owns Live View (about
 * 20 times a second) and after each HUD draw. Touches the screen only when
 * the box changed or something painted over it. */
void xpan_photo_af_update(void)
{
    if (!xpan_photo_ui_active() || !xpan_ui_memory(1)) return;
    BMP_LOCK(
        uint8_t *screen=bmp_vram_real();
        if (screen && xpan_af_find()) {
            if (xpan_box_next->runs && xpan_loading_covers(xpan_box_next)) xpan_box_clear(xpan_box_next);
            if (!xpan_box_same(xpan_box_next,xpan_box_shown)) {
                if (xpan_box_erase(xpan_box_shown,xpan_box_next,screen,BMPPITCH)) xpan_grid_restore();
                struct xpan_box *t=xpan_box_shown; xpan_box_shown=xpan_box_next; xpan_box_next=t;
                xpan_box_paint(xpan_box_shown,screen,BMPPITCH);
            } else if (!xpan_box_intact(xpan_box_shown,screen,BMPPITCH))
                xpan_box_paint(xpan_box_shown,screen,BMPPITCH);
        }
    )
}
/* 65:24: a box outside the visible picture (moved there in 3:2 or before XPan
 * was on) would be invisible. Bring it to the nearest visible place. */
void xpan_photo_af_bring_inside(void)
{
    static int tries,last_ms;
    struct xpan_box_area r;
    int top,bottom,shift,ax,ay,aw,ah,W,H;
    if (!xpan_photo_is_panoramic() || lv_af_system==2 || lv_af_system==3 || !xpan_af_canon_rect(&r) ||
        !xpan_af_picture(0,&top,&bottom,&shift) || !get_afframe_rect(&ax,&ay,&aw,&ah,&W,&H)) return;
    int height=r.y1-r.y0, y=(r.y0+r.y1)/2+shift, to=xpan_af_keep_inside(y,height,top,bottom);
    if (ABS(to-y)<=height/4+2) { tries=0; return; }       /* visible enough */
    if (tries>=3 || get_halfshutter_pressed() || lens_info.job_state || get_ms_clock()-last_ms<1000) return;
    tries++; last_ms=get_ms_clock();
    set_lv_afframe_center(ax+aw/2,(to-shift-os.y0)*H/os.y_ex);
}

/* XPan > Grid lines (rule of thirds), drawn by this renderer so the HUD's own
 * full-screen clear (overlay OFF) and the AF box erase cannot remove it.
 * In 3:2 with the overlay on, the HUD panel rows stay free of lines. */
int xpan_photo_grid_mode(void);   /* cropmarks.c: 0 OFF, 1 thirds */
static struct { short x,y,w,h,s0,s1; char on; } xpan_grid_drawn;
/* Lines go under everything: only empty pixels are painted, and only the
 * lines' own pixels are cleared (AF box, loading box and HUD stay whole). */
static void xpan_grid_line(int color, int x, int y, int w, int h)
{
    uint8_t *screen=bmp_vram_real();
    if (!screen) return;
    int from=color==COLOR_EMPTY ? COLOR_GRAY(80):COLOR_EMPTY;
    for (int j=MAX(y,0);j<MIN(y+h,480);j++)
        for (int i=MAX(x,0);i<MIN(x+w,720);i++)
            if (screen[j*BMPPITCH+i]==from) screen[j*BMPPITCH+i]=color;
}
static void xpan_grid_lines(int x, int y, int w, int h, int s0, int s1, int color)
{
    for (int k=1;k<3;k++) {
        int gx=x+w*k/3, gy=y+h*k/3;
        int a1=MIN(y+h,s0);                         /* vertical, above the panel */
        if (a1>y) xpan_grid_line(color,gx,y,1,a1-y);
        int b0=MAX(y,s1);                           /* vertical, below the panel */
        if (y+h>b0) xpan_grid_line(color,gx,b0,1,y+h-b0);
        if (gy<s0 || gy>=s1) xpan_grid_line(color,x,gy,w,1);
    }
}
/* Repair lines the AF box or the loading box covered. */
static void xpan_grid_restore(void)
{
    if (xpan_grid_drawn.on) xpan_grid_lines(xpan_grid_drawn.x,xpan_grid_drawn.y,xpan_grid_drawn.w,xpan_grid_drawn.h,
        xpan_grid_drawn.s0,xpan_grid_drawn.s1,COLOR_GRAY(80));
}
static void xpan_grid_draw(int hud_y)
{
    int fx,fy,fw,fh,want=xpan_photo_grid_mode() && lv_dispsize==1 &&
        xpan_photo_get_liveview_frame_rect(&fx,&fy,&fw,&fh);
    int x=0,y=0,s0=0,s1=0;
    if (want) {
        x=os.x0+fx; y=os.y0+fy;
        if (!xpan_photo_is_panoramic() && xpan_photo_hud_is_enabled() && hud_y>=0)
        { s0=hud_y; s1=hud_y+XPAN_PHOTO_HUD_HEIGHT; }
    }
    if (xpan_grid_drawn.on && (!want || xpan_grid_drawn.x!=x || xpan_grid_drawn.y!=y ||
        xpan_grid_drawn.w!=fw || xpan_grid_drawn.h!=fh || xpan_grid_drawn.s0!=s0 || xpan_grid_drawn.s1!=s1))
        xpan_grid_lines(xpan_grid_drawn.x,xpan_grid_drawn.y,xpan_grid_drawn.w,xpan_grid_drawn.h,
            xpan_grid_drawn.s0,xpan_grid_drawn.s1,COLOR_EMPTY);
    xpan_grid_drawn.on=0;
    if (!want) return;
    xpan_grid_lines(x,y,fw,fh,s0,s1,COLOR_GRAY(80));
    xpan_grid_drawn.x=x; xpan_grid_drawn.y=y; xpan_grid_drawn.w=fw; xpan_grid_drawn.h=fh;
    xpan_grid_drawn.s0=s0; xpan_grid_drawn.s1=s1; xpan_grid_drawn.on=1;
}

#ifdef CONFIG_XPAN
/* "Loading..." box in the middle of the picture while a LUT is prepared
 * (photo 65:24 and 3:2, movie). The LUT name below it is the one selected,
 * which may already be ahead of the table being built. */
static struct { short x,y,w,h; } xpan_loading_drawn;
#define XPAN_LOADING_W 320
#define XPAN_LOADING_H 76
static int xpan_loading_covers(const struct xpan_box *b)
{
    if (!xpan_loading_drawn.w) return 0;
    for (int i=0;i<b->runs;i++) {
        const struct xpan_box_run *r=&b->run[i];
        if (r->y>=xpan_loading_drawn.y && r->y<xpan_loading_drawn.y+xpan_loading_drawn.h &&
            r->x+r->len>xpan_loading_drawn.x && r->x<xpan_loading_drawn.x+xpan_loading_drawn.w) return 1;
    }
    return 0;
}
static int xpan_loading_erase(void)
{
    if (!xpan_loading_drawn.w) return 0;
    bmp_fill(COLOR_EMPTY,xpan_loading_drawn.x,xpan_loading_drawn.y,xpan_loading_drawn.w,xpan_loading_drawn.h);
    xpan_loading_drawn.w=0;
    return 1;
}
/* The box widens to fit the reason when the look is blocked. */
static int xpan_loading_width(void)
{
    const char *blocked=xpan_native_look_blocked();
    if (!blocked) return XPAN_LOADING_W;
    return MIN(700,MAX(XPAN_LOADING_W,bmp_string_width(FONT_MED,blocked)+25));
}
/* Picture rows top..bottom (LCD); the box is centred in them. While the LUT
 * loads it shows "Loading..." and the LUT name; when a Canon setting or a
 * failed hook blocks the look, "LUT not loaded" and what to change. */
static void xpan_loading_box(int top, int bottom, int color)
{
    const char *blocked=xpan_native_look_blocked();
    int W=xpan_loading_width();
    int x=360-W/2, y=(top+bottom)/2-XPAN_LOADING_H/2;
    char name[64],state[24];
    xpan_native_look_hud_label(name,sizeof(name),state,sizeof(state));
    const char *title=blocked ? "LUT not loaded":"Loading...";
    const char *line=blocked ? blocked:name;
    int background=xpan_hud_background;
    xpan_hud_background=COLOR_TRANSPARENT_BLACK;   /* dims Live View, keeps it visible */
    bmp_fill(COLOR_TRANSPARENT_BLACK,x,y,W,XPAN_LOADING_H);
    bmp_draw_rect(color,x,y,W-1,XPAN_LOADING_H-1);
    int w=bmp_string_width(FONT_LARGE,title)+1;
    xpan_hud_text(360-w/2,y+6,w,36,FONT_LARGE,COLOR_WHITE,title);
    w=MIN(W-24,bmp_string_width(FONT_MED,line)+1);
    xpan_hud_text(360-w/2,y+44,w,26,FONT_MED,color,line);
    xpan_hud_background=background;
    xpan_loading_drawn.x=x; xpan_loading_drawn.y=y;
    xpan_loading_drawn.w=W; xpan_loading_drawn.h=XPAN_LOADING_H;
}
/* Photo: the visible picture is the Live View frame, minus the HUD panel
 * when it overlays the 3:2 view. Returns 0 when nothing is loading. */
static int xpan_loading_photo_area(int hud_y, int *top, int *bottom)
{
    if (!xpan_native_look_loading() && !xpan_native_look_blocked()) return 0;
    int fx,fy,fw,fh;
    *top=0; *bottom=480;
    if (xpan_photo_get_liveview_frame_rect(&fx,&fy,&fw,&fh)) { *top=os.y0+fy; *bottom=*top+fh; }
    if (!xpan_photo_is_panoramic() && xpan_photo_hud_is_enabled() && hud_y>=0) {
        if (hud_y<=*top) *top=MAX(*top,hud_y+XPAN_PHOTO_HUD_HEIGHT);
        else *bottom=MIN(*bottom,hud_y);
    }
    if (*bottom-*top<XPAN_LOADING_H) { *top=0; *bottom=480; }
    return 1;
}
int xpan_movie_enabled(void);   /* cropmarks.c: XPan ON/OFF in movie mode */
/* Video LUT selector (README-XPAN.md "Video LUT selector", as on the M50):
 * movie mode has no XPan HUD, so a "<  NAME  >" box sits above Canon's
 * setting bar; a tap on its left third picks the previous LUT, anywhere
 * else on it the next one, also while recording (xpan-hud-controls.c). The
 * name is the HUD's (xpan_native_look_hud_label: RAM only, no card access). */
int xpan_native_look_movie_lut_shown(void);
static struct { short x,y,w,h; } xpan_movie_lut_drawn;
#define XPAN_MOVIE_LUT_Y 366
#define XPAN_MOVIE_LUT_H 46          /* bottom at 412, above Canon's setting bar */
#define XPAN_MOVIE_LUT_PAD 18
int xpan_movie_lut_visible(void)
{
    return is_movie_mode() && xpan_movie_enabled() && lv && !gui_menu_shown() && !PLAY_OR_QR_MODE &&
        gui_state==GUISTATE_IDLE && xpan_native_look_movie_lut_shown();
}
int xpan_movie_lut_hit(int x, int y)
{
    int bx=xpan_movie_lut_drawn.x, by=xpan_movie_lut_drawn.y, bw=xpan_movie_lut_drawn.w, bh=xpan_movie_lut_drawn.h;
    if (!bw || x<bx || x>=bx+bw || y<by-8 || y>=by+bh+8) return 0;   /* 8 px of slack for a finger */
    return x<bx+bw/3 ? -1 : 1;
}
static void xpan_movie_lut_erase(void)
{
    if (!xpan_movie_lut_drawn.w) return;
    bmp_fill(COLOR_EMPTY,xpan_movie_lut_drawn.x,xpan_movie_lut_drawn.y,xpan_movie_lut_drawn.w,xpan_movie_lut_drawn.h);
    xpan_movie_lut_drawn.w=0;
}
static void xpan_movie_lut_draw(int hidden)
{
    static char last[48];
    static int last_ms;
    if (hidden || !xpan_movie_lut_visible()) { xpan_movie_lut_erase(); last[0]=0; return; }
    char name[40], state[16], text[48];
    xpan_native_look_hud_label(name,sizeof(name),state,sizeof(state));
    snprintf(text,sizeof(text),"<  %s  >",name);
    if (xpan_movie_lut_drawn.w && !strcmp(text,last) && get_ms_clock()-last_ms<500) return;
    last_ms=get_ms_clock();
    /* +1: xpan_hud_text keeps 1 px for the bold stroke (else it shrinks the name) */
    int tw=bmp_string_width(FONT_LARGE,text)+1;
    int w=MIN(700,tw+2*XPAN_MOVIE_LUT_PAD);
    if (xpan_movie_lut_drawn.w && xpan_movie_lut_drawn.w!=w) xpan_movie_lut_erase();
    int x=360-w/2, y=XPAN_MOVIE_LUT_Y, color=xpan_photo_theme_color();
    bmp_fill(COLOR_TRANSPARENT_BLACK,x,y,w,XPAN_MOVIE_LUT_H);
    bmp_draw_rect(color,x,y,w-1,XPAN_MOVIE_LUT_H-1);
    xpan_hud_text(x+XPAN_MOVIE_LUT_PAD,y+5,w-2*XPAN_MOVIE_LUT_PAD,36,FONT_LARGE,COLOR_WHITE,text);
    xpan_movie_lut_drawn.x=x; xpan_movie_lut_drawn.y=y; xpan_movie_lut_drawn.w=w; xpan_movie_lut_drawn.h=XPAN_MOVIE_LUT_H;
    snprintf(last,sizeof(last),"%s",text);
}
/* Movie mode has no XPan HUD: called from ML's Live View info loop. Redrawn
 * every half second, because Canon's movie screen can paint over it. */
void xpan_movie_loading_draw(void)
{
    xpan_movie_lut_draw(xpan_loading_drawn.w!=0);   /* under the loading box: hidden */
    static int last_ms;
    int want=is_movie_mode() && xpan_movie_enabled() && lv && !gui_menu_shown() &&
        (xpan_native_look_loading() || xpan_native_look_blocked());
    if (!want) { xpan_loading_erase(); return; }
    if (xpan_loading_drawn.w && xpan_loading_drawn.w!=xpan_loading_width()) xpan_loading_erase();
    if (xpan_loading_drawn.w && get_ms_clock()-last_ms<500) return;
    last_ms=get_ms_clock();
    xpan_loading_box(os.y0,os.y0+os.y_ex,xpan_photo_theme_color());
}
#endif

/* Show finished HUD rows, from row 'from' of the drawing they are in. */
static void xpan_hud_show_band(const uint8_t *from, int y0, int h)
{
    uint8_t *real=bmp_vram_real();
    if (!real || !from) return;
    for (int i=0;i<h;i++) if (y0+i>=0 && y0+i<480) memcpy(real+(y0+i)*BMPPITCH,from+i*BMPPITCH,720);
}

/* Everything XPan draws over the picture itself, straight on the screen:
 * grid, AF box and the loading box on top. */
static void xpan_hud_draw_picture_marks(int y, int theme)
{
    (void)theme;
#ifdef CONFIG_XPAN
    /* Erased only when it ends or moves (no flicker), and before the grid and
     * the AF box so they repair what it covered. */
    int top=0,bottom=0,loading=xpan_loading_photo_area(y,&top,&bottom);
    if (xpan_loading_drawn.w && (!loading || xpan_loading_drawn.w!=xpan_loading_width() ||
        xpan_loading_drawn.y!=(top+bottom)/2-XPAN_LOADING_H/2)) xpan_loading_erase();
#endif
    xpan_grid_draw(y);
#ifdef CONFIG_XPAN
    if (loading) xpan_loading_box(top,bottom,theme);
#endif
    xpan_photo_af_update();
}

/* White balance as one number: the preset, or the Kelvin value. */
static int xpan_hud_wb_code(void)
{
    return lens_info.wb_mode==WB_KELVIN ? (int)lens_info.kelvin:(int)lens_info.wb_mode;
}
/* Value of one of the five large cells, as Canon writes it. */
static void xpan_hud_cell_text(int cell, char *text, int size)
{
    int raw,mode=XPAN_HUD_VALUE(XPAN_HUD_MODE,shooting_mode);
    snprintf(text,size,"--");
    switch (cell) {
        case XPAN_HUD_ISO:
            raw=XPAN_HUD_VALUE(XPAN_HUD_ISO,lens_info.raw_iso);
            if (raw) snprintf(text,size,"%d",raw!=(int)lens_info.raw_iso || !lens_info.iso ? RAW2VALUE(iso,raw):(int)lens_info.iso);
            else if (lens_info.iso_auto) snprintf(text,size,"A%d",(int)lens_info.iso_auto);
            else snprintf(text,size,"AUTO");
            break;
        case XPAN_HUD_APERTURE: {
            /* Set by the camera in Tv: Canon publishes the automatic value
             * only while metering (half-press). */
            if (mode==SHOOTMODE_TV) { snprintf(text,size,"AUTO"); break; }
            raw=XPAN_HUD_VALUE(XPAN_HUD_APERTURE,lens_info.raw_aperture);
            int f=raw ? xpan_nominal_aperture_x10(raw,raw!=(int)lens_info.raw_aperture ? RAW2VALUE(aperture,raw):(int)lens_info.aperture):0;
            if (!lens_info.lens_exists) f=xpan_photo_manual_aperture_x10();
            if (f>0 && f<100) snprintf(text,size,SYM_F_SLASH "%d.%d",f/10,f%10);
            else if (f>0) snprintf(text,size,SYM_F_SLASH "%d",f/10);
            break;
        }
        case XPAN_HUD_SHUTTER:
            if (mode==SHOOTMODE_AV) { snprintf(text,size,"AUTO"); break; }
            raw=XPAN_HUD_VALUE(XPAN_HUD_SHUTTER,lens_info.raw_shutter);
            if (is_bulb_mode()) snprintf(text,size,"BULB");
            /* Canon's nominal label (1/50), not the exact 1/48. */
            else if (raw==16) snprintf(text,size,"30\"");
            else if (raw==24) snprintf(text,size,"15\"");
            else if (raw) snprintf(text,size,"%s",lens_format_shutter(raw));
            break;
        case XPAN_HUD_WB:
            raw=XPAN_HUD_VALUE(XPAN_HUD_WB,xpan_hud_wb_code());
            switch (raw) {
                case WB_AUTO: snprintf(text,size,"AUTO"); break;
                case WB_SUNNY: snprintf(text,size,"SUN"); break;
                case WB_SHADE: snprintf(text,size,"SHADE"); break;
                case WB_CLOUDY: snprintf(text,size,"CLOUDY"); break;
                case WB_TUNGSTEN: snprintf(text,size,"TUNGST."); break;
                case WB_FLUORESCENT: snprintf(text,size,"FLUO."); break;
                case WB_FLASH: snprintf(text,size,"FLASH"); break;
                case WB_CUSTOM: snprintf(text,size,"CUSTOM"); break;
                default: if (raw>=1000) snprintf(text,size,"%dK",raw);
            }
            break;
        case XPAN_HUD_FOCUS:
            /* Canon's own magnifier indicator is hidden with its GUI. */
            if (lv_dispsize==5 || lv_dispsize==10) snprintf(text,size,"%dx",lv_dispsize);
            else info_get_string(text,size,INFO_STRING_FOCUSMODE);
            break;
    }
}

/* Which lens information the header shows. */
static int xpan_hud_equivalents(char *text, int size)
{
    int focal=0,aperture=0,raw=XPAN_HUD_VALUE(XPAN_HUD_APERTURE,lens_info.raw_aperture);
    int eq=xpan_photo_get_lens_equivalents(lens_info.lens_exists,lens_info.focal_len,
        raw!=(int)lens_info.raw_aperture ? RAW2VALUE(aperture,raw):lens_info.aperture,
        xpan_photo_manual_focal_mm(),xpan_photo_manual_aperture_x10(),&focal,&aperture);
    int n=eq&1 ? snprintf(text,size,"%dmm",focal):snprintf(text,size,"--mm");
    if ((eq&2) && aperture<100) snprintf(text+n,size-n,"  f/%d.%d",aperture/10,aperture%10);
    else if (eq&2) snprintf(text+n,size-n,"  f/%d",(aperture+5)/10);
    else snprintf(text+n,size-n,"  f/--");
    return eq;
}

static void xpan_photo_render_hud(info_elem_t *config)
{
    (void)config;
    static int last_hud_y=-1,last_top_y=-1;
    int panoramic=xpan_photo_is_panoramic();
    int y=xpan_photo_get_hud_y(),theme=xpan_photo_theme_color();
    /* ty: the panel's first row; above the picture in Split, else y. */
    int ty=xpan_photo_get_hud_top_y();
    int band[2][2],bands=xpan_hud_rows(y,ty,band);
    int old_band[2][2],old_bands=last_hud_y>=0 ? xpan_hud_rows(last_hud_y,last_top_y,old_band):0;
    int moved=last_hud_y>=0 && (last_hud_y!=y || last_top_y!=ty);
    xpan_hud_render_calls++;
    xpan_hud_last_y=y; xpan_hud_last_top_y=ty;
    xpan_hud_last_clipped=(y<0 || y+XPAN_PHOTO_HUD_HEIGHT>480);
    if (xpan_hud_last_clipped) return;
    xpan_ui_memory(1);
    /* Skip identical frames. Anything the controls change is in the signature;
     * a full refresh every 600 ms still covers the clock, battery, card space
     * and ML redraws. The AF box is not part of it (xpan_photo_af_update). */
    int fresh=0;
    {
        unsigned sig=2166136261u;
        #define XPAN_HUD_SIG(v) (sig=(sig^(unsigned)(v))*16777619u)
        XPAN_HUD_SIG(y); XPAN_HUD_SIG(ty); XPAN_HUD_SIG(theme); XPAN_HUD_SIG(panoramic); XPAN_HUD_SIG(xpan_photo_hud_is_enabled());
        XPAN_HUD_SIG(xpan_photo_grid_mode()); XPAN_HUD_SIG(lv_dispsize);
        XPAN_HUD_SIG(XPAN_HUD_VALUE(XPAN_HUD_MODE,shooting_mode)); XPAN_HUD_SIG(XPAN_HUD_VALUE(XPAN_HUD_ISO,lens_info.raw_iso));
        XPAN_HUD_SIG(lens_info.iso_auto); XPAN_HUD_SIG(XPAN_HUD_VALUE(XPAN_HUD_SHUTTER,lens_info.raw_shutter));
        XPAN_HUD_SIG(XPAN_HUD_VALUE(XPAN_HUD_APERTURE,lens_info.raw_aperture)); XPAN_HUD_SIG(XPAN_HUD_VALUE(XPAN_HUD_EV,lens_info.ae));
        XPAN_HUD_SIG(XPAN_HUD_VALUE(XPAN_HUD_WB,xpan_hud_wb_code())); XPAN_HUD_SIG(lens_info.lens_exists);
        XPAN_HUD_SIG(lens_info.focal_len); XPAN_HUD_SIG(af_mode); XPAN_HUD_SIG(XPAN_HUD_VALUE(XPAN_HUD_DRIVE,drive_mode));
        XPAN_HUD_SIG(XPAN_HUD_VALUE(XPAN_HUD_METER,metering_mode));
        XPAN_HUD_SIG(XPAN_HUD_VALUE(XPAN_HUD_FORMAT,pic_quality)); XPAN_HUD_SIG(xpan_pic_quality_valid);
#ifdef CONFIG_XPAN
        XPAN_HUD_SIG(xpan_native_look_wb_held()); XPAN_HUD_SIG(xpan_native_look_iso_held());
        XPAN_HUD_SIG(xpan_hud_controls_field()); XPAN_HUD_SIG(xpan_native_look_loading());
        XPAN_HUD_SIG((uintptr_t)xpan_native_look_blocked());
        XPAN_HUD_SIG(xpan_photo_debug_enabled());
        {
            char name[64],state[24];
            xpan_native_look_hud_label(name,sizeof(name),state,sizeof(state));
            for (char *c=name;*c;c++) XPAN_HUD_SIG(*c);
            for (char *c=state;*c;c++) XPAN_HUD_SIG(*c);
        }
#endif
#ifdef CONFIG_XPAN
        XPAN_HUD_SIG(xpan_film_grain_enabled());
#endif
        #undef XPAN_HUD_SIG
        static unsigned last_sig; static int last_ms;
        int now=get_ms_clock();
        if (xpan_hud_force) { xpan_hud_force=0; last_sig=~sig; fresh=1; }
        if (sig==last_sig && now-last_ms<600 && !xpan_photo_debug_enabled()) return;
        last_sig=sig; last_ms=now;
    }
    if (!xpan_photo_hud_is_enabled()) {
        /* Overlay OFF: a clean picture with the AF box and the grid only. The
         * screen is wiped once, on the way in or after a forced redraw. */
        if (last_hud_y>=0 || fresh) {
            /* True empty pixels: transparent black dims the EOS M image. */
            bmp_fill(COLOR_EMPTY,0,0,720,480);
            xpan_photo_af_hide(0); xpan_grid_drawn.on=0;
#ifdef CONFIG_XPAN
            xpan_loading_drawn.w=0;
#endif
        }
        last_hud_y=-1; last_top_y=-1;
#ifdef CONFIG_XPAN
        xpan_hud_hit_valid=0;
#endif
        xpan_hud_draw_picture_marks(y,theme);
        return;
    }
    /* New layout, or back from overlay OFF: the marks on the picture were laid
     * out for the old one. Take them off before the panel covers those rows. */
    if (moved || last_hud_y<0) {
        xpan_photo_af_hide(1);
        if (xpan_grid_drawn.on) xpan_grid_lines(xpan_grid_drawn.x,xpan_grid_drawn.y,xpan_grid_drawn.w,
            xpan_grid_drawn.h,xpan_grid_drawn.s0,xpan_grid_drawn.s1,COLOR_EMPTY);
        xpan_grid_drawn.on=0;
#ifdef CONFIG_XPAN
        xpan_loading_erase();
#endif
    }
    /* Erase the old layout before showing the selected Top/Bottom/Split one. */
    if (moved) for (int b=0;b<old_bands;b++) bmp_fill(COLOR_EMPTY,0,old_band[b][0],720,old_band[b][1]);
    last_hud_y=y; last_top_y=ty;
    /* The panel is always drawn in one piece at the top of the private strip;
     * only the copy at the end knows where its rows go on the screen. */
    const int screen_y=y,screen_ty=ty,private=xpan_layer!=NULL;
    if (private) { y=0; ty=0; bands=xpan_hud_rows(y,ty,band); bmp_draw_to_private(xpan_layer); }
    else bmp_draw_to_idle(1);
    /* Share the panoramic layout; the EOS M transparent-black color softens
     * the panel when it overlays the full-height 3:2 Live View. */
    xpan_hud_background=panoramic ? COLOR_BLACK:COLOR_TRANSPARENT_BLACK;
    for (int b=0;b<bands;b++) bmp_fill(xpan_hud_background,0,band[b][0],720,band[b][1]);
    /* First row (logo .. battery): drawn at ty, the top bar in Split. */
    xpan_hud_logo(ty,theme);

    char text[96];
    xpan_hud_equivalents(text,sizeof(text));
    /* Bound the equivalents before the mode, then compact the status group.
     * Optional clock/space cells retain their positions when hidden. */
    int equivalents_width=xpan_hud_text(152,ty+13,240,30,FONT_MED_LARGE,theme,text);
    const char *mode=xpan_hud_photo_mode(XPAN_HUD_VALUE(XPAN_HUD_MODE,shooting_mode));
    int mode_font=bmp_string_width(FONT_MED_LARGE,mode)+1<=48 ? FONT_MED_LARGE:FONT_MONO_20;
    int mode_width=MIN(56,bmp_string_width(mode_font,mode)+1);
    /* Center in the visible gap after the fitted equivalents, not their full
     * reserved cell. Keep the clock edge fixed even when it is hidden. */
    int mode_center=(152+equivalents_width+478)/2;
    xpan_hud_text(mode_center-mode_width/2,ty+13,mode_width,30,mode_font,COLOR_WHITE,mode);
    /* The font's capital ink sits3px above its cell center; align the frame
     * to that ink while retaining the mode's existing text baseline.
     * After the text, whose background is taller than the frame. */
    bmp_draw_rect(theme,mode_center-33,ty+8,66,34);
    if (XPAN_HUD_SELECTED(XPAN_HUD_MODE)) xpan_hud_select_line(mode_center-33,ty+44,66,theme);
    XPAN_HUD_HIT(XPAN_HUD_MODE,mode_center-40,ty,80,XPAN_PHOTO_SPLIT_BAR);
    if (xpan_photo_status_time_enabled()) {
        struct tm now;LoadCalendarFromRTC(&now);
        snprintf(text,sizeof(text),"%02d:%02d",now.tm_hour,now.tm_min);
        xpan_hud_text(478,ty+15,70,28,FONT_MED,COLOR_WHITE,text);
    }
    if (xpan_photo_status_space_enabled()) {
        int space=get_free_space_32k(get_shooting_card());
        snprintf(text,sizeof(text),"%d.%dGB",space>>15,((space&32767)*10)>>15);
        xpan_hud_text(560,ty+15,95,28,FONT_MED,COLOR_WHITE,text);
    }
    xpan_hud_battery(666,ty+3);
#ifdef CONFIG_XPAN
    /* XPan > Debug info: key/touch diagnostics (off by default). */
    if (xpan_photo_debug_enabled()) {
        xpan_hud_controls_debug(text,sizeof(text));
        xpan_hud_text(478,ty+46,232,13,FONT_SMALL,COLOR_GRAY(70),text);
        xpan_hud_controls_events(text,sizeof(text));
        xpan_hud_text(152,ty+46,320,13,FONT_SMALL,COLOR_GRAY(70),text);
    }
#endif

    /* Equal-width bounded cells keep25600ISO,1/4000 and10000K readable. */
    const char *labels[]={"ISO","APERTURE","SHUTTER","WB",lv_dispsize==1 ? "FOCUS":"ZOOM"};
    /* Cell i is HUD field i (ISO, APERTURE, SHUTTER, WB, FOCUS). */
#ifdef CONFIG_XPAN
    int lut_wb=xpan_native_look_wb_held(),lut_iso=xpan_native_look_iso_held();
    if (lut_wb) labels[XPAN_HUD_WB]="LUT WB";
    if (lut_iso) labels[XPAN_HUD_ISO]="LUT ISO";
#else
    const int lut_wb=0,lut_iso=0;
#endif
    for (int i=0;i<(int)COUNT(labels);i++) {
        int x=10+i*144;
        int enabled=XPAN_HUD_ENABLED(i);
        xpan_hud_text(x,y+68,125,20,FONT_MONO_20,enabled ? theme:COLOR_GRAY(45),labels[i]);
        /* not adjustable, but good to know */
        enabled|=i==XPAN_HUD_FOCUS || (i==XPAN_HUD_WB && lut_wb) || (i==XPAN_HUD_ISO && lut_iso);
        xpan_hud_cell_text(i,text,sizeof(text));
        int value_width=xpan_hud_text(x,y+90,125,44,FONT_LARGE,enabled ? COLOR_WHITE:COLOR_GRAY(45),text);
        if (XPAN_HUD_SELECTED(i)) xpan_hud_select_line(x,y+130,value_width,theme);
        XPAN_HUD_HIT(i,x-8,y+62,144,74);
        /* Trim10px from the separator's top; retain its previous bottom. */
        if (i) bmp_fill(COLOR_GRAY(45),x-10,y+70,1,58);
    }
    bmp_fill(COLOR_GRAY(40),10,y+135,700,1);
    xpan_hud_text(10,y+144,40,17,FONT_SMALL,theme,"DRIVE");
    int field_width=xpan_hud_text(56,y+141,98,23,FONT_MONO_20,COLOR_WHITE,xpan_hud_drive(XPAN_HUD_VALUE(XPAN_HUD_DRIVE,drive_mode)));
    if (XPAN_HUD_SELECTED(XPAN_HUD_DRIVE)) xpan_hud_select_line(56,y+164,field_width,theme);
    XPAN_HUD_HIT(XPAN_HUD_DRIVE,0,y+136,156,36);
    xpan_hud_text(162,y+144,40,17,FONT_SMALL,theme,"METER");
    field_width=xpan_hud_text(208,y+141,115,23,FONT_MONO_20,COLOR_WHITE,xpan_hud_metering(XPAN_HUD_VALUE(XPAN_HUD_METER,metering_mode)));
    if (XPAN_HUD_SELECTED(XPAN_HUD_METER)) xpan_hud_select_line(208,y+164,field_width,theme);
    XPAN_HUD_HIT(XPAN_HUD_METER,156,y+136,172,36);
    xpan_hud_text(334,y+144,24,17,FONT_SMALL,theme,"FMT");
    unsigned picq=(unsigned)XPAN_HUD_VALUE(XPAN_HUD_FORMAT,pic_quality);
    if (xpan_pic_quality_valid!=1) snprintf(text,sizeof(text),"--");
    else if ((picq&0x60000)==0x60000)
        snprintf(text,sizeof(text),"%s",(picq>>24)==4 ? "RAW":"RAW+JPG F");
    else snprintf(text,sizeof(text),"JPG L %s",(picq>>24)==2 ? "N":"F");
    field_width=xpan_hud_text(364,y+141,180,23,FONT_MONO_20,COLOR_WHITE,text);
    if (XPAN_HUD_SELECTED(XPAN_HUD_FORMAT)) xpan_hud_select_line(364,y+164,field_width,theme);
    XPAN_HUD_HIT(XPAN_HUD_FORMAT,328,y+136,152,36);
#ifdef CONFIG_XPAN
    if (xpan_film_grain_enabled()) xpan_hud_grain_icon(364+field_width+10,y+145);
#endif

    char state[24];
#ifdef CONFIG_XPAN
    /* The name follows the selection at once, so the next LUT can be picked
     * without waiting; "Loading..." goes in the middle of the picture. */
    xpan_native_look_hud_label(text,sizeof(text),state,sizeof(state));
#else
    snprintf(text,sizeof(text),"CANON");state[0]=0;
#endif
    /* A two-line40px column centers LUT/strength beside the28px name.
     * Status text no longer occupies the space next to the -3EV tick. */
    int label_width=bmp_string_width(FONT_SMALL,"LUT");
    int strength_width=MIN(40,bmp_string_width(FONT_SMALL,state));
    xpan_hud_text(30-label_width/2,y+178,label_width,12,FONT_SMALL,theme,"LUT");
    if (strength_width) xpan_hud_text(30-strength_width/2,y+194,strength_width,12,FONT_SMALL,theme,state);
    field_width=xpan_hud_text(62,y+178,415,28,FONT_MED,COLOR_WHITE,text);
    if (XPAN_HUD_SELECTED(XPAN_HUD_LUT)) xpan_hud_select_line(62,y+206,field_width,theme);
    XPAN_HUD_HIT(XPAN_HUD_LUT,0,y+172,480,XPAN_PHOTO_HUD_HEIGHT-172);
    xpan_hud_exposure_scale(y,theme);
    bmp_draw_to_private(NULL); bmp_draw_to_idle(0);
#ifdef CONFIG_XPAN
    for (int f=0;f<XPAN_HUD_FIELDS;f++) xpan_hud_hit_new[f].y+=f==XPAN_HUD_MODE ? screen_ty-ty:screen_y-y;
    uint32_t old=cli();                       /* a tap sees the old set or the new one */
    memcpy(xpan_hud_hit,xpan_hud_hit_new,sizeof(xpan_hud_hit)); xpan_hud_hit_valid=1;
    sei(old);
#endif
    bands=xpan_hud_rows(screen_y,screen_ty,band);
    for (int b=0;b<bands;b++) {
        int row=b ? XPAN_PHOTO_SPLIT_BAR:0;                /* of the strip */
        xpan_hud_show_band(private ? xpan_layer+row*BMPPITCH:bmp_vram_idle()+band[b][0]*BMPPITCH,band[b][0],band[b][1]);
    }
    y=screen_y;
    xpan_hud_draw_picture_marks(y,theme);
}
