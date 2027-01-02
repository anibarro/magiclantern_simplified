/* XPan halation (README-XPAN-M50.md "Halation"), pure C: no camera calls,
 * so build_tools/xpan_halation_test.c runs exactly this code on the host
 * against build_tools/xpan_halation_proto.py.
 *
 * Film: light from a strong highlight crosses the emulsion, reflects off the
 * base and exposes the red-sensitive layer again from behind: an orange-red
 * rim around lamps, windows and bright lines, the highlight itself white.
 *
 * Image: Canon's developed YCbCr 4:2:2 after the LUT (words U Y0 V Y1, U and
 * V signed, JPEG full range), the same rows XPan's Film grain works on.
 *   1. hal_hist_row: histogram of every 8th row -> the image's white
 *      (99.99th percentile, at least HAL_WHITE_MIN: XPan Cineon's white is
 *      about Y 222, Canon's 255).
 *   2. hal_set_white: key tables, smoothstep from HAL_THR levels under the
 *      white to the white, squared.
 *   3. hal_acc_row: sum of key(Y) per 16 x 16 cell.
 *   4. hal_blur: cell means -> the inner map (1/16) and the tail map (1/32,
 *      2 x 2 means), Gaussian blurs (sigma 0.25 % and 1.2 % of the width),
 *      stored gamma-coded in 8 bits (fine steps near zero) in place.
 *   5. hal_glow: per word, the glow from both maps (bilinear), minus the
 *      pixel's own key (only outside the highlight), screen blend in linear
 *      light with the tints; parts without glow are not touched.
 * Integers only per pixel; float only for the tables and kernels.
 *
 * Speed (the EOS M's image is in uncached memory and has 9 million words):
 *   - pixels are read and written 8 words at a time, one burst instead of
 *     eight single accesses;
 *   - the image is done in tiles between the map's cell centres; a tile
 *     without glow is skipped, inside one the glow is only stepped;
 *   - the glow colour is worked out once per cell, gamma-coded, and the
 *     change of a colour value by a glow comes from one table
 *     (hal_change_table) instead of a linear-light blend per value.
 *     Highlight pixels keep the exact way (hal_word_key).
 * build_tools/xpan_halation_test.c compares this with the first, plain
 * per-word version: highlights equal, the rest no further from the exact
 * formula. */
#if defined(__arm__) && !defined(__thumb__) && defined(__ARM_FEATURE_DSP) && !defined(HAL_PLAIN)
#define HAL_FAST __attribute__((optimize("-O3")))
#define HAL_TILE __attribute__((optimize("-O2")))     /* as fast, half the size */
/* p[0..7] into w0..w7 with one LDM */
#define HAL_LOAD8(p) \
    register uint32_t w0 __asm__("r3"); register uint32_t w1 __asm__("r4"); \
    register uint32_t w2 __asm__("r5"); register uint32_t w3 __asm__("r6"); \
    register uint32_t w4 __asm__("r7"); register uint32_t w5 __asm__("r8"); \
    register uint32_t w6 __asm__("r9"); register uint32_t w7 __asm__("r10"); \
    __asm__ __volatile__("ldmia %8,{r3-r10}" : "=r"(w0),"=r"(w1),"=r"(w2),"=r"(w3), \
        "=r"(w4),"=r"(w5),"=r"(w6),"=r"(w7) : "r"(p) : "memory")
