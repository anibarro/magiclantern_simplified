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

struct hwl_run { unsigned rc,us,got,done,state,aborted,g0,g1,vds; };
/* Lab C (LCX9): when and how a job starts relative to the vsync, where its
 * output goes. NULL in hwl.sync = the plain job of lab A. */
struct hwl_sync {
    uint8_t vds;                     /* vsyncs to wait between arming and starting the reads */
    uint8_t delay_ms;                /* then this long after the last vsync */
    uint8_t late;                    /* 1: registers before that wait, unit enables after it */
    uint8_t noreset;                 /* 1: do not reset the units before use */
    uint8_t ccdsel;                  /* 0xC0F08100 during the job */
    uint8_t apply;                   /* 1: 0xC0F06000=1 after arming (what ML's FPS code does in LV) */
    uint8_t quiet;                   /* 1: Live View's own pre-processing units reset during the job */
    uint8_t drvlv;                   /* 1: unit enables through EngDrvOutLV */
    uint8_t mask;                    /* reads to start: 1 = a, 2 = b */
    uint8_t slurp;                   /* 1: output through the RAW slurp (channel 0x12, connection 0) */
    uint8_t rawtype;                 /* 0xC0F37014 for the slurp route */
};
struct hwe_stop;
static struct {
    uint8_t *alloc,*a,*b,*out;       /* uncached planes, 64-byte aligned */
    unsigned unsafe,ready,phase,exact,exact_max,ndone;
    uint32_t rf,wf;                  /* transfer flags picked by the first group */
    int best;                        /* config usable for the two-pass maximum */
    unsigned swap;                   /* 1: DARK gives b - a */
    int one;                         /* config that is a maximum by itself */
    unsigned full_us[2][2],full_bad[2],full_ran[2];
    const struct hwl_sync *sync;     /* lab C */
    const struct hwl_cfg *max_cfg;   /* lab C: the one-pass maximum */
    const struct hwe_stop *stop;     /* lab E: applied from just before the reads to the end of the job */
    uint32_t stuck;                  /* the lock kept by a job whose channels did not go idle */
    unsigned lv_ok,partial;          /* lab C: exact jobs / jobs with any output in Live View */
} hwl;
static char hwl_text[64000];static unsigned hwl_n;
/* The core does not export vsnprintf to modules. */
#define hwl_log(...) do { if (hwl_n+512<=sizeof(hwl_text)) { \
    const int n_=snprintf(hwl_text+hwl_n,512,__VA_ARGS__);if (n_>0) hwl_n+=MIN(n_,511); } } while (0)
static void hwl_path(char *p,unsigned size,struct card_info *card,const char *ext)
{ snprintf(p,size,hwl.ready<10 ? "%s:/DCIM/LIVE/LVHWLAB%d.%s":"%s:/DCIM/LIVE/LVHWLA%d.%s",card->drive_letter,hwl.ready,ext); }   /* 8.3 names */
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

/* ---- Labs E to G: registers changed for the length of a job ---- */
/* Timing generator words (0xC0F06004-0xC0F07FFC) that are not zero: the clock
 * bit 0 of 0xC0F01000 resets that block, so they have to be written again. */
#define HWF_TG_MAX 400u
static uint16_t hwf_reg[HWF_TG_MAX];static uint32_t hwf_val[HWF_TG_MAX];static unsigned hwf_n;
static unsigned hwf_snapshot(void)
{
    hwf_n=0;
    for (unsigned a=0x6004u;a<0x8000u && hwf_n<HWF_TG_MAX;a+=4) {
        const uint32_t v=shamem_read(0xC0F00000u+a);
        if (v) { hwf_reg[hwf_n]=(uint16_t)a;hwf_val[hwf_n++]=v; }
    }
    return hwf_n;
}
/* Everything but the two enables, then: 1 = enables, latch; 2 = the enables
 * off first, latch, 10 ms, enables, latch. */
static void hwf_replay(unsigned kind)
{
    if (kind==2) { EngDrvOut(0xC0F07000u,0);EngDrvOut(0xC0F06004u,0); }
    for (unsigned i=0;i<hwf_n;i++) if (hwf_reg[i]!=0x6004u && hwf_reg[i]!=0x7000u) EngDrvOut(0xC0F00000u+hwf_reg[i],hwf_val[i]);
    if (kind==2) { EngDrvOut(0xC0F06000u,1);msleep(10); }
    EngDrvOut(0xC0F06004u,1);
    EngDrvOut(0xC0F07000u,1);
    EngDrvOut(0xC0F06000u,1);
}
struct hwe_stop {
    const char *name;
    uint8_t replay;                  /* hwf_replay() after the registers are back */
    uint8_t n;                       /* registers */
    uint8_t clear;                   /* 1: val = bits to clear; 0: val = value to write */
    struct { uint32_t reg,val; } r[4];
};
static uint32_t hwe_was[4];
static void hwe_set(const struct hwe_stop *q,unsigned on)
{
    if (on) for (unsigned i=0;i<q->n;i++) {
        const uint32_t v=hwe_was[i]=shamem_read(q->r[i].reg);
        EngDrvOut(q->r[i].reg,q->clear ? v&~q->r[i].val:q->r[i].val);
    } else for (unsigned i=q->n;i-->0;) {
        /* Bits: only ours come back, Canon may have changed others meanwhile. */
        const uint32_t v=shamem_read(q->r[i].reg);
        EngDrvOut(q->r[i].reg,q->clear ? v|(hwe_was[i]&q->r[i].val):hwe_was[i]);
    }
    if (!on && q->replay) {
        const unsigned t0=(unsigned)get_us_clock();
        while ((unsigned)get_us_clock()-t0<200u) continue;       /* the clock is back: let it settle */
        hwf_replay(q->replay);
    }
}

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
    const unsigned first=hwl.sync && hwl.sync->slurp;             /* slurp route: PACK16 stays out */
    if (on) for (unsigned i=first;i<4;i++) { if (hwl.sync && hwl.sync->drvlv) EngDrvOutLV(u[i],1); else EngDrvOut(u[i],1); }
    else for (unsigned i=4;i-->0;) EngDrvOut(u[i],0x80000000u);
}
/* The pre-processing units Live View keeps started: SHAD, PACK32, DEFM, HIV,
 * RSHD. Reset them only between two readouts, then start them again. */
