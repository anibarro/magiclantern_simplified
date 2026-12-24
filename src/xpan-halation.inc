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
 *   5. hal_row: per word, the glow from both maps (bilinear), minus the
 *      pixel's own key (only outside the highlight), screen blend in linear
 *      light with the tints; words with no glow are copied unchanged.
 * Integers only per pixel; expf/log2f only for the tables and kernels.
 *
 * Speed (the EOS M's image is in uncached memory and has 9 million words):
 *   - pixels are read and written 8 words (one 16-pixel cell) at a time, one
 *     burst instead of eight single accesses;
 *   - cells whose glow is zero everywhere are not read again at all, rows of
 *     them are skipped with one test;
 *   - inside the glow the bilinear positions are stepped, not recomputed,
 *     and equal neighbours are computed once.
 * None of this changes a result: the test compares every word with the plain
 * per-word version kept in build_tools/xpan_halation_test.c. */
#if defined(__arm__) && !defined(__thumb__) && defined(__ARM_FEATURE_DSP)
#define HAL_FAST __attribute__((optimize("-O3")))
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
/* acc + e*(low, high half of k): one cycle each */
static inline int hal_mlab(int acc, int e, int k)
{ int d; __asm__("smlabb %0,%1,%2,%3" : "=r"(d) : "r"(e),"r"(k),"r"(acc)); return d; }
static inline int hal_mlat(int acc, int e, int k)
{ int d; __asm__("smlabt %0,%1,%2,%3" : "=r"(d) : "r"(e),"r"(k),"r"(acc)); return d; }
/* 0..255 */
static inline int hal_clamp8(int v)
{ __asm__("cmp %0,#255\n\tmvnhi %0,%0,asr #31\n\tandhi %0,%0,#255" : "+r"(v) : : "cc"); return v; }
#else
#define HAL_FAST
static inline int hal_mlab(int acc, int e, int k) { return acc+(int16_t)e*(int16_t)k; }
static inline int hal_mlat(int acc, int e, int k) { return acc+(int16_t)e*(k>>16); }
static inline int hal_clamp8(int v) { return (unsigned)v<=255u ? v : v<0 ? 0 : 255; }
#define HAL_LOAD8(p) uint32_t w0=(p)[0],w1=(p)[1],w2=(p)[2],w3=(p)[3],w4=(p)[4],w5=(p)[5],w6=(p)[6],w7=(p)[7]
static inline void hal_copy8(uint32_t *d, const uint32_t *s) { memcpy(d,s,32); }
#endif

#define HAL_CELL        16u
#define HAL_MAX_W       6016u
#define HAL_MAX_ROWS    4000u
#define HAL_MW          (HAL_MAX_W/HAL_CELL)                  /* 376 */
#define HAL_MH          ((HAL_MAX_ROWS+HAL_CELL-1)/HAL_CELL)  /* 250 */
#define HAL_STRIDE      ((HAL_MW+15u)&~15u)                   /* 384 cells: rows start on 32-byte lines */
#define HAL_TW          ((HAL_MW+1u)/2u)
#define HAL_TH          ((HAL_MH+1u)/2u)
#define HAL_TSTRIDE     ((HAL_TW+15u)&~15u)                   /* 192 */
#define HAL_THR         30
#define HAL_WHITE_MIN   210
#define HAL_KMAX        12                                    /* kernel radius cap */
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
    int32_t tmp[HAL_TMP];       /* blur line */
};
struct hal_job {
    unsigned width, rows, mw, mh, tw, th, white;
    unsigned dark;              /* highest Y with key 0 */
    uint16_t *acc;              /* HAL_STRIDE x HAL_MH: key sums -> inner glow -> coded bytes */
    uint16_t *tail;             /* HAL_TSTRIDE x HAL_TH: tail glow -> coded bytes */
    struct hal_tables *t;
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
    for (int i=0;i<4096;i++) t->blend[i]=t->inv[4095-i];
    for (int v=0;v<256;v++) t->rem[v]=65535u-t->lin[v];
}
/* Strength 0..100 % (XPan's task). Tints in linear light: inner orange-red
 * (1, 0.30, 0.10) 65 %, tail deeper red (1, 0.12, 0.03) 35 % (prototype).
 * 70 % = the prototype's strength 1.0 (user, 2026-11-13: stronger; 100 %
 * = 1.43). */
