/* GPL-2.0-or-later. EXPERIMENTAL (LC_HWX builds only, not in the product).
 * Hardware-merge lab: two routes LCM9-40 / LCX1-7 never tried, run while the
 * full-res x5 Live View is RUNNING, then again with Live View paused as the
 * reference. Included by fullres-lv.c. Why these two: README.md here.
 *
 * A. DARK route. Canon's pre-processing chain can subtract two RAW14 images
 *    from memory: UNPACK24 (read connection 0) and DSUNPACK (1) -> DARK
 *    (0xC0F08000) -> PACK16 -> WDMAC16 (write connection 16). It does not
 *    use PROC24 (0xC0F0D000) or write connection 1, the two parts of the
 *    max job that produced nothing in Live View. Live View locks neither
 *    PACK16/WDMAC16 (0x5001d/0x5001f) nor connection 16 (LCM39 registry).
 *    DARK is expected to give clip(a - b + S, 0, L). Then:
 *      P   = clip(acc - frame + K, 0, K)      K = 16383
 *      acc = clip(acc - P + K, 0, K) = max(acc, frame)   exactly,
 *    two passes, no third buffer (P replaces the frame). A sum needs one
 *    pass on an inverted accumulator (N = K - acc): N = N - frame + black.
 * B. Canon's max job with its output on ML's memcpy write channel 0x13 (and
 *    0x14-0x16, 0x10). Only channels 0, 3-6 were ever tried; 0x13 is known
 *    to move data at full speed in Live View (edmac_memcpy, lossless RAW).
 *
 * Safety: resources by Canon's non-waiting try-lock only; every channel must
 * be idle before it is configured; DMA targets are our own buffers with
 * guards; every wait has a timeout; a channel that does not go idle after an
 * abort of our own transfer ends the lab with "reboot". Registers written
 * are read from Canon's shadow first and put back at the end. */
#ifndef LIVECOMP_HWX_LAB_H
#define LIVECOMP_HWX_LAB_H
#include "hwx-res.h"
#ifdef LC_HWX_NATIVE
#include "native-max.h"
#endif

#define HWL_PITCH 9240u
#define HWL_WIDTH 5280u
#define HWL_ROWS 32u                 /* rows per DARK job */
#define HWL_PLANE_ROWS 72u           /* 64 rows + 2 x 4 halo rows (native job) */
#define HWL_PLANE (HWL_PLANE_ROWS*HWL_PITCH)
#define HWL_K 0x3FFFu
#define HWL_WR 0x13u                 /* edmac_memcpy's write channel */
#define HWL_RA 40u                   /* read channels of Canon's max job: */
#define HWL_RB 41u                   /* free and working in LV (LCM12-LCX2) */
#define HWL_CONN_A 0u                /* UNPACK24 */
#define HWL_CONN_B 1u                /* DSUNPACK (raw_twk.c) */
#define HWL_CONN_OUT 16u             /* PACK16/WDMAC16 (raw_twk.c) */
#define HWL_TIMEOUT_US 60000u
#define HWL_GUARD 0xA5u

#define DARK_ENB        0xC0F08000u
#define DARK_MODE       0xC0F08004u
#define DARK_SETUP      0xC0F08010u  /* 14-bit offset */
#define DARK_LIMIT      0xC0F08014u  /* 14-bit upper limit */
#define DARK_SAT        0xC0F08018u
#define DSUNPACK_ENB    0xC0F08060u
#define DSUNPACK_MODE   0xC0F08064u
#define UNPACK24_ENB    0xC0F08070u
#define UNPACK24_MODE   0xC0F08074u
#define PACK16_ENB      0xC0F08120u
/* Registers saved before the lab and restored after it. */
enum { G_DS_SEL,G_ISEL,G_ISEL2,G_WISEL,G_DSM,G_DSDM,G_UPM,G_UPDM,G_MODE,G_SETUP,G_LIMIT,G_SAT,
       G_KZA,G_KZB,G_PM,G_PDEFM,G_PILIM,G_PDM,G_N };
static const uint32_t hwl_reg[G_N]={
    0xC0F08104u,0xC0F082D0u,0xC0F0839Cu,0xC0F082D8u,DSUNPACK_MODE,0xC0F08274u,UNPACK24_MODE,0xC0F08260u,
    DARK_MODE,DARK_SETUP,DARK_LIMIT,DARK_SAT,0xC0F082A0u,0xC0F082A4u,0xC0F08124u,0xC0F082B8u,0xC0F085B4u,0xC0F0827Cu};
static uint32_t hwl_saved[G_N];

