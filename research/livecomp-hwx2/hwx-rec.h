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
#endif