static inline void hal_copy8(uint32_t *d, const uint32_t *s)
{
    __asm__ __volatile__("ldmia %1,{r3-r10}\n\tstmia %0,{r3-r10}" : : "r"(d),"r"(s)
        : "r3","r4","r5","r6","r7","r8","r9","r10","memory");
}
/* hal_copy8, plus: *y = all words ORed (Y bits), *c = their w ^ w<<1 ORed */
static inline void hal_scan8(uint32_t *d, const uint32_t *s, uint32_t *y, uint32_t *c)
{
    uint32_t o;
    __asm__ __volatile__("ldmia %1,{r3-r10}\n\tstmia %2,{r3-r10}\n\t"
        "orr %0,r3,r4\n\torr %0,%0,r5\n\torr %0,%0,r6\n\torr %0,%0,r7\n\torr %0,%0,r8\n\torr %0,%0,r9\n\torr %0,%0,r10\n\t"
        "eor r3,r3,r3,lsl#1\n\teor r4,r4,r4,lsl#1\n\teor r5,r5,r5,lsl#1\n\teor r6,r6,r6,lsl#1\n\t"
        "eor r7,r7,r7,lsl#1\n\teor r8,r8,r8,lsl#1\n\teor r9,r9,r9,lsl#1\n\teor r10,r10,r10,lsl#1\n\t"
        "orr r3,r3,r4\n\torr r5,r5,r6\n\torr r7,r7,r8\n\torr r9,r9,r10\n\torr r3,r3,r5\n\torr r7,r7,r9\n\torr %1,r3,r7"
        : "=&r"(o),"+&r"(s) : "r"(d) : "r3","r4","r5","r6","r7","r8","r9","r10","memory");
    *y=o; *c=(uint32_t)s;
}
/* acc + e*(low, high half of k): one cycle each */
static inline int hal_mlab(int acc, int e, int k)
{ int d; __asm__("smlabb %0,%1,%2,%3" : "=r"(d) : "r"(e),"r"(k),"r"(acc)); return d; }
static inline int hal_mlat(int acc, int e, int k)
{ int d; __asm__("smlabt %0,%1,%2,%3" : "=r"(d) : "r"(e),"r"(k),"r"(acc)); return d; }
static inline int hal_mul(int e, int k)
{ int d; __asm__("smulbb %0,%1,%2" : "=r"(d) : "r"(e),"r"(k)); return d; }
/* 0..255 */
static inline int hal_clamp8(int v)
{ __asm__("cmp %0,#255\n\tmvnhi %0,%0,asr #31\n\tandhi %0,%0,#255" : "+r"(v) : : "cc"); return v; }
#else
#define HAL_FAST
#define HAL_TILE
static inline int hal_mlab(int acc, int e, int k) { return acc+(int16_t)e*(int16_t)k; }
static inline int hal_mlat(int acc, int e, int k) { return acc+(int16_t)e*(k>>16); }
static inline int hal_mul(int e, int k) { return e*k; }
static inline int hal_clamp8(int v) { return (unsigned)v<=255u ? v : v<0 ? 0 : 255; }
#define HAL_LOAD8(p) uint32_t w0=(p)[0],w1=(p)[1],w2=(p)[2],w3=(p)[3],w4=(p)[4],w5=(p)[5],w6=(p)[6],w7=(p)[7]
static inline void hal_copy8(uint32_t *d, const uint32_t *s) { memcpy(d,s,32); }
static inline void hal_scan8(uint32_t *d, const uint32_t *s, uint32_t *y, uint32_t *c)
{ uint32_t a=0,b=0; for (int i=0;i<8;i++) { uint32_t w=d[i]=s[i]; a|=w; b|=w^(w<<1); } *y=a; *c=b; }
#endif

#define HAL_CELL        16u
#define HAL_MAX_W       6016u
#define HAL_MAX_ROWS    4000u                                  /* room for the maps; images: hal_fits */
#define HAL_MW          (HAL_MAX_W/HAL_CELL)                  /* 376 */
#define HAL_MH          ((HAL_MAX_ROWS+HAL_CELL-1)/HAL_CELL)  /* 250 */
#define HAL_STRIDE      ((HAL_MW+15u)&~15u)                   /* 384 cells: rows start on 32-byte lines */
#define HAL_TW          ((HAL_MW+1u)/2u)
#define HAL_TH          ((HAL_MH+1u)/2u)
#define HAL_TSTRIDE     ((HAL_TW+15u)&~15u)                   /* 192 */
#define HAL_THR         30
#define HAL_WHITE_MIN   210
#define HAL_KMAX        12                                    /* kernel radius cap */
#define HAL_VLO         64u                                   /* hal_change_table: rows for v < 0 */
#define HAL_VN          384u                                  /* and all its rows */
#define HAL_TMP         (HAL_MW+2u*HAL_KMAX+8u)

struct hal_tables {
    uint16_t lin[256];          /* display -> linear 0..65535 (gamma 2.2) */
    uint16_t dec[4096];         /* gamma-coded glow (8.4 bits) -> linear 0..65535 */
    uint8_t inv[4096];          /* linear >> 4 -> display 0..255 */
    uint8_t key8[256];          /* key 0..255 (map sums) */
    uint16_t key16[256];        /* key 0..65535 (pixel) */
    uint32_t hist[2][256];      /* per worker */
    /* The screen blend L + (65535-L)*g/65536, then inv[]: with M = 65535-L
     * its index is 4095 - ((M*(65536-g) + 65535) >> 20), exactly. */
    uint32_t rem[256];          /* M */
    uint8_t blend[4096];        /* inv[] backwards */
    uint16_t enc[3072];         /* hal_enc: linear -> gamma-coded, 8.4 bits */
    int32_t tmp[HAL_TMP];       /* blur line */
};
struct hal_job {
    unsigned width, rows, mw, mh, tw, th, white;
    unsigned dark;              /* highest Y with key 0 */
    uint16_t *acc;              /* HAL_STRIDE x HAL_MH: key sums -> inner glow -> coded bytes */
    uint16_t *tail;             /* HAL_TSTRIDE x HAL_TH: tail glow -> coded bytes */
    struct hal_tables *t;
    uint8_t *change;            /* hal_change_table, in acc's second half */
    int ai[3], at[3];           /* tint x share x strength, 1/4096 */
    uint8_t ilive[HAL_MH], tlive[HAL_TH];   /* map rows with any glow */
};