struct hwl_cfg { uint32_t isel,mode,setup,limit,sat,kz,dm,rflags,wflags; };
#define F2 0x20000000u
#define F4 0x40000000u
#define F8 0x20001000u
#define F16 0x40001000u
#define M0 0x11014u                  /* forum DIGIC 4 dark-frame code */
#define MRES 0xFFFFFFFFu             /* keep the mode Canon left in the register */
static const struct hwl_cfg hwl_cfgs[]={
    /* transfer size: which one completes, and is the data in order? */
    {0,M0,0x400,HWL_K,HWL_K,1,0,F2,F2},{0,M0,0x400,HWL_K,HWL_K,1,0,F4,F4},
    {0,M0,0x400,HWL_K,HWL_K,1,0,F8,F8},{0,M0,0x400,HWL_K,HWL_K,1,0,F16,F16},
    {0,M0,0x400,HWL_K,HWL_K,1,0,F2,F4},{0,M0,0x400,HWL_K,HWL_K,1,0,F4,F2},
    {0,M0,0x400,HWL_K,HWL_K,1,0,F2,F16},{0,M0,0x400,HWL_K,HWL_K,1,0,F16,F2},
    /* offset: how many bits does the subtractor keep? */
    {0,M0,0,HWL_K,HWL_K,1,0,0,0},{0,M0,0x7FF,HWL_K,HWL_K,1,0,0,0},{0,M0,0x1FFF,HWL_K,HWL_K,1,0,0,0},
    {0,M0,0x2000,HWL_K,HWL_K,1,0,0,0},{0,M0,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,M0,0x4000,HWL_K,HWL_K,1,0,0,0},
    {0,M0,0x7FFF,HWL_K,HWL_K,1,0,0,0},
    /* limits, defect marks */
    {0,M0,0x400,0x1000,HWL_K,1,0,0,0},{0,M0,0x3FFF,HWL_K,0,1,0,0,0},{0,M0,0x3FFF,HWL_K,0,3,0,0,0},
    {0,M0,0x3FFF,HWL_K,HWL_K,0,0,0,0},{0,M0,0x3FFF,HWL_K,HWL_K,3,1,0,0},{0,M0,0x3FFF,HWL_K,0,3,1,0,0},
    /* mode bits */
    {0,MRES,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,0,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,1,0x3FFF,HWL_K,HWL_K,1,0,0,0},
    {0,0x10,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,0x14,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,0x1014,0x3FFF,HWL_K,HWL_K,1,0,0,0},
    {0,0x10014,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,0x11010,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,0x11004,0x3FFF,HWL_K,HWL_K,1,0,0,0},
    {0,0x11000,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,0x11015,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,0x11016,0x3FFF,HWL_K,HWL_K,1,0,0,0},
    {0,0x1101C,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,0x11034,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,0x11054,0x3FFF,HWL_K,HWL_K,1,0,0,0},
    {0,0x11094,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,0x11114,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,0x11214,0x3FFF,HWL_K,HWL_K,1,0,0,0},
    {0,0x11414,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,0x11814,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,0x13014,0x3FFF,HWL_K,HWL_K,1,0,0,0},
    {0,0x15014,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,0x19014,0x3FFF,HWL_K,HWL_K,1,0,0,0},{0,0x31014,0x3FFF,HWL_K,HWL_K,1,0,0,0},
    /* PACK16 input selector: is DARK somewhere else on DIGIC 5? */
    {1,M0,0x400,HWL_K,HWL_K,1,0,0,0},{2,M0,0x400,HWL_K,HWL_K,1,0,0,0},{3,M0,0x400,HWL_K,HWL_K,1,0,0,0},
    {5,M0,0x400,HWL_K,HWL_K,1,0,0,0},{6,M0,0x400,HWL_K,HWL_K,1,0,0,0},{7,M0,0x400,HWL_K,HWL_K,1,0,0,0},
    {8,M0,0x400,HWL_K,HWL_K,1,0,0,0},{9,M0,0x400,HWL_K,HWL_K,1,0,0,0},{10,M0,0x400,HWL_K,HWL_K,1,0,0,0},
};
#define HWL_CFGS ((unsigned)COUNT(hwl_cfgs))
#define HWL_FLAG_CFGS 8u
#define HWL_CANDS 8u
static const char *const hwl_cand[HWL_CANDS]={"a-b+S","b-a+S","max","min","a","b","zero","a+b-S"};

