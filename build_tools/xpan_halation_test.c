/* Host test of src/xpan-halation.inc (README-XPAN-M50.md "Halation").
 *
 *   xpan_halation_test selftest
 *       synthetic 6000 x 3888 night scene in Canon's YCbCr 4:2:2 words:
 *       checks the glow is red-orange outside a lamp, the lamp core and far
 *       pixels unchanged, and an image without highlights untouched; run by
 *       build_xpan.sh.
 *   xpan_halation_test file IN.uyvy OUT.uyvy WIDTH ROWS STRENGTH
 *       the camera's phases on a raw dump (words U Y0 V Y1, U/V signed),
 *       for comparing with build_tools/xpan_halation_proto.py.
 *
 * Every run also goes through ref_*: the first, camera-tested version of the
 * pixel code, one word at a time. Words with a highlight pixel must be the
 * same, bit for bit. For the others the faster code rounds differently: both
 * are compared with the same formula in floating point, and the faster one
 * may not be further from it (check_quality). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#define MIN(a,b) ((a)<(b) ? (a):(b))
#include "../src/xpan-halation.inc"

/* --- the reference: do not optimize --- */
static void ref_hal_acc_row(const struct hal_job *j, const uint32_t *src, unsigned y)
{
    const uint8_t *k=j->t->key8;
    uint16_t *a=j->acc+(y/HAL_CELL)*HAL_STRIDE;
    for (unsigned cx=0;cx<j->mw;cx++) {
        const uint32_t *s=src+cx*8u;
        unsigned sum=0;
        for (unsigned i=0;i<8;i++) { uint32_t w=s[i]; sum+=k[(w>>8)&255]+k[w>>24]; }
        a[cx]=(uint16_t)(a[cx]+sum);
    }
}
static void ref_hal_row_prep(const struct hal_job *j, unsigned y, uint16_t *ri, uint16_t *rt)
{
    const uint8_t *im=(const uint8_t *)j->acc, *tm=(const uint8_t *)j->tail;
    unsigned c0,c1,f;
    hal_pos((int)(2*y+1)*8-128,j->mh,&c0,&c1,&f);
    for (unsigned x=0;x<j->mw;x++) ri[x]=(uint16_t)(im[c0*HAL_STRIDE+x]*(256u-f)+im[c1*HAL_STRIDE+x]*f);
    hal_pos((int)(2*y+1)*4-128,j->th,&c0,&c1,&f);
    for (unsigned x=0;x<j->tw;x++) rt[x]=(uint16_t)(tm[c0*HAL_TSTRIDE+x]*(256u-f)+tm[c1*HAL_TSTRIDE+x]*f);
}
static inline int ref_hal_clamp8(int v) { return v<0 ? 0 : v>255 ? 255 : v; }
/* Phase 5: one row, src -> dst (may not overlap). Returns words changed. */
static unsigned ref_hal_row(const struct hal_job *j, uint32_t *dst, const uint32_t *src, const uint16_t *ri, const uint16_t *rt)
{
    const struct hal_tables *t=j->t;
    const int ai0=j->ai[0],ai1=j->ai[1],ai2=j->ai[2],at0=j->at[0],at1=j->at[1],at2=j->at[2];
    unsigned changed=0;
    for (unsigned i=0;i<j->width/2;i++) {
        uint32_t w=src[i];
        unsigned c0,c1,f;
        hal_pos((int)(32*i)-112,j->mw,&c0,&c1,&f);
        unsigned ci=(ri[c0]*(256u-f)+ri[c1]*f)>>12;
        hal_pos((int)(16*i)-120,j->tw,&c0,&c1,&f);
        unsigned ct=(rt[c0]*(256u-f)+rt[c1]*f)>>12;
        if (!ci && !ct) { dst[i]=w; continue; }
        int gi=t->dec[ci], gt=t->dec[ct];
        int u=(int8_t)(w&255u), v=(int8_t)((w>>16)&255u);
        int yv[2]={(int)((w>>8)&255u),(int)(w>>24)};
        int dr_ru=(91881*v+32768)>>16, dg_uv=(22554*u+46802*v+32768)>>16, db_bu=(116130*u+32768)>>16;
        int sr=0,sg=0,sb=0,dy[2]={0,0};
        for (int p=0;p<2;p++) {
            int y=yv[p], k=t->key16[y];
            int ei=gi>k ? gi-k : 0, et=gt>k ? gt-k : 0;
            if (!ei && !et) continue;
            int gr=(ei*ai0+et*at0)>>12, gg=(ei*ai1+et*at1)>>12, gb=(ei*ai2+et*at2)>>12;
            gr=MIN(gr,65535); gg=MIN(gg,65535); gb=MIN(gb,65535);
            int r=ref_hal_clamp8(y+dr_ru), g=ref_hal_clamp8(y-dg_uv), b=ref_hal_clamp8(y+db_bu);
            uint32_t L;
            L=t->lin[r]; L+=((65535u-L)*(uint32_t)gr)>>16; int r2=t->inv[L>>4];
            L=t->lin[g]; L+=((65535u-L)*(uint32_t)gg)>>16; int g2=t->inv[L>>4];
            L=t->lin[b]; L+=((65535u-L)*(uint32_t)gb)>>16; int b2=t->inv[L>>4];
            int er=r2-r, eg=g2-g, eb=b2-b;
            dy[p]=(19595*er+38470*eg+7471*eb+32768)>>16;
            sr+=er; sg+=eg; sb+=eb;
        }
        if (!sr && !sg && !sb && !dy[0] && !dy[1]) { dst[i]=w; continue; }
        int y0=ref_hal_clamp8(yv[0]+dy[0]), y1=ref_hal_clamp8(yv[1]+dy[1]);
        int du=(-11059*sr-21709*sg+32768*sb+65536)>>17, dv=(32768*sr-27439*sg-5329*sb+65536)>>17;
        int u2=u+du, v2=v+dv;
        u2=u2<-128 ? -128 : u2>127 ? 127 : u2;
        v2=v2<-128 ? -128 : v2>127 ? 127 : v2;
        dst[i]=((uint32_t)(uint8_t)u2)|((uint32_t)y0<<8)|((uint32_t)(uint8_t)v2<<16)|((uint32_t)y1<<24);
        changed++;
    }
    return changed;
}
static void ref_run(struct hal_job *j, uint32_t *img, unsigned width, unsigned rows)
{
    static uint16_t ri[HAL_MW+1], rt[HAL_TW+1];
    const unsigned pitch=width/2;
    hal_job_size(j,width,rows);
    memset(j->t->hist,0,sizeof(j->t->hist));
    for (unsigned y=0;y<rows;y+=8) for (unsigned i=0;i<pitch;i++) { uint32_t w=img[y*pitch+i]; j->t->hist[0][(w>>8)&255]++; j->t->hist[0][w>>24]++; }
    hal_set_white(j);
    memset(j->acc,0,HAL_STRIDE*j->mh*2u);
    for (unsigned y=0;y<rows;y++) ref_hal_acc_row(j,img+y*pitch,y);
    hal_blur(j);
    for (unsigned y=0;y<rows;y++) { ref_hal_row_prep(j,y,ri,rt); ref_hal_row(j,img+y*pitch,img+y*pitch,ri,rt); }
}