static float hal_pow(float x, float a) { return x<=0 ? 0 : expf(a*0.69314718f*log2f(x)); }

/* Once (XPan's task). */
static void hal_tables_init(struct hal_tables *t)
{
    for (int i=0;i<256;i++) t->lin[i]=(uint16_t)(65535.0f*hal_pow(i/255.0f,2.2f)+0.5f);
    for (int i=0;i<4096;i++) {
        float d=65535.0f*hal_pow(MIN(i,4080)/4080.0f,2.2f)+0.5f;
        t->dec[i]=(uint16_t)MIN(d,65535.0f);
        t->inv[i]=(uint8_t)(255.0f*hal_pow(i/4095.0f,1/2.2f)+0.5f);
    }
    for (int i=0;i<1024;i++) {
        t->enc[i]=(uint16_t)(4080.0f*hal_pow(i/65535.0f,1/2.2f)+0.5f);
        t->enc[1024+i]=(uint16_t)(4080.0f*hal_pow((i*16+8)/65535.0f,1/2.2f)+0.5f);
        t->enc[2048+i]=(uint16_t)(4080.0f*hal_pow((i*64+32)/65535.0f,1/2.2f)+0.5f);
    }
    for (int i=0;i<4096;i++) t->blend[i]=t->inv[4095-i];
    for (int v=0;v<256;v++) t->rem[v]=65535u-t->lin[v];
}
/* Strength 0..100 % (XPan's task). Tints in linear light: inner orange-red
 * (1, 0.30, 0.10) 65 %, tail deeper red (1, 0.12, 0.03) 35 % (prototype).
 * 70 % = the prototype's strength 1.0 (user, 2026-11-13: stronger; 100 %
 * = 1.43).
 * mono 0..100 %: how black and white the picture is. Film with one layer has
 * no colour to give the glow: all three get its luminance (Rec. 709 of the
 * tints), so that the glow stays as bright. Red stays the largest. */
static void hal_set_strength(struct hal_job *j, int pct, int mono)
{
    static const int in[3]={1000,300,100}, out[3]={1000,120,30}, grey[2]={434,300};
    for (int c=0;c<3;c++) {
        j->ai[c]=4096*pct*65/70*(in[c]+(grey[0]-in[c])*mono/100)/100000;      /* 100 %: 3803, 1141, 380 */
        j->at[c]=4096*pct*35/70*(out[c]+(grey[1]-out[c])*mono/100)/100000;     /* 100 %: 2048, 245, 61 */
    }
}

static void hal_job_size(struct hal_job *j, unsigned width, unsigned rows)
{
    j->width=width; j->rows=rows;
    j->mw=width/HAL_CELL; j->mh=(rows+HAL_CELL-1)/HAL_CELL;
    j->tw=(j->mw+1)/2; j->th=(j->mh+1)/2; j->white=0;
}
static int hal_fits(unsigned width, unsigned rows)
{
    return width>=64 && width<=HAL_MAX_W && !(width%HAL_CELL) && rows>=HAL_CELL &&
        ((rows+HAL_CELL-1)/HAL_CELL)*HAL_STRIDE+HAL_VN*256u<=HAL_STRIDE*HAL_MH*2u;
}

/* Phase 1: one row of the histogram (rows with (y & 7) == 0). */
static void HAL_FAST hal_hist_row(uint32_t *hist, const uint32_t *src, unsigned width)
{
    uint32_t line[8];
    for (const uint32_t *end=src+width/2;src<end;src+=8) {
        hal_copy8(line,src);
        for (unsigned i=0;i<8;i++) { uint32_t w=line[i]; hist[(w>>8)&255]++; hist[w>>24]++; }
    }
}
/* Phase 2: the white and the key tables. */
static void hal_set_white(struct hal_job *j)
{
    struct hal_tables *t=j->t;
    uint32_t total=0;
    for (int i=0;i<256;i++) total+=t->hist[0][i]+t->hist[1][i];
    uint32_t above=0, lim=total/10000u;
    int white=255;
    for (;white>0;white--) { above+=t->hist[0][white]+t->hist[1][white]; if (above>lim) break; }
    if (white<HAL_WHITE_MIN) white=HAL_WHITE_MIN;
    j->white=(unsigned)white; j->dark=0;
    for (int y=0;y<256;y++) {
        float u=(float)(y-(white-HAL_THR))/HAL_THR;
        u=u<0 ? 0 : u>1 ? 1 : u;
        float s=u*u*(3-2*u); s*=s;
        t->key8[y]=(uint8_t)(255.0f*s+0.5f);
        t->key16[y]=(uint16_t)(t->key8[y]*257u);
        if (!t->key8[y]) j->dark=(unsigned)y;           /* the key only rises */
    }
}
/* Phase 3: add one row's keys to its cell row (cells of 8 words). Most cells
 * have no pixel above 'dark': both Y of a word are compared at once, by the
 * carry out of their 8 bits. */