struct hwl_run { unsigned rc,us,got,done,state,aborted; };
static struct {
    uint8_t *alloc,*a,*b,*out;       /* uncached planes, 64-byte aligned */
    unsigned unsafe,ready,phase,exact,exact_max,ndone;
    uint32_t rf,wf;                  /* transfer flags picked by the first group */
    int best;                        /* config usable for the two-pass maximum */
    unsigned swap;                   /* 1: DARK gives b - a */
    int one;                         /* config that is a maximum by itself */
    unsigned full_us[2][2],full_bad[2],full_ran[2];
} hwl;
static char hwl_text[40000];static unsigned hwl_n;
/* The core does not export vsnprintf to modules. */
#define hwl_log(...) do { if (hwl_n+512<=sizeof(hwl_text)) { \
    const int n_=snprintf(hwl_text+hwl_n,512,__VA_ARGS__);if (n_>0) hwl_n+=MIN(n_,511); } } while (0)
static void hwl_path(char *p,unsigned size,struct card_info *card,const char *ext)
{ snprintf(p,size,"%s:/DCIM/LIVE/LVHWLAB%d.%s",card->drive_letter,hwl.ready,ext); }
static void hwl_flush(struct card_info *card)
{
    if (!card || ml_shutdown_requested) return;
    char p[48];hwl_path(p,sizeof(p),card,"LOG");
    FILE *f=FIO_CreateFile(p);
    if (!f || f==(void *)-1) return;
    FIO_WriteFile(f,hwl_text,hwl_n);FIO_CloseFile(f);
}
static uint8_t *hwl_uncached(const void *p) { return (uint8_t *)(uintptr_t)(physical(p)|livecomp_camera.cache_alias_mask); }

/* Test images, 8 rows each: a ramp with b=0; b ramp with a=8192; a=b ramp;
 * independent pseudo-random values over the full 14 bits. */
static void hwl_value(unsigned x,unsigned y,unsigned *a,unsigned *b)
{
    const unsigned ramp=(x*3u+y*97u)&HWL_K;
    switch ((y/8u)&3u) {
        case 0: *a=ramp;*b=0;break;
        case 1: *a=8192;*b=ramp;break;
        case 2: *a=ramp;*b=ramp;break;
        default: {
            uint32_t s=(x+1u)*2654435761u+y*40503u;
            s^=s>>15;s*=2246822519u;s^=s>>13;
            *a=s&HWL_K;*b=(s>>16)&HWL_K;
        }
    }
}
static void hwl_fill(void)
{
    for (unsigned y=0;y<HWL_PLANE_ROWS;y++) for (unsigned x=0;x<HWL_WIDTH;x+=8) {
        uint16_t pa[8],pb[8];
        for (unsigned i=0;i<8;i++) { unsigned a,b;hwl_value(x+i,y,&a,&b);pa[i]=(uint16_t)a;pb[i]=(uint16_t)b; }
        lc_raw14_pack((uint16_t *)(void *)(hwl.a+y*HWL_PITCH+x/8*14),pa);
        lc_raw14_pack((uint16_t *)(void *)(hwl.b+y*HWL_PITCH+x/8*14),pb);
    }
}
static unsigned hwl_clip(int v,unsigned limit) { return v<0 ? 0u:(unsigned)v>limit ? limit:(unsigned)v; }

/* ---- one UNPACK24/DSUNPACK -> DARK -> PACK16 job ---- */
static volatile unsigned hwl_cb;
static void hwl_cbr(void *ctx) { hwl_cb|=(unsigned)(uintptr_t)ctx; }
static const uint32_t hwl_ids[]={
    0x20000u|HWL_CONN_OUT,0x30000u|HWL_CONN_A,0x30000u|HWL_CONN_B,0x50002,0x50003,0x50006,0x5001d,0x5001f,0x80000};