/* The formula without rounding (glow as in ref_hal_row), then Y0 Y1 U V. */
static double ideal_code(const uint8_t *m, unsigned stride, unsigned w, unsigned h, int px, int py)
{
    unsigned c0,c1,f,r0,r1,g;
    hal_pos(px,w,&c0,&c1,&f); hal_pos(py,h,&r0,&r1,&g);
    return ((m[r0*stride+c0]*(256.0-g)+m[r1*stride+c0]*g)*(256.0-f)+(m[r0*stride+c1]*(256.0-g)+m[r1*stride+c1]*g)*f)/65536.0;
}
static double inv22[65537];
static void ideal(const struct hal_job *j, uint32_t w, unsigned x, unsigned y, double *o)
{
    const double gi=pow(ideal_code((const uint8_t *)j->acc,HAL_STRIDE,j->mw,j->mh,(int)(32*x)-112,(int)(2*y+1)*8-128)/255,2.2);
    const double gt=pow(ideal_code((const uint8_t *)j->tail,HAL_TSTRIDE,j->tw,j->th,(int)(16*x)-120,(int)(2*y+1)*4-128)/255,2.2);
    const int u=(int8_t)w, v=(int8_t)(w>>16);
    const double off[3]={1.402*v,-0.344136*u-0.714136*v,1.772*u};
    double s[3]={0,0,0};
    for (int p=0;p<2;p++) {
        const double yy=p ? w>>24 : (w>>8)&255u;
        double e[3];
        for (int c=0;c<3;c++) {
            double d=yy+off[c], g=(gi*j->ai[c]+gt*j->at[c])/4096;
            d=d<0 ? 0 : d>255 ? 255 : d; g=g>1 ? 1 : g;
            const double l=pow(d/255,2.2), at=(l+(1-l)*g)*65536;
            const int i=(int)at<65535 ? (int)at:65535;
            e[c]=255*(at<2048 ? pow(at/65536,1/2.2) : inv22[i]+(inv22[i+1]-inv22[i])*(at-i))-d; s[c]+=e[c];
        }
        o[p]=fmin(yy+0.299*e[0]+0.587*e[1]+0.114*e[2],255);
    }
    o[2]=fmax(-128,fmin(127,u+(-0.168736*s[0]-0.331264*s[1]+0.5*s[2])/2));
    o[3]=fmax(-128,fmin(127,v+(0.5*s[0]-0.418688*s[1]-0.081312*s[2])/2));
}
#ifdef __arm__
void plain_run(uint32_t *img, unsigned width, unsigned rows, int pct, int mono);     /* xpan_pixels_plain.c */
#endif
static int differences;
/* Distance from the formula, over all runs: [0] the reference, [1] this code */
static struct { double sum[4], bias[4], most[4]; } off[2];
static double off_words;
static void check_quality(const struct hal_job *j, const uint32_t *img, const uint32_t *ref, const uint32_t *out, unsigned pitch, unsigned rows)
{
    if (!inv22[65536]) for (int i=0;i<=65536;i++) inv22[i]=pow(i/65536.0,1/2.2);
    unsigned n=0;
    for (unsigned y=0;y<rows;y++) for (unsigned x=0;x<pitch;x++) {
        const unsigned i=y*pitch+x; const uint32_t w=img[i];
        if (((w>>8)&255u)>j->dark || (w>>24)>j->dark) {
            if (ref[i]!=out[i]) { if (!differences++) printf("FAIL: highlight word %u,%u: %08lx -> %08lx, not %08lx\n",x,y,(unsigned long)w,(unsigned long)out[i],(unsigned long)ref[i]); }
            continue;
        }
        if (w==ref[i] && w==out[i]) continue;
#ifdef __arm__
        continue;                                       /* the host does this */
#endif
        if (pitch<5184u/2u || ++n%7) continue;          /* photo width (smaller: the map is hardly blurred); a sample, this is slow */
        double o[4];
        ideal(j,w,x,y,o);
        off_words++;
        for (int k=0;k<2;k++) {
            const uint32_t r=k ? out[i]:ref[i];
            const double d[4]={(double)((r>>8)&255u)-o[0],(double)(r>>24)-o[1],(int8_t)r-o[2],(int8_t)(r>>16)-o[3]};
            for (int c=0;c<4;c++) { off[k].sum[c]+=fabs(d[c]); off[k].bias[c]+=d[c]; if (fabs(d[c])>off[k].most[c]) off[k].most[c]=fabs(d[c]); }
        }
    }
}
static int quality(void)
{
    int bad=0;
    static const char *const name[4]={"Y0","Y1","U","V"};
    for (int c=0;c<4;c++) {
        printf("distance from the exact formula, %-2s: mean %.3f (first version %.3f), bias %+.3f (%+.3f), most %.2f (%.2f)\n",name[c],
            off[1].sum[c]/off_words,off[0].sum[c]/off_words,off[1].bias[c]/off_words,off[0].bias[c]/off_words,off[1].most[c],off[0].most[c]);
        if (off[1].sum[c]>off[0].sum[c]*1.1 || off[1].most[c]>off[0].most[c]+0.5) bad=1;
    }
    printf(bad ? "FAIL: further from the formula than the first version\n" : "ok: no further from the formula than the first version (%.0f words)\n",off_words);
    return bad;
}
static unsigned run(uint32_t *img, uint32_t *out, unsigned width, unsigned rows, int pct, int mono, unsigned *white)
{
    static struct hal_tables t;
    static uint32_t acc[HAL_STRIDE*HAL_MH/2], tail[HAL_TSTRIDE*HAL_TH/2];
    static struct hal_node r[HAL_NODES];
    static struct hal_job j;
    j.acc=(uint16_t *)acc; j.tail=(uint16_t *)tail; j.t=&t;
    hal_tables_init(&t);
    hal_set_strength(&j,pct,mono);
    if (!hal_fits(width,rows)) { fprintf(stderr,"size does not fit\n"); exit(2); }
    size_t bytes=(size_t)width*rows*2;
    uint32_t *ref=malloc(bytes); memcpy(ref,img,bytes); ref_run(&j,ref,width,rows);
    memcpy(out,img,bytes);
    unsigned changed=hal_run(&j,out,width,rows,r);
    check_quality(&j,img,ref,out,width/2,rows);
#ifdef __arm__
    memcpy(ref,img,bytes); plain_run(ref,width,rows,pct,mono);
    if (memcmp(ref,out,bytes)) differences++;
#endif
    free(ref);
    *white=j.white;
    return changed;
}