static void HAL_FAST hal_acc_row(const struct hal_job *j, const uint32_t *src, unsigned y)
{
    const uint8_t *k=j->t->key8;
    uint16_t *a=j->acc+(y/HAL_CELL)*HAL_STRIDE, *end=a+j->mw;
    const uint32_t ys=0x00ff00ffu, up=(255u-j->dark)*0x00010001u;
    for (;a<end;a++,src+=8) {
        HAL_LOAD8(src);
        if (!((w0|w1|w2|w3|w4|w5|w6|w7)&0x80008000u)) continue;     /* all Y under 128 */
        uint32_t over=((w0>>8)&ys)+up;
        over|=((w1>>8)&ys)+up; over|=((w2>>8)&ys)+up; over|=((w3>>8)&ys)+up;
        over|=((w4>>8)&ys)+up; over|=((w5>>8)&ys)+up; over|=((w6>>8)&ys)+up;
        over|=((w7>>8)&ys)+up;
        if (!(over&0x01000100u)) continue;
        unsigned sum=k[(w0>>8)&255]+k[w0>>24]+k[(w1>>8)&255]+k[w1>>24]
                    +k[(w2>>8)&255]+k[w2>>24]+k[(w3>>8)&255]+k[w3>>24];
        sum+=k[(w4>>8)&255]+k[w4>>24]+k[(w5>>8)&255]+k[w5>>24]
            +k[(w6>>8)&255]+k[w6>>24]+k[(w7>>8)&255]+k[w7>>24];
        *a=(uint16_t)(*a+sum);
    }
}

/* Gaussian kernel, weights summing to 65536; returns the radius. */
static int hal_kernel(int32_t *kw, float sigma)
{
    int r=(int)(3*sigma+0.999f);
    if (r<1) r=1;
    if (r>HAL_KMAX) r=HAL_KMAX;
    float w[HAL_KMAX+1], sum=0;
    for (int i=0;i<=r;i++) { w[i]=expf(-(float)(i*i)/(2*sigma*sigma)); sum+=i ? 2*w[i] : w[i]; }
    int32_t tot=0;
    for (int i=1;i<=r;i++) { kw[i]=(int32_t)(65536.0f*w[i]/sum+0.5f); tot+=2*kw[i]; }
    kw[0]=65536-tot;
    return r;
}
/* One line (n values, step apart) blurred in place, edges repeated. */
static void HAL_FAST hal_blur_line(uint16_t *v, unsigned n, unsigned step, const int32_t *kw, int r, int32_t *tmp)
{
    for (int i=0;i<(int)n+2*r;i++) { int k=i-r; k=k<0 ? 0 : k>=(int)n ? (int)n-1 : k; tmp[i]=v[(unsigned)k*step]; }
    for (unsigned i=0;i<n;i++) {
        /* values <= 65535, weights sum to 65536: the total fits 32 bits */
        const int32_t *p=tmp+i+r;
        uint32_t acc=(uint32_t)p[0]*(uint32_t)kw[0];
        for (int k=1;k<=r;k++) acc+=(uint32_t)(p[k]+p[-k])*(uint32_t)kw[k];
        acc=(acc+32768u)>>16;
        v[i*step]=(uint16_t)MIN(acc,65535u);
    }
}
static void hal_blur_map(uint16_t *m, unsigned w, unsigned h, unsigned stride, float sigma, int32_t *tmp)
{
    int32_t kw[HAL_KMAX+1];
    int r=hal_kernel(kw,sigma);
    for (unsigned y=0;y<h;y++) hal_blur_line(m+y*stride,w,1,kw,r,tmp);
    for (unsigned x=0;x<w;x++) hal_blur_line(m+x,h,stride,kw,r,tmp);
}
/* uint16 linear -> gamma-coded byte, in place (byte i over the uint16 i/2,
 * already read). live[y]: the row has any glow. */
