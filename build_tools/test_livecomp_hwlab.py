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
struct frlv_result { unsigned pitch,height,bytes,hooks; };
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
static unsigned cli(void) { return 0; }
static void sei(unsigned i) { (void)i; }
#include "hwx-rec.h"
#define MEM(a) (*(uint32_t *)(void *)&(uint32_t){0xE92D4000u|((a)&15u)})
static void (*hook_set)(uint32_t *,uint32_t *,uint32_t),(*hook_start)(uint32_t *,uint32_t *,uint32_t);
static unsigned hooks;
static int patch_hook_function(uint32_t a,uint32_t i,void (*f)(uint32_t *,uint32_t *,uint32_t),const char *n) { (void)n;assert(i>>16==0xE92D);if (a==0x1C5FCu) hook_set=f;else hook_start=f;hooks++;return 0; }
static int unpatch_memory(uint32_t a) { (void)a;hooks--;hook_set=hook_start=NULL;return 0; }
#define FRLV_RAW_TYPE_REG 0xC0F37014u
#define FRLV_RAW_TYPE 0x10u
static const uint32_t raw_write_chan=0x12;static uint32_t rawtype=0x10;
#define FRLV_VSYNC_RING 32u
/* Frame timing: 7000=0 holds it; without bit 0 of 1000 the block forgets its words. */
static unsigned tg_ok=1,raw_ok=3,off_n,on_n,cfg_ok=1,sel0,sel1,shut=1,fed=1;    /* raw_ok: the unit behind the clock has its two registers */
static uint8_t *scene;static uint32_t scene_bytes;
static unsigned frozen,dead,hold_t,holds,vsync_us[32],in_flight,done_pointer;static uint8_t *capture_target;
static unsigned frame_interval_ms(unsigned n) { return n<2 ? 0:(vsync_us[(n-1)%32]-vsync_us[(n-2)%32])/1000u; }
static void canon_frame(void);
static void vd(void) { if (holds && (frozen || dead)) return;while (clk-last_vsync_us>=333000u) { last_vsync_us+=333000u;vsync_us[vsyncs%32]=last_vsync_us;vsyncs++;
    if (in_flight && scene && raw_ok==3 && !sel0 && !sel1) { const unsigned n=fed==3 ? scene_bytes:8000;memcpy(capture_target,scene,n);done_pointer+=n; }
    in_flight=0;if (holds) canon_frame(); } }