static uint32_t word(int y0, int y1, int u, int v) { return (uint32_t)(uint8_t)u|(uint32_t)y0<<8|(uint32_t)(uint8_t)v<<16|(uint32_t)y1<<24; }
static void rgb_of(uint32_t w, int p, int *r, int *g, int *b)
{
    int u=(int8_t)(w&255), v=(int8_t)((w>>16)&255), y=p ? (int)(w>>24) : (int)((w>>8)&255);
    *r=y+(int)lround(1.402*v); *g=y-(int)lround(0.344136*u+0.714136*v); *b=y+(int)lround(1.772*u);
}

static int rnd(unsigned n) { static unsigned seed=1; seed=seed*1103515245u+12345u; return (int)((seed>>12)%n); }

/* Lamps, lit windows, skies, noise, colours: each run() compares. */
static unsigned against_reference(uint32_t *img, uint32_t *out, const unsigned size[][2], unsigned sizes, unsigned count)
{
    unsigned images=0, white;
    for (unsigned k=0;k<count;k++) {
        unsigned w=size[k%sizes][0], h=size[k%sizes][1], p=w/2; int kind=k%4, noise=1+rnd(12), base=rnd(120), pct=k<2 ? 100:1+rnd(100);
        for (unsigned y=0;y<h;y++) for (unsigned x=0;x<p;x++) {
            int l=kind==0 ? base : kind==1 ? (int)(255-300u*y/h) : kind==2 ? rnd(256) : (int)((x*2+y)/8%256);
            int n0=rnd(noise), n1=rnd(noise);
            #define C8(v) ((v)<0 ? 0 : (v)>255 ? 255 : (v))
            img[y*p+x]=word(C8(l+n0),C8(l+n1),rnd(kind==3 ? 256:16)-(kind==3 ? 128:8),rnd(kind==3 ? 256:30)-(kind==3 ? 128:10));
        }
        for (int s=0;s<25;s++) {                    /* highlights, white to coloured */
            int cx=rnd(p), cy=rnd(h), rad=1+rnd(s<20 ? 12:90), yy=200+rnd(56), uu=rnd(60)-30, vv=rnd(60)-30;
            for (int y=cy-rad;y<=cy+rad;y++) for (int x=cx-rad;x<=cx+rad;x++)
                if (x>=0 && y>=0 && x<(int)p && y<(int)h && (x-cx)*(x-cx)+(y-cy)*(y-cy)<=rad*rad) img[y*p+x]=word(yy,yy,uu,vv);
        }
        run(img,out,w,h,pct,k%5==3 ? 100:k%5==4 ? 50:0,&white); images++;
    }
    return images;
}
#ifdef __arm__
/* The camera's compiler and assembly, run by xpan_halation_arm_test.py:
 * 0 = highlights equal the reference, all else the build without assembly. */