static void hal_encode(uint16_t *m, unsigned h, unsigned stride, const uint8_t *inv, uint8_t *live)
{
    uint8_t *b=(uint8_t *)m;
    for (unsigned y=0;y<h;y++) {
        unsigned any=0;
        for (unsigned x=0;x<stride;x++) any|=*b++=inv[*m++>>4];
        live[y]=any!=0;
    }
}
/* Phase 4: cell means, tail map, blurs, coding. */
static void hal_blur(struct hal_job *j)
{
    struct hal_tables *t=j->t;
    for (unsigned cy=0;cy<j->mh;cy++) {
        unsigned rows=MIN(HAL_CELL,j->rows-cy*HAL_CELL), count=HAL_CELL*rows*255u;
        uint16_t *a=j->acc+cy*HAL_STRIDE;
        for (unsigned cx=0;cx<j->mw;cx++) a[cx]=(uint16_t)(((uint32_t)a[cx]*65535u+count/2)/count);
        for (unsigned cx=j->mw;cx<HAL_STRIDE;cx++) a[cx]=0;
    }
    for (unsigned ty=0;ty<j->th;ty++) {
        uint16_t *o=j->tail+ty*HAL_TSTRIDE;
        for (unsigned tx=0;tx<j->tw;tx++) {
            unsigned s=0,n=0;
            for (unsigned dy=0;dy<2;dy++) for (unsigned dx=0;dx<2;dx++) {
                unsigned cy=ty*2+dy, cx=tx*2+dx;
                if (cy<j->mh && cx<j->mw) { s+=j->acc[cy*HAL_STRIDE+cx]; n++; }
            }
            o[tx]=(uint16_t)(n ? (s+n/2)/n : 0);
        }
        for (unsigned tx=j->tw;tx<HAL_TSTRIDE;tx++) o[tx]=0;
    }
    hal_blur_map(j->acc,j->mw,j->mh,HAL_STRIDE,0.0025f*j->width/HAL_CELL,t->tmp);
    hal_blur_map(j->tail,j->tw,j->th,HAL_TSTRIDE,0.012f*j->width/(2*HAL_CELL),t->tmp);
    hal_encode(j->acc,j->mh,HAL_STRIDE,t->inv,j->ilive);
    hal_encode(j->tail,j->th,HAL_TSTRIDE,t->inv,j->tlive);
}

/* Bilinear position: centre p (in 1/256 cell) -> cell c0, c1, weight f. */
static inline void hal_pos(int p, unsigned n, unsigned *c0, unsigned *c1, unsigned *f)
{
    if (p<0) { *c0=*c1=0; *f=0; return; }
    unsigned c=(unsigned)p>>8;
    if (c>=n-1) { *c0=*c1=n-1; *f=0; return; }
    *c0=c; *c1=c+1; *f=(unsigned)p&255u;
}
/* Two YCbCr factors in one register, for hal_mlab / hal_mlat */
#define HAL_K(low,high) ((int)(((uint32_t)(high)<<16)|((uint32_t)(low)&0xffffu)))
/* The word w with glow g0 on its first and g1 on its second pixel; both are
 * 65536 - glow for R, G, B. One channel after the other: e is its change,
 * Y0/Y1/U/V collect the changes of the word in 16.16 (U and V of both pixels:
 * 15.17). keep: 1 = the first, 2 = the second pixel stays as it is. */
static inline __attribute__((always_inline)) uint32_t hal_word(const struct hal_tables *t, uint32_t w, const uint32_t *g0, const uint32_t *g1, int keep)
{
    const uint32_t *rem=t->rem;
    const uint8_t *blend=t->blend;
    const int u=(int8_t)w, v=(int8_t)(w>>16);
    const int ya=(int)((w>>8)&255u), yb=(int)(w>>24);
    int Y0=32768, Y1=32768, U=65536, V=65536, d, a, b;
    #define HAL_CHANNEL(n) \
        a=hal_clamp8(ya+d); b=hal_clamp8(yb+d); \
        a=(int)blend[(rem[a]*g0[n]+65535u)>>20]-a; \
        b=(int)blend[(rem[b]*g1[n]+65535u)>>20]-b; \
        if (keep&1) a=0; \
        if (keep&2) b=0;
    d=hal_mlab(32768,v,26345)+v*65536; d>>=16;                          /* 91881 v */
    HAL_CHANNEL(0)                              /* R: Y 19595, U -11059, V 32768 */
    Y0=hal_mlab(Y0,a,HAL_K(19595,-11059)); Y1=hal_mlab(Y1,b,HAL_K(19595,-11059));
    a+=b; U=hal_mlat(U,a,HAL_K(19595,-11059)); V+=a*32768;
    d=hal_mlab(hal_mlat(32768,v,HAL_K(22554,-18734)),u,HAL_K(22554,-18734))+v*65536; d=-(d>>16);  /* 22554 u + 46802 v */
    HAL_CHANNEL(1)                              /* G: Y 65536-27066, U -21709, V -27439 */
    Y0=hal_mlab(Y0+a*65536,a,HAL_K(-27066,-21709)); Y1=hal_mlab(Y1+b*65536,b,HAL_K(-27066,-21709));
    a+=b; U=hal_mlat(U,a,HAL_K(-27066,-21709)); V=hal_mlab(V,a,-27439);
    d=hal_mlab(32768,u,-14942)+u*131072; d>>=16;                        /* 116130 u */
    HAL_CHANNEL(2)                              /* B: Y 7471, U 32768, V -5329 */
    Y0=hal_mlab(Y0,a,HAL_K(7471,-5329)); Y1=hal_mlab(Y1,b,HAL_K(7471,-5329));
    a+=b; U+=a*32768; V=hal_mlat(V,a,HAL_K(7471,-5329));
    #undef HAL_CHANNEL
    if (Y0==32768 && Y1==32768 && U==65536 && V==65536) return w;
    a=hal_clamp8(ya+(Y0>>16)); b=hal_clamp8(yb+(Y1>>16));
    U=hal_clamp8(u+(U>>17)+128); V=hal_clamp8(v+(V>>17)+128);
    return ((uint32_t)U|((uint32_t)a<<8)|((uint32_t)V<<16)|((uint32_t)b<<24))^0x00800080u;
}
/* 65536 - the glow colour of the linear inner and tail light. Only red can
 * pass the maximum (hal_set_strength). */
