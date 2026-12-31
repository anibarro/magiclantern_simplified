/* Recorder for Canon's register writes (lab I). Called from the hooks on
 * engio_write and EngDrvOut, after livecomp's own changes, so the values are
 * the ones that reach the hardware. Research builds only (LC_HWX). */
#ifndef LIVECOMP_HWX_REC_H
#define LIVECOMP_HWX_REC_H
struct hwi_w { uint32_t reg,val,t; };
static struct hwi_w *hwi_rec;
static volatile unsigned hwi_n,hwi_max,hwi_on,hwi_lost;
static void hwi_put(uint32_t reg,uint32_t val)
{
    if (!hwi_on || (reg&0xFFFC0003u)!=0xC0F00000u) return;
    const unsigned irq=cli(),i=hwi_n;
    if (i<hwi_max) { hwi_n=i+1;hwi_rec[i].reg=reg;hwi_rec[i].val=val;hwi_rec[i].t=(uint32_t)get_us_clock(); }
    else hwi_lost++;
    sei(irq);
}
static void hwi_put_list(const uint32_t *l)
{
    if (!hwi_on || !l) return;
    for (unsigned i=0;i<4096 && l[2*i]!=0xFFFFFFFFu;i++) hwi_put(l[2*i],l[2*i+1]);
}
/* The EDMAC setups and starts of the same frames (lab K): kept per channel,
 * and put into the record as 3F000+4*channel=address (set) and
 * 3F200+4*channel=mode (start). */
struct hwk_dma { uint32_t addr,flags,mode,set_t,start_t;struct edmac_info info;uint8_t set,started; };
static struct hwk_dma hwk_dma[48];
static void hwk_set_hook(uint32_t *regs,uint32_t *stack,uint32_t pc)
{
    (void)stack;(void)pc;
    const uint32_t c=regs[0];
    if (!hwi_on || c>=48u || !regs[2]) return;
    hwk_dma[c].addr=regs[1];hwk_dma[c].info=*(const struct edmac_info *)(uintptr_t)regs[2];hwk_dma[c].flags=regs[3];
    hwk_dma[c].set_t=(uint32_t)get_us_clock();hwk_dma[c].set=1;
    hwi_put(0xC0F3F000u+4*c,regs[1]);
}
static void hwk_start_hook(uint32_t *regs,uint32_t *stack,uint32_t pc)
{
    (void)stack;(void)pc;
    const uint32_t c=regs[0];
    if (!hwi_on || c>=48u) return;
    hwk_dma[c].mode=regs[1];hwk_dma[c].start_t=(uint32_t)get_us_clock();hwk_dma[c].started=1;
    hwi_put(0xC0F3F200u+4*c,regs[1]);
}
#endif
