/* Canon's own AF box, moved to where the 65:24 picture is.
 *
 * While the XPan HUD owns Live View, Canon's GUI is kept off the screen
 * (canon_gui_disable_front_buffer), but Canon goes on drawing into its back
 * buffer (bmp_vram_idle), the same way ML's upside-down display mode uses it.
 * The AF box is in there, drawn by Canon at its 3:2 position. XPan lifts
 * exactly those pixels - shape, shadow and colour, white / green / orange are
 * all Canon's - and shows them shifted by as many rows as the picture.
 *
 * This file is plain pixel code without camera calls, so that
 * build_tools/xpan_ui_test.c can run it on the host. xpan-photo-hud.inc
 * decides where to look and what to do when Canon has drawn no box. */
#define XPAN_BOX_RUNS   1400
#define XPAN_BOX_PIXELS 7168
struct xpan_box_run { uint16_t y,x,len,off; };
struct xpan_box {
    int runs,pixels;
    struct xpan_box_run run[XPAN_BOX_RUNS];   /* sorted by row, then column */
    uint8_t pix[XPAN_BOX_PIXELS];
};
struct xpan_box_area { int x0,y0,x1,y1; };    /* x1/y1 excluded */

static void xpan_box_clear(struct xpan_box *b) { b->runs=0; b->pixels=0; }

static int xpan_box_add(struct xpan_box *b, int y, int x, const uint8_t *src, int color, int len)
{
    if (len<=0) return 1;
    if (b->runs>=XPAN_BOX_RUNS || b->pixels+len>XPAN_BOX_PIXELS) return 0;
    struct xpan_box_run *r=&b->run[b->runs++];
    r->y=y; r->x=x; r->len=len; r->off=b->pixels;
    if (src) memcpy(b->pix+b->pixels,src,len); else memset(b->pix+b->pixels,color,len);
    b->pixels+=len;
    return 1;
}

/* A line that reaches both sides of the area is Canon's grid, not a box. */
static int xpan_box_row_is_line(const uint8_t *row, int x0, int x1)
{
    int a=0,b=0;
    for (int i=0;i<4;i++) { a|=row[x0+i]; b|=row[x1-1-i]; }
    return a && b;
}
static int xpan_box_column_is_line(const uint8_t *src, int pitch, int x, int y0, int y1)
{
    int a=0,b=0;
    for (int i=0;i<4;i++) { a|=src[(y0+i)*pitch+x]; b|=src[(y1-1-i)*pitch+x]; }
    return a && b;
}

/* AF boxes are thin outlines. An 8x8 cell with its corners and its centre
 * all painted is a panel, an icon or a leftover menu. */
static int xpan_box_has_solid(const uint8_t *src, int pitch, const struct xpan_box_area *a)
{
    for (int y=a->y0;y+8<=a->y1;y+=6)
        for (int x=a->x0;x+8<=a->x1;x+=6) {
            const uint8_t *p=src+y*pitch+x;
            if (p[0] && p[7] && p[7*pitch] && p[7*pitch+7] && p[3*pitch+3] && p[4*pitch+4]) return 1;
        }
    return 0;
}

/* Lift Canon's box pixels from 'src' (LCD pixel 0,0) inside 'from', shifted
 * down by 'shift' rows and kept inside rows clip0..clip1-1 of the screen.
 * 'expect' (or NULL) is where PROP_LV_AFFRAME says the box is: anything whose
 * outline is not about that size and place (Canon is still moving the box, or
 * it is something else) does not count.
 * Returns 1 = box in 'b', 0 = nothing usable there, -1 = something solid. */