static void hal_set_strength(struct hal_job *j, int pct)
{
    static const int in[3]={1000,300,100}, out[3]={1000,120,30};
    for (int c=0;c<3;c++) {
        j->ai[c]=4096*pct*65/70*in[c]/100000;      /* 100 %: 3803, 1141, 380 */
        j->at[c]=4096*pct*35/70*out[c]/100000;     /* 100 %: 2048, 245, 61 */
    }
}

static void hal_job_size(struct hal_job *j, unsigned width, unsigned rows)
{
    j->width=width; j->rows=rows;
    j->mw=width/HAL_CELL; j->mh=(rows+HAL_CELL-1)/HAL_CELL;
    j->tw=(j->mw+1)/2; j->th=(j->mh+1)/2;
}
static int hal_fits(unsigned width, unsigned rows)
{
    return width>=64 && width<=HAL_MAX_W && !(width%HAL_CELL) && rows>=HAL_CELL && rows<=HAL_MAX_ROWS;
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
/* a*(256-f)+b*f for n cells (rounded up to 4), four at a time in 16-bit
 * halves: 255*256 fits. a and b are 32-byte aligned map rows. */
static inline void hal_mix(uint32_t *d, const uint8_t *a, const uint8_t *b, unsigned f, unsigned n)
{
    const uint32_t *p=(const uint32_t *)(const void *)a, *q=(const uint32_t *)(const void *)b, *end=p+(n+3)/4;
    const uint32_t even=0x00ff00ffu, g=256u-f;
    for (;p<end;p++,q++,d+=2) {
        uint32_t u=*p, v=*q;
        if (!(u|v)) { d[0]=0; d[1]=0; continue; }
        uint32_t e=(u&even)*g+(v&even)*f, o=((u>>8)&even)*g+((v>>8)&even)*f;
        d[0]=(e&0xffffu)|(o<<16); d[1]=(e>>16)|(o&0xffff0000u);
    }
}
/* The two map rows for one image row (8.8 coded), with the edge values
 * repeated at [-1] and [n]. */
struct hal_rows { uint32_t i[(HAL_MW+8u)/2u], t[(HAL_TW+8u)/2u]; };
#define HAL_RI(r) ((uint16_t *)(r)->i+2)
#define HAL_RT(r) ((uint16_t *)(r)->t+2)
/* Phase 5, per row. Returns 0 when the row has no glow (nothing to do). */
static int HAL_FAST hal_row_prep(const struct hal_job *j, unsigned y, struct hal_rows *r)
{
    unsigned i0,i1,fi,t0,t1,ft;
    hal_pos((int)(2*y+1)*8-128,j->mh,&i0,&i1,&fi);
    hal_pos((int)(2*y+1)*4-128,j->th,&t0,&t1,&ft);
    if (!(j->ilive[i0]|j->ilive[i1]|j->tlive[t0]|j->tlive[t1])) return 0;
    const uint8_t *im=(const uint8_t *)j->acc, *tm=(const uint8_t *)j->tail;
    uint16_t *ri=HAL_RI(r), *rt=HAL_RT(r);
    hal_mix(r->i+1,im+i0*HAL_STRIDE,im+i1*HAL_STRIDE,fi,j->mw);
    hal_mix(r->t+1,tm+t0*HAL_TSTRIDE,tm+t1*HAL_TSTRIDE,ft,j->tw);
    ri[-1]=ri[0]; ri[j->mw]=ri[j->mw-1];
    rt[-1]=rt[0]; rt[j->tw]=rt[j->tw-1];
    return 1;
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
static uint32_t HAL_FAST __attribute__((noinline)) hal_word_key(const struct hal_job *j, uint32_t w, int gi, int gt)
{
    uint32_t g[2][3];
    int k0=j->t->key16[(w>>8)&255u], k1=j->t->key16[w>>24], most=gi>gt ? gi:gt;
    if (most<=k0 && most<=k1) return w;
    hal_tint(j,gi>k0 ? gi-k0:0,gt>k0 ? gt-k0:0,g[0]);
    hal_tint(j,gi>k1 ? gi-k1:0,gt>k1 ? gt-k1:0,g[1]);
    return hal_word(j->t,w,g[0],g[1],(most<=k0 ? 1:0)|(most<=k1 ? 2:0));
}
/* Phase 5: one row, in place. Returns words changed.
 * Word i sits at 32i-112 (1/256 cell) of the inner map and 16i-120 of the
 * tail map. So in cell n the inner glow runs from cell n-1 to n (words 0-3)
 * and n to n+1 (words 4-7), the tail between one pair of its cells. */
static unsigned HAL_FAST hal_row(const struct hal_job *j, uint32_t *row, const struct hal_rows *r)
{
    const uint16_t *ri=HAL_RI(r), *rt=HAL_RT(r), *dec=j->t->dec;
    const struct hal_tables *t=j->t;
    const uint32_t up=(255u-j->dark)*0x00010001u;
    unsigned changed=0;
    uint32_t line[8];
    /* per word: 65536 - the glow of R, G, B; the linear inner | tail << 16 */
    uint32_t glow[8][4];
    for (unsigned n=0;n<j->mw;n++,row+=8) {
        const uint16_t *ip=ri+n, *tp=rt+(n>>1)-!(n&1);
        int i0=ip[-1], i1=ip[0], i2=ip[1], t0=tp[0], t1=tp[1];
        /* a glow code needs 16 (>>12 of value*256) */
        if ((i0|i1|i2|t0|t1)<16) continue;
        int b=t0*256+(t1-t0)*((n&1) ? 8:136), db=(t1-t0)*16;
        int a=i0*256+(i1-i0)*144, da=(i1-i0)*32;
        uint32_t *g=glow[0], *end=glow[8];
        for (;;) {
            const int gi=dec[a>>12], gt=dec[b>>12];
            hal_tint(j,gi,gt,g);
            g[3]=(uint32_t)gi|((uint32_t)gt<<16);
            g+=4; a+=da; b+=db;
            if (g==glow[4]) { a=i1*256+(i2-i1)*16; da=(i2-i1)*32; }
            else if (g==end) break;
        }
        hal_copy8(line,row);
        const unsigned was=changed;
        g=glow[0];
        for (uint32_t *p=line;g<end;p++,g+=4) {
            const uint32_t w=*p;
            uint32_t now;
            if (!g[3]) continue;
            if ((((w>>8)&0x00ff00ffu)+up)&0x01000100u) now=hal_word_key(j,w,(int)(g[3]&0xffffu),(int)(g[3]>>16));
            else now=hal_word(t,w,g,g,0);
            if (now!=w) { *p=now; changed++; }
        }
        if (changed!=was) hal_copy8(row,line);
    }
    return changed;
}
/* All phases for an image in place (one task). */
static unsigned hal_run(struct hal_job *j, uint32_t *img, unsigned width, unsigned rows, struct hal_rows *r)
{
    const unsigned pitch=width/2u;
    unsigned changed=0;
    hal_job_size(j,width,rows);
    memset(j->t->hist,0,sizeof(j->t->hist));
    for (unsigned y=0;y<rows;y+=8) hal_hist_row(j->t->hist[0],img+y*pitch,width);
    hal_set_white(j);
    memset(j->acc,0,HAL_STRIDE*j->mh*2u);
    for (unsigned y=0;y<rows;y++) hal_acc_row(j,img+y*pitch,y);
    hal_blur(j);
    for (unsigned y=0;y<rows;y++) if (hal_row_prep(j,y,r)) changed+=hal_row(j,img+y*pitch,r);
    return changed;
}