static unsigned hwl_lock(uint32_t *handle)
{
    uint32_t ids[COUNT(hwl_ids)+3];
    ids[0]=edmac_channel_to_index(HWL_WR);
    ids[1]=0x10000u|edmac_channel_to_index(HWL_RA);
    ids[2]=0x10000u|edmac_channel_to_index(HWL_RB);
    for (unsigned i=0;i<COUNT(hwl_ids);i++) ids[3+i]=hwl_ids[i];
    return hwx_hold(ids,COUNT(ids),handle);
}
static void hwl_units(unsigned on)
{
    static const uint32_t u[4]={PACK16_ENB,DARK_ENB,DSUNPACK_ENB,UNPACK24_ENB};
    if (on) for (unsigned i=0;i<4;i++) EngDrvOut(u[i],1);
    else for (unsigned i=4;i-->0;) EngDrvOut(u[i],0x80000000u);
}
/* Our own transfer only: the programmed address must still be ours. */
static unsigned hwl_idle(unsigned ch,uint32_t addr,struct hwl_run *r)
{
    if (!edmac_get_state(ch)) return 1;
    if (physical((void *)(uintptr_t)edmac_get_address(ch))!=addr) return 0;
    AbortEDmac(ch);r->aborted++;
    const unsigned t0=(unsigned)get_us_clock();
    while (edmac_get_state(ch) && (unsigned)get_us_clock()-t0<20000u) continue;
    return !edmac_get_state(ch);
}
enum { HR_LOCK=1,HR_BUSY=2,HR_TIMEOUT=4,HR_SHORT=8,HR_STUCK=16,HR_UNLOCK=32 };
/* out = f(a,b), `rows` rows of 5280 packed samples. out may equal a or b. */
static unsigned hwl_job(const struct hwl_cfg *c,const void *a,const void *b,void *out,unsigned rows,unsigned timeout_us,struct hwl_run *r)
{
    memset(r,0,sizeof(*r));
    uint32_t lock;
    if (hwl_lock(&lock)) return r->rc=HR_LOCK;
    if (edmac_get_state(HWL_WR) || edmac_get_state(HWL_RA) || edmac_get_state(HWL_RB)) {
        r->rc=HR_BUSY;if (hwx_release(lock)) { r->rc|=HR_UNLOCK;hwl.unsafe=1; }
        return r->rc;
    }
    const uint32_t rf=c->rflags ? c->rflags:hwl.rf,wf=c->wflags ? c->wflags:hwl.wf;
    hwl_units(0);
    uint32_t v[G_N];
    v[G_DS_SEL]=0;v[G_ISEL]=c->isel;v[G_ISEL2]=0;v[G_WISEL]=0;
    v[G_DSM]=v[G_UPM]=v[G_PM]=0x20;v[G_DSDM]=v[G_UPDM]=v[G_PDM]=c->dm;       /* 0x20: 14 bits */
    v[G_MODE]=c->mode==MRES ? hwl_saved[G_MODE]:c->mode;
    v[G_SETUP]=c->setup;v[G_LIMIT]=c->limit;v[G_SAT]=c->sat;
    v[G_KZA]=c->kz&1u;v[G_KZB]=c->kz>>1;v[G_PDEFM]=1;v[G_PILIM]=HWL_K;
    for (unsigned i=0;i<G_N;i++) EngDrvOut(hwl_reg[i],v[i]);
    const uint32_t pa=physical(a),pb=physical(b),po=physical(out),bytes=rows*HWL_PITCH;
    struct edmac_info info={0};info.xb=HWL_PITCH;info.yb=rows-1;
    hwl_cb=0;
    RegisterEDmacCompleteCBR(HWL_WR,hwl_cbr,(void *)1);
    RegisterEDmacCompleteCBR(HWL_RA,hwl_cbr,(void *)2);
    RegisterEDmacCompleteCBR(HWL_RB,hwl_cbr,(void *)4);
    ConnectWriteEDmac(HWL_WR,HWL_CONN_OUT);
    ConnectReadEDmac(HWL_RA,HWL_CONN_A);
    ConnectReadEDmac(HWL_RB,HWL_CONN_B);
    SetEDmac(HWL_WR,(void *)(uintptr_t)po,&info,wf);
    SetEDmac(HWL_RA,(void *)(uintptr_t)pa,&info,rf);
    SetEDmac(HWL_RB,(void *)(uintptr_t)pb,&info,rf);
    const unsigned t0=(unsigned)get_us_clock();
    StartEDmac(HWL_WR,0);
    hwl_units(1);
    StartEDmac(HWL_RA,2);
    StartEDmac(HWL_RB,2);
    while (!(hwl_cb&1u)) {
        const unsigned el=(unsigned)get_us_clock()-t0;
        if (el>timeout_us) break;
        if (el>3000u) msleep(1);
    }
    r->us=(unsigned)get_us_clock()-t0;r->done=hwl_cb;
    r->state=edmac_get_state(HWL_WR)|edmac_get_state(HWL_RA)<<4|edmac_get_state(HWL_RB)<<8;
    r->got=physical((void *)(uintptr_t)edmac_get_pointer(HWL_WR))-po;
    if (!(r->done&1u)) r->rc|=HR_TIMEOUT;
    if (r->got!=bytes) r->rc|=HR_SHORT;
    hwl_units(0);
    /* All three, whatever the first answers. */
    const unsigned i0=hwl_idle(HWL_RA,pa,r),i1=hwl_idle(HWL_RB,pb,r),i2=hwl_idle(HWL_WR,po,r);
    UnregisterEDmacCompleteCBR(HWL_WR);
    UnregisterEDmacCompleteCBR(HWL_RA);
    UnregisterEDmacCompleteCBR(HWL_RB);
    if (!i0 || !i1 || !i2) { r->rc|=HR_STUCK;hwl.unsafe=1;return r->rc; }   /* keep the lock */
    if (hwx_release(lock)) { r->rc|=HR_UNLOCK;hwl.unsafe=1; }
    return r->rc;
}
/* Fraction (permille) of the 4 x 5280 checked samples that equal each
 * candidate; *sa: the output where a = b (row 16, mid-width) = the offset
 * the hardware really applied. */