static inline void hal_tint(const struct hal_job *j, int gi, int gt, uint32_t *g)
{
    int v=(gi*j->ai[0]+gt*j->at[0])>>12;
    g[0]=(uint32_t)(v>65535 ? 1:65536-v);
    g[1]=(uint32_t)(65536-((gi*j->ai[1]+gt*j->at[1])>>12));
    g[2]=(uint32_t)(65536-((gi*j->ai[2]+gt*j->at[2])>>12));
}
/* A word with a highlight pixel: each pixel's own key comes off its glow. */
static uint32_t HAL_TILE __attribute__((noinline)) hal_word_key(const struct hal_job *j, uint32_t w, int gi, int gt)
{
    uint32_t g[2][3];
    int k0=j->t->key16[(w>>8)&255u], k1=j->t->key16[w>>24], most=gi>gt ? gi:gt;
    if (most<=k0 && most<=k1) return w;
    hal_tint(j,gi>k0 ? gi-k0:0,gt>k0 ? gt-k0:0,g[0]);
    hal_tint(j,gi>k1 ? gi-k1:0,gt>k1 ? gt-k1:0,g[1]);
    return hal_word(j->t,w,g[0],g[1],(most<=k0 ? 1:0)|(most<=k1 ? 2:0));
}
/* Glow of the inner and the tail map (linear) at word x of row y. */
static void __attribute__((noinline)) hal_glow_at(const struct hal_job *j, unsigned x, unsigned y, int *gi, int *gt)
{
    unsigned c0,c1,f,r0,r1,g;
    const uint8_t *m=(const uint8_t *)j->acc;
    hal_pos((int)(32*x)-112,j->mw,&c0,&c1,&f); hal_pos((int)(2*y+1)*8-128,j->mh,&r0,&r1,&g);
    r0*=HAL_STRIDE; r1*=HAL_STRIDE;
    *gi=j->t->dec[((m[r0+c0]*(256u-g)+m[r1+c0]*g)*(256u-f)+(m[r0+c1]*(256u-g)+m[r1+c1]*g)*f)>>12];
    m=(const uint8_t *)j->tail;
    hal_pos((int)(16*x)-120,j->tw,&c0,&c1,&f); hal_pos((int)(2*y+1)*4-128,j->th,&r0,&r1,&g);
    r0*=HAL_TSTRIDE; r1*=HAL_TSTRIDE;
    *gt=j->t->dec[((m[r0+c0]*(256u-g)+m[r1+c0]*g)*(256u-f)+(m[r0+c1]*(256u-g)+m[r1+c1]*g)*f)>>12];
}
/* Linear 0..65535 -> gamma-coded, 8.4 bits. */
static inline unsigned hal_enc(const struct hal_tables *t, unsigned v)
{
    return t->enc[v<1024u ? v : v<16384u ? 1024u+(v>>4) : 2048u+(v>>6)];
}
/* The change of a colour value v (rows -HAL_VLO .. HAL_VN-HAL_VLO-1, those
 * outside 0..255 as if clamped) by a glow of code q: screen blend in linear
 * light. Lies behind the inner map, which hal_encode has halved. */
static void HAL_FAST hal_change_table(struct hal_job *j)
{
    const struct hal_tables *t=j->t;
    uint8_t *o=j->change=(uint8_t *)j->acc+HAL_STRIDE*j->mh;
    uint32_t dec[256];
    for (unsigned q=0;q<256u;q++) dec[q]=t->dec[q*16u];
    memset(o+(HAL_VLO+256u)*256u,0,(HAL_VN-HAL_VLO-256u)*256u);
    for (unsigned v=0;v<256u;v++) {
        uint8_t *row=o+(HAL_VLO+v)*256u;
        const uint32_t l=t->lin[v], m=65535u-l;
        row[0]=0;
        for (unsigned q=1;q<256u;q++) {
            unsigned n=(hal_enc(t,l+((m*dec[q])>>16))+8u)>>4;
            row[q]=(uint8_t)(n>v ? n-v:0);
        }
    }
    for (unsigned v=0;v<HAL_VLO;v++) memcpy(o+v*256u,o+HAL_VLO*256u,256u);
}
/* Glow of R, G and B (8.4 codes) at the centres of cell row n; the edge
 * values repeated at [-1] and [mw]. Returns 0 when there is none. */
