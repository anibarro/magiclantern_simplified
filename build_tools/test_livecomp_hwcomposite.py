#!/usr/bin/env python3
"""Research build (LC_HWX): the composite that follows the hardware-merge lab.
fullres-lv.c on test_livecomp_frlv.py's simulated camera, with the lab and
the hardware job replaced by stubs. Checks when the job runs, that no frame
is missed at 1 s, and that a failing job falls back to the CPU."""
from pathlib import Path
import tempfile
import test_livecomp_frlv as base

LAB = r'''
#define G_N 2
static void PauseLiveView(void) {}
static void ResumeLiveView(void) {}
static uint32_t hwl_reg[G_N],hwl_saved[G_N];static struct { unsigned unsafe; } hwl;static struct { unsigned ready; } hwm;
extern int sim_ready,sim_fail_at,sim_jobs,sim_edmac_locks;extern char sim_log[4096];
static unsigned hwl_lock(uint32_t *h) { *h=1;return 0; }
static unsigned hwx_release(uint32_t h) { (void)h;return 0; }
static void hwl_flush(struct card_info *c) { (void)c; }
static void hwl_finish(struct card_info *c) { (void)c; }
static const char *hwl_summary(void) { return "lab"; }
static void hwl_failed(struct card_info *c,unsigned l,const char *m) { (void)c;(void)l;(void)m; }
#define hwl_log(...) snprintf(sim_log,sizeof(sim_log),__VA_ARGS__)
static unsigned hwl_phase(struct card_info *c,unsigned l,unsigned p,const struct frlv_result *r,uint8_t *cap,uint8_t *acc)
{ (void)c;(void)l;(void)p;(void)r;(void)cap;(void)acc;msleep(2000);hwm.ready=sim_ready;sim_period_us=1000000;return 0; }
static unsigned hwm_merge(uint8_t *acc,const uint8_t *cap,unsigned height,unsigned *us)
{
    const unsigned v=vsyncs,since=get_us_clock()-last_vsync_us;
    if (in_flight || since<40000u || edmac_get_state(raw_write_chan)) abort();      /* never with a capture armed */
    if (++sim_jobs==sim_fail_at) { hwm.ready=0;msleep(250);return 1; }
    const unsigned n=height*9240u/28u;
    lc_raw14_max_sel((uint32_t *)(void *)acc,(const uint32_t *)(const void *)cap,n);
    msleep(120);*us=120000;
    if (vsyncs!=v) abort();
    return 0;
}
'''
MAIN = r'''
int sim_ready=1,sim_fail_at,sim_jobs;char sim_log[4096];
int main(void)
{
    volatile unsigned cancel=0;const char *status="";
    struct lc_frlv_options o={LC_FRR_FPS_DEFAULT,6,0,1,LC_MODE_COMPOSITE,0,0,LC_FORMAT_DNG,0,LC_INFO_FRAMES,1,12};
    const unsigned bytes=9240u*3506u;(void)bytes;
    for (int k=0;k<3;k++) {
        reset();sim_period_us=2500000;sim_jobs=0;sim_ready=k!=2;sim_fail_at=k==1 ? 5:0;
        const unsigned w=(0x538-0x12)*4,h=0xDB2;dng_size_ok=2048+w*14/8*h;sim_log[0]=0;
        const unsigned u=livecomp_frlv_run(&card,&o,&cancel,&status);
        printf("case %d: %s; jobs %d, DNGs %u, frames %d%s",k,status,sim_jobs,dng_files,slurp_frames,sim_log);
        assert(!u && zoom==1 && allocs==frees && unpatched==5 && !locked);
        if (k==0) assert(sim_jobs==39 && slurp_frames==40 && dng_files==1 && strstr(sim_log,"40 merged, 39 by the hardware (0 failed), missed 0, late 0, partial 0"));
        if (k==1) assert(sim_jobs==5 && dng_files==1 && strstr(sim_log,"40 merged, 4 by the hardware (1 failed)"));
        if (k==2) assert(!sim_jobs && !dng_files && !sim_log[0]);
    }
    puts("sim ok");return 0;
}
'''

def main():
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        (tmp / 'stub.h').write_text(base.STUB)
        for h in ('dryos.h', 'module.h', 'lens.h', 'raw.h', 'mem.h', 'patch.h', 'edmac.h', 'fps.h',
                  'shoot.h', 'propvalues.h', 'gui-common.h', 'powersave.h', 'vram.h', 'notify_box.h', 'zebra.h', 'bmp.h'):
            (tmp / h).write_text('#include "stub.h"\n')
        (tmp / 'hwx-lab.h').write_text(LAB.replace('extern int sim_ready', 'extern unsigned sim_period_us;extern int sim_ready').replace(',sim_edmac_locks', ''))
        (tmp / 'hwx-rec.h').write_text('#define hwi_put(r,v) ((void)0)\n#define hwi_put_list(l) ((void)0)\n')
        src = (base.MOD / 'fullres-lv.c').read_text()
        for a, b in (('(unsigned)p&~livecomp_camera.cache_alias_mask', '(uintptr_t)p&~(uintptr_t)livecomp_camera.cache_alias_mask'),
                     ('static unsigned physical(', 'static uintptr_t physical('),
                     ('regs[0]=(uint32_t)cmos_copy', 'regs[0]=(uint32_t)(uintptr_t)cmos_copy'),
                     ('regs[1]=(uint32_t)adtg_copy', 'regs[1]=(uint32_t)(uintptr_t)adtg_copy'),
                     ('#define FRLV_ALLOCATION 32488032u', '#define FRLV_ALLOCATION 32488032u\n#define LIVECOMP_BUILD_ID "host"')):
            src = src.replace(a, b)
        (tmp / 'fullres-lv-host.c').write_text(src)
        sim = base.SIM[:base.SIM.index('int main(void)')].replace('static unsigned sim_period_us', 'unsigned sim_period_us')
        sim = sim.replace('static uint32_t *pdm_word(void){ static uint32_t w; return &w; }\n', '')
        base.run(sim + MAIN, 'hwsim', tmp, ['-DLC_HWX', str(tmp / 'fullres-lv-host.c'), '-no-pie'])
    print('PASS: composite after the hardware-merge lab (job timing, no missed frame at 1 s, CPU fallback)')

if __name__ == '__main__':
    main()