static void hwl_classify(const struct hwl_cfg *c,unsigned hit[HWL_CANDS],unsigned *sa)
{
    unsigned n=0,eq[HWL_CANDS]={0};
    for (unsigned y=0;y<HWL_ROWS;y+=8) for (unsigned x=0;x<HWL_WIDTH;x+=8) {
        uint16_t o[8];
        lc_raw14_unpack((const uint16_t *)(void *)(hwl.out+y*HWL_PITCH+x/8*14),o);
        for (unsigned i=0;i<8;i++,n++) {
            unsigned a,b;hwl_value(x+i,y,&a,&b);
            const int d=(int)a-(int)b,s=(int)c->setup;
            const unsigned v[HWL_CANDS]={hwl_clip(d+s,c->limit),hwl_clip(s-d,c->limit),a>b ? a:b,a<b ? a:b,a,b,0,
                hwl_clip((int)(a+b)-s,c->limit)};
            for (unsigned k=0;k<HWL_CANDS;k++) eq[k]+=o[i]==v[k];
            if (y==16 && x+i==HWL_WIDTH/2) *sa=o[i];
        }
    }
    for (unsigned k=0;k<HWL_CANDS;k++) hit[k]=eq[k]==n ? 1000u:MIN(999u,eq[k]*1000u/n);
}
/* DARK sweep. Raw output rows 0, 8, 16, 24 of every job go to the BIN file
 * (36,960 bytes per config, in order) for analysis on the computer. */
static void hwl_sweep(struct card_info *card)
{
    char p[48];hwl_path(p,sizeof(p),card,hwl.phase ? "BNP":"BNL");
    FILE *bin=FIO_CreateFile(p);
    if (bin==(void *)-1) bin=NULL;
    static char line[48];
    unsigned best_flags=0;
    hwl.rf=hwl.wf=F2;hwl.best=hwl.one=-1;hwl.exact=hwl.ndone=0;
    hwl_log("cfg isel mode setup limit sat kz dm rflags wflags | rc us bytes done state aborts | out(a=b) | permille equal to");
    for (unsigned k=0;k<HWL_CANDS;k++) hwl_log(" %s",hwl_cand[k]);
    hwl_log("\n");
    for (unsigned i=0;i<HWL_CFGS && !hwl.unsafe && !ml_shutdown_requested;i++) {
        const struct hwl_cfg *c=&hwl_cfgs[i];
        snprintf(line,sizeof(line),"HW lab A (%s): %d/%d",hwl.phase ? "paused":"LV on",i+1,HWL_CFGS);
        show_text(line);
        memset(hwl.out,HWL_GUARD,HWL_PLANE);
        struct hwl_run r;
        hwl_job(c,hwl.a,hwl.b,hwl.out,HWL_ROWS,HWL_TIMEOUT_US,&r);
        unsigned hit[HWL_CANDS],sa=0,over=0;
        hwl_classify(c,hit,&sa);
        for (unsigned k=0;k<64;k++) over|=hwl.out[HWL_ROWS*HWL_PITCH+k]!=HWL_GUARD;
        hwl_log("%d %x %x %x %x %x %d %d %x %x | %x %d %d %x %x %d | %d |",i,c->isel,c->mode,c->setup,c->limit,c->sat,c->kz,c->dm,
            c->rflags ? c->rflags:hwl.rf,c->wflags ? c->wflags:hwl.wf,r.rc,r.us,r.got,r.done,r.state,r.aborted,sa);
        for (unsigned k=0;k<HWL_CANDS;k++) hwl_log(" %d",hit[k]);
        hwl_log(over ? " OVERRUN\n":"\n");
        if (bin) for (unsigned y=0;y<HWL_ROWS;y+=8) FIO_WriteFile(bin,hwl.out+y*HWL_PITCH,HWL_PITCH);
        const unsigned good=!r.rc && !over;
        hwl.ndone+=good;
        if (good && (hit[0]==1000 || hit[1]==1000)) hwl.exact++;
        /* Later groups use the transfer size that matched best. */
        if (i<HWL_FLAG_CFGS && good && MAX(hit[0],hit[1])>best_flags) { best_flags=MAX(hit[0],hit[1]);hwl.rf=c->rflags;hwl.wf=c->wflags; }
        if (good && hwl.best<0 && c->setup==HWL_K && c->limit==HWL_K && (hit[0]==1000 || hit[1]==1000)) { hwl.best=(int)i;hwl.swap=hit[0]!=1000; }
        if (good && hwl.one<0 && hit[2]==1000) hwl.one=(int)i;
        if (i%8==7) hwl_flush(card);
    }
    if (bin) FIO_CloseFile(bin);
    hwl_log("Completed %d/%d, exact subtraction %d, two-pass config %d swap %d, one-pass max config %d, flags %x/%x\n",
        hwl.ndone,HWL_CFGS,hwl.exact,hwl.best,hwl.swap,hwl.one,hwl.rf,hwl.wf);
    hwl_flush(card);
}
/* acc = max(acc, frame) with the configuration the sweep found. The frame
 * buffer is used as scratch. us[0], us[1]: time of each pass. */
