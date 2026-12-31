#!/usr/bin/env python3
"""Hardware merge in Live Composite and Live Bulb (hw-merge.h, LCM72).

fullres-lv.c on test_livecomp_frlv.py's simulated camera plus a model of the
merge pipeline: 120 ms per frame, closed while Live View's two route registers
are 0; a capture is spoiled if the route is open, or the capture not armed,
when the readout (last 185 ms of a frame) begins. Every sample has 20 DN of dark
signal, a bright patch clips in a sum and has 500 DN: with the lens covered only
those remain. A light moves on in EVERY
frame, captured or not: a missed frame is a cut in its trail. Not hardware
evidence."""
from pathlib import Path
import tempfile
import test_livecomp_frlv as base

HW = r'''
#include "raw14-max.h"
#define MS 1000u
static uint8_t *big[8];static unsigned nbig;
static uint8_t *host(uint32_t a){ for (unsigned i=0;i<nbig;i++) if (a-(uint32_t)(uintptr_t)big[i]<33000000u) return big[i]+(a-(uint32_t)(uintptr_t)big[i]); abort(); }
static uint32_t hreg[0x10000];static int hw_mode;   /* 0 good, 1 route never opens, 2 stops at job fail_at, 3 lock refused, 4 capture lost after a job */
static unsigned hw_jobs,fail_at,held,spoiled,late_us,late_job,opened_at,closed_at,arm_at;
static struct { uint32_t addr,bytes,state,conn; } hc[64];
static void (*hw_cb)(void *);static unsigned hw_done_at;
static unsigned route(void){ return hreg[0x37000/4]==0xFFFFu && hreg[0x37008/4]==0x7FFFFFFFu; }
unsigned lchw_hold(const uint32_t *ids,unsigned n,uint32_t *h){ assert(n==12 && ids[3]==0x20010u && !held);if (hw_mode==3) return 4;held=1;*h=7;return 0; }
unsigned lchw_release(uint32_t h){ assert(h==7 && held);held=0;return 0; }
uint32_t edmac_channel_to_index(uint32_t ch){ return ch; }
static void hw_reg(uint32_t a,uint32_t v)
{
    const unsigned was=route();
    hreg[(a&0x3FFFFu)/4]=v;
    if (!was && route()) { assert(!slurp_armed);opened_at=now_us; }
    if (was && !route()) closed_at=now_us;
}
static void hw_start(unsigned ch)
{
    hc[ch].state=1;
    if (!(hc[0x13].state && hc[40].state && hc[41].state)) return;
    assert(held && hc[0x13].conn==16 && hc[40].conn==0 && hc[41].conn==1 && hc[0x13].bytes==hc[40].bytes && hc[40].bytes==hc[41].bytes);
    assert(hreg[0x8000/4]==1 && hreg[0x8060/4]==1 && hreg[0x8070/4]==1 && hreg[0x8120/4]==1 && hreg[0x8014/4]==0x3FFF);
    assert(!slurp_armed);
    hw_jobs++;
    if (!route() || hw_mode==1 || (hw_mode==2 && hw_jobs==fail_at)) { hc[40].state=hc[41].state=0;return; }
    hw_done_at=now_us+120*MS;
}
static void hw_tick(void)
{
    if (!hw_done_at || now_us<hw_done_at) return;
    hw_done_at=0;
    const unsigned n=hc[0x13].bytes/14;const uint32_t op=hreg[0x8004/4],s=hreg[0x8010/4];
    uint16_t *o=(uint16_t *)(void *)host(hc[0x13].addr);const uint16_t *a=(uint16_t *)(void *)host(hc[40].addr),*b=(uint16_t *)(void *)host(hc[41].addr);
    if (op==0x31014u) { assert(!s);if (a==b) memmove(o,b,n*14);else { assert(o==a);lc_raw14_max(o,b,n); } }
    else {
        assert(op==0x1014u && o==a);const int g=(int)(s^0x2000)-0x2000;
        for (unsigned k=0;k<n;k++,o+=7,b+=7) { uint16_t x[8],y[8];lc_raw14_unpack(o,x);lc_raw14_unpack(b,y);
            for (unsigned i=0;i<8;i++) { const int v=x[i]+y[i]+g;x[i]=(uint16_t)(v<0 ? 0:v>16383 ? 16383:v); }
            lc_raw14_pack(o,x); }
    }
    hc[0x13].state=hc[40].state=hc[41].state=0;hc[0x13].addr+=0;hc[0x13].conn|=0x100;     /* pointer at the end */
    if (hw_cb) hw_cb((void *)1);
}
/* The scene: black border 2048, 2148 elsewhere, a light one step further in every frame. */
static unsigned light;
static void scene(uint8_t *d,unsigned w,unsigned h)
{
    static uint8_t *rows[2];uint16_t v[8];uint8_t *row=rows[lens_covered];
    if (!row) { rows[lens_covered]= row=malloc(w);for (unsigned k=0;k<w/14;k++) { for (unsigned i=0;i<8;i++) v[i]=k<9 ? 2048:lens_covered ? 2068:2148;lc_raw14_pack((uint16_t *)(void *)(row+14*k),v); } }
    for (unsigned y=0;y<h;y++) if (y>=28) memcpy(d+y*w,row,w);else for (unsigned k=0;k<w;k+=126) memcpy(d+y*w+k,row,MIN(126u,w-k));
    for (unsigned i=0;i<8;i++) v[i]=lens_covered ? 2548:9000;
    for (unsigned y=3000;y<3008;y++) for (unsigned k=200;k<210;k++) lc_raw14_pack((uint16_t *)(void *)(d+y*w+14*k),v);
    if (lens_covered) return;
    for (unsigned i=0;i<8;i++) v[i]=12000;
    for (unsigned y=1000+16*(light/60);y<1012+16*(light/60);y++) for (unsigned k=0;k<8;k++) lc_raw14_pack((uint16_t *)(void *)(d+y*w+14*(20+10*(light%60)+k)),v);
}
'''
MAIN = r'''

static unsigned pix(const uint8_t *a,unsigned x,unsigned y)      /* the saved buffer: DNG byte order */
{ uint16_t w[7],v[8];memcpy(w,a+y*9240u+x/8*14,14);for (unsigned i=0;i<7;i++) w[i]=(uint16_t)(w[i]>>8|w[i]<<8);lc_raw14_unpack(w,v);return v[x%8]; }
struct want { const char *name;unsigned fps,mode,hw,fail,limit,ms,on,jobs,gaps;const char *status;unsigned dark,dark_hw,extra; };   /* dark 1 on, 2 + Save unprocessed; extra 1: no room for LVTM */
int main(void)
{
    setvbuf(stdout,0,_IONBF,0);
    static const struct want w[]={
        {"composite 0.5 s",0,LC_MODE_COMPOSITE,0,0,40,500,1,41,0,"Composite saved: 40 frames"},
        {"composite 0.8 s",1,LC_MODE_COMPOSITE,0,0,8,800,1,9,0,"saved: 8 frames"},
        {"composite 1 s",2,LC_MODE_COMPOSITE,0,0,8,1000,1,9,0,"saved: 8 frames"},
        {"composite 4 s",7,LC_MODE_COMPOSITE,0,0,5,4000,1,6,0,"saved: 5 frames"},
        {"bulb 0.5 s",0,LC_MODE_BULB,0,0,40,500,1,41,0,"Bulb saved: 40 frames, 20 s"},
        {"bulb 2 s",4,LC_MODE_BULB,0,0,6,2000,1,7,0,"Bulb saved: 6 frames, 12 s"},
        {"route stays closed",0,LC_MODE_COMPOSITE,1,0,6,2000,0,1,0,"6 frames of 2.0 s (no hardware merge)"},
        {"lock refused, bulb",2,LC_MODE_BULB,3,0,6,2500,0,0,0,"6 frames of 2.5 s (no hardware merge)"},
        {"capture lost after the check",0,LC_MODE_COMPOSITE,4,0,6,2000,0,1,0,"6 frames of 2.0 s (no hardware merge)"},
        {"stops during 0.5 s",0,LC_MODE_COMPOSITE,2,10,20,500,0,10,0,"9 frames; hardware merge failed"},
        {"stops during 2.5 s: CPU goes on",5,LC_MODE_BULB,2,4,8,2500,0,4,0,"Bulb saved: 8 frames, 20 s"},
        {"bulb 0.5 s + dark",0,LC_MODE_BULB,0,0,20,500,1,41,0,"20 frames, 10 s, dark subtracted",1,20},
        {"bulb 1.5 s + dark",3,LC_MODE_BULB,0,0,5,1500,1,11,0,"5 frames, 7 s, dark subtracted",1,5},
        {"bulb 2.5 s + dark",5,LC_MODE_BULB,0,0,4,2500,1,9,0,"4 frames, 10 s, dark subtracted",1,4},
        {"bulb 4 s + dark: CPU keeps up",7,LC_MODE_BULB,0,0,4,4000,1,5,0,"4 frames, 16 s, dark subtracted",1,0},
        {"bulb 0.5 s + dark + unprocessed",0,LC_MODE_BULB,0,0,6,500,1,13,0,"6 frames, 3 s, dark subtracted",2,6},
        {"bulb 0.5 s, 2 darks: in place",0,LC_MODE_BULB,0,0,2,500,1,3,0,"2 frames, 1 s, dark subtracted",1,0},
        {"dark merge stops: CPU goes on",0,LC_MODE_BULB,2,11,6,500,0,11,0,"6 frames, 3 s, dark subtracted",1,3},
        {"no room for the light sum",0,LC_MODE_BULB,0,0,6,500,1,7,0,"6 frames, 3 s, dark subtracted",1,0,1},
        {"composite 0.5 s + dark",0,LC_MODE_COMPOSITE,0,0,6,500,1,7,0,"6 frames, dark subtracted",1,0},
    };
    volatile unsigned cancel=0;const char *status="";
    /* Every case with Debug ON and OFF: the same picture and message, and with
     * OFF no file but the picture and no trace hook. */
    for (unsigned k=0;k<sizeof(w)/sizeof(*w);k++) for (unsigned dbg=2;dbg-->0;) {
        static uint64_t sum_on;static char status_on[128];
        struct lc_frlv_options o={w[k].fps,w[k].limit,0,dbg,w[k].mode,w[k].dark>0,w[k].dark>1,LC_FORMAT_DNG,0,LC_INFO_FRAMES,1,1};
        reset();memset(hreg,0,sizeof(hreg));memset(hc,0,sizeof(hc));nbig=0;last_log[0]=0;hw_mode=w[k].hw;fail_at=w[k].fail;hw_jobs=held=spoiled=late_us=late_job=0;tmp_fail=w[k].extra;light=0;hw_done_at=0;closed_at=0;
        const unsigned bytes=9240u*3506u;dng_size_ok=2048+bytes;
        const unsigned u=livecomp_frlv_run(&card,&o,&cancel,&status);
        const char *q=NULL;if (dbg) { q=strstr(last_log,"HW_merge_want_on_jobs");unsigned v[9]={0};
        assert(q && sscanf(strchr(q,':')+1," %u,%u,%u,%u,%u,%x,%u,%u,%u",v,v+1,v+2,v+3,v+4,v+5,v+6,v+7,v+8)==9); }
        /* the trail in the saved picture */
        /* the light sum read back is in the capture buffer */
        const uint8_t *acc=lvbr_reads ? (uint8_t *)(((uintptr_t)big[0]+64u+63u)&~(uintptr_t)63):(uint8_t *)(((uintptr_t)big[1]+63u)&~(uintptr_t)63);unsigned lit=0,first=~0u,last=0;
        for (unsigned i=0;i<=light;i++) if (pix(acc,8*(20+10*(i%60)+4),1006+16*(i/60))>8000) { lit++;first=MIN(first,i);last=i; }

        unsigned dk[16]={0};
        if (dbg) { const char *d=strstr(last_log,"Dark_want_");d=strstr(d,": ")+2;for (unsigned i=0;i<16;i++) { dk[i]=strtoul(d,(char **)&d,10);d++; }
            if (w[k].dark) printf("  dark: state %u (%s), %u frames, %u in hardware, %u ms incl. the 10 s countdown\n",dk[2],status,dk[3],dk[14],dk[6]);
            assert(dk[14]==w[k].dark_hw && dk[15]==(w[k].dark==1 && w[k].dark_hw>0));
            if (w[k].dark_hw==w[k].limit) assert(dk[6]<10000+(w[k].limit+3)*w[k].ms+1000); }
        assert(tmp_files==(w[k].dark==1 && (w[k].dark_hw || w[k].extra)) && tmp_removed==tmp_files);
        const unsigned patch=pix(acc,1640,3004);assert(w[k].mode==LC_MODE_BULB ? (lit>=3 || w[k].limit==2) && (w[k].limit==2 || patch>=15000):patch>8000);
        const unsigned net=w[k].dark ? 80:100;
        const unsigned scene=pix(acc,3000,2000),n=w[k].mode==LC_MODE_BULB ? lit:1u;
        printf("%s: %s | %u jobs, %u spoiled, arm to readout at least %u ms, trail %u of %u, scene %u, period %u\n",w[k].name,status,hw_jobs,spoiled,late_us/1000,lit,last-first+1,scene,sim_seen_period);
        uint64_t sum=0;for (unsigned i=0;i<bytes/8;i++) sum=sum*31u+((const uint64_t *)(const void *)acc)[i];
        if (dbg) { sum_on=sum;snprintf(status_on,sizeof(status_on),"%s",status);assert(log_files); }
        else assert(!log_files && !csv_written && !last_log[0] && sum==sum_on && (strstr(status_on,"; DNG") ? !strncmp(status,status_on,strlen(status)):!strcmp(status,status_on)));
        if (dbg && getenv("SHOW")) { puts(q);puts(strstr(last_log,"Black_OB")); }
        assert(!u && zoom==1 && allocs==frees && unpatched==(dbg ? 5:4) && !locked && !held && !route());
        assert(strstr(status,w[k].status) && hw_jobs==w[k].jobs && !spoiled && sim_seen_period==w[k].ms*1000u);
        assert(lit==last-first+1 && (scene>2048+net*n-10 && scene<2048+net*n+10));
        if (w[k].dark) assert(lit==w[k].limit);
        if (w[k].limit==40) assert(lit==40 && !strstr(status,"late"));
        for (unsigned i=0;i<4;i++) assert(hw_mode==3 || !hreg[0x8014/4]);           /* registers put back */
    }
    puts("sim ok");return 0;
}
'''

