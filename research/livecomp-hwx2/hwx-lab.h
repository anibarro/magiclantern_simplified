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

/* ---- Labs E, F: registers changed for the length of a job ---- */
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
    uint8_t replay;                  /* lab F: hwf_replay() after the registers are back */
    uint8_t phase;                   /* lab F: start at vsync + phase_us instead of right away */
    int phase_us;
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
/* Busy wait until us after the next vsync is due (us may be negative). */
static unsigned hwf_period_us(void)
{
    const unsigned n=vsyncs;
    return n<2 ? 333000u:vsync_us[(n-1)%FRLV_VSYNC_RING]-vsync_us[(n-2)%FRLV_VSYNC_RING];
}
static unsigned hwf_nominal;         /* undisturbed frame, us */
static void hwf_until(int us)
{
    const unsigned at=last_vsync_us+hwf_nominal+(unsigned)us,t0=(unsigned)get_us_clock();
    while ((int)(at-(unsigned)get_us_clock())>12000 && (unsigned)get_us_clock()-t0<500000u) msleep(1);
    while ((int)(at-(unsigned)get_us_clock())>0 && (unsigned)get_us_clock()-t0<500000u) continue;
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
    if (hwl.stop) { if (hwl.stop->phase) hwf_until(hwl.stop->phase_us);hwe_set(hwl.stop,1);t0=(unsigned)get_us_clock(); }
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
/* One candidate, one line. 0 = Live View is gone, stop testing. */
static unsigned hwe_try(struct card_info *card,const struct hwe_stop *q,uint8_t *cap,struct hwe_stop *best,unsigned *nbest)
{
    struct hwe_result e;
    uint32_t was[4]={0};for (unsigned i=0;i<q->n;i++) was[i]=shamem_read(q->r[i].reg);
    show_text(q->name);
    hwl_log("%s (was %x): ",q->name,was[0]);hwl_flush(card);          /* on the card before it can hang */
    hwe_hold(q,&e);
    hwl_log("jobs %d ok %d first %d us, held %d us, frame %d ms then %d ms%s%s\n",e.jobs,e.ok,e.first_ok_us,e.held_us,e.frame_ms,e.next_ms,
        e.ok ? " OPEN":"",e.alive ? "":" DEAD");
    unsigned alive=e.alive;
    if (!alive && !hwl.unsafe) alive=hwe_revive(cap);
    if (e.ok==e.jobs && e.alive && *nbest<8) best[(*nbest)++]=*q;
    hwl.lv_ok+=e.ok && e.alive;
    hwl_flush(card);
    return alive && !hwl.unsafe && !ml_shutdown_requested;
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
/* Whole frames, merged while a candidate holds the timing. */
static unsigned hwf_merge(struct card_info *card,const struct frlv_result *r,uint8_t *cap,uint8_t *acc,const struct hwe_stop *best,unsigned from,unsigned to)
{
    unsigned alive=1;
    static const struct hwl_sync start={.vds=1,.delay_ms=5,.mask=3};
    for (unsigned i=from;i<to && alive;i++) {
        hwl_log("\nWhole frame with %s:\n",best[i].name);hwl_flush(card);
        hwe_frame("to merge",r,cap);
        hwl.stop=&best[i];hwl.sync=&start;hwl.one=0;hwl.max_cfg=&hwc_cfg[0];
        const unsigned v=vsyncs;
        hwl_full(r,cap,acc);
        hwl.stop=NULL;hwl.sync=NULL;hwl.max_cfg=NULL;hwl.one=-1;
        hwe_wait_frames(vsyncs,2,1500);
        hwl_log("Intervals:");for (unsigned k=v+1;k<=vsyncs && k<v+8;k++) hwl_log(" %d",frame_interval_ms(k));
        hwl_log(" ms\n");
        hwe_frame("after",r,cap);hwl_flush(card);
        const unsigned v1=vsyncs;hwe_wait_frames(v1,2,1500);
        if (vsyncs-v1<2) alive=hwe_revive(cap);
        if (hwl.unsafe) alive=0;
    }
    return alive && !hwl.unsafe && !ml_shutdown_requested;
}
/* ---- Lab F (LCX12): the timing CAN be held; what else closes the route? ----
 * LCX11: 0xC0F07000=0 for 23 ms made that frame exactly 23 ms longer and Live
 * View went on, but the route stayed closed. Clearing bit 0 of 0xC0F01000 opened
 * it at once and ended the vsyncs: that bit clocks the timing block, which then
 * loses its settings (rewriting only the enables did not start it again).
 *  1. held by 7000=0, each word of the timing block at 0: is one the gate?
 *  2. LCX2 saw 8 KB come out at each vsync and a few bytes per line, so the
 *     gate may follow a sync pulse: hold in the middle of a pulse.
 *  3. clock bit off, merge, bit on, every word of the block written again. */
static unsigned hwf_words(struct card_info *card,struct hwe_stop *best,unsigned *nbest)
{
    static char names[2][24];
    unsigned opened=0;
    hwl_log("\nWords at 0 while held by 7000=0: ");
    for (unsigned i=0;i<hwf_n;) {
        hwl_wait_vd(1,5);
        const unsigned v=vsyncs,first=i;
        EngDrvOut(TG,0);
        for (;i<hwf_n && i<first+30 && !hwl.unsafe;i++) {
            const uint32_t reg=0xC0F00000u+hwf_reg[i];
            if (reg==TG) continue;
            struct hwl_run r;
            const uint32_t was=shamem_read(reg);
            EngDrvOut(reg,0);
            const unsigned ok=hwd_probe(&r);
            EngDrvOut(reg,was);
            if (!ok && !r.got) continue;
            hwl_log("[%x: ok %d bytes %d] ",hwf_reg[i],ok,r.got);
            if (ok && opened<2) {
                struct hwe_stop *q=&best[(*nbest)++];
                memset(q,0,sizeof(*q));
                snprintf(names[opened],sizeof(names[0]),"7000=0 %x=0",hwf_reg[i]);
                q->name=names[opened];q->n=2;q->r[0].reg=TG;q->r[1].reg=reg;opened++;
            }
        }
        EngDrvOut(TG,1);
        if (hwl.unsafe) return 0;
        hwe_wait_frames(v,2,2000);
        if (vsyncs-v<2) { hwl_log("vsyncs stopped after words %x to %x\n",hwf_reg[first],hwf_reg[i-1]);hwl_flush(card);return 0; }
    }
    hwl_log("%d of %d open it\n",opened,hwf_n);hwl_flush(card);
    return 1;
}
/* 7000=0 at vsync + us, one job, 7000=1. */
static unsigned hwf_at(int us,unsigned *got)
{
    struct hwl_run r;
    hwf_until(us);
    EngDrvOut(TG,0);
    const unsigned ok=hwd_probe(&r);
    EngDrvOut(TG,1);
    *got=r.got;
    return ok;
}
static unsigned hwf_pulses(struct card_info *card,struct hwe_stop *best,unsigned *nbest)
{
    unsigned got,hits=0,some=0;
    int from=0,to=0;
    hwl_log("\nHeld around the vsync, -1000 to +1500 us in steps of 25 (us:bytes):");
    static char line[40];
    for (int us=-1000;us<=1500 && !hwl.unsafe;us+=25) {
        if (us%250==0) { snprintf(line,sizeof(line),"HW lab F: vsync %d us",us);show_text(line); }
        hwl_wait_vd(0,20);
        const unsigned v=vsyncs;
        const unsigned ok=hwf_at(us,&got);
        if (ok || got) hwl_log(" %d:%d%s",us,got,ok ? "!":"");
        if (ok) { if (!hits++) from=us;to=us; }
        some+=got!=0;
        hwe_wait_frames(v,1,2000);
        if (vsyncs==v) { hwl_log(" vsyncs stopped at %d us\n",us);hwl_flush(card);return 0; }
    }
    hwl_log(" | %d open, %d with output\n",hits,some);hwl_flush(card);
    if (hits && *nbest<4) {
        struct hwe_stop *q=&best[(*nbest)++];
        memset(q,0,sizeof(*q));q->name="7000=0 at the vsync";q->n=1;q->r[0].reg=TG;q->phase=1;q->phase_us=(from+to)/2;
    }
    /* Inside the readout: lines, so many short pulses. */
    unsigned n=0,open=0;some=0;
    for (unsigned f=0;f<4 && !hwl.unsafe;f++) {
        const unsigned v=vsyncs;
        hwl_wait_vd(1,210);
        for (unsigned k=0;k<15 && !hwl.unsafe;k++,n++) {
            const unsigned t0=(unsigned)get_us_clock();
            while ((unsigned)get_us_clock()-t0<500u+n*7u) continue;
            const unsigned t=(unsigned)get_us_clock();
            EngDrvOut(TG,0);
            struct hwl_run r;const unsigned ok=hwd_probe(&r);
            EngDrvOut(TG,1);
            (void)t;open+=ok;some+=r.got!=0;
        }
        hwe_wait_frames(v,3,2500);
        if (vsyncs-v<2) { hwl_log("vsyncs stopped during the readout holds\n");hwl_flush(card);return 0; }
    }
    hwl_log("Held inside the readout: %d times, %d open, %d with output\n",n,open,some);hwl_flush(card);
    return !hwl.unsafe;
}
static void hwf_run(struct card_info *card,const struct frlv_result *r,uint8_t *cap,uint8_t *acc)
{
    static struct hwe_stop best[8];
    unsigned nbest=0,alive=1;
    hwl_wait_vd(2,5);
    hwf_nominal=hwf_period_us();
    hwl_log("Frame %d us. Timing block, %d words:",hwf_nominal,hwf_snapshot());
    for (unsigned i=0;i<hwf_n;i++) hwl_log(" %x=%x",hwf_reg[i],hwf_val[i]);
    hwl_log("\n");hwl_flush(card);
    hwe_frame("before",r,cap);
    static const struct hwe_stop hold={.name="7000=0",.n=1,.r={{TG,0}}};
    static struct hwe_stop dummy[4];unsigned nd=0;
    alive=hwe_try(card,&hold,cap,dummy,&nd);
    hwe_frame("after a hold",r,cap);
    show_text("HW lab F: timing words");
    if (alive && !hwf_words(card,best,&nbest)) alive=!hwl.unsafe && hwe_revive(cap);
    show_text("HW lab F: sync pulses");
    if (alive && !hwf_pulses(card,best,&nbest)) alive=!hwl.unsafe && hwe_revive(cap);
    /* What was found so far, before the step that can end Live View. */
    if (alive) alive=hwf_merge(card,r,cap,acc,best,0,nbest);
    static const struct hwe_stop clock[2]={
        {.name="clock bit off, replay 1",.replay=1,.n=1,.clear=1,.r={{CK,1}}},
        {.name="clock bit off, replay 2",.replay=2,.n=1,.clear=1,.r={{CK,1}}}};
    const unsigned n0=nbest;
    hwl_log("\n");
    for (unsigned i=0;i<2 && alive;i++) {
        const unsigned n1=nbest;
        alive=hwe_try(card,&clock[i],cap,best,&nbest);
        if (alive) hwe_frame("after the restart",r,cap);
        if (nbest>n1) break;                             /* open and running again */
    }
    if (alive) alive=hwf_merge(card,r,cap,acc,best,n0,nbest);
    if (!alive) hwl_log("Live View stopped: tests ended early\n");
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
    hwl_log(LIVECOMP_BUILD_ID "\nHardware-merge lab %s\n",lab==6 ? "F: the timing block":lab==3 ? "C: start in step with the vsync":lab==2 ? "B: max job on other channels":"A: DARK subtract route");
    if (!hwl.alloc) hwl.alloc=fio_malloc(3*(HWL_PLANE+128)+64);
    if (!hwl.alloc) { hwl_log("No memory\n");hwl_flush(card);return 0; }
    uint8_t *p=hwl_uncached((void *)(((uintptr_t)hwl.alloc+63)&~(uintptr_t)63));
    hwl.a=p;hwl.b=p+((HWL_PLANE+127)&~63u);hwl.out=hwl.b+((HWL_PLANE+127)&~63u);
    hwl_fill();
    sync_caches();
    return 1;
}
/* lab: 1 = A, 2 = B, 3 = C, 6 = F (D: git 493bc22, E: git 1882a49). phase 0: x5 full-res Live View running at 3 fps;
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
            if (lab==6) { hwl.rf=hwl.wf=F2;hwf_run(card,r,cap,acc); }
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
    if (hwl.ready==6) {
        snprintf(s,sizeof(s),"HW lab F: %s, frame %s %d ms",hwl.unsafe ? "DMA stuck, reboot":hwl.lv_ok ? "MERGE ROUTE OPEN":"done, log saved",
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