int arm_main(void)
{
    static uint32_t img[5184/2*131], out[5184/2*131];
    static const unsigned size[][2]={{5184,131},{1040,333},{64,16},{80,17}};
    if (against_reference(img,out,size,4,24)!=24) return -1;
    return differences;
}
#endif

static int selftest(void)
{
    const unsigned W=6000,H=3888,P=W/2;
    uint32_t *img=malloc(W*H*2), *out=malloc(W*H*2);
    int fails=0;
    /* 0. the camera's allocations (hal_poll), each under 512 KB */
    {
        unsigned sz[4]={HAL_STRIDE*HAL_MH*2u,HAL_TSTRIDE*HAL_TH*2u,(unsigned)sizeof(struct hal_tables),
                        HAL_NODES*(unsigned)sizeof(struct hal_node)};
        for (int i=0;i<4;i++) if (sz[i]+32u>=512u*1024u) { printf("FAIL: allocation %d is %u bytes\n",i,sz[i]); fails++; }
        printf("ok: halation allocations %u + %u + %u + %u bytes\n",sz[0],sz[1],sz[2],sz[3]);
    }
    /* 1. dark scene with a mid-grey card, nothing near white: untouched */
    for (unsigned i=0;i<P*H;i++) img[i]=word(28,28,0,0);
    for (unsigned y=1500;y<2500;y++) for (unsigned x=1500/2;x<2500/2;x++) img[y*P+x]=word(150,150,0,0);
    unsigned white, ch=run(img,out,W,H,100,0,&white);
    if (ch || memcmp(img,out,W*H*2)) { printf("FAIL: no highlights, %u words changed\n",ch); fails++; }
    else printf("ok: no highlights: image unchanged (white %u)\n",white);
    /* 2. a lamp (radius 40 px, Y 222) */
    for (unsigned i=0;i<P*H;i++) img[i]=word(28,28,0,0);
    for (int y=900;y<1100;y++) for (int x=2900/2;x<3100/2;x++) {
        int dx=2*x+1-3000, dy=y-1000;
        if (dx*dx+dy*dy<40*40) img[y*P+x]=word(222,222,0,0);
    }
    ch=run(img,out,W,H,100,0,&white);
    int r,g,b,r0,g0,b0;
    rgb_of(img[1000*P+3060/2],0,&r0,&g0,&b0);
    rgb_of(out[1000*P+3060/2],0,&r,&g,&b);          /* 60 px right of the centre: 20 px outside */
    printf("rim (20 px out): rgb %d %d %d -> %d %d %d; white %u, %u words changed\n",r0,g0,b0,r,g,b,white,ch);
    if (!(r-r0>=20 && r-r0>g-g0 && g-g0>=b-b0 && b-b0>=0)) { printf("FAIL: rim not red-orange\n"); fails++; }
    rgb_of(out[1000*P+3000/2],0,&r,&g,&b);
    if (abs(r-222)>2 || abs(g-222)>2 || abs(b-222)>2) { printf("FAIL: lamp core changed: %d %d %d\n",r,g,b); fails++; }
    else printf("ok: lamp core unchanged (%d %d %d)\n",r,g,b);
    rgb_of(out[3000*P+500/2],0,&r,&g,&b);
    if (out[3000*P+500/2]!=img[3000*P+500/2]) { printf("FAIL: far pixel changed\n"); fails++; }
    else printf("ok: far pixel unchanged\n");
    if (white!=222) { printf("FAIL: white %u, expected 222 (lamp)\n",white); fails++; }
    /* 3. the same with a black and white LUT: as bright, without colour */
    {
        double glow=0;
        for (unsigned i=0;i<P*H;i++) glow+=(double)((out[i]>>8)&255u)-((img[i]>>8)&255u);
        unsigned tinted=0; int most=0; double grey=0;
        run(img,out,W,H,100,100,&white);
        for (unsigned i=0;i<P*H;i++) {
            int u=abs((int8_t)out[i]), v=abs((int8_t)(out[i]>>16)), m=u>v ? u:v;
            if (m) tinted++;
            if (m>most) most=m;
            grey+=(double)((out[i]>>8)&255u)-((img[i]>>8)&255u);
        }
        printf("black and white: most colour %d (%u words), brightness of the glow %.2f x colour film's\n",most,tinted,grey/glow);
        if (most>1 || grey<=0) { printf("FAIL: glow not grey\n"); fails++; }
        else printf("ok: grey glow with a black and white LUT\n");
    }
    /* 4. against the reference */
    static const unsigned size[][2]={{5184,1920},{1040,333},{64,16},{80,17},{5184,3456}};
    const unsigned images=against_reference(img,out,size,5,20);
    if (differences) fails++; else printf("ok: highlights as the reference, bit for bit (%u images)\n",images+2);
    fails+=quality();
    free(img); free(out);
    printf(fails ? "HALATION TEST FAILED\n" : "HALATION TEST OK\n");
    return fails ? 1 : 0;
}

int main(int argc, char **argv)
{
    if (argc==2 && !strcmp(argv[1],"selftest")) return selftest();
    if ((argc==7 || argc==8) && !strcmp(argv[1],"file")) {
        unsigned W=(unsigned)atoi(argv[4]), H=(unsigned)atoi(argv[5]);
        uint32_t *img=malloc((size_t)W*H*2), *out=malloc((size_t)W*H*2);
        FILE *f=fopen(argv[2],"rb");
        if (!f || fread(img,2,(size_t)W*H,f)!=(size_t)W*H) { fprintf(stderr,"read %s\n",argv[2]); return 2; }
        fclose(f);
        unsigned white, ch=run(img,out,W,H,atoi(argv[6]),argc==8 ? atoi(argv[7]):0,&white);
        f=fopen(argv[3],"wb"); fwrite(out,2,(size_t)W*H,f); fclose(f);
        printf("white %u, %u of %u words changed (%.1f%%)\n",white,ch,W*H/2,100.0*ch/(W*H/2));
        return 0;
    }
    fprintf(stderr,"usage: %s selftest | file IN OUT WIDTH ROWS STRENGTH [BLACK_AND_WHITE]\n",argv[0]);
    return 2;
}