def main():
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        (tmp / 'stub.h').write_text(base.STUB);(tmp / 'hw-res.h').write_text(base.HW_RES)
        for h in ('dryos.h', 'module.h', 'lens.h', 'raw.h', 'mem.h', 'patch.h', 'edmac.h', 'fps.h',
                  'shoot.h', 'propvalues.h', 'gui-common.h', 'powersave.h', 'vram.h', 'notify_box.h', 'zebra.h', 'bmp.h'):
            (tmp / h).write_text('#include "stub.h"\n')
        src = (base.MOD / 'fullres-lv.c').read_text()
        sim = base.SIM[:base.SIM.index('int main(void)')].replace('0x10012', '0x10010')
        def sub(s, reps):
            for a, b in reps:
                assert s.count(a) == 1, (s.count(a), a)
                s = s.replace(a, b)
            return s
        src = sub(src, (('(unsigned)p&~livecomp_camera.cache_alias_mask', '(uintptr_t)p&~(uintptr_t)livecomp_camera.cache_alias_mask'),
            ('static unsigned physical(', 'static uintptr_t physical('),
            ('regs[0]=(uint32_t)cmos_copy', 'regs[0]=(uint32_t)(uintptr_t)cmos_copy'),
            ('regs[1]=(uint32_t)adtg_copy', 'regs[1]=(uint32_t)(uintptr_t)adtg_copy'),
            ('#define FRLV_ALLOCATION 32488032u', '#define FRLV_ALLOCATION 32488032u\n#define LIVECOMP_BUILD_ID "host"')))
        sim = sim.replace('void *fio_malloc(size_t n)', HW + 'void *fio_malloc(size_t n)', 1)
        sim = sub(sim, (
            ('void EngDrvOut(uint32_t r,uint32_t v){ (void)r;(void)v; }', 'static unsigned sim_seen_period;\nvoid EngDrvOut(uint32_t r,uint32_t v){ hw_reg(r,v); }'),
            ('int edmac_get_state(uint32_t ch){ (void)ch;', 'int edmac_get_state(uint32_t ch){ if (ch!=0x12) return hc[ch].state;'),
            ('uint32_t edmac_get_pointer(uint32_t ch){ (void)ch;', 'uint32_t edmac_get_pointer(uint32_t ch){ if (ch!=0x12) return hc[ch].addr+(hc[ch].conn&0x100 ? hc[ch].bytes:0);'),
            ('uint32_t edmac_get_address(uint32_t ch){ (void)ch; return 0; }', 'uint32_t edmac_get_address(uint32_t ch){ return hc[ch].addr; }\nvoid UnregisterEDmacCompleteCBR(int ch){ if (ch==0x13) hw_cb=0; }'),
            ('void *ctx){ (void)ch; sim_cb=cbr;', 'void *ctx){ if (ch!=0x12) { if (ch==0x13) { assert(ctx==(void *)1);hw_cb=cbr; } return; } sim_cb=cbr;'),
            ('void ConnectWriteEDmac(unsigned ch,unsigned where){ (void)ch;(void)where; }', 'void ConnectWriteEDmac(unsigned ch,unsigned where){ if (ch!=0x12) hc[ch].conn=where; }\nvoid ConnectReadEDmac(unsigned ch,unsigned where){ hc[ch].conn=where; }'),
            ('int flags){ (void)ch;(void)flags; pending_dst=addr;', 'int flags){ if (ch!=0x12) { assert(held && !hc[ch].state && flags==0x20000000);hc[ch].addr=(uint32_t)(uintptr_t)addr;hc[ch].bytes=info->xb*(info->yb+1);return; } pending_dst=addr;'),
            ('void StartEDmac(unsigned ch,int flags){ (void)ch;(void)flags;', 'void StartEDmac(unsigned ch,int flags){ (void)flags;if (ch!=0x12) { hw_start(ch);return; } assert(!route());arm_at=now_us;'),
            ('slurp_dst=pending_dst; slurp_w', 'slurp_dst=host((uint32_t)(uintptr_t)pending_dst); slurp_w'),
            ('void AbortEDmac(unsigned ch){ (void)ch;', 'void AbortEDmac(unsigned ch){ if (ch!=0x12) { hc[ch].state=0;return; }'),
            ('allocs++; return calloc(1,n); }', 'allocs++; uint8_t *p=calloc(1,n);if (n>30000000u) { for (unsigned i=0;i<2;i++) if (nbig<2) { big[nbig++]=p;break; } } return p; }'),
            ('void fio_free(void *p){ frees++; free(p); }', 'static uint8_t *hold_big[2];void fio_free(void *p){ frees++;for (unsigned i=0;i<nbig;i++) if (big[i]==p) { free(hold_big[i]);hold_big[i]=p;return; } free(p); }'),
            ('        for (int i=0;i<slurp_w*slurp_h;i+=4096) slurp_dst[i]=(uint8_t)(slurp_frames*7+i);\n        memset(slurp_dst+slurp_w*slurp_h-8,0x11,8);\n',
             '        scene(slurp_dst,slurp_w,slurp_h);\n        { const unsigned ro=now_us-185000u;if (!slurp_warm) { if (arm_at>ro || closed_at>ro) spoiled++;else late_us=late_us ? MIN(late_us,ro-arm_at):ro-arm_at; } }\n'
             '        if (hw_mode==4 && hw_jobs && slurp_warm) last_written=77;\n'),
            ('    if (stall_after_zoom && zoom==5) return;\n', '    if (stall_after_zoom && zoom==5) return;\n    if (zoom==5 && reg6014!=0x1E03) light++;\n'),
            ('static uint32_t *pdm_word(void){ static uint32_t w; return &w; }\n', ''),
        ))
        # x5 frame length from timer B, like the camera; the pipeline finishes in msleep.
        sim = sub(sim, (('(reg6014==0x1E03 ? 333333u:sim_period_us)', '(reg6014==0x1E03 ? 333333u:(sim_seen_period=sim_k(reg6014)))'),
            ('static unsigned sim_period(void){', 'static unsigned sim_k(uint32_t b){ for (unsigned i=0;i<LC_FRR_FPS_CHOICES;i++) if (lc_frr_timing[i].timer_b==b) return lc_frr_timing[i].period_ms*1000u;return 333333u; }\nstatic unsigned sim_period(void){'),
            ('    now_us=end;\n}', '    now_us=end;hw_tick();\n}')))
        sim = sim.replace('return reg6014; return 0; }', 'return reg6014; return hreg[(a&0x3FFFFu)/4]; }', 1)
        (tmp / 'fullres-lv-host.c').write_text(src)
        base.run(sim + MAIN, 'hwmerge', tmp, ['-DSIM_HW', '-Wno-format-truncation', '-Wno-unused-variable', '-Wno-unused-but-set-variable', '-Wno-missing-field-initializers', str(tmp / 'fullres-lv-host.c'), '-no-pie'])
    print('PASS: hardware merge in the product (simulated: no cut in a moving light at 0.5 s, exact sums, fallbacks to the CPU)')

if __name__ == '__main__':
    main()