static int xpan_box_harvest(struct xpan_box *b, const uint8_t *src, int pitch,
    const struct xpan_box_area *from, const struct xpan_box_area *expect,
    int shift, int clip0, int clip1)
{
    xpan_box_clear(b);
    struct xpan_box_area a=*from;
    if (a.x0<0) a.x0=0;
    if (a.y0<0) a.y0=0;
    if (a.x1>720) a.x1=720;
    if (a.y1>480) a.y1=480;
    if (a.x1-a.x0<16 || a.y1-a.y0<16) return 0;
    if (xpan_box_has_solid(src,pitch,&a)) return -1;
    static uint8_t skip[720];
    int lines=0;
    for (int x=a.x0;x<a.x1;x++) lines|=skip[x]=xpan_box_column_is_line(src,pitch,x,a.y0,a.y1);
    int bx0=720,bx1=-1,by0=480,by1=-1;          /* outline, before clipping */
    for (int y=a.y0;y<a.y1;y++) {
        const uint8_t *row=src+y*pitch;
        int x=a.x0;
        /* Most rows are empty: skip them four pixels at a time. */
        while (x<a.x1 && (x&3)) { if (row[x]) break; x++; }
        if (!(x&3)) while (x+4<=a.x1 && !*(const uint32_t *)(row+x)) x+=4;
        while (x<a.x1 && !row[x]) x++;
        if (x>=a.x1 || xpan_box_row_is_line(row,a.x0,a.x1)) continue;
        while (x<a.x1) {
            if (!row[x] || (lines && skip[x])) { x++; continue; }
            int start=x;
            while (x<a.x1 && row[x] && !(lines && skip[x])) x++;
            if (start<bx0) bx0=start;
            if (x-1>bx1) bx1=x-1;
            if (y<by0) by0=y;
            if (y>by1) by1=y;
            if (y+shift>=clip0 && y+shift<clip1 && !xpan_box_add(b,y+shift,start,row+start,0,x-start))
            { xpan_box_clear(b); return -1; }
        }
    }
    if (bx1<0) return 0;
    if (expect) {
        int w=bx1-bx0+1,h=by1-by0+1,ew=expect->x1-expect->x0,eh=expect->y1-expect->y0;
        int dx=(bx0+bx1)/2-(expect->x0+expect->x1)/2, dy=(by0+by1)/2-(expect->y0+expect->y1)/2;
        if (dx<0) dx=-dx;
        if (dy<0) dy=-dy;
        if (w*2<ew || h*2<eh || w>ew*2 || h>eh*2 || dx>ew/6+4 || dy>eh/6+4) { xpan_box_clear(b); return 0; }
    }
    return b->pixels>=8;
}

/* Same look when Canon has no box to lift: 2 px outline with Canon's 1 px
 * black shadow at the bottom and right. Clipped like the lifted one. */
static void xpan_box_make(struct xpan_box *b, int x, int y, int w, int h, int color, int shadow, int clip0, int clip1)
{
    xpan_box_clear(b);
    for (int j=0;j<=h;j++) {
        int yy=y+j;
        if (yy<clip0 || yy>=clip1) continue;
        if (j==h) { xpan_box_add(b,yy,x+1,NULL,shadow,w); break; }
        if (j<2 || j>=h-2) xpan_box_add(b,yy,x,NULL,color,w);
        else {
            xpan_box_add(b,yy,x,NULL,color,2);
            xpan_box_add(b,yy,x+2,NULL,shadow,1);
            if (j==2) xpan_box_add(b,yy,x+3,NULL,shadow,w-5);
            xpan_box_add(b,yy,x+w-2,NULL,color,2);
        }
        if (j) xpan_box_add(b,yy,x+w,NULL,shadow,1);
    }
}

static int xpan_box_same(const struct xpan_box *a, const struct xpan_box *b)
{
    return a->runs==b->runs && a->pixels==b->pixels &&
        !memcmp(a->run,b->run,a->runs*sizeof(a->run[0])) && !memcmp(a->pix,b->pix,a->pixels);
}
/* Is the box still on the screen as it was painted? */
static int xpan_box_intact(const struct xpan_box *b, const uint8_t *screen, int pitch)
{
    for (int i=0;i<b->runs;i++)
        if (memcmp(screen+b->run[i].y*pitch+b->run[i].x,b->pix+b->run[i].off,b->run[i].len)) return 0;
    return 1;
}
static void xpan_box_paint(const struct xpan_box *b, uint8_t *screen, int pitch)
{
    for (int i=0;i<b->runs;i++)
        memcpy(screen+b->run[i].y*pitch+b->run[i].x,b->pix+b->run[i].off,b->run[i].len);
}
/* Remove 'old' except where 'keep' paints anyway (no flicker), and only
 * pixels that still are the box: anything painted over it stays. */
static int xpan_box_erase(const struct xpan_box *old, const struct xpan_box *keep, uint8_t *screen, int pitch)
{
    int k=0,erased=0;
    for (int i=0;i<old->runs;i++) {
        const struct xpan_box_run *r=&old->run[i];
        uint8_t *row=screen+r->y*pitch;
        for (int n=0;n<r->len;n++) {
            int x=r->x+n;
            while (k<keep->runs && (keep->run[k].y<r->y ||
                (keep->run[k].y==r->y && keep->run[k].x+keep->run[k].len<=x))) k++;
            if (k<keep->runs && keep->run[k].y==r->y && keep->run[k].x<=x) continue;
            if (row[x]==old->pix[r->off+n]) { row[x]=0; erased++; }
        }
    }
    return erased;
}