struct hal_node { uint16_t c[3]; };
#define HAL_NODES (2u*(HAL_MW+2u))      /* two rows, with both ends */
static unsigned hal_nodes(const struct hal_job *j, int n, struct hal_node *o)
{
    unsigned r0,r1,f,any=0;
    n=n<0 ? 0 : n>=(int)j->mh ? (int)j->mh-1 : n;
    hal_pos((2*n-1)*64,j->th,&r0,&r1,&f);
    const uint8_t *im=(const uint8_t *)j->acc+(unsigned)n*HAL_STRIDE;
    const uint8_t *ta=(const uint8_t *)j->tail+r0*HAL_TSTRIDE, *tb=(const uint8_t *)j->tail+r1*HAL_TSTRIDE;
    if (!(j->ilive[n]|j->tlive[r0]|j->tlive[r1])) { memset(o-1,0,(j->mw+2u)*sizeof(*o)); return 0; }
    for (unsigned x=0;x<j->mw;x++) {
        unsigned c0,c1,g;
        hal_pos((2*(int)x-1)*64,j->tw,&c0,&c1,&g);
        const unsigned t=((ta[c0]*(256u-f)+tb[c0]*f)*(256u-g)+(ta[c1]*(256u-f)+tb[c1]*f)*g)>>12, i=im[x]*16u;
        if (!(t|i)) { o[x].c[0]=o[x].c[1]=o[x].c[2]=0; continue; }
        const int gi=j->t->dec[i], gt=j->t->dec[t];
        for (unsigned c=0;c<3u;c++) {
            unsigned v=(unsigned)(gi*j->ai[c]+gt*j->at[c])>>12;
            o[x].c[c]=(uint16_t)hal_enc(j->t,MIN(v,65535u));
        }
        any|=o[x].c[0];
    }
    o[-1]=o[0]; o[j->mw]=o[j->mw-1];
    return any;
}
/* One word below the highlights. r: glow code of R, 8.20; gb: of G and B,
 * 8.8 each. The change of each value from the table, then back to YCbCr
 * (weights in 1/256; U and V, half of both pixels' changes, in one sum).
 * wide: any U and V, else Y under 128 and U, V within +-32; there R is far
 * from 255, so a glow too weak to change it changes nothing (G, B get less). */
static inline __attribute__((always_inline)) void hal_pair(uint32_t *p, const uint8_t *zero, unsigned r, unsigned gb, int wide)
{
    uint8_t *b=(uint8_t *)p;
    int v=(int8_t)b[2], k;
    unsigned y0=b[1], y1=b[3], e0, e1, ey;
    const uint8_t *t;
    #define HAL_LOOK(q,d) \
        t=zero+(q); k=(d); \
        if (wide) { k>>=8; e0=t[hal_clamp8((int)y0+k)<<8]; e1=t[hal_clamp8((int)y1+k)<<8]; } \
        else { t+=k&~255; e0=t[y0<<8]; e1=t[y1<<8]; }
    HAL_LOOK(r>>20,hal_mul(v,360))
    if (!wide && !(e0|e1)) return;
    int u=(int8_t)b[0];
    ey=0x00800080u+(e0|(e1<<16))*77u; e0+=e1;
    int uv=(128<<16)+128+(int)e0*((64<<16)-22);
    HAL_LOOK(gb>>24,-hal_mlab(hal_mul(v,183),u,88))
    ey+=(e0|(e1<<16))*150u; e0+=e1;
    uv+=(int)e0*(-(54<<16)-42);
    HAL_LOOK((gb>>8)&255u,hal_mul(u,452))
    ey+=(e0|(e1<<16))*29u; e0+=e1;
    uv+=(int)e0*(-(10<<16)+64);
    #undef HAL_LOOK
    y0+=(ey>>8)&255u; y1+=ey>>24;
    v+=uv>>24; u+=(int)((uint32_t)uv<<16)>>24;
    if (__builtin_expect((y0|y1|(unsigned)(v+128)|(unsigned)(u+128))>>8,0)) {
        y0=MIN(y0,255u); y1=MIN(y1,255u);
        v=hal_clamp8(v+128)-128; u=hal_clamp8(u+128)-128;
    }
    b[0]=(uint8_t)u; b[1]=(uint8_t)y0; b[2]=(uint8_t)v; b[3]=(uint8_t)y1;
}
/* Phase 5: the words between two cell centres each way (8 x 16, half at the
 * image's edges), where the glow is bilinear between the nodes a, a+1, b,
 * b+1. f: the first row's place, 1/256. */