static unsigned hwl_max(void *acc,void *frame,unsigned rows,unsigned us[2])
{
    struct hwl_run r;us[0]=us[1]=0;
    if (hwl.one>=0) {
        const unsigned e=hwl_job(&hwl_cfgs[hwl.one],acc,frame,acc,rows,1000000u,&r);
        us[0]=r.us;return e;
    }
    const struct hwl_cfg *c=&hwl_cfgs[hwl.best];
    unsigned e=hwl_job(c,hwl.swap ? frame:acc,hwl.swap ? acc:frame,frame,rows,1000000u,&r);
    us[0]=r.us;
    if (e) return e;
    e=hwl_job(c,hwl.swap ? frame:acc,hwl.swap ? acc:frame,acc,rows,1000000u,&r);
    us[1]=r.us;return e;
}
/* 16 blocks of 4 rows of the whole frame, checked against the CPU maximum. */
#define HWL_BLOCKS 16u
#define HWL_BROWS 4u
#define HWL_BBYTES (HWL_BLOCKS*HWL_BROWS*HWL_PITCH)
static void hwl_blocks(uint8_t *dst,const uint8_t *src,unsigned height)
{
    for (unsigned k=0;k<HWL_BLOCKS;k++)
        memcpy(dst+k*HWL_BROWS*HWL_PITCH,src+(height-HWL_BROWS)*k/(HWL_BLOCKS-1)*HWL_PITCH,HWL_BROWS*HWL_PITCH);
}
static unsigned hwl_blocks_bad(const uint8_t *a,const uint8_t *b,const uint8_t *o)
{
    unsigned bad=0;
    for (unsigned k=0;k<HWL_BBYTES;k+=14) {
        uint16_t x[8],y[8],z[8];
        lc_raw14_unpack((const uint16_t *)(const void *)(a+k),x);
        lc_raw14_unpack((const uint16_t *)(const void *)(b+k),y);
        lc_raw14_unpack((const uint16_t *)(const void *)(o+k),z);
        for (unsigned i=0;i<8;i++) bad+=z[i]!=(x[i]>y[i] ? x[i]:y[i]);
    }
    return bad;
}
/* Whole 32 MB frames: cap holds a real frame (last warm-up capture), acc
 * gets the same frame shifted by 2 rows and 8 columns: real noise, different
 * at every pixel. */
