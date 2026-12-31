/* GPL-2.0-or-later. Merge of two whole RAW14 frames by the image pipeline
 * while Live View runs (EOS M 2.0.2): ~120 ms instead of ~1.5-2 s.
 *
 *   UNPACK24 (accumulator, read channel 40, connection 0) \
 *   DSUNPACK (new frame,   read channel 41, connection 1) -> DARK -> PACK16
 *     -> connection 16 -> write channel 0x13 -> accumulator (in place)
 *
 * DARK computes max(a,b) or clip(a+b+S) on 14-bit samples. Live View keeps
 * this route closed with 0 in the two registers below; another value opens
 * it, 0 closes it again. Camera (LCX18, 2026-12-31): 100 of 100 consecutive
 * 3 fps frames merged, every capture complete, no vsync lost.
 *
 * Only between two readouts: with the route open no sensor data arrives.
 * How this was found: HARDWARE-MERGE.md. Included by fullres-lv.c. */
#ifndef LIVECOMP_HW_MERGE_H
#define LIVECOMP_HW_MERGE_H

#define LCHW_ROUTE_A 0xC0F37000u
#define LCHW_ROUTE_B 0xC0F37008u
#define LCHW_OPEN_A 0xFFFFu
#define LCHW_OPEN_B 0x7FFFFFFFu
#define LCHW_WR 0x13u                /* edmac_memcpy's write channel: release its lock first */
#define LCHW_RA 40u
#define LCHW_RB 41u
#define LCHW_PITCH 9240u             /* 5280 packed samples */
#define LCHW_FLAGS 0x20000000u
#define LCHW_TIMEOUT_US 250000u
#define LCHW_JOB_MS 200u             /* time allowed for a job (measured: 119 ms, back after 126-140) */
#define LCHW_READOUT_MS 185u         /* sensor readout at the end of a frame, times k */
enum { LCHW_COPY,LCHW_MAX,LCHW_SUM };
enum { LCHW_E_LOCK=1,LCHW_E_BUSY=2,LCHW_E_TIMEOUT=4,LCHW_E_SHORT=8,LCHW_E_STUCK=16,LCHW_E_UNLOCK=32,
       LCHW_E_UNITS=64,LCHW_E_SIZE=128,LCHW_E_DATA=256,LCHW_E_CAPTURE=512 };
static const uint32_t lchw_unit[4]={0xC0F08120u,0xC0F08000u,0xC0F08060u,0xC0F08070u};   /* PACK16, DARK, DSUNPACK, UNPACK24 */
enum { LCHW_REGS=18 };
static const uint32_t lchw_reg[LCHW_REGS]={                 /* [0] operation, [1] offset S */
    0xC0F08004u,0xC0F08010u,0xC0F08014u,0xC0F08018u,0xC0F08104u,0xC0F082D0u,0xC0F0839Cu,0xC0F082D8u,0xC0F08064u,
    0xC0F08274u,0xC0F08074u,0xC0F08260u,0xC0F082A0u,0xC0F082A4u,0xC0F08124u,0xC0F082B8u,0xC0F085B4u,0xC0F0827Cu};