static void HAL_TILE __attribute__((noinline)) hal_tile(const struct hal_job *j, uint32_t *img, unsigned x, unsigned y, unsigned words, unsigned rows, unsigned f, const struct hal_node *a, const struct hal_node *b)
{
    const uint8_t *zero=j->change+HAL_VLO*256u;
    const uint32_t up=(255u-j->dark)*0x00010001u;
    const unsigned pitch=j->width/2u, k0=x ? 0:4;    /* the left edge starts in the middle */
    int s[3], ds[3], d[3], dd[3];                    /* value and step per row; the same per word */
    for (unsigned c=0;c<3u;c++) {
        const int l=a[0].c[c], r=a[1].c[c], dl=(int)b[0].c[c]-l, dr=(int)b[1].c[c]-r;
        const int left=l*256+dl*(int)f, right=r*256+dr*(int)f;
        s[c]=left*256+(right-left)*16+(1<<19); ds[c]=(dl*256+(dr-dl)*16)*16;
        d[c]=(right-left)*32; dd[c]=(dr-dl)*16*32;
        s[c]+=d[c]*(int)k0; ds[c]+=dd[c]*(int)k0;
    }
    uint32_t line[8];
    img+=y*pitch+x;
    for (unsigned r=0;r<rows;r++,img+=pitch) {
        unsigned cr=(unsigned)s[0], cgb=((unsigned)(s[1]>>12)<<16)+(unsigned)(s[2]>>12);
        const unsigned dr=(unsigned)d[0], dgb=((unsigned)(d[1]>>12)<<16)+(unsigned)(d[2]>>12);
        uint32_t ys, cs;
        for (unsigned c=0;c<3u;c++) { s[c]+=ds[c]; d[c]+=dd[c]; }
        if (words==8u) hal_scan8(line,img,&ys,&cs);
        else { for (unsigned i=0;i<words;i++) line[i]=img[i]; ys=cs=~0u; }
        uint32_t *p=line, *end=line+words;
        /* Y under 128 (key 0) and U, V within +-32: the common case */
        if (!((ys&0x80008000u)|(cs&0x00c000c0u))) {
            for (;p<end;p++) { hal_pair(p,zero,cr,cgb,0); cr+=dr; cgb+=dgb; }
        } else for (;p<end;p++) {
            const uint32_t w=*p;
            if (!((((w>>8)&0x00ff00ffu)+up)&0x01000100u)) hal_pair(p,zero,cr,cgb,1);
            else if (j->t->key8[(w>>8)&255u]<255u || j->t->key8[w>>24]<255u) {
                int gi,gt;
                hal_glow_at(j,x+(unsigned)(p-line),y+r,&gi,&gt);
                if (gi|gt) *p=hal_word_key(j,w,gi,gt);
            }
            cr+=dr; cgb+=dgb;
        }
        if (words==8u) hal_copy8(img,line);
        else for (unsigned i=0;i<words;i++) img[i]=line[i];
    }
}
/* Phase 5 for the whole image. Returns the words in cells with glow. */
static unsigned hal_glow(struct hal_job *j, uint32_t *img, struct hal_node *nodes)
{
    struct hal_node *a=nodes+1, *b=nodes+HAL_MW+3u, *swap;
    const unsigned pitch=j->width/2u;
    unsigned done=0, la=hal_nodes(j,-1,a), lb;
    for (int cy=-1;cy<(int)j->mh;cy++) {
        const unsigned y=cy<0 ? 0:(unsigned)cy*HAL_CELL+8u, end=MIN(j->rows,(unsigned)(cy+1)*HAL_CELL+8u);
        lb=hal_nodes(j,cy+1,b);
        if ((la|lb) && y<end) for (int cx=-1;cx<(int)j->mw;cx++) {
            if (!(a[cx].c[0]|a[cx+1].c[0]|b[cx].c[0]|b[cx+1].c[0])) continue;
            const unsigned x=cx<0 ? 0:(unsigned)cx*8u+4u, words=MIN(8u,cx<0 ? 4u:pitch-x);
            hal_tile(j,img,x,y,words,end-y,8u,a+cx,b+cx);
            done+=words*(end-y);
        }
        swap=a; a=b; b=swap; la=lb;
    }
    return done;
}
/* Phases 1-3 for the cell rows from 'first' on (all of them when the white
 * is not the one of the last call; hal_job_size starts afresh). */
static void hal_map(struct hal_job *j, const uint32_t *img, unsigned first)
{
    const unsigned pitch=j->width/2u, white=j->white;
    memset(j->t->hist,0,sizeof(j->t->hist));
    for (unsigned y=0;y<j->rows;y+=8) hal_hist_row(j->t->hist[0],img+y*pitch,j->width);
    hal_set_white(j);
    if (j->white!=white) first=0;
    memset(j->acc+first*HAL_STRIDE,0,HAL_STRIDE*(j->mh-first)*2u);
    for (unsigned y=first*HAL_CELL;y<j->rows;y++) hal_acc_row(j,img+y*pitch,y);
}
/* Phases 4 and 5. Returns the words inside the glow. */
static unsigned hal_finish(struct hal_job *j, uint32_t *img, struct hal_node *nodes)
{
    hal_blur(j);
    hal_change_table(j);
    return hal_glow(j,img,nodes);
}
/* All phases for an image in place (one task). */
static unsigned hal_run(struct hal_job *j, uint32_t *img, unsigned width, unsigned rows, struct hal_node *nodes)
{
    hal_job_size(j,width,rows);
    hal_map(j,img,0);
    return hal_finish(j,img,nodes);
}