static void hwl_quiet(unsigned on)
{
    static const uint32_t u[5]={0xC0F08020u,0xC0F08090u,0xC0F08130u,0xC0F08180u,0xC0F08540u};
    static uint32_t was[5];
    for (unsigned i=0;i<5;i++) {
        if (on) { was[i]=shamem_read(u[i]);if (was[i]==1) EngDrvOut(u[i],0x80000000u); }
        else if (was[i]==1) EngDrvOut(u[i],1);
    }
}
/* Wait for n vsyncs (bounded), then until ms after the last one. */
static void hwl_wait_vd(unsigned n,unsigned ms)
{
    const unsigned v=vsyncs,t0=(unsigned)get_us_clock();
    while (vsyncs-v<n && (unsigned)get_us_clock()-t0<1500000u) msleep(1);
    while ((unsigned)get_us_clock()-last_vsync_us<ms*1000u && (unsigned)get_us_clock()-t0<2500000u) msleep(1);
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
    static const struct hwl_sync plain={.mask=3};
    const struct hwl_sync *const y=hwl.sync ? hwl.sync:&plain;
    const unsigned wr=y->slurp ? raw_write_chan:HWL_WR;
    uint32_t lock;
    if (hwl_lock(&lock)) return r->rc=HR_LOCK;
    if (edmac_get_state(wr) || edmac_get_state(HWL_RA) || edmac_get_state(HWL_RB)) {
        r->rc=HR_BUSY;if (hwx_release(lock)) { r->rc|=HR_UNLOCK;hwl.unsafe=1; }
        return r->rc;
    }
    const uint32_t rf=c->rflags ? c->rflags:hwl.rf,wf=c->wflags ? c->wflags:hwl.wf;
    if (!y->noreset) hwl_units(0);
    uint32_t v[G_N];
    v[G_DS_SEL]=0;v[G_ISEL]=c->isel;v[G_ISEL2]=0;v[G_WISEL]=0;
    v[G_DSM]=v[G_UPM]=v[G_PM]=0x20;v[G_DSDM]=v[G_UPDM]=v[G_PDM]=c->dm;       /* 0x20: 14 bits */
    v[G_MODE]=c->mode==MRES ? hwl_saved[G_MODE]:c->mode;
    v[G_SETUP]=c->setup;v[G_LIMIT]=c->limit;v[G_SAT]=c->sat;
    v[G_KZA]=c->kz&1u;v[G_KZB]=c->kz>>1;v[G_PDEFM]=1;v[G_PILIM]=HWL_K;
    for (unsigned i=0;i<G_N;i++) EngDrvOut(hwl_reg[i],v[i]);
    const uint32_t ccd0=shamem_read(0xC0F08100u);
    if (y->ccdsel) EngDrvOut(0xC0F08100u,y->ccdsel);
    if (y->slurp) EngDrvOut(FRLV_RAW_TYPE_REG,y->rawtype);
    const uint32_t pa=physical(a),pb=physical(b),po=physical(out),bytes=rows*HWL_PITCH;
    struct edmac_info info={0};info.xb=HWL_PITCH;info.yb=rows-1;
    hwl_cb=0;
    RegisterEDmacCompleteCBR(wr,hwl_cbr,(void *)1);
    RegisterEDmacCompleteCBR(HWL_RA,hwl_cbr,(void *)2);
    RegisterEDmacCompleteCBR(HWL_RB,hwl_cbr,(void *)4);
    ConnectWriteEDmac(wr,y->slurp ? 0:HWL_CONN_OUT);
    ConnectReadEDmac(HWL_RA,HWL_CONN_A);
    ConnectReadEDmac(HWL_RB,HWL_CONN_B);
    SetEDmac(wr,(void *)(uintptr_t)po,&info,wf);
    SetEDmac(HWL_RA,(void *)(uintptr_t)pa,&info,rf);
    SetEDmac(HWL_RB,(void *)(uintptr_t)pb,&info,rf);
    if (y->quiet) hwl_quiet(1);
    const unsigned v0=vsyncs;
    unsigned t0=(unsigned)get_us_clock();
    StartEDmac(wr,0);
    if (!y->late) hwl_units(1);
    if (y->apply) EngDrvOutLV(0xC0F06000,1);
    if (y->vds) {
        hwl_wait_vd(y->vds,y->delay_ms);
        r->g0=physical((void *)(uintptr_t)edmac_get_pointer(wr))-po;   /* written before any input */
        t0=(unsigned)get_us_clock();
    }
    if (y->late) hwl_units(1);
    if (hwl.stop) { hwe_set(hwl.stop,1);t0=(unsigned)get_us_clock(); }
    if (y->mask&1u) StartEDmac(HWL_RA,2);
    if (y->mask&2u) StartEDmac(HWL_RB,2);
    while (!(hwl_cb&1u)) {
        const unsigned el=(unsigned)get_us_clock()-t0;
        if (el>timeout_us) break;
        if (!r->g1 && el>5000u) r->g1=physical((void *)(uintptr_t)edmac_get_pointer(wr))-po;
        if (el>3000u) msleep(1);
    }
    if (hwl.stop) hwe_set(hwl.stop,0);
    r->vds=vsyncs-v0;
    r->us=(unsigned)get_us_clock()-t0;r->done=hwl_cb;
    r->state=edmac_get_state(wr)|edmac_get_state(HWL_RA)<<4|edmac_get_state(HWL_RB)<<8;
    r->got=physical((void *)(uintptr_t)edmac_get_pointer(wr))-po;
    if (!(r->done&1u)) r->rc|=HR_TIMEOUT;
    if (r->got!=bytes) r->rc|=HR_SHORT;
    hwl_units(0);
    if (y->quiet) hwl_quiet(0);
    if (y->ccdsel) EngDrvOut(0xC0F08100u,ccd0);
    if (y->slurp) EngDrvOut(FRLV_RAW_TYPE_REG,FRLV_RAW_TYPE);
    /* All three, whatever the first answers. */
    const unsigned i0=hwl_idle(HWL_RA,pa,r),i1=hwl_idle(HWL_RB,pb,r),i2=hwl_idle(wr,po,r);
    UnregisterEDmacCompleteCBR(wr);
    UnregisterEDmacCompleteCBR(HWL_RA);
    UnregisterEDmacCompleteCBR(HWL_RB);
    if (!i0 || !i1 || !i2) { r->rc|=HR_STUCK;hwl.unsafe=1;hwl.stuck=lock;return r->rc; }   /* keep the lock */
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
        const unsigned e=hwl_job(hwl.max_cfg ? hwl.max_cfg:&hwl_cfgs[hwl.one],acc,frame,acc,rows,1000000u,&r);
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
/* ---- Lab C (LCX9): start the job in step with Live View's vsync ----
 * LCX8 on the camera (tests/livecomp/LCX8-camera), Live View paused, one pass
 * of 32 rows in 1.15 ms, signed 14-bit offset S, exact with KZMK_SAV = 0:
 *   mode 0x11014: clip(a - b + S)     mode 0x01014: clip(a + b + S)
 *   mode 0x31014: max(a + S, b)       (Canon's max job uses this mode, S = 0)
 * With Live View running the inputs are swallowed and nothing is written.
 * Every in-LV job so far started its reads right after writing the registers.
 * LCX2 saw output only at vsyncs, so the units may take over their settings at
 * the vsync, too late for inputs that are long gone. Not tried before: arm,
 * let a vsync pass, then start the reads. Also: RAW slurp as the output (it
 * works in Live View; its source selector 0xC0F37014 has other taps). */
#define HWC_MAX 0x31014u
#define HWC_SUM 0x01014u
#define HWC_SUB 0x11014u
#define HWC_CFG(m,s) {0,m,s,HWL_K,HWL_K,0,0,F2,F2}
static const struct hwl_cfg hwc_cfg[3]={HWC_CFG(HWC_MAX,0),HWC_CFG(HWC_SUM,0x3800u),HWC_CFG(HWC_SUB,0x800u)};
static const char *const hwc_op[3]={"max(a,b)","a+b-2048","a-b+2048"};
static unsigned hwc_expect(unsigned op,unsigned a,unsigned b)
{
    return op==0 ? (a>b ? a:b):op==1 ? hwl_clip((int)(a+b)-2048,HWL_K):hwl_clip((int)a-(int)b+2048,HWL_K);
}
static const struct hwl_sync hwc_sync[]={
    /* vds,delay,late,noreset,ccdsel,apply,quiet,drvlv,mask,slurp,rawtype */
    {0,0,0,0,0,0,0,0,3,0,0},                             /* control: as in lab A */
    {1,1,0,0,0,0,0,0,3,0,0},{1,20,0,0,0,0,0,0,3,0,0},{1,100,0,0,0,0,0,0,3,0,0},{1,200,0,0,0,0,0,0,3,0,0},
    {2,1,0,0,0,0,0,0,3,0,0},{2,200,0,0,0,0,0,0,3,0,0},{3,200,0,0,0,0,0,0,3,0,0},
    {1,1,1,0,0,0,0,0,3,0,0},{1,200,1,0,0,0,0,0,3,0,0},{2,200,1,0,0,0,0,0,3,0,0},
    {0,0,0,1,0,0,0,0,3,0,0},{1,1,0,1,0,0,0,0,3,0,0},{1,200,0,1,0,0,0,0,3,0,0},
    {0,0,0,0,0,1,0,0,3,0,0},{1,1,0,0,0,1,0,0,3,0,0},{1,200,0,0,0,1,0,0,3,0,0},
    {0,0,0,0,0,0,0,1,3,0,0},{1,1,0,0,0,0,0,1,3,0,0},{1,200,0,0,0,0,0,1,3,0,0},
    {0,0,0,0,1,0,0,0,3,0,0},{0,0,0,0,2,0,0,0,3,0,0},{0,0,0,0,3,0,0,0,3,0,0},
    {1,200,0,0,1,0,0,0,3,0,0},{1,200,0,0,2,0,0,0,3,0,0},{1,200,0,0,3,0,0,0,3,0,0},
    /* does the sensor's own stream come through? no input, one input */
    {1,1,0,0,0,0,0,0,0,0,0},{1,1,0,0,0,0,0,0,2,0,0},{1,1,0,0,0,0,0,0,1,0,0},
    {1,1,0,0,1,0,0,0,0,0,0},{1,1,0,0,1,0,0,0,2,0,0},
};
#define HWC_SYNCS ((unsigned)COUNT(hwc_sync))
static struct hwl_sync hwc_best;     /* first start sequence that is exact in Live View */
static unsigned hwc_wrong(unsigned op,unsigned rows)
{
    unsigned bad=0;
    for (unsigned y=0;y<rows;y+=8) for (unsigned x=0;x<HWL_WIDTH;x+=8) {
        uint16_t o[8];lc_raw14_unpack((const uint16_t *)(void *)(hwl.out+y*HWL_PITCH+x/8*14),o);
        for (unsigned i=0;i<8;i++) { unsigned a,b;hwl_value(x+i,y,&a,&b);bad+=o[i]!=hwc_expect(op,a,b); }
    }
    return bad;
}
/* One job, one log line. Returns 1 if complete and exact. */
static unsigned hwc_try(unsigned n,unsigned op,const struct hwl_sync *y,unsigned timeout_us,FILE *bin)
{
    struct hwl_run r;
    memset(hwl.out,HWL_GUARD,HWL_PLANE);
    /* After the readout, with 60 ms or more left before the next vsync. */
    if (!hwl.phase) hwl_wait_vd((unsigned)get_us_clock()-last_vsync_us>265000u,200);
    hwl.sync=y;hwl_job(&hwc_cfg[op],hwl.a,hwl.b,hwl.out,HWL_ROWS,timeout_us,&r);hwl.sync=NULL;
    const unsigned bad=hwc_wrong(op,HWL_ROWS),good=!r.rc && !bad;
    unsigned dirty=0;
    for (unsigned k=0;k<HWL_ROWS*HWL_PITCH;k+=512) dirty+=hwl.out[k]!=HWL_GUARD || hwl.out[k+1]!=HWL_GUARD;
    hwl_log("%d %d %d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%x | %x %d %d,%d,%d %x %x %d %d | %d %d %s\n",n,op,
        y->vds,y->delay_ms,y->late,y->noreset,y->ccdsel,y->apply,y->quiet,y->drvlv,y->mask,y->slurp,y->rawtype,
        r.rc,r.us,r.g0,r.g1,r.got,r.done,r.state,r.aborted,r.vds,dirty,bad,good ? "EXACT":"");
    /* First 2 rows of anything that wrote, for the computer. */
    if (bin && dirty) { uint32_t h[2]={0x43425748u,n};FIO_WriteFile(bin,h,sizeof(h));FIO_WriteFile(bin,hwl.out,2*HWL_PITCH); }
    if (!hwl.phase) { hwl.lv_ok+=good;hwl.partial+=dirty!=0; }
    if (good && !hwl.phase && !hwc_best.mask) hwc_best=*y;
    return good;
}
static void hwc_run(struct card_info *card,const struct frlv_result *r,uint8_t *cap,uint8_t *acc)
{
    static const struct hwl_sync plain={.mask=3};
    static char line[48];
    char p[48];hwl_path(p,sizeof(p),card,hwl.phase ? "BNP":"BNL");
    FILE *bin=FIO_CreateFile(p);
    if (bin==(void *)-1) bin=NULL;
    hwl_log("test op vds,delay,late,noreset,ccdsel,apply,quiet,drvlv,mask,slurp,rawtype | rc us before,5ms,end done state aborts vsyncs | dirty wrong(of 21120)\n");
    unsigned n=0,paused_ok=0;
    if (!hwl.phase) {
        memset(&hwc_best,0,sizeof(hwc_best));
        for (unsigned i=0;i<HWC_SYNCS && !hwl.unsafe && !ml_shutdown_requested;i++,n++) {
            snprintf(line,sizeof(line),"HW lab C: start %d/%d",i+1,HWC_SYNCS);show_text(line);
            /* No or one input: follow it over a whole frame. */
            hwc_try(n,0,&hwc_sync[i],hwc_sync[i].mask==3 ? HWL_TIMEOUT_US:700000u,bin);
            if (i%8==7) hwl_flush(card);
        }
        hwl_flush(card);
        /* RAW slurp as output: every source of its selector, idle window. */
        for (unsigned i=0;i<128 && !hwl.unsafe && !ml_shutdown_requested;i++,n++) {
            struct hwl_sync y={.mask=3,.slurp=1};y.rawtype=(uint8_t)(i&63u);
            if (i>=64) { y.vds=1;y.delay_ms=200; }       /* second round: armed one vsync ahead */
            snprintf(line,sizeof(line),"HW lab C: tap %d/128",i+1);show_text(line);
            hwc_try(n,0,&y,HWL_TIMEOUT_US,bin);
            if (i%16==15) hwl_flush(card);
        }
        /* Last: Live View's own units off for the length of one job. */
        static const struct hwl_sync q[2]={{.quiet=1,.mask=3},{.quiet=1,.mask=3,.noreset=1}};
        show_text("HW lab C: units off");
        for (unsigned i=0;i<2 && !hwl.unsafe && !ml_shutdown_requested;i++,n++) hwc_try(n,0,&q[i],HWL_TIMEOUT_US,bin);
        hwl_flush(card);
        if (hwc_best.mask && !hwl.unsafe) for (unsigned op=1;op<3;op++,n++) hwc_try(n,op,&hwc_best,HWL_TIMEOUT_US,bin);
        hwl_log("Live View: exact %d, any output %d\n",hwl.lv_ok,hwl.partial);
    } else {
        for (unsigned op=0;op<3 && !hwl.unsafe;op++,n++) paused_ok+=hwc_try(n,op,&plain,HWL_TIMEOUT_US,bin);
        hwl_log("Paused: exact %d of 3\n",paused_ok);
    }
    if (bin) FIO_CloseFile(bin);
    hwl_flush(card);
    /* A whole 32 MB frame, one pass. */
    if (!hwl.unsafe && r->pitch==HWL_PITCH && (hwl.phase ? paused_ok:hwc_best.mask)) {
        hwl.one=0;hwl.max_cfg=&hwc_cfg[0];
        hwl.sync=hwl.phase ? &plain:&hwc_best;
        hwl_full(r,cap,acc);
        hwl.sync=NULL;hwl.max_cfg=NULL;hwl.one=-1;
    }
}
/* ---- Lab E (LCX11): freeze the sensor timing, merge, let it go on ----
 * LCX10: with every register, lock and flag at its Live View value the route
 * is OPEN once the frame timing no longer runs (writing the paused value to
 * the clock word 0xC0F01000 for 1.5 ms ended it; restoring the value did not
 * bring the vsyncs back). So the running timing itself closes the route. A
 * merge needs 118 ms. If the timing can be held that long in the idle part of
 * an exposure and continue, the frame only gets longer: no gap.
 * Each candidate is held for 20 ms from 5 ms after a vsync while 8-row jobs
 * run. LOG: did the route open, do the vsyncs go on, and how long did the
 * frame get (+20 ms = really held). Mildest candidates first. */
#define HWD_ROWS 8u
#define HWD_JOB_US 1500u
#define HWE_HOLD_US 20000u
static const struct hwl_sync hwd_sync={.mask=3};
/* One 8-row maximum. 1 = written completely and correct where checked. */
static unsigned hwd_probe(struct hwl_run *r)
{
    memset(hwl.out,HWL_GUARD,HWD_ROWS*HWL_PITCH);
    hwl.sync=&hwd_sync;hwl_job(&hwc_cfg[0],hwl.a,hwl.b,hwl.out,HWD_ROWS,HWD_JOB_US,r);hwl.sync=NULL;
    if (r->rc) return 0;
    uint16_t v[8];unsigned bad=0;
    lc_raw14_unpack((const uint16_t *)(void *)(hwl.out+(HWD_ROWS-1)*HWL_PITCH),v);
    for (unsigned i=0;i<8;i++) { unsigned a,b;hwl_value(i,HWD_ROWS-1,&a,&b);bad+=v[i]!=hwc_expect(0,a,b); }
    return !bad;
}
#define TG 0xC0F07000u
#define T6 0xC0F06004u
#define CK 0xC0F01000u
struct hwe_result { unsigned jobs,ok,first_ok_us,held_us,frame_ms,next_ms,alive; };
static void hwe_wait_frames(unsigned v,unsigned n,unsigned ms)
{
    const unsigned t0=get_ms_clock();
    while (vsyncs-v<n && get_ms_clock()-t0<ms) msleep(5);
}
static void hwe_hold(const struct hwe_stop *q,struct hwe_result *e)
{
    memset(e,0,sizeof(*e));
    hwl_wait_vd(1,5);
    const unsigned v=vsyncs,t0=(unsigned)get_us_clock();
    hwe_set(q,1);
    do {
        struct hwl_run r;
        const unsigned ok=hwd_probe(&r);
        if (ok && !e->ok) e->first_ok_us=(unsigned)get_us_clock()-t0;
        e->ok+=ok;e->jobs++;
    } while ((unsigned)get_us_clock()-t0<HWE_HOLD_US && !hwl.unsafe);
    hwe_set(q,0);
    if (hwl.unsafe && hwl.stuck) {
        /* A held clock may be the DMA's own: with it back, abort again. The
         * lock is still ours, so these are still our transfers. */
        static const uint8_t ch[3]={HWL_RA,HWL_RB,HWL_WR};
        unsigned busy=0;
        for (unsigned i=0;i<3;i++) if (edmac_get_state(ch[i])) AbortEDmac(ch[i]);
        msleep(20);
        for (unsigned i=0;i<3;i++) busy|=edmac_get_state(ch[i]);
        if (!busy && !hwx_release(hwl.stuck)) hwl.unsafe=0;
        hwl_log("(DMA %s) ",busy ? "stuck":"stopped late");
        hwl.stuck=0;
    }
    e->held_us=(unsigned)get_us_clock()-t0;
    hwe_wait_frames(v,2,1500);
    e->alive=vsyncs-v>=2;
    if (vsyncs!=v) e->frame_ms=frame_interval_ms(v+1);
    if (e->alive) e->next_ms=frame_interval_ms(v+2);
}
/* Do rows still arrive from the sensor? Bytes the RAW slurp gets in 700 ms. */
static unsigned hwe_sensor_bytes(uint8_t *cap)
{
    if (in_flight || edmac_get_state(raw_write_chan)) return 0;
    capture_target=cap;
    arm_from_task();
    msleep(700);
    const unsigned n=edmac_get_pointer(raw_write_chan)-physical(cap);
    if (edmac_get_state(raw_write_chan) && !raw_dma_abort()) hwl.unsafe=1;
    in_flight=0;
    return n;
}
/* The vsyncs stopped: which write starts the timing again? 1 = running. */
static unsigned hwe_revive(uint8_t *cap)
{
    static const char *const name[]={"wait","6000=1","6004 0 1, 6000=1","7000 0 1, 6000=1","replay 1","replay 2","clock off on, replay 2"};
    hwl_log("  vsyncs stopped; sensor bytes %d;",hwe_sensor_bytes(cap));
    for (unsigned k=0;k<COUNT(name) && !hwl.unsafe;k++) {
        const unsigned v=vsyncs;
        if (k==2) { EngDrvOut(T6,0);msleep(10);EngDrvOut(T6,1); }
        if (k==3) { EngDrvOut(TG,0);msleep(10);EngDrvOut(TG,1); }
        if (k==1 || k==2 || k==3) EngDrvOutLV(0xC0F06000u,1);
        if (k==6) { EngDrvOut(CK,shamem_read(CK)&~1u);msleep(10);EngDrvOut(CK,shamem_read(CK)|1u);msleep(1); }
        if (k>=4) hwf_replay(k==4 ? 1:2);
        hwe_wait_frames(v,2,1200);
        hwl_log(" [%s: %d]",name[k],vsyncs-v);
        if (vsyncs-v>=2) { hwl_log(" running again\n");return 1; }
    }
    hwl_log(" not revived\n");
    return 0;
}
/* Mean of 5280 samples of one row, x16. */
static unsigned hwe_row_mean(const uint8_t *p)
{
    unsigned sum=0;
    for (unsigned k=0;k<HWL_PITCH;k+=14) { uint16_t v[8];lc_raw14_unpack((const uint16_t *)(const void *)(p+k),v);for (unsigned i=0;i<8;i++) sum+=v[i]; }
    return sum/(HWL_WIDTH/16u);
}
/* A frame captured the normal way: complete? plausible? */
static void hwe_frame(const char *what,const struct frlv_result *r,uint8_t *cap)
{
    const uint8_t *u=hwl_uncached(cap);
    memset(hwl_uncached(cap)+(r->height-1)*HWL_PITCH,0,HWL_PITCH);
    hwl_wait_vd(1,45);
    capture_target=cap;arm_from_task();
    const unsigned v=vsyncs;hwe_wait_frames(v,1,2000);
    if (in_flight || edmac_get_state(raw_write_chan)) { if (!raw_dma_abort()) hwl.unsafe=1; }
    hwl_log("Frame %s: %d of %d bytes, %d ms, row means x16:",what,done_pointer-physical(cap),r->bytes,frame_interval_ms(vsyncs));
    for (unsigned k=0;k<6;k++) hwl_log(" %d",hwe_row_mean(u+(r->height-1)*k/5*HWL_PITCH));
    hwl_log("\n");
}
/* ---- Lab L (LCX18): everything that is left, in one run ----
 * LCX17: after a clock reset the route stays open with all settings and all
 * units running until Canon's zeros reach 0xC0F37000 and 0xC0F37008; both
 * must keep their reset value, and then no sensor data arrives: they switch
 * between the two. Writing them in a normal frame and 0 afterwards left the
 * frame good. Their reset value cannot be seen in the shadow.
 *  1. After a reset, which values of each register keep the route open?
 *  2. Pairs of those in a normal frame, without any reset. (Plan A)
 *  3. If none works: with the eleven units stopped that can be restarted.
 *  4. If none works: reset, settings, and Canon's restart written exactly as
 *     recorded, with the two tables of read channel 9 and the one of 8 (plan B;
 *     LCX17 with only the last table: 3.8 MB of the frame instead of 8 KB).
 *  5. What works: 4 checked cycles, 100 consecutive frames, and then
 *     fullres-lv.c goes on with a real composite at 1 s with this merge. */
#define HWJ_STOP 0x80000000u         /* as "mask": Canon's stop list instead of a clock reset */
static const uint32_t hwj_stop[][2]={
    {0x37450,0x80000000u},{0x8D68,0x80000000u},{0x8D5C,0},{0x8130,0x80000000u},{0x37A60,0x80000000u},{0x37B7C,0x80000000u},
    {0x83B0,0},{0x8180,0x80000000u},{0x37AB8,0x80000000u},{0x8020,0x80000000u},{0x37270,0x80000000u},{0x8090,0x80000000u}};
/* 0xFFFFFFFF: the value of the running mode, from the shadow. */
static const uint32_t hwj_start[][2]={
    {0x8180,0},{0x820C,0xFFFFFFFFu},{0x8208,0x11},{0x81B8,0},{0x81BC,0xFFFFFFFFu},{0x8654,1},{0x8650,0},{0x8200,0},{0x81A0,1},{0x81A0,0},
    {0x8208,0x10},{0x8208,0},{0x37270,1},{0x8020,1},{0x37AB8,1},{0x8180,1},{0x83B0,1},{0x37B7C,1},{0x37A60,1},{0x8130,1},{0x8D5C,1},
    {0x8D68,1},{0x37450,1},{0x8090,1}};
#define HWK_SET_FN 0x1C5FCu          /* SetEDmac, StartEDmac (stubs.S, 2.0.2) */
#define HWK_START_FN 0x1C914u
#define HWI_MAX 12000u
static struct hwi_w *hwi_list,*hwi_try;
#define HWK_OFF 64u
static struct hwi_w hwk_off[HWK_OFF];static unsigned hwk_off_n;    /* what HWJ_STOP writes */
#define HWK_DMA 0xFFFF0000u          /* pseudo register in a list: a recorded EDMAC setup, by number */
static unsigned hwh_n;
static uint32_t hwh_mask;            /* clock bits of 0xC0F01000 that are switched, or HWJ_STOP */
static unsigned hwi_pace;            /* longest pause kept between two writes, us */
static unsigned hwh_ref[6];          /* row means of a normal capture */
static unsigned hwh_ours(uint32_t reg)
{
    for (unsigned i=0;i<G_N;i++) if (hwl_reg[i]==reg) return 1;
    return reg==PACK16_ENB || reg==DARK_ENB || reg==DSUNPACK_ENB || reg==UNPACK24_ENB || reg==0xC0F06000u;
}
static unsigned hwk_rearmed,hwk_busy,hwk_aborted;
/* A recorded setup of channel 8, 9 or 17 again, or (0x100+channel) only the
 * start of 1 or 2. Canon's own one may still wait: a short wait, then abort. */
static void hwk_rearm(unsigned i)
{
    const unsigned only=i&0x100u;
    if (!only && i>=HWM_SETS) return;
    const unsigned c=only ? i&0xFFu:hwm_set[i].ch;
    if (only ? c!=1u && c!=2u:c!=8u && c!=9u && c!=17u) return;
    unsigned t0=(unsigned)get_us_clock();
    while (edmac_get_state(c) && (unsigned)get_us_clock()-t0<300u) continue;
    if (edmac_get_state(c)) {
        AbortEDmac(c);hwk_aborted++;t0=(unsigned)get_us_clock();
        while (edmac_get_state(c) && (unsigned)get_us_clock()-t0<1000u) continue;
    }
    if (edmac_get_state(c)) { hwk_busy++;return; }
    if (only) { StartEDmac(c,0);hwk_rearmed++;return; }
    struct edmac_info info=hwm_set[i].info;
    SetEDmac(c,(void *)(uintptr_t)hwm_set[i].addr,&info,(int)hwm_set[i].flags);
    StartEDmac(c,(int)hwm_set[i].mode);
    hwk_rearmed++;
}
/* In order, then the latch. */
static void hwi_replay(const struct hwi_w *l,unsigned n)
{
    for (unsigned i=0;i<n;i++) {
        if (hwi_pace && i) {
            const unsigned gap=MIN(l[i].t-l[i-1].t,hwi_pace),t0=(unsigned)get_us_clock();
            if (gap>10u) while ((unsigned)get_us_clock()-t0<gap) continue;
        }
        if (l[i].reg>=HWK_DMA) hwk_rearm(l[i].reg&0x1FFu);else EngDrvOut(l[i].reg,l[i].val);
    }
    if (hwh_mask!=HWJ_STOP) EngDrvOut(0xC0F06000u,1);
}
static unsigned hwi_off_us=300;       /* how long the clock stays off */
static void hwh_reset(uint32_t mask)
{
    if (mask==HWJ_STOP) {
        for (unsigned i=0;i<hwk_off_n;i++) EngDrvOut(hwk_off[i].reg,hwk_off[i].val);
        return;
    }
    const uint32_t v=shamem_read(CK);
    EngDrvOut(CK,v&~mask);
    const unsigned t0=(unsigned)get_us_clock();
    while ((unsigned)get_us_clock()-t0<hwi_off_us) continue;
    EngDrvOut(CK,shamem_read(CK)|(v&mask));
    while ((unsigned)get_us_clock()-t0<hwi_off_us+200u) continue;
}
/* Arm now, wait for the frame. 0 = data missing, 1 = all bytes but another
 * picture, 2 = like the reference. */
static unsigned hwh_capture(const struct frlv_result *r,uint8_t *cap,unsigned *bytes,unsigned mean[6])
{
    const uint8_t *u=hwl_uncached(cap);
    for (unsigned k=0;k<6;k++) memset(hwl_uncached(cap)+(r->height-1)*k/5*HWL_PITCH,0,HWL_PITCH);
    while ((unsigned)get_us_clock()-last_vsync_us<45000u) msleep(1);
    capture_target=cap;arm_from_task();
    const unsigned v=vsyncs;hwe_wait_frames(v,1,1500);
    if (in_flight || edmac_get_state(raw_write_chan)) { if (!raw_dma_abort()) hwl.unsafe=1; }
    *bytes=done_pointer-physical(cap);
    unsigned same=0;
    for (unsigned k=0;k<6;k++) {
        mean[k]=hwe_row_mean(u+(r->height-1)*k/5*HWL_PITCH);
        const unsigned d=mean[k]>hwh_ref[k] ? mean[k]-hwh_ref[k]:hwh_ref[k]-mean[k];
        same+=d<=hwh_ref[k]/3u;
    }
    return *bytes!=r->bytes ? 0u:same==6 ? 2u:1u;
}
static unsigned hwh_alive(uint8_t *cap)
{
    const unsigned v=vsyncs;hwe_wait_frames(v,1,1000);
    if (hwl.unsafe || ml_shutdown_requested) return 0;
    return vsyncs!=v || hwe_revive(cap);
}
/* Reset, write the list, capture the same frame. */
static unsigned hwh_cycle(const struct frlv_result *r,uint8_t *cap,uint32_t mask,const struct hwi_w *list,unsigned n,unsigned loud)
{
    unsigned bytes,mean[6];
    hwl_wait_vd(1,5);
    if (mask) hwh_reset(mask);
    if (list) hwi_replay(list,n);
    unsigned ok=hwh_capture(r,cap,&bytes,mean);
    if (loud) {
        hwl_log(" %d of %d bytes, row means x16:",bytes,r->bytes);
        for (unsigned k=0;k<6;k++) hwl_log(" %d",mean[k]);
        hwl_log("%s\n",ok==2 ? " GOOD":"");
    }
    if (ok==1 && loud) {                                 /* wrong only once? */
        hwl_wait_vd(1,5);
        const unsigned next=hwh_capture(r,cap,&bytes,mean);
        hwl_log("  next frame: %d bytes",bytes);for (unsigned k=0;k<6;k++) hwl_log(" %d",mean[k]);
        hwl_log("%s\n",next==2 ? " good":"");
    }
    return ok;
}
/* n frames: reset, merge the last capture into acc, registers back, capture.
 * check: compare 16 blocks of 4 rows with the maximum computed by the CPU. */
static unsigned hwh_merge(struct card_info *card,const struct frlv_result *r,uint8_t *cap,uint8_t *acc,const struct hwi_w *list,unsigned n,unsigned frames,unsigned check)
{
    uint8_t *ucap=hwl_uncached(cap),*uacc=hwl_uncached(acc),*save=check ? fio_malloc(3*HWL_BBYTES):NULL;
    unsigned good=0,exact=0,worst=0,late=0,first=0,last=0,lo=~0u,hi=0;
    if (check && !save) { hwl_log("No memory\n");return 0; }
    show_text(check ? "HW lab L: whole cycle, checked":"HW lab L: every frame");
    hwl_log("\n%s, %d writes, timing running:\n",check ? "Whole cycle, checked":"Consecutive frames",n);
    hwl_flush(card);
    if (hwh_cycle(r,cap,hwh_mask,list,n,1)<2) { hwl_log("No good frame to start with\n");if (save) fio_free(save);return 0; }
    memcpy(uacc,ucap,r->bytes);sync_caches();
    for (unsigned i=0;i<frames && !hwl.unsafe && !ml_shutdown_requested;i++) {
        struct hwl_run run;unsigned bytes,mean[6];
        if (check) { hwl_blocks(save,uacc,r->height);hwl_blocks(save+HWL_BBYTES,ucap,r->height); }
        if (check || !i) hwl_wait_vd(1,5);               /* later ones: right after the vsync that ended the capture */
        const unsigned v=vsyncs;
        if (!first) first=v;
        hwh_reset(hwh_mask);
        const unsigned rc=hwl_job(&hwc_cfg[0],uacc,ucap,uacc,r->height,400000u,&run);
        hwi_replay(list,n);
        const unsigned at=(unsigned)get_us_clock()-last_vsync_us;
        const unsigned ok=hwh_capture(r,cap,&bytes,mean);
        last=vsyncs;late+=vsyncs-v!=1;
        good+=ok==2 && !rc;worst=MAX(worst,at);lo=MIN(lo,mean[1]);hi=MAX(hi,mean[1]);
        if (check && !hwl.unsafe) {
            hwl_blocks(save+2*HWL_BBYTES,uacc,r->height);
            const unsigned bad=hwl_blocks_bad(save,save+HWL_BBYTES,save+2*HWL_BBYTES);
            exact+=!bad && !rc;
            hwl_log("  merge rc %x %d us, wrong samples %d of %d; registers back %d us after the vsync; next capture %d bytes",rc,run.us,bad,
                HWL_BLOCKS*HWL_BROWS*HWL_WIDTH,at,bytes);
            for (unsigned k=0;k<6;k++) hwl_log(" %d",mean[k]);
            hwl_log("%s\n",ok==2 ? " GOOD":"");
            hwl.full_ran[0]=1;hwl.full_us[0][0]=run.us;hwl.full_bad[0]+=bad+(rc ? 1u:0u);
        } else if (rc || ok<2) hwl_log("  frame %d: merge rc %x, capture %d bytes, %s\n",i,rc,bytes,ok==1 ? "other picture":ok ? "good":"incomplete");
        hwl_flush(check ? card:NULL);
    }
    if (check) hwl_log("%d of %d merges exact, %d good captures\n",exact,frames,good);
    else {
        hwl_log("%d of %d frames merged with a good capture, %d vsyncs in all, %d took more than one, registers back at most %d us after the vsync, brightness of one row %d to %d\n",
            good,frames,last-first,late,worst,lo,hi);
        hwl.lv_ok+=good;
    }
    if (save) fio_free(save);
    hwl_flush(card);
    return check ? exact==frames && good==frames:good==frames;
}
static void hwj_reference(const struct frlv_result *r,uint8_t *cap)
{
    unsigned bytes;
    hwl_wait_vd(1,5);hwh_capture(r,cap,&bytes,hwh_ref);
    hwl_log("  Reference: %d of %d bytes, row means x16:",bytes,r->bytes);
    for (unsigned k=0;k<6;k++) hwl_log(" %d",hwh_ref[k]);
    hwl_log("\n");
}
/* Canon's own way back; the light may have changed since the last reference. */
static void hwj_recover(const struct frlv_result *r,uint8_t *cap)
{
    PauseLiveView();msleep(300);ResumeLiveView();msleep(1500);
    hwl_log("  Pause and resume.");
    hwj_reference(r,cap);
}
static unsigned hwj_add_start(struct hwi_w *l,unsigned n)
{
    for (unsigned i=0;i<COUNT(hwj_start) && n<HWI_MAX;i++,n++) {
        l[n].reg=0xC0F00000u+hwj_start[i][0];l[n].t=0;
        l[n].val=hwj_start[i][1]==0xFFFFFFFFu ? shamem_read(l[n].reg):hwj_start[i][1];
    }
    return n;
}
static unsigned hwj_add_stop(struct hwi_w *l,unsigned n)
{
    for (unsigned i=0;i<COUNT(hwj_stop) && n<HWI_MAX;i++,n++) { l[n].reg=0xC0F00000u+hwj_stop[i][0];l[n].val=hwj_stop[i][1];l[n].t=0; }
    return n;
}
static void hwi_save(struct card_info *card,const uint32_t mark[4])
{
    if (ml_shutdown_requested) return;
    char p[48];snprintf(p,sizeof(p),"%s:/DCIM/LIVE/LVHWREC.TXT",card->drive_letter);
    FILE *f=FIO_CreateFile(p);
    if (!f || f==(void *)-1) return;
    static char b[4096];unsigned n=0;
    n=(unsigned)snprintf(b,sizeof(b),"us since the pause began, register (C0Fxxxxx), value; pause called at 0, resume at %d, done at %d\n",mark[1]-mark[0],mark[2]-mark[0]);
    for (unsigned i=0;i<hwi_n;i++) {
        n+=(unsigned)snprintf(b+n,40,"%d %x %x\n",hwi_rec[i].t-mark[0],hwi_rec[i].reg&0xFFFFFu,hwi_rec[i].val);
        if (n+48>sizeof(b)) { FIO_WriteFile(f,b,n);n=0; }
    }
    if (n) FIO_WriteFile(f,b,n);
    FIO_CloseFile(f);
}
/* One small job in the idle part of the frame: open and closed as expected? */
static unsigned hwj_open(const struct frlv_result *r,uint8_t *cap,const char *name)
{
    struct hwl_run a,b;unsigned bytes,mean[6];
    hwl_wait_vd(1,5);
    hwh_reset(hwh_mask);
    const unsigned open=hwd_probe(&a);
    if (hwl.unsafe) return 0;
    hwi_replay(hwi_list,hwh_n);
    const unsigned after=hwd_probe(&b);
    if (hwl.unsafe) return 0;
    const unsigned ok=hwh_capture(r,cap,&bytes,mean);
    hwl_log("%s: merge %s (%d bytes), after the start %s; same frame %d bytes",name,open ? "OPEN":"closed",a.got,after ? "still open":"closed",bytes);
    for (unsigned k=0;k<6;k++) hwl_log(" %d",mean[k]);
    hwl_log("%s\n",ok==2 ? " GOOD":"");
    return open+2u*(ok==2);
}
/* ---- the way that was found, kept for the composite ---- */
#define HWM_LIST 400u
static struct { unsigned ready,n,off_n,pace;uint32_t mask;struct hwi_w off[HWK_OFF],list[HWM_LIST]; } hwm;
static void hwm_keep(void)
{
    if (hwh_n>HWM_LIST) return;
    hwm.mask=hwh_mask;hwm.n=hwh_n;hwm.pace=hwi_pace;hwm.off_n=hwk_off_n;
    memcpy(hwm.list,hwi_list,hwh_n*sizeof(*hwi_list));memcpy(hwm.off,hwk_off,sizeof(hwk_off));
    hwm.ready=1;
}
/* acc = max(acc,cap), whole frame, sensor running, nothing armed. 0 = done. */
static unsigned hwm_merge(uint8_t *acc,const uint8_t *cap,unsigned height,unsigned *us)
{
    struct hwl_run run;
    sync_caches();
    hwh_mask=hwm.mask;hwi_pace=hwm.pace;hwk_off_n=hwm.off_n;memcpy(hwk_off,hwm.off,sizeof(hwk_off));
    hwh_reset(hwh_mask);
    const unsigned rc=hwl_job(&hwc_cfg[0],acc,cap,acc,height,250000u,&run);
    hwi_replay(hwm.list,hwm.n);
    *us=run.us;
    if (rc || hwl.unsafe) hwm.ready=0;                   /* the CPU takes over */
    return rc;
}
static const uint32_t hwm_reg[2]={0xC0F37000u,0xC0F37008u};
static void hwm_window(void) { if ((unsigned)get_us_clock()-last_vsync_us>110000u) hwl_wait_vd(1,5); }
static unsigned hwm_latch;           /* the two registers need 0xC0F06000=1 to be taken over */
static void hwm_put(unsigned which,uint32_t v)
{
    EngDrvOut(hwm_reg[which],v);
    if (hwm_latch) EngDrvOut(0xC0F06000u,1);
}
/* Does a 0 close the route by itself, or only with the latch? */
static void hwm_find_latch(void)
{
    unsigned open[2][2];struct hwl_run a;
    for (unsigned w=0;w<2 && !hwl.unsafe;w++) for (hwm_latch=0;hwm_latch<2 && !hwl.unsafe;hwm_latch++) {
        hwm_window();hwh_reset(2);hwm_put(w,0);open[w][hwm_latch]=hwd_probe(&a);
    }
    if (hwl.unsafe) return;
    hwl_log("Reset, then 0 to 37000: %s, with latch %s; 0 to 37008: %s, with latch %s\n",open[0][0] ? "open":"closed",open[0][1] ? "open":"closed",
        open[1][0] ? "open":"closed",open[1][1] ? "open":"closed");
    hwm_latch=open[0][0] || open[1][0];
}
/* Values of one register that keep the route open after a reset, and those
 * that open it again after a 0. */
static unsigned hwm_scan(unsigned which,uint32_t *out,unsigned max)
{
    static uint32_t all[65],again[65];
    unsigned n=0,m=0,tried=0,k=0;
    hwl_wait_vd(1,5);
    hwl_log("%x after a reset, open with:",hwm_reg[which]&0xFFFFFu);
    for (unsigned i=0;i<COUNT(all) && !hwl.unsafe && !ml_shutdown_requested;i++) {
        static const uint32_t more[6]={0xFFu,0xFFFFu,0x10001u,0x80000001u,0x7FFFFFFFu,0xFFFFFFFFu};
        const uint32_t v=i<32 ? i:i<59 ? 1u<<(i-27):more[i-59];
        struct hwl_run a;
        hwm_window();
        hwh_reset(2);hwm_put(which,v);
        tried++;
        if (hwd_probe(&a)) { hwl_log(" %x",v);all[n++]=v; }
    }
    hwl_log(" (%d of %d); opened again after a 0 with:",n,tried);
    for (unsigned i=0;i<n && !hwl.unsafe && !ml_shutdown_requested;i++) {
        struct hwl_run a;
        hwm_window();
        hwh_reset(2);hwm_put(which,0);hwm_put(which,all[i]);
        if (hwd_probe(&a)) { hwl_log(" %x",all[i]);again[m++]=all[i]; }
    }
    hwl_log(" (%d of %d)\n",m,n);
    /* For the pairs: those that open it again, else all; evenly spread. */
    const uint32_t *l=m ? again:all;
    if (m) n=m;
    for (;k<MIN(n,max);k++) out[k]=l[n>max ? k*n/max:k];
    return k;
}
/* Opener and closer for a pair; units: 1 = also stop the eleven restartable
 * ones, 2 = with the latch. */
static void hwm_pair(uint32_t a,uint32_t b,unsigned units)
{
    const unsigned latch=units&2u || hwm_latch;
    hwh_mask=HWJ_STOP;hwk_off_n=0;hwh_n=0;hwi_pace=0;units&=1u;
    if (units) for (unsigned i=0;i<COUNT(hwj_stop);i++) if (hwj_stop[i][0]!=0x8180u) {
        hwk_off[hwk_off_n].reg=0xC0F00000u+hwj_stop[i][0];hwk_off[hwk_off_n++].val=hwj_stop[i][1];
    }
    hwk_off[hwk_off_n].reg=hwm_reg[0];hwk_off[hwk_off_n++].val=a;
    hwk_off[hwk_off_n].reg=hwm_reg[1];hwk_off[hwk_off_n++].val=b;
    if (latch) { hwk_off[hwk_off_n].reg=0xC0F06000u;hwk_off[hwk_off_n++].val=1; }
    for (unsigned i=0;i<2;i++) { hwi_list[hwh_n].reg=hwm_reg[i];hwi_list[hwh_n].val=0;hwi_list[hwh_n++].t=0; }
    if (latch) { hwi_list[hwh_n].reg=0xC0F06000u;hwi_list[hwh_n].val=1;hwi_list[hwh_n++].t=0; }
    if (units) for (unsigned i=COUNT(hwj_stop);i-->0;) if (hwj_stop[i][0]!=0x8180u) {
        hwi_list[hwh_n].reg=0xC0F00000u+hwj_stop[i][0];hwi_list[hwh_n].val=1;hwi_list[hwh_n++].t=0;
    }
}
static unsigned hwm_pairs(const struct frlv_result *r,uint8_t *cap,const uint32_t *a,unsigned na,const uint32_t *b,unsigned nb,unsigned units)
{
    unsigned open=0,tried=0,found=0;
    static uint32_t good[8][2];
    hwl_wait_vd(1,5);
    for (unsigned i=0;i<na && !hwl.unsafe && !ml_shutdown_requested;i++) for (unsigned k=0;k<nb && !hwl.unsafe && !ml_shutdown_requested;k++) {
        struct hwl_run run;
        hwm_window();
        hwm_pair(a[i],b[k],units);
        hwh_reset(hwh_mask);
        const unsigned ok=hwd_probe(&run);
        hwi_replay(hwi_list,hwh_n);
        tried++;
        if (ok && open<8) { good[open][0]=a[i];good[open][1]=b[k]; }
        open+=ok;
    }
    hwl_log("Pairs in a normal frame%s%s: %d of %d open\n",units&1u ? ", eleven units stopped":"",units&2u || hwm_latch ? ", latched":"",open,tried);
    if (hwl.unsafe || !hwh_alive(cap)) return 0;
    for (unsigned i=0;i<MIN(open,8u) && !found && !hwl.unsafe;i++) {
        static char name[48];
        hwl_wait_vd(1,5);                                /* one quiet frame */
        hwm_pair(good[i][0],good[i][1],units);
        snprintf(name,sizeof(name),"37000=%x 37008=%x",good[i][0],good[i][1]);
        found=hwj_open(r,cap,name)==3;
    }
    return found;
}
/* Whole cycles with what is set up now; 1 = every frame merged and good. */
static unsigned hwk_cycles(struct card_info *card,const struct frlv_result *r,uint8_t *cap,uint8_t *acc)
{
    hwj_reference(r,cap);
    if (!hwh_merge(card,r,cap,acc,hwi_list,hwh_n,4,1) || hwl.unsafe) return 0;
    const unsigned all=hwh_merge(card,r,cap,acc,hwi_list,hwh_n,100,0);
    hwl_log("At the end, plain capture:");
    if (hwh_cycle(r,cap,0,NULL,0,1)==2 && all && !hwl.unsafe) { hwm_keep();return 1; }
    return 0;
}
static void hwi_run(struct card_info *card,const struct frlv_result *r,uint8_t *cap,uint8_t *acc,struct hwi_w *mem)
{
    static uint32_t mark[4],va[24],vb[24];
    unsigned na,nb,found=0;
    hwi_rec=mem;hwi_list=mem+HWI_MAX;hwi_try=mem+2*HWI_MAX;
    hwi_pace=0;hwi_n=hwi_lost=0;hwi_max=HWI_MAX;hwi_off_us=300;hwm.ready=0;
    hwf_snapshot();                                      /* for the recovery */
    hwj_reference(r,cap);
    hwl_log("Plain capture:");hwh_cycle(r,cap,0,NULL,0,1);
    /* The recordings for plan B first, while everything is untouched. */
    show_text("HW lab L: recording");
    memset(hwk_dma,0,sizeof(hwk_dma));hwm_n=0;
    hwl_wait_vd(1,5);
    mark[0]=(uint32_t)get_us_clock();hwi_on=1;
    const unsigned v0=vsyncs;hwe_wait_frames(v0,2,2000);msleep(5);
    hwi_on=0;mark[1]=mark[2]=(uint32_t)get_us_clock();
    static struct hwi_w conf[260],frame[100];
    unsigned nconf=0,nframe=0,last=0,sets=hwm_n;
    for (unsigned i=0;i<hwi_n;i++) if (hwi_rec[i].reg==0xC0F37450u && hwi_rec[i].val==0x80000000u) last=i;
    for (unsigned i=last;i<hwi_n && nframe<COUNT(frame) && hwi_rec[i].t-hwi_rec[last].t<900u;i++) {
        const uint32_t reg=hwi_rec[i].reg,pg=(reg>>12)&0x3Fu;
        if ((pg==8 || pg==0x37) && !hwh_ours(reg)) frame[nframe++]=hwi_rec[i];
        else if (reg==0xC0F3F204u || reg==0xC0F3F208u) { frame[nframe]=hwi_rec[i];frame[nframe++].reg=HWK_DMA|0x100u|((reg&0xFFu)/4u); }
        else if (reg==0xC0F3F020u || reg==0xC0F3F024u || reg==0xC0F3F044u) { frame[nframe]=hwi_rec[i];frame[nframe++].reg=HWK_DMA|hwi_rec[i].val; }
    }
    hwi_save(card,mark);
    /* 1. */
    show_text("HW lab L: values");
    hwm_latch=0;hwm_find_latch();hwl_flush(card);
    na=hwl.unsafe ? 0:hwm_scan(0,va,COUNT(va));hwl_flush(card);
    nb=hwl.unsafe ? 0:hwm_scan(1,vb,COUNT(vb));hwl_flush(card);
    if (hwl.unsafe || ml_shutdown_requested) return;
    hwi_n=0;hwi_on=1;PauseLiveView();msleep(300);ResumeLiveView();msleep(1500);hwi_on=0;hwm_n=MIN(hwm_n,sets);
    hwl_log("Pause and resume.");hwj_reference(r,cap);
    unsigned from=0,to=0;
    for (unsigned i=0;i<hwi_n;i++) if (hwi_rec[i].reg==0xC0F37000u) from=i;
    for (to=from;to<hwi_n;to++) if (hwi_rec[to].reg==0xC0F37450u && hwi_rec[to].val==0x80000000u && hwi_rec[to].t-hwi_rec[from].t>10000u) break;
    for (unsigned i=from;i<to && nconf<COUNT(conf);i++) {
        const uint32_t reg=hwi_rec[i].reg,pg=(reg>>12)&0x3Fu;
        if ((pg==8 || pg==0x37) && !hwh_ours(reg)) conf[nconf++]=hwi_rec[i];
    }
    hwl_log("For plan B: %d settings, %d writes per frame, %d EDMAC setups\n",nconf,nframe,sets);hwl_flush(card);
    /* 2, 3: plan A. */
    show_text("HW lab L: plan A");
    if (na && nb) {
        for (unsigned u=0;u<4 && !found && !hwl.unsafe && !ml_shutdown_requested;u++) {
            static const uint8_t how[4]={0,2,1,3};       /* plain, latched, units stopped, both */
            if (u && hwh_cycle(r,cap,0,NULL,0,0)!=2) hwj_recover(r,cap);
            found=hwm_pairs(r,cap,va,u ? MIN(na,4u):na,vb,u ? MIN(nb,4u):nb,how[u]);hwl_flush(card);
        }
        if (hwl.unsafe) return;
        if (found && hwk_cycles(card,r,cap,acc)) return;
    }
    if (hwl.unsafe || ml_shutdown_requested) return;
    /* 4: plan B. */
    show_text("HW lab L: plan B");
    for (unsigned k=0;k<4 && !hwl.unsafe && !ml_shutdown_requested;k++) {
        static const char *const what[4]={"Exact restart, no reset","Reset, settings, exact restart","Reset, settings, exact restart, real gaps","Reset, settings, exact restart, all channels"};
        if (hwh_cycle(r,cap,0,NULL,0,0)!=2) hwj_recover(r,cap);
        /* The recording begins with the stop; the first of its writes is enough as opener. */
        hwh_mask=k ? 2:HWJ_STOP;hwk_off_n=hwj_add_stop(hwk_off,0);hwh_n=0;hwi_pace=k==1 ? 40:400;
        if (k) for (unsigned i=0;i<nconf;i++) { hwi_list[hwh_n]=conf[i];hwi_list[hwh_n++].t=0; }
        for (unsigned i=0;i<nframe;i++) {
            const uint32_t q=frame[i].reg;               /* channels 1, 2 and 17 only in the last try */
            if (k<3 && q>=HWK_DMA && (q&0x100u || hwm_set[q&0xFFu].ch==17u)) continue;
            hwi_list[hwh_n]=frame[i];hwi_list[hwh_n++].t=frame[i].t-frame[0].t;
        }
        hwk_rearmed=hwk_busy=hwk_aborted=0;
        const unsigned res=hwj_open(r,cap,what[k]);
        hwl_log("  tables sent %d, channels aborted %d, busy %d\n",hwk_rearmed,hwk_aborted,hwk_busy);hwl_flush(card);
        if (hwl.unsafe || !hwh_alive(cap)) return;
        if (res==3 && hwk_cycles(card,r,cap,acc)) return;
    }
    if (hwl.unsafe || ml_shutdown_requested) return;
    /* Last: what do the two registers hold after a reset? */
    hwj_recover(r,cap);
    hwl_log("Reading the registers after a reset: ");hwl_flush(card);
    hwl_wait_vd(1,5);hwh_reset(2);
    const uint32_t x0=MEM(0xC0F37000u),x1=MEM(0xC0F37004u),x2=MEM(0xC0F37008u);
    hwl_log("37000=%x 37004=%x 37008=%x; ",x0,x1,x2);hwl_flush(card);
    hwj_recover(r,cap);
    if (x0 && x2 && !hwl.unsafe && hwm_pairs(r,cap,&x0,1,&x2,1,0)) hwk_cycles(card,r,cap,acc);
}
static void hwh_run(struct card_info *card,const struct frlv_result *r,uint8_t *cap,uint8_t *acc)
{
    struct hwi_w *mem=fio_malloc(3*HWI_MAX*sizeof(*mem));
    /* RAM functions; hooked only if they begin with STMFD or with a data
     * instruction on an immediate that does not use PC. */
    static const uint32_t site[2]={HWK_SET_FN,HWK_START_FN};
    unsigned hooked[2]={0,0};
    for (unsigned i=0;i<2 && mem;i++) if ((MEM(site[i])&0xFFFF0000u)==0xE92D0000u ||
        ((MEM(site[i])&0xFE000000u)==0xE2000000u && ((MEM(site[i])>>16)&15u)!=15u && ((MEM(site[i])>>12)&15u)!=15u))
        hooked[i]=!patch_hook_function(site[i],MEM(site[i]),i ? hwk_start_hook:hwk_set_hook,"livecomp: EDMAC trace");
    hwl_log("EDMAC trace: %d %d (%x %x)\n",hooked[0],hooked[1],MEM(site[0]),MEM(site[1]));
    if (mem) hwi_run(card,r,cap,acc,mem);
    else hwl_log("No memory for the record\n");
    hwi_on=0;
    for (unsigned i=0;i<2;i++) if (hooked[i] && unpatch_memory(site[i])) hwl_log("EDMAC trace %d not removed\n",i);
    hwi_on=0;hwi_max=0;
    if (mem) fio_free(mem);
}
static const char *hwl_summary(void);
/* Last lines of the LOG: what the screen says and whether Live View runs.
 * If it does not, Canon's own pause and resume start it again. */
static void hwl_finish(struct card_info *card)
{
    static const char *const after[]={"At the end","After the replay","After pause and resume","After the info screen"};
    observing=1;
    for (unsigned k=0;k<COUNT(after);k++) {
        const unsigned v=vsyncs,t0=get_ms_clock();
        msleep(1000);
        const unsigned n=vsyncs-v;
        hwl_log("\n%s: lv %d paused %d zoom %d, %d vsyncs in %d ms, unsafe %d\n",after[k],lv,LV_PAUSED,lv_dispsize,
            n,get_ms_clock()-t0,hwl.unsafe);
        hwl_flush(card);
        if (n || (!lv && k!=3) || hwl.unsafe || ml_shutdown_requested) break;
        if (k==0) {                                      /* x1 now: its own words, clock on */
            EngDrvOut(CK,shamem_read(CK)|1u);
            hwf_snapshot();hwf_replay(2);
        } else if (k==1) {
            PauseLiveView();msleep(300);
            ResumeLiveView();msleep(1000);
        } else if (k==2) {                               /* Canon leaves and enters Live View */
            SetGUIRequestMode(21);msleep(1500);
            hwl_log("Info screen: lv %d\n",lv);
            SetGUIRequestMode(0);msleep(2500);
        }
    }
    hwl_log("Screen: %s\n",hwl_summary());
    observing=0;
    hwl_flush(card);
}
/* The session ended before the lab could start: say why in the LOG. */
static void hwl_failed(struct card_info *card,unsigned lab,const char *msg)
{
    hwl.ready=lab;hwl_n=0;
    hwl_log(LIVECOMP_BUILD_ID "\nThe lab did not reach x5.\nScreen: %s\n",msg ? msg:"-");
    hwl_flush(card);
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
/* Buffers, test images and an empty LOG. 0 = no memory. */
static unsigned hwl_begin(struct card_info *card,unsigned lab)
{
    uint8_t *keep=hwl.alloc;                         /* never freed: a stuck DMA may own it */
    memset(&hwl,0,sizeof(hwl));hwl.alloc=keep;hwl.ready=lab;hwl_n=0;
    hwl_log(LIVECOMP_BUILD_ID "\nHardware-merge lab %s\n",lab==12 ? "L: everything that is left":lab==3 ? "C: start in step with the vsync":lab==2 ? "B: max job on other channels":"A: DARK subtract route");
    if (!hwl.alloc) hwl.alloc=fio_malloc(3*(HWL_PLANE+128)+64);
    if (!hwl.alloc) { hwl_log("No memory\n");hwl_flush(card);return 0; }
    uint8_t *p=hwl_uncached((void *)(((uintptr_t)hwl.alloc+63)&~(uintptr_t)63));
    hwl.a=p;hwl.b=p+((HWL_PLANE+127)&~63u);hwl.out=hwl.b+((HWL_PLANE+127)&~63u);
    hwl_fill();
    sync_caches();
    return 1;
}
/* lab: 1 = A, 2 = B, 3 = C, 12 = L (D: git 493bc22, E: 1882a49, F: 539d6b0, G: 9420614, H: 966eee4, I: bc5bbb2, J: eea4687, K: 5e38d95). phase 0: x5 full-res Live View running at 3 fps;
 * phase 1: Live View paused by the caller. Returns 1 if DMA is uncertain. */
static unsigned hwl_phase(struct card_info *card,unsigned lab,unsigned phase,const struct frlv_result *r,uint8_t *cap,uint8_t *acc)
{
    if (!phase && !hwl_begin(card,lab)) return 0;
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
            if (lab==12) { hwl.rf=hwl.wf=F2;hwh_run(card,r,cap,acc); }
            else if (lab==3) hwc_run(card,r,cap,acc);
            else { hwl_sweep(card);hwl_full(r,cap,acc); }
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
    if (hwl.ready==12) {
        snprintf(s,sizeof(s),"HW lab L: %s, frame %s %d ms",hwl.unsafe ? "DMA stuck, reboot":hwl.lv_ok ? "MERGE ROUTE OPEN":"done, log saved",
            !hwl.full_ran[0] ? "-":hwl.full_bad[0] ? "WRONG":"OK",t0);
        return s;
    }
    if (hwl.ready==3) {
        snprintf(s,sizeof(s),"HW lab C: LV exact %d, partial %d, frame %s %d ms; paused %s %d ms",hwl.lv_ok,hwl.partial-MIN(hwl.lv_ok,hwl.partial),
            !hwl.full_ran[0] ? "-":hwl.full_bad[0] ? "WRONG":"OK",t0,!hwl.full_ran[1] ? "-":hwl.full_bad[1] ? "WRONG":"OK",t1);
        return s;
    }
    snprintf(s,sizeof(s),"HW lab %s: LV %s %d ms, paused %s %d ms",hwl.ready==3 ? "C":hwl.ready==2 ? "B":"A",
        !hwl.full_ran[0] ? "no merge":hwl.full_bad[0] ? "WRONG":"MERGE OK",t0,!hwl.full_ran[1] ? "no merge":hwl.full_bad[1] ? "WRONG":"OK",t1);
    return s;
}
#endif
