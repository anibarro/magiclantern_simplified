#!/usr/bin/env python3
"""Hardware-merge lab (research/livecomp-hwx2/hwx-lab.h) on a simulated image
pipeline: UNPACK24/DSUNPACK -> DARK -> PACK16 between three EDMAC channels.
Proves the lab's own logic, NOT that the camera's hardware behaves this way."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[1]
CODE=r'''
#define _GNU_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#define MIN(a,b) ((a)<(b)?(a):(b))
#define MAX(a,b) ((a)>(b)?(a):(b))
#define COUNT(a) (sizeof(a)/sizeof((a)[0]))
#define LIVECOMP_BUILD_ID "SIM"
#include "raw14-max.h"
#define LOW 0x10000000u
#define ALIAS 0x40000000u
#define SPAN 0x06000000u
struct edmac_info { unsigned off1a,off1b,off2a,off2b,off3,xa,xb,ya,yb,xn,yn; };
struct card_info { const char *drive_letter; };
struct frlv_result { unsigned pitch,height,bytes; };
static struct { uint32_t cache_alias_mask; } livecomp_camera={ALIAS};
static unsigned physical(const void *p) { return (unsigned)(uintptr_t)p&~ALIAS; }
static int ml_shutdown_requested;
static uint32_t heap=LOW+0x5000000u;
static void *fio_malloc(unsigned n) { uint32_t p=heap;heap+=(n+127)&~63u;assert(heap<LOW+SPAN);return (void *)(uintptr_t)(p|ALIAS); }
static void fio_free(void *p) { (void)p; }
static void sync_caches(void) {}
static unsigned clk;static unsigned get_us_clock(void) { return clk+=7; }
static unsigned vsyncs,last_vsync_us;static void EngDrvOut(uint32_t a,uint32_t v);
#define EngDrvOutLV EngDrvOut
#define FRLV_RAW_TYPE_REG 0xC0F37014u
#define FRLV_RAW_TYPE 0x10u
static const uint32_t raw_write_chan=0x12;static uint32_t rawtype=0x10;
static void vd(void) { while (clk-last_vsync_us>=333000u) { last_vsync_us+=333000u;vsyncs++; } }
static volatile unsigned observing;static int lv=1,lv_paused,lv_dispsize=1,pauses,resumes;
#define LV_PAUSED lv_paused
static unsigned get_ms_clock(void) { return clk/1000u; }
static void PauseLiveView(void) { lv_paused=1;pauses++; }
static void ResumeLiveView(void) { lv_paused=0;resumes++; }
static unsigned in_task;static void task_step(void);
/* The probe task runs to its end at once; task_step() plays the camera. */
static void task_create(const char *n,int p,int s,void (*f)(void *),int a) { (void)n;(void)s;(void)a;assert(p>0x1e);in_task=1;f(0);in_task=0; }
static void msleep(unsigned ms) { if (in_task) task_step(); clk+=ms*1000u;vd(); }
static void show_text(const char *s) { (void)s; }
#define FILE_ int
#define FILE void
static unsigned written,files;
static void *FIO_CreateFile(const char *n) { (void)n;files++;return &files; }
static int FIO_WriteFile(void *f,const void *p,unsigned n) { (void)f;(void)p;written+=n;return (int)n; }
static void FIO_CloseFile(void *f) { (void)f; }
/* registers */
static uint32_t reg[0x10000];
static uint32_t shamem_read(uint32_t a) { return reg[(a&0x3FFFF)/4]; }
/* simulated behaviour */
enum { OK,NO_OUTPUT,STUCK,BUSY_LOCK,SWAPPED,WRONG_ORDER2,NARROW,LATCH,TAP3,GATE };
static int behave;static unsigned locks,armed_vs,sim_phase;
#define LIVECOMP_HWX_RES_H
static unsigned hwx_hold(const uint32_t *ids,unsigned n,uint32_t *h)
{ assert(n<=16);for (unsigned i=0;i<n;i++) assert(ids[i]!=0x50005 && ids[i]!=5);if (behave==BUSY_LOCK) return 4;assert(!locks);locks=1;*h=1;return 0; }
static unsigned hwx_release(uint32_t h) { assert(h==1 && locks);locks=0;return 0; }
static unsigned hwx_resource_list(uint32_t *a,uint32_t *b,unsigned n) { (void)n;a[0]=5;b[0]=1;return 1; }
static uint32_t edmac_channel_to_index(uint32_t c) { return c==0x13 ? 10:c-28; }
static struct { uint32_t addr,ptr,flags,state,bytes,conn;void (*cbr)(void *);void *ctx; } ch[64];
static void EngDrvOut(uint32_t a,uint32_t v) {
    assert(locks);
    if (a==FRLV_RAW_TYPE_REG) { rawtype=v;return; }
    if (a==0xC0F08000u && v==1) armed_vs=vsyncs;
    reg[(a&0x3FFFF)/4]=v;
}
static void RegisterEDmacCompleteCBR(int c,void (*f)(void *),void *x) { ch[c].cbr=f;ch[c].ctx=x; }
static void UnregisterEDmacCompleteCBR(int c) { ch[c].cbr=0; }
static void ConnectWriteEDmac(unsigned c,unsigned w) { assert((c==0x13 && w==16) || (c==0x12 && !w));ch[c].conn=w; }
static void ConnectReadEDmac(unsigned c,unsigned w) { assert(c==40||c==41);ch[c].conn=w; }
static void SetEDmac(unsigned c,void *a,struct edmac_info *i,int f)
{ assert(locks && !ch[c].state);ch[c].addr=ch[c].ptr=(uint32_t)(uintptr_t)a;ch[c].bytes=i->xb*(i->yb+1);ch[c].flags=(uint32_t)f;assert(ch[c].addr>=LOW && ch[c].addr+ch[c].bytes<=LOW+SPAN); }
static uint32_t edmac_get_state(uint32_t c) { assert(locks);return ch[c].state; }
static uint32_t edmac_get_address(uint32_t c) { return ch[c].addr; }
static uint32_t edmac_get_pointer(uint32_t c) { return ch[c].ptr; }
static void AbortEDmac(unsigned c) { if (behave!=STUCK) ch[c].state=0; }
static void finish(unsigned c) { ch[c].state=0;ch[c].ptr=ch[c].addr+ch[c].bytes;if (ch[c].cbr) ch[c].cbr(ch[c].ctx); }
static void StartEDmac(unsigned c,int m)
{
    (void)m;ch[c].state=1;
    const unsigned w=ch[0x12].state ? 0x12:0x13;
    if (!(ch[40].state && ch[41].state && ch[w].state)) return;
    #define R(a) reg[((a)&0xFFFF)/4]
    assert(R(0xC0F08000)==1 && R(0xC0F08060)==1 && R(0xC0F08070)==1 && (R(0xC0F08120)==1)==(w==0x13));
    finish(40);finish(41);
    if (behave==NO_OUTPUT || behave==STUCK || R(0xC0F082D0)!=0) return;
    if (behave==GATE && reg[(0xC0F38310u&0x3FFFF)/4]!=0x80000000u) return;     /* one register keeps it closed */
    if (behave==LATCH && !sim_phase && vsyncs==armed_vs) return;      /* settings taken over at the vsync only */
    if (w==0x12 && (behave!=TAP3 || rawtype!=3)) return;
    if (w==0x13 && behave==TAP3 && !sim_phase) return;
    assert(ch[40].conn==0 && ch[41].conn==1);
    const uint16_t *a=(void *)(uintptr_t)ch[40].addr,*b=(void *)(uintptr_t)ch[41].addr;uint16_t *o=(void *)(uintptr_t)ch[w].addr;
    const int s=(int)(R(0xC0F08010)&(behave==NARROW ? 0x1FFFu:0x3FFFu)),l=(int)R(0xC0F08014);
    for (unsigned k=0;k<ch[w].bytes/14;k++,a+=7,b+=7,o+=7) {
        uint16_t x[8],y[8],z[8];lc_raw14_unpack(a,x);lc_raw14_unpack(b,y);
        for (unsigned i=0;i<8;i++) { int v=(behave==SWAPPED ? y[i]-x[i]:x[i]-y[i])+s;
            const int g=(s^0x2000)-0x2000;                       /* LCX8 on the camera: signed offset */
            if (R(0xC0F08004)==0x31014u) v=MAX(x[i]+g,y[i]);
            if (R(0xC0F08004)==0x1014u) v=x[i]+y[i]+g;
            z[i]=(uint16_t)(v<0 ? 0:v>l ? l:v); }
        lc_raw14_pack(o,z);
        if (behave==WRONG_ORDER2 && ch[40].flags==0x20000000u) { uint16_t t=o[0];o[0]=o[1];o[1]=t; }
    }
    finish(w);
}
#include "hwx-lab.h"
static void task_step(void)
{
    if (++in_task==3) { reg[(0xC0F38310u&0x3FFFF)/4]=0x80000000u; }        /* Canon opens the route */
    if (in_task==6) hwd.stop=1;
}
static void reset(int b)
{
    memset(ch,0,sizeof(ch));memset(reg,0,sizeof(reg));locks=0;behave=b;heap=LOW+0x5000000u;hwl.alloc=0;hwl_n=0;rawtype=0x10;sim_phase=0;
    for (unsigned i=0;i<G_N;i++) reg[(hwl_reg[i]&0xFFFF)/4]=0x100+i;
}
int main(void)
{
    const int fd=memfd_create("ram",0);assert(fd>=0 && !ftruncate(fd,SPAN));
    assert(mmap((void *)(uintptr_t)LOW,SPAN,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_FIXED,fd,0)==(void *)(uintptr_t)LOW);
    assert(mmap((void *)(uintptr_t)(LOW|ALIAS),SPAN,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_FIXED,fd,0)!=MAP_FAILED);
    struct card_info card={"B"};
    struct frlv_result r={9240,400,9240*400};                  /* short "full frame": same code */
    uint8_t *cap=(uint8_t *)(uintptr_t)(LOW|ALIAS),*acc=(uint8_t *)(uintptr_t)(LOW+0x2000000u);
    static const int cases[]={OK,SWAPPED,WRONG_ORDER2,NARROW,NO_OUTPUT,STUCK,BUSY_LOCK};
    for (unsigned k=0;k<COUNT(cases);k++) {
        reset(cases[k]);
        uint32_t s=1;for (unsigned i=0;i<r.bytes/2;i++) { s=s*1103515245u+12345u;((uint16_t *)(void *)cap)[i]=(uint16_t)(s>>13); }
        const unsigned u=hwl_phase(&card,1,0,&r,cap,acc);
        const int merges=cases[k]==OK || cases[k]==SWAPPED || cases[k]==WRONG_ORDER2;
        assert(u==(cases[k]==STUCK));
        assert(hwl.full_ran[0]==(unsigned)merges);
        if (merges) { assert(!hwl.full_bad[0] && hwl.best>=0 && hwl.swap==(cases[k]==SWAPPED)); }
        if (cases[k]==WRONG_ORDER2) assert(hwl.rf==F4);
        if (cases[k]==NARROW) assert(hwl.best<0 && hwl.exact>0);
        if (cases[k]!=STUCK) {
            assert(!locks);
            for (unsigned i=0;i<G_N;i++) assert(reg[(hwl_reg[i]&0xFFFF)/4]==0x100+i);     /* put back */
            assert(!hwl_phase(&card,1,1,&r,cap,acc) && hwl.full_ran[1]==(unsigned)merges);
        } else assert(locks && hwl_phase(&card,1,1,&r,cap,acc));                      /* nothing more runs */
        assert(hwl_n<sizeof(hwl_text)-1024);                /* log not truncated */
        printf("case %d: %s\n",cases[k],hwl_summary());
    }
    /* A unit Canon has running is never touched. */
    reset(OK);reg[0x8120/4]=1;assert(!hwl_phase(&card,1,0,&r,cap,acc) && !hwl.ndone && reg[0x8120/4]==1);
    /* Lab C: finds the start that works, uses it for the whole frame. */
    static const int cc[]={LATCH,TAP3,NO_OUTPUT,OK,STUCK};
    for (unsigned k=0;k<COUNT(cc);k++) {
        reset(cc[k]);clk=0;last_vsync_us=0;vsyncs=0;
        uint32_t s=1;for (unsigned i=0;i<r.bytes/2;i++) { s=s*1103515245u+12345u;((uint16_t *)(void *)cap)[i]=(uint16_t)(s>>13); }
        const unsigned u=hwl_phase(&card,3,0,&r,cap,acc),none=cc[k]==NO_OUTPUT || cc[k]==STUCK;
        assert(u==(cc[k]==STUCK));
        assert(hwl.full_ran[0]==!none && !hwl.full_bad[0]);
        if (cc[k]==LATCH) assert(hwc_best.vds==1 && !hwc_best.slurp);
        if (cc[k]==TAP3) assert(hwc_best.slurp && hwc_best.rawtype==3 && !hwc_best.vds);
        if (cc[k]==OK) assert(!hwc_best.vds && !hwc_best.slurp);
        if (none) assert(!hwl.lv_ok);
        if (!u) {
            assert(!locks && rawtype==0x10 && hwl_n<sizeof(hwl_text)-1024);
            for (unsigned i=0;i<G_N;i++) assert(reg[(hwl_reg[i]&0xFFFF)/4]==0x100+i);
            sim_phase=1;
            assert(!hwl_phase(&card,3,1,&r,cap,acc));
            if (!none) assert(hwl.full_ran[1] && !hwl.full_bad[1]);
        }
        printf("lab C case %d: %s (%d s)\n",cc[k],hwl_summary(),clk/1000000u);
    }
    /* Lab D: finds the register, sees the flip in the timeline. */
    static const int dc[]={GATE,NO_OUTPUT};
    for (unsigned k=0;k<COUNT(dc);k++) {
        reset(dc[k]);clk=0;last_vsync_us=0;vsyncs=0;
        for (unsigned i=0;i<HWD_REGS;i++) reg[(hwd_reg(i)&0x3FFFF)/4]=i<LC_PAUSE_ABC ? lc_pause_regs[i].paused+5:7;
        uint32_t s=1;for (unsigned i=0;i<r.bytes/2;i++) { s=s*1103515245u+12345u;((uint16_t *)(void *)cap)[i]=(uint16_t)(s>>13); }
        const uint32_t closed=reg[(0xC0F38310u&0x3FFFF)/4];
        assert(hwl_begin(&card,4));
        hwd_pause_resume(&card);assert(pauses==resumes && pauses==2*(int)(k+1) && !hwl.unsafe && !locks);
        reg[(0xC0F38310u&0x3FFFF)/4]=closed;
        assert(!hwl_phase(&card,4,0,&r,cap,acc));
        for (unsigned i=0;i<HWD_REGS;i++) assert(reg[(hwd_reg(i)&0x3FFFF)/4]==(i<LC_PAUSE_ABC ? lc_pause_regs[i].paused+5:7));  /* all put back */
        assert(hwl.full_ran[0]==(dc[k]==GATE) && !hwl.full_bad[0] && (hwl.lv_ok>0)==(dc[k]==GATE));
        assert(hwd_start());hwd_stop(&card,"Leaving x5",0);
        hwl_finish(&card);
        if (dc[k]==GATE) assert(strstr(hwl_text," WORKS") && strstr(hwl_text,"f38310=80000000"));
        assert(hwl_n<sizeof(hwl_text)-1024);
        printf("lab D case %d: %s, log %d bytes\n",dc[k],hwl_summary(),hwl_n);
        if (dc[k]==GATE) printf("%s",strstr(hwl_text,"Single registers"));
    }
    hwl_failed(&card,4,0,"test");assert(strstr(hwl_text,"Screen: test"));
    puts("PASS: hardware-merge lab logic (two-pass maximum exact, failures contained)");
    return 0;
}
'''
def main():
    with tempfile.TemporaryDirectory() as tmp:
        p=Path(tmp);(p/'t.c').write_text(CODE)
        subprocess.run([os.environ.get('CC','cc'),'-std=gnu99','-O2','-Wall','-Wextra','-Wno-unused-function','-Wno-format',
            '-I'+str(ROOT/'modules/livecomp'),'-I'+str(ROOT/'research/livecomp-hwx2'),'-I'+str(ROOT/'research/livecomp-hwx'),str(p/'t.c'),'-o',str(p/'t')],check=True)
        subprocess.run([str(p/'t')],check=True)
if __name__=='__main__': main()