static void hwl_full(const struct frlv_result *r,uint8_t *cap,uint8_t *acc)
{
    const unsigned p=hwl.phase;
    if ((hwl.best<0 && hwl.one<0) || hwl.unsafe || r->pitch!=HWL_PITCH) return;
    uint8_t *save=fio_malloc(3*HWL_BBYTES);
    if (!save) { hwl_log("Full frame: no memory\n");return; }
    show_text("HW lab A: full frame");
    uint8_t *ucap=hwl_uncached(cap),*uacc=hwl_uncached(acc);
    memcpy(uacc,ucap+2*HWL_PITCH+14,r->bytes-2*HWL_PITCH-14);
    sync_caches();
    hwl_blocks(save,uacc,r->height);hwl_blocks(save+HWL_BBYTES,ucap,r->height);
    const unsigned e=hwl_max(uacc,ucap,r->height,hwl.full_us[p]);
    if (!hwl.unsafe) {
        hwl_blocks(save+2*HWL_BBYTES,uacc,r->height);
        hwl.full_bad[p]=hwl_blocks_bad(save,save+HWL_BBYTES,save+2*HWL_BBYTES)+(e ? 1u:0u);
        hwl.full_ran[p]=1;
    }
    hwl_log("Full frame %d rows: rc %x, passes %d + %d us, wrong samples %d of %d\n",r->height,e,hwl.full_us[p][0],hwl.full_us[p][1],
        hwl.full_bad[p],HWL_BLOCKS*HWL_BROWS*HWL_WIDTH);
    fio_free(save);
}
#ifdef LC_HWX_NATIVE
/* B: Canon's max job (native-max.c), 64 rows, then a whole frame. */
static void hwl_native(struct card_info *card,const struct frlv_result *r,uint8_t *cap,uint8_t *acc)
{
    static uint32_t *geometry;
    if (!geometry) geometry=fio_malloc(128);
    const unsigned pe=geometry ? lc_native_engine_prepare((uint32_t *)(((uintptr_t)geometry+63)&~63u)):999u;
    if (pe) { hwl_log("Native: prepare %x\n",pe);return; }
    /* Paused: channel 5 first, the reference that worked in LCM27-40. */
    static const uint8_t chans[2][6]={{0x13,0x14,0x15,0x16,0x10,0},{5,0x13,0x14,0x15,0x16,0}};
    static char line[48];
    struct lc_native_engine_result res;
    int ok=-1;
    hwl_log("Native max: ch reason lock setup wait us done_a done_b done_out out_bytes aborted safe wrong(of 64 rows)\n");
    for (unsigned i=0;i<6 && chans[hwl.phase][i] && !hwl.unsafe;i++) {
        const unsigned ch=chans[hwl.phase][i];
        snprintf(line,sizeof(line),"HW lab B (%s): channel %d",hwl.phase ? "paused":"LV on",ch);show_text(line);
        memset(hwl.out,HWL_GUARD,HWL_PLANE);
        struct lc_native_plane a={(uint32_t)(uintptr_t)hwl.a,HWL_PLANE,(uint32_t)(uintptr_t)hwl.a+4*HWL_PITCH,HWL_WIDTH,64,HWL_PITCH},b=a,o=a;
        b.storage=(uint32_t)(uintptr_t)hwl.b;b.pixels=b.storage+4*HWL_PITCH;
        o.storage=(uint32_t)(uintptr_t)hwl.out;o.pixels=o.storage+4*HWL_PITCH;
        lc_native_set_wait_ms(200);
        const unsigned reason=lc_native_engine_max_ch(&a,&b,&o,&res,ch);
        unsigned bad=0;
        for (unsigned y=4;y<68;y++) for (unsigned x=0;x<HWL_WIDTH;x+=8) {
            uint16_t v[8];lc_raw14_unpack((const uint16_t *)(void *)(hwl.out+y*HWL_PITCH+x/8*14),v);
            for (unsigned k=0;k<8;k++) { unsigned va,vb;hwl_value(x+k,y,&va,&vb);bad+=v[k]!=(va>vb ? va:vb); }
        }
        hwl_log("%x %x %x %x %x %d %d %d %d %d %d %d %d\n",ch,reason,res.lock,res.setup,res.wait,res.elapsed_us,
            res.completed[0],res.completed[1],res.completed[2],res.after_wait[11]-res.after_wait[10],res.aborted,res.resume_safe,bad);
        if (!res.resume_safe) hwl.unsafe=1;
        /* Values near 0 are not plain numbers to this engine (LCM28), so
         * "it writes everything" counts, exactness is judged from the log. */
        if (!reason && ok<0) ok=(int)ch;
        hwl_flush(card);
    }
    if (ok>=0 && !hwl.unsafe && r->pitch==HWL_PITCH && r->height==3506) {
        const unsigned p=hwl.phase,rows[2]={1754,1744};
        uint8_t *save=fio_malloc(3*HWL_BBYTES),*ucap=hwl_uncached(cap),*uacc=hwl_uncached(acc);
        if (save) {
            show_text("HW lab B: full frame");
            memcpy(uacc,ucap+2*HWL_PITCH+14,r->bytes-2*HWL_PITCH-14);sync_caches();
            hwl_blocks(save,uacc+4*HWL_PITCH,3498);hwl_blocks(save+HWL_BBYTES,ucap+4*HWL_PITCH,3498);
            unsigned y=4,e=0;
            for (unsigned k=0;k<2 && !e;k++) {
                struct lc_native_plane a={(uint32_t)(uintptr_t)uacc,r->bytes,(uint32_t)(uintptr_t)uacc+y*HWL_PITCH,HWL_WIDTH,rows[k],HWL_PITCH},b=a;
                b.storage=(uint32_t)(uintptr_t)ucap;b.pixels=b.storage+y*HWL_PITCH;
                lc_native_set_wait_ms(600);
                e=lc_native_engine_max_ch(&a,&b,&b,&res,(unsigned)ok);
                hwl.full_us[p][k]=res.elapsed_us;y+=rows[k];
                if (!res.resume_safe) hwl.unsafe=1;
            }
            if (!hwl.unsafe) {
                hwl_blocks(save+2*HWL_BBYTES,ucap+4*HWL_PITCH,3498);
                hwl.full_bad[p]=hwl_blocks_bad(save,save+HWL_BBYTES,save+2*HWL_BBYTES)+(e ? 1u:0u);hwl.full_ran[p]=1;
            }
            hwl_log("Native full frame ch %x: reason %x, bands %d + %d us, wrong samples %d of %d\n",ok,e,hwl.full_us[p][0],hwl.full_us[p][1],
                hwl.full_bad[p],HWL_BLOCKS*HWL_BROWS*HWL_WIDTH);
            fio_free(save);
        }
    }
    if (!hwl.unsafe && lc_native_engine_close()) hwl.unsafe=1;
}
#endif
/* lab: 1 = A, 2 = B. phase 0: x5 full-res Live View running at 3 fps;
 * phase 1: Live View paused by the caller. Returns 1 if DMA is uncertain. */