static volatile unsigned observing;static int lv=1,lv_paused,lv_dispsize=1,pauses,resumes;
#define LV_PAUSED lv_paused
static unsigned get_ms_clock(void) { return clk/1000u; }
static int gui_calls;static void SetGUIRequestMode(int m) { (void)m;gui_calls++; }
static void PauseLiveView(void) { lv_paused=1;pauses++; }
static void resume_writes(void);
static void ResumeLiveView(void) { lv_paused=0;resumes++;dead=0;last_vsync_us=clk;resume_writes(); }
static void msleep(unsigned ms) {  clk+=ms*1000u;vd(); }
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
enum { OK,NO_OUTPUT,STUCK,BUSY_LOCK,SWAPPED,WRONG_ORDER2,NARROW,LATCH,TAP3,GATE,FEED,NOHOLD };
static int behave;static unsigned locks,armed_vs,sim_phase;
#define LIVECOMP_HWX_RES_H
static unsigned hwx_hold(const uint32_t *ids,unsigned n,uint32_t *h)
{ assert(n<=16);for (unsigned i=0;i<n;i++) assert(ids[i]!=0x50005 && ids[i]!=5);if (behave==BUSY_LOCK) return 4;assert(!locks);locks=1;*h=1;return 0; }
static unsigned hwx_release(uint32_t h) { assert(h==1 && locks);locks=0;return 0; }
static unsigned hwx_resource_list(uint32_t *a,uint32_t *b,unsigned n) { (void)n;a[0]=5;b[0]=1;return 1; }
static uint32_t edmac_channel_to_index(uint32_t c) { return c==0x13 ? 10:c-28; }
static struct { uint32_t addr,ptr,flags,state,bytes,conn;void (*cbr)(void *);void *ctx; } ch[64];
static void EngDrvOut(uint32_t a,uint32_t v) {
    assert(locks || holds || a>=0xC0F06000u || a<0xC0F02000u);
    if (holds && a==0xC0F07000u && !dead) {
        if (!v && !frozen) { vd();frozen=1;hold_t=clk; }
        if (v && frozen) { frozen=0;last_vsync_us+=clk-hold_t; }
    }
    if (holds && a==0xC0F01000u && !(v&1u) && !dead) { dead=1;tg_ok=0;frozen=0; }
    hwi_put(a,v);
    /* raw_ok 3: started; 0: stopped by all twelve writes, or without its settings. */
    if (holds && a==0xC0F01000u && !(v&2u)) { raw_ok=0;cfg_ok=0;sel0=5;sel1=3;shut=0; }        /* its reset values */
    if (holds) {
        static const uint32_t off[12]={0x37450,0x8D68,0x8D5C,0x8130,0x37A60,0x37B7C,0x83B0,0x8180,0x37AB8,0x8020,0x37270,0x8090};
        const uint32_t o=a-0xC0F00000u;
        if (o==0x37020u && v==0x220000u) cfg_ok=1;
        if (o==off[0] && v==0x80000000u) off_n=0;
        if (off_n<12 && o==off[off_n] && v==(o==0x8D5Cu || o==0x83B0u ? 0:0x80000000u) && ++off_n==12) { raw_ok=0;fed=0; }
        if (o==0x820Cu && v==0x50F0000u) on_n=1;
        if (o==0x81BCu && v==0x54u && on_n==1) on_n=2;
        if (o==0x8090u && v==1u && on_n==2 && cfg_ok) { on_n=0;raw_ok=3; }
        if (o==0x37000u) { sel0=v;shut|=!v; }            /* FEED: a 0 closes until the next reset */
        if (o==0x37008u) { sel1=v;shut|=!v; }
    }
    if (holds && a==0xC0F06014u && (reg[0x1000/4]&1u)) tg_ok=1;
    if (holds && a==0xC0F07000u && v && dead && tg_ok) { dead=0;last_vsync_us=clk; }
    if (a==FRLV_RAW_TYPE_REG) { rawtype=v;return; }
    if (a==0xC0F08000u && v==1) armed_vs=vsyncs;
    reg[(a&0x3FFFF)/4]=v;
}
static void stop_writes(void)
{
    static const uint32_t off[12]={0x37450,0x8D68,0x8D5C,0x8130,0x37A60,0x37B7C,0x83B0,0x8180,0x37AB8,0x8020,0x37270,0x8090};
    for (unsigned i=0;i<12;i++) EngDrvOut(0xC0F00000u+off[i],off[i]==0x8D5C || off[i]==0x83B0 ? 0:0x80000000u);
}
static void canon_frame(void)
{
    static const uint32_t on[][2]={{0x8180,0},{0x820C,0x50F0000},{0x8208,0x11},{0x81B8,0},{0x81BC,0x54},{0x8654,1},{0x8208,0},{0x37270,1},{0x8020,1},
        {0x37AB8,1},{0x8180,1},{0x83B0,1},{0x37B7C,1},{0x37A60,1},{0x8130,1},{0x8D5C,1},{0x8D68,1},{0x37450,1},{0x8090,1}};
    static struct edmac_info *low;if (!low) low=fio_malloc(sizeof(*low));
    low->xb=100;low->yb=3;
    stop_writes();
    for (unsigned k=0;k<3;k++) {                         /* two tables on channel 9, one on 8 */
        const uint32_t c=k==2 ? 8u:9u;
        if (hook_set) { uint32_t g[4]={c,0x1234000u+0x1000u*k,(uint32_t)(uintptr_t)low,0x20000000u};hook_set(g,0,0);uint32_t h[4]={c,2,0,0};hook_start(h,0,0); }
    }
    if (hook_start) { uint32_t h[4]={1,0,0,0};hook_start(h,0,0); }
    fed=3;ch[8].state=ch[9].state=1;
    for (unsigned i=0;i<COUNT(on);i++) EngDrvOut(0xC0F00000u+on[i][0],on[i][1]);
}
static void resume_writes(void)
{
    if (!holds) return;
    for (unsigned k=0;k<2;k++) {                         /* two modes, the last one counts */
        EngDrvOut(0xC0F37000u,0);EngDrvOut(0xC0F37008u,0);EngDrvOut(0xC0F37020u,k ? 0x220000u:1u);EngDrvOut(0xC0F37450u,0x80000000u);EngDrvOut(0xC0F370A0u,1);
        for (unsigned i=0;i<300;i++) EngDrvOut(0xC0F09000u+4*i,i);
        for (unsigned i=0;i<700;i++) EngDrvOut(0xC0F03800u+4*(i%200),i+5);
        msleep(100);canon_frame();
    }
}
static void RegisterEDmacCompleteCBR(int c,void (*f)(void *),void *x) { ch[c].cbr=f;ch[c].ctx=x; }
static void UnregisterEDmacCompleteCBR(int c) { ch[c].cbr=0; }
static void ConnectWriteEDmac(unsigned c,unsigned w) { assert((c==0x13 && w==16) || (c==0x12 && !w));ch[c].conn=w; }
static void ConnectReadEDmac(unsigned c,unsigned w) { assert(c==40||c==41);ch[c].conn=w; }
static void SetEDmac(unsigned c,void *a,struct edmac_info *i,int f)
{ if (c==9 || c==8) { assert(!ch[c].state && i->xb==100 && f==0x20000000);ch[c].addr=(uint32_t)(uintptr_t)a;return; }
  assert(locks && !ch[c].state);ch[c].addr=ch[c].ptr=(uint32_t)(uintptr_t)a;ch[c].bytes=i->xb*(i->yb+1);ch[c].flags=(uint32_t)f;assert(ch[c].addr>=LOW && ch[c].addr+ch[c].bytes<=LOW+SPAN); }