static const uint32_t lchw_val[LCHW_REGS]={0,0,0x3FFFu,0x3FFFu,0,0,0,0,0x20u,0,0x20u,0,0,0,0x20u,1u,0x3FFFu,0};
static struct {
    unsigned on;                     /* checked in this session, usable */
    unsigned unsafe;                 /* a channel did not stop: buffers and lock are kept */
    unsigned saved,error,jobs,max_us,end_us;
    uint32_t was[LCHW_REGS];
} lchw;
static volatile unsigned lchw_cb;
static void lchw_cbr(void *ctx) { lchw_cb|=(unsigned)(uintptr_t)ctx; }     /* 1 write, 2 and 4 reads */
static unsigned lchw_lock(uint32_t *h)
{
    const uint32_t ids[]={edmac_channel_to_index(LCHW_WR),0x10000u|edmac_channel_to_index(LCHW_RA),0x10000u|edmac_channel_to_index(LCHW_RB),
        0x20010u,0x30000u,0x30001u,0x50002u,0x50003u,0x50006u,0x5001Du,0x5001Fu,0x80000u};
    return lchw_hold(ids,COUNT(ids),h);
}
static void lchw_units(unsigned on)
{
    if (on) for (unsigned i=0;i<4;i++) EngDrvOut(lchw_unit[i],1);
    else for (unsigned i=4;i-->0;) EngDrvOut(lchw_unit[i],0x80000000u);
}
/* Our own transfer only: the programmed address must still be ours. */
static unsigned lchw_idle(unsigned ch,uint32_t addr)
{
    if (!edmac_get_state(ch)) return 1;
    if (physical((void *)(uintptr_t)edmac_get_address(ch))!=addr) return 0;
    AbortEDmac(ch);
    for (unsigned i=0;i<20 && edmac_get_state(ch);i++) msleep(1);
    return !edmac_get_state(ch);
}
/* acc = op(acc,src), `rows` rows. *got: bytes written. 0 = done. */
static unsigned lchw_job(unsigned op,uint8_t *acc,const uint8_t *src,unsigned rows,unsigned black,unsigned *got,unsigned *us)
{
    uint32_t lock;unsigned rc=0;
    *got=*us=0;
    if (lchw.unsafe) return LCHW_E_STUCK;
    if (lchw_lock(&lock)) return LCHW_E_LOCK;
    if (edmac_get_state(LCHW_WR) || edmac_get_state(LCHW_RA) || edmac_get_state(LCHW_RB)) {
        if (lchw_release(lock)) { lchw.unsafe=1;return LCHW_E_BUSY|LCHW_E_UNLOCK; }
        return LCHW_E_BUSY;
    }
    sync_caches();                                       /* the CPU's part of acc into RAM */
    const uint32_t po=physical(acc),pb=physical(src),pa=op==LCHW_COPY ? pb:po,bytes=rows*LCHW_PITCH;   /* copy = max(b,b) */
    EngDrvOut(LCHW_ROUTE_A,LCHW_OPEN_A);EngDrvOut(LCHW_ROUTE_B,LCHW_OPEN_B);
    lchw_units(0);
    for (unsigned i=0;i<LCHW_REGS;i++) EngDrvOut(lchw_reg[i],
        i==0 ? (op==LCHW_SUM ? 0x01014u:0x31014u):i==1 ? (op==LCHW_SUM ? (0x4000u-black)&0x3FFFu:0u):lchw_val[i]);
    struct edmac_info info={0};info.xb=LCHW_PITCH;info.yb=rows-1;
    lchw_cb=0;
    RegisterEDmacCompleteCBR(LCHW_WR,lchw_cbr,(void *)1);
    RegisterEDmacCompleteCBR(LCHW_RA,lchw_cbr,(void *)2);RegisterEDmacCompleteCBR(LCHW_RB,lchw_cbr,(void *)4);
    ConnectWriteEDmac(LCHW_WR,16);ConnectReadEDmac(LCHW_RA,0);ConnectReadEDmac(LCHW_RB,1);
    SetEDmac(LCHW_WR,(void *)(uintptr_t)po,&info,LCHW_FLAGS);
    SetEDmac(LCHW_RA,(void *)(uintptr_t)pa,&info,LCHW_FLAGS);
    SetEDmac(LCHW_RB,(void *)(uintptr_t)pb,&info,LCHW_FLAGS);
    const unsigned t0=(unsigned)get_us_clock();
    StartEDmac(LCHW_WR,0);
    lchw_units(1);
    StartEDmac(LCHW_RA,2);StartEDmac(LCHW_RB,2);
    while (!(lchw_cb&1u) && (unsigned)get_us_clock()-t0<LCHW_TIMEOUT_US) msleep(1);
    *us=(unsigned)get_us_clock()-t0;
    *got=physical((void *)(uintptr_t)edmac_get_pointer(LCHW_WR))-po;
    if (!(lchw_cb&1u)) rc|=LCHW_E_TIMEOUT;
    if (*got!=bytes) rc|=LCHW_E_SHORT;
    if (*got>bytes) *got=0;
    lchw_units(0);
    EngDrvOut(LCHW_ROUTE_A,0);EngDrvOut(LCHW_ROUTE_B,0);
    const unsigned i0=lchw_idle(LCHW_RA,pa),i1=lchw_idle(LCHW_RB,pb),i2=lchw_idle(LCHW_WR,po);
    UnregisterEDmacCompleteCBR(LCHW_WR);UnregisterEDmacCompleteCBR(LCHW_RA);UnregisterEDmacCompleteCBR(LCHW_RB);
    if (!i0 || !i1 || !i2) { lchw.unsafe=1;return rc|LCHW_E_STUCK; }      /* keep the lock */
    if (lchw_release(lock)) { lchw.unsafe=1;rc|=LCHW_E_UNLOCK; }
    return rc;
}
/* Start of a session. A unit Canon has started belongs to Canon: hands off. */
static unsigned lchw_begin(unsigned pitch)
{
    memset(&lchw,0,sizeof(lchw));
    if (pitch!=LCHW_PITCH) { lchw.error=LCHW_E_SIZE;return 0; }
    for (unsigned i=0;i<4;i++) if (shamem_read(lchw_unit[i])==1) { lchw.error=LCHW_E_UNITS;return 0; }
    for (unsigned i=0;i<LCHW_REGS;i++) lchw.was[i]=shamem_read(lchw_reg[i]);
    lchw.saved=1;
    return 1;
}
/* Check during the warm-up, right after a vsync, nothing armed: copy the last
 * frame and compare 16 rows. The caller checks the next capture. */
static void lchw_probe(uint8_t *acc,const uint8_t *cap,unsigned rows)
{
    unsigned got,us;
    lchw.error=lchw_job(LCHW_COPY,acc,cap,rows,0,&got,&us);
    sync_caches();
    for (unsigned k=0;k<16 && !lchw.error;k++) {
        const unsigned y=(rows-1)*k/15;
        if (memcmp(acc+y*LCHW_PITCH,(const uint8_t *)(uintptr_t)physical(cap)+y*LCHW_PITCH,LCHW_PITCH)) lchw.error=LCHW_E_DATA;
    }
    lchw.on=!lchw.error;lchw.max_us=us;
}
/* End of a session: the registers as Canon left them. */
static void lchw_end(void)
{
    uint32_t lock;
    lchw.on=0;
    if (!lchw.saved || lchw.unsafe || lchw_lock(&lock)) return;
    for (unsigned i=0;i<LCHW_REGS;i++) EngDrvOut(lchw_reg[i],lchw.was[i]);
    if (lchw_release(lock)) lchw.unsafe=1;
}
#endif