static unsigned hwl_phase(struct card_info *card,unsigned lab,unsigned phase,const struct frlv_result *r,uint8_t *cap,uint8_t *acc)
{
    if (!phase) {
        uint8_t *keep=hwl.alloc;                         /* never freed: a stuck DMA may own it */
        memset(&hwl,0,sizeof(hwl));hwl.alloc=keep;hwl.ready=lab;hwl_n=0;
        hwl_log(LIVECOMP_BUILD_ID "\nHardware-merge lab %s\n",lab==2 ? "B: max job on other channels":"A: DARK subtract route");
        if (!hwl.alloc) hwl.alloc=fio_malloc(3*(HWL_PLANE+128)+64);
        if (!hwl.alloc) { hwl_log("No memory\n");hwl_flush(card);return 0; }
        uint8_t *p=hwl_uncached((void *)(((uintptr_t)hwl.alloc+63)&~(uintptr_t)63));
        hwl.a=p;hwl.b=p+((HWL_PLANE+127)&~63u);hwl.out=hwl.b+((HWL_PLANE+127)&~63u);
        hwl_fill();
        sync_caches();
    }
    if (!hwl.alloc || hwl.unsafe) return hwl.unsafe;
    hwl.phase=phase;
    hwl_log("\n== %s ==\nShadow (nonzero) before:",phase ? "Live View paused":"Live View running, x5 full-res, 3 fps");
    for (unsigned a=0xC0F08000u;a<0xC0F08600u;a+=4) { const uint32_t v=shamem_read(a);if (v) hwl_log(" %x=%x",a&0xFFFFu,v); }
    for (unsigned a=0xC0F0D000u;a<0xC0F0D100u;a+=4) { const uint32_t v=shamem_read(a);if (v) hwl_log(" %x=%x",a&0xFFFFu,v); }
    static uint32_t ids[256],st[256];                    /* who holds what, if a lock is refused */
    const unsigned nr=hwx_resource_list(ids,st,256);
    hwl_log("\nLocked resources (of %d):",nr);
    for (unsigned i=0;i<nr;i++) if (st[i]) hwl_log(" %x",ids[i]);
    hwl_log("\n");hwl_flush(card);
    if (lab==2) {
#ifdef LC_HWX_NATIVE
        hwl_native(card,r,cap,acc);
#endif
    } else {
        /* A unit Canon has started belongs to the running path: hands off. */
        const uint32_t e[4]={shamem_read(PACK16_ENB),shamem_read(DARK_ENB),shamem_read(DSUNPACK_ENB),shamem_read(UNPACK24_ENB)};
        if (e[0]==1 || e[1]==1 || e[2]==1 || e[3]==1) hwl_log("Refused: units in use %x %x %x %x\n",e[0],e[1],e[2],e[3]);
        else {
            for (unsigned i=0;i<G_N;i++) hwl_saved[i]=shamem_read(hwl_reg[i]);
            hwl_sweep(card);
            hwl_full(r,cap,acc);
            uint32_t lock;                               /* units powered while restoring */
            if (!hwl.unsafe && !hwl_lock(&lock)) {
                for (unsigned i=0;i<G_N;i++) EngDrvOut(hwl_reg[i],hwl_saved[i]);
                if (hwx_release(lock)) hwl.unsafe=1;
            }
        }
    }
    hwl_log("Unsafe: %d\n",hwl.unsafe);hwl_flush(card);
    return hwl.unsafe;
}
/* One line for the screen. */
static const char *hwl_summary(void)
{
    static char s[96];
    const unsigned t0=(hwl.full_us[0][0]+hwl.full_us[0][1])/1000u,t1=(hwl.full_us[1][0]+hwl.full_us[1][1])/1000u;
    snprintf(s,sizeof(s),"HW lab %s: LV %s %d ms, paused %s %d ms",hwl.ready==2 ? "B":"A",
        !hwl.full_ran[0] ? "no merge":hwl.full_bad[0] ? "WRONG":"MERGE OK",t0,!hwl.full_ran[1] ? "no merge":hwl.full_bad[1] ? "WRONG":"OK",t1);
    return s;
}
#endif