static uint32_t edmac_get_state(uint32_t c) { assert(locks || c==0x12 || c<10);return ch[c].state; }
static uint32_t edmac_get_address(uint32_t c) { return ch[c].addr; }
static uint32_t edmac_get_flags(uint32_t c) { return ch[c].flags; }
static struct edmac_info edmac_get_info(uint32_t c) { (void)c;struct edmac_info i={0};return i; }
static uint32_t edmac_get_pointer(uint32_t c) { return ch[c].ptr; }
static void AbortEDmac(unsigned c) { if (behave!=STUCK) ch[c].state=0; }
static void finish(unsigned c) { ch[c].state=0;ch[c].ptr=ch[c].addr+ch[c].bytes;if (ch[c].cbr) ch[c].cbr(ch[c].ctx); }
static void StartEDmac(unsigned c,int m)
{
    if (c==1) return;
    if (c==9 || c==8) { assert(m==2);const unsigned k=(ch[c].addr-0x1234000u)/0x1000u;fed=k==fed ? k+1:0;ch[c].state=k>0;return; }
    (void)m;ch[c].state=1;
    const unsigned w=ch[0x12].state ? 0x12:0x13;
    if (!(ch[40].state && ch[41].state && ch[w].state)) return;
    #define R(a) reg[((a)&0xFFFF)/4]
    assert(R(0xC0F08000)==1 && R(0xC0F08060)==1 && R(0xC0F08070)==1 && (R(0xC0F08120)==1)==(w==0x13));
    finish(40);finish(41);
    if (behave==NO_OUTPUT || behave==STUCK || R(0xC0F082D0)!=0) return;
    /* Open only while the RAW unit has no settings. */
    if (behave==GATE && ((sel0!=5 && sel0!=0x100) || sel1!=3)) return;
    if (behave==FEED && (!sel0 || !sel1 || shut)) return;
    if (behave==NOHOLD) return;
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
static uint32_t simbytes;
static unsigned raw_dma_abort(void) { in_flight=0;return 1; }
static void arm_from_task(void) { in_flight=1;done_pointer=physical(capture_target)+(scene ? 0:simbytes); }
#include "hwx-lab.h"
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
    struct frlv_result r={9240,400,9240*400,5};                  /* short "full frame": same code */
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
    /* Lab L: the values that open the route are found and switched in a normal
     * frame; or, if a 0 closes it for good, reset and Canon's exact restart. */
    static const int ec[]={GATE,FEED,NOHOLD};
    simbytes=r.bytes;scene_bytes=r.bytes;scene=malloc(r.bytes);
    { uint32_t s=1;for (unsigned i=0;i<r.bytes/2;i++) { s=s*1103515245u+12345u;((uint16_t *)(void *)scene)[i]=(uint16_t)(s>>13); } }
    for (unsigned k=0;k<COUNT(ec);k++) {
        reset(ec[k]);holds=1;clk=0;last_vsync_us=0;vsyncs=0;frozen=dead=0;tg_ok=1;raw_ok=3;cfg_ok=1;off_n=on_n=0;fed=3;sel0=sel1=0;shut=1;memset(&hwl,0,sizeof(hwl));
        reg[0x7000/4]=1;reg[0x6004/4]=1;reg[0x6014/4]=0x7813;reg[0x7138/4]=0xc;reg[0x1000/4]=0x2405b6e7;reg[0x1004/4]=0x240536e7;
        reg[0x8090/4]=1;reg[0x8020/4]=1;reg[0x820C/4]=0x50F0000;reg[0x81BC/4]=0x54;reg[0x370A0/4]=1;reg[0x8130/4]=1;
        assert(!hwl_phase(&card,12,0,&r,cap,acc));
        if (getenv("SHOW")) { puts(strstr(hwl_text,"  Reference"));fflush(stdout); }
        assert(reg[0x7000/4]==1 && reg[0x1000/4]==0x2405b6e7 && raw_ok==3 && cfg_ok && reg[0x8090/4]==1 && !hwi_lost && !hwi_on && !hooks && !sel0 && !sel1);
        if (ec[k]!=NOHOLD) assert(hwl.full_ran[0] && !hwl.full_bad[0] && hwl.lv_ok==100 && hwm.ready);
        else assert(!hwl.full_ran[0] && !hwm.ready);
        if (ec[k]==GATE) assert(strstr(hwl_text,"37000=5 37008=3: merge OPEN"));
        if (hwm.ready) {                                 /* the composite's own call: exact, and the capture still works */
            unsigned us,bytes,m[6];uint8_t *want=malloc(r.bytes);
            uint16_t x[8],y[8];
            for (unsigned i=0;i<r.bytes/2;i++) ((uint16_t *)(void *)acc)[i]=(uint16_t)(i*40503u>>3);
            for (unsigned i=0;i<r.bytes/14;i++) { lc_raw14_unpack((uint16_t *)(void *)(acc+14*i),x);lc_raw14_unpack((uint16_t *)(void *)(cap+14*i),y);
                for (unsigned q=0;q<8;q++) x[q]=MAX(x[q],y[q]);
                lc_raw14_pack((uint16_t *)(void *)(want+14*i),x); }
            hwl_wait_vd(1,40);
            assert(!hwm_merge(acc,cap,r.height,&us) && !memcmp(acc,want,r.bytes) && hwm.ready);
            assert(hwh_capture(&r,cap,&bytes,m)==2);free(want);
        }
        if (ec[k]==FEED) assert(strstr(hwl_text,"Reset, settings, exact restart: merge OPEN"));
        dead=1;tg_ok=0;hwl_finish(&card);assert(!dead && !locks);
        assert(hwl_n<sizeof(hwl_text)-1024);
        printf("lab L case %d: %s, log %d bytes (%d s)\n",ec[k],hwl_summary(),hwl_n,clk/1000000u);
        puts(strstr(hwl_text,"Reference"));
        holds=0;
    }
    free(scene);scene=NULL;
    hwl_failed(&card,12,"test");assert(strstr(hwl_text,"Screen: test"));
    puts("PASS: hardware-merge lab logic (two-pass maximum exact, failures contained)");
    return 0;
}
'''
def main():
    with tempfile.TemporaryDirectory() as tmp:
        p=Path(tmp);(p/'t.c').write_text(CODE)
        subprocess.run([os.environ.get('CC','cc'),'-std=gnu99','-O2','-Wall','-Wextra','-Wno-unused-function','-Wno-format',
            '-I'+str(ROOT/'modules/livecomp'),'-I'+str(ROOT/'research/livecomp-hwx2'),str(p/'t.c'),'-o',str(p/'t')],check=True)
        subprocess.run([str(p/'t')],check=True)
if __name__=='__main__': main()
