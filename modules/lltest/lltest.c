/* Lossless compression test (1100D port, doc/1100D/LOSSLESS.md).
 *
 * Compresses a 1280x720 frame with each variant of lossless.c: Canon's CR2
 * route on ML/LLIN.RAW (LiveView off only) and the direct RDMAC -> RABBIT
 * route on a synthetic pattern, and saves the outputs to ML/LOGS, so they
 * can be decoded on a PC and compared with the input.  Log lines are appended and closed one by one, so a hang shows
 * where it stopped.
 */
#include <dryos.h>
#include <module.h>
#include <menu.h>
#include <raw.h>
#include <edmac.h>
#include <edmac-memcpy.h>
#include <exmem.h>
#include <propvalues.h>
#include <vram.h>
#include "../silent/lossless.h"

static void ll_log(const char *fmt, ...);
extern int lossless_d4_variant;
extern int lossless_d4_in_bpp;
extern uint32_t lossless_d4_diag[10];
extern volatile int lossless_d4_armed;
/* T3-M26 display hold: removed from lossless.c (not usable at 25 fps,
 * where every LiveView frame is pink); stubs until lltest is reworked */
static int lossless_d4_disp_hold = 0;
static int lossless_d4_disp_holds = 0;
static uint32_t * lossless_d4_disp_log = NULL;
static int lossless_d4_disp_log_n = 0;
static volatile int lossless_d4_disp_log_i = 0;
static void lossless_d4_display_hook() {}
static void lossless_d4_released() {}
extern uint32_t raw_write_chan;
extern uint32_t ttj4_resources[15];
extern uint32_t ttj4_res_direct[6];
extern int lossless_d4_res_locked(uint32_t id);

/* which of our resources are taken, and by which lock entries
 * (Canon's LockEntry: +0 signature, +4 state 2 = locked / 1 = waiting,
 * +0x14 resource list, +0x18 count; signature from FF1D7A60) */
static int ll_probe_resources(uint32_t *res, int nres)
{
    int busy = 0;
    char line[200]; int len = 0;
    len += snprintf(line + len, sizeof(line) - len, "resources:");
    for (int i = 0; i < nres; i++)
    {
        int st = lossless_d4_res_locked(res[i]);
        if (st) busy++;
        len += snprintf(line + len, sizeof(line) - len, " %x%s", res[i],
            st == 1 ? "=LOCKED" : st < 0 ? "=?" : "");
    }
    ll_log("%s\n", line);

    uint32_t sig = MEM(MEM(0xFF1D7A60) + 4);
    int found = 0;
    for (uint32_t a = 0x00100000; a < 0x01000000 && found < 12; a += 4)
    {
        if (MEM(a) != sig) continue;
        uint32_t state = MEM(a + 4), lst = MEM(a + 0x14), cnt = MEM(a + 0x18);
        if (state == 0 || lst < 0x1000 || lst >= 0x10000000 || cnt == 0 || cnt > 64) continue;
        int overlap = 0;
        for (uint32_t k = 0; k < cnt; k++)
            for (int i = 0; i < nres; i++)
                if (MEM(lst + 4*k) == res[i]) overlap++;
        if (!overlap) continue;
        found++;
        len = snprintf(line, sizeof(line), "entry %x state %d (%d shared):", a, state, overlap);
        for (uint32_t k = 0; k < cnt && len < (int)sizeof(line) - 10; k++)
            len += snprintf(line + len, sizeof(line) - len, " %x", MEM(lst + 4*k));
        ll_log("%s\n", line);
    }
    ll_log("%d of our resources taken, %d lock entries holding/waiting\n", busy, found);
    return busy;
}

#define LL_LOG "ML/LOGS/LLTEST.LOG"
#define LL_W 1280
#define LL_H 720
#define LL_SRC "ML/LLIN.RAW"    /* LL_IN.RAW from T3-M16, for runs with LiveView off */

static char ll_result[64] = "not run";

static void ll_log(const char *fmt, ...)
{
    char msg[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    FILE *f = FIO_CreateFileOrAppend(LL_LOG);
    if (f)
    {
        FIO_WriteFile(f, msg, strlen(msg));
        FIO_CloseFile(f);
    }
}

static void ll_save(const char *name, void *buf, int size)
{
    FILE *f = FIO_CreateFile(name);
    if (f)
    {
        FIO_WriteFile(f, buf, size);
        FIO_CloseFile(f);
    }
}

/* direct-route input: 16-bit words, low 14 bits a smooth ramp, top 2 bits a
 * marker, so the decoded output shows how RABBIT reads its input
 * (16-bit low / high bits, or ML's 14-bit packing) */
static void ll_synth(uint16_t *p, int w, int h)
{
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            p[y * w + x] = ((x * 3 + y * 5) & 0x3FFF) | (((x >> 3) & 3) << 14);
}

static int ll_run(int v, void *in, int w, int h, uint8_t *out, int out_size)
{
    memset(out, 0, out_size);
    lossless_d4_variant = v;
    lossless_d4_in_bpp = (v >= 2) ? 16 : 14;
    memset(lossless_d4_diag, 0, sizeof(lossless_d4_diag));
    ll_log("variant %d: start (input %d bpp)\n", v, lossless_d4_in_bpp);
    struct memSuite *suite = CreateMemorySuite(out, out_size, 0);
    if (!suite)
    {
        ll_log("variant %d: no memsuite\n", v);
        return 0;
    }
    int t0 = get_ms_clock();
    int r = lossless_compress_raw_rectangle(suite, in, w, 0, 0, w, h);
    int t1 = get_ms_clock();
    DeleteMemorySuite(suite);
    uint32_t *d = lossless_d4_diag;
    ll_log("variant %d: result %d, %d ms, first words %08x %08x %08x %08x\n",
        v, r, t1 - t0, MEM(out), MEM(out + 4), MEM(out + 8), MEM(out + 12));
    ll_log("  JPCORE size %x error %x; RD1 %x..%x (%d bytes) state %x; WR1 %x..%x (%d bytes) state %x; waited %d ms\n",
        d[0], d[1], d[3], d[2], d[2] - d[3], d[6], d[5], d[4], d[4] - d[5], d[7], d[8]);

    /* save what came out: the stream, or what WR1 wrote */
    int n = (r > 0) ? r + 16 : (int)(d[4] - d[5]) + 4096;
    if (n < 64 * 1024) n = 64 * 1024;
    if (n > out_size) n = out_size;
    char name[32];
    snprintf(name, sizeof(name), "ML/LOGS/LL_V%d.%s", v, r > 0 ? "LJ" : "BAD");
    ll_save(name, out, n);
    return r;
}

static void lltest_task()
{
    snprintf(ll_result, sizeof(ll_result), "running...");
    ll_log("lltest (T3-M19)\n");

    int ok = lossless_init();
    ll_log("lossless_init: %d\n", ok);
    if (!ok)
    {
        snprintf(ll_result, sizeof(ll_result), "init failed");
        return;
    }

    int use_lv = lv;
    ll_log("mode: %s, LiveView %d\n", is_movie_mode() ? "movie" : "photo", lv);
    if (use_lv)
    {
        /* with the raw stream on, as while recording */
        raw_lv_request();
        msleep(500);
    }
    int busy_cr2 = ll_probe_resources(ttj4_resources, 15);
    int busy_direct = ll_probe_resources(ttj4_res_direct, 6);

    int w = LL_W, h = LL_H;
    int packed = w * 14 / 8 * h;
    int in_size = w * h * 2;

    void *in_raw = fio_malloc(in_size + 0x100);
    int out_size = (in_size + 0x1FFF) & ~0xFFF;
    void *out_raw = fio_malloc(out_size + 0x1000);
    if (!in_raw || !out_raw)
    {
        ll_log("no memory\n");
        snprintf(ll_result, sizeof(ll_result), "no memory (RAW video off?)");
        goto end;
    }
    uint8_t *in = UNCACHEABLE(((uint32_t)in_raw + 0x3F) & ~0x3F);
    uint8_t *out = UNCACHEABLE(((uint32_t)out_raw + 0xFFF) & ~0xFFF);

    int res[5] = {0, 0, 0, 0, 0};

    /* Canon's CR2 route, baseline for the completion fix (LiveView off:
     * the frame saved in T3-M16) */
    if (busy_cr2 || use_lv)
    {
        ll_log("variant 0: skipped (%s)\n", use_lv ? "LiveView" : "resources taken");
    }
    else
    {
        FILE *f = FIO_OpenFile(LL_SRC, O_RDONLY);
        int got = f ? FIO_ReadFile(f, in, packed) : -1;
        if (f) FIO_CloseFile(f);
        ll_log("input from %s: %d of %d bytes (14-bit packed, %dx%d)\n", LL_SRC, got, packed, w, h);
        if (got == packed)
        {
            res[0] = ll_run(0, in, w, h, out, out_size);
        }
    }

    /* direct route RDMAC -> RABBIT -> WDMAC */
    if (busy_direct)
    {
        ll_log("direct route: skipped (resources taken)\n");
    }
    else
    {
        ll_synth((uint16_t *) in, w, h);
        if (!use_lv)
        {
            ll_save("ML/LOGS/LL_SYN.RAW", in, in_size);
        }
        ll_log("synthetic input: %d bytes (16-bit, %dx%d) at %x\n", in_size, w, h, in);
        for (int v = 2; v <= 4; v++)
        {
            res[v] = ll_run(v, in, w, h, out, out_size);
        }
    }
    lossless_d4_variant = 0;
    lossless_d4_in_bpp = 14;

    snprintf(ll_result, sizeof(ll_result), "%s: V0 %d, V2 %d, V3 %d, V4 %d",
        use_lv ? "LV" : "no LV", res[0], res[2], res[3], res[4]);
    ll_log("%s\n", ll_result);

end:
    if (in_raw) fio_free(in_raw);
    if (out_raw) fio_free(out_raw);
    if (use_lv) raw_lv_release();
}

/* T3-M21: which stage does the encoder see, and can its input be moved?
 * With ML's raw stream released (raw_lv_vsync then copies nothing), the
 * vsync hook takes the raw copy itself: it sets the copy's source
 * (PACK32_ISEL, ML's "raw type", 5 by default), starts the copy for this
 * frame (edmac_raw_slurp, write connection 0) and releases the encoder,
 * so stream and copy are the same frame.  Part B also sets one selector
 * that LiveView leaves at 0 for that frame, to see if the stream moves. */
static void *ll_cmp_raw = 0;
static int ll_vsync_hits = 0;
static int ll_type = 5;
static uint32_t ll_reg = 0, ll_val = 0;
static int ll_pitch = 0, ll_h = 0;

/* T3-M22: every vsync is counted and timed, and the vsync that released
 * the encoder is recorded, so a burst shows which frames were compressed.
 * T3-M23: each vsync also records the LiveView image shown (mean Y, U, V
 * of 64 points of the display buffer: a pink frame shows as U and V far
 * from the idle values) and the encoder state; with ll_reset_done_mode
 * the hook puts RABBIT back into reset at the first vsync after JPCORE
 * has completed, instead of waiting for Canon's Stop. */
static volatile int ll_vs_count = 0;
static uint32_t ll_vs_us[512];
static volatile int ll_rel_frame = -1;
static volatile int ll_own = 0;     /* ll23_task is compressing */

#define LLF_REL     1   /* released the encoder at this vsync */
#define LLF_FLIGHT  2   /* a released call was in progress */
#define LLF_DONE    4   /* JPCORE had completed (size stored) */
#define LLF_RESET   8   /* the hook reset RABBIT here */
#define LLF_FIX     16  /* T3-M25: the hook covered the shown frame here */
struct ll_vs_rec
{
    uint8_t flags, seg, y, u, v;
    uint32_t disp;      /* LiveView buffer shown (MEM(0x2438)) */
};
static struct ll_vs_rec ll_vs[512];
static int ll_seg = 0;
static int ll_reset_mode = 0;           /* T3-M23 segment B */
static int ll_reset_done = 0;
static int ll_no_isel = 0;              /* T3-M23 segment D: leave PACK32_ISEL alone */
static int ll_lv_w = 0, ll_lv_h = 0, ll_lv_pitch = 0;
extern uint32_t ttj4_state;

/* T3-M25: at the first vsync after a release, the frame shown is the
 * compressed one (pink, T3-M23).  1: show the buffer shown at the
 * release again (MEM(0x2438), as ML's HDR video and display filters do
 * on this camera); 2: copy that buffer's image over the pink one */
static int ll_fix_mode = 0;
static uint32_t ll_prev_disp = 0;

/* T3-M33: Canon's raw window (C0F06084 first line | column, C0F06088
 * last line | column; columns in 2-pixel units, src/raw.c), written at a
 * vsync (frame start) on request; while it is changed, Canon's Evf error
 * history is cleared at every vsync (as lossless.c does during a run)
 * and the frames Canon saw as engine errors are counted */
static volatile int ll_win_req = 0;
static uint32_t ll_win_a = 0, ll_win_b = 0;
static volatile int ll_win_guard = 0;
static volatile int ll_win_evf = 0;

static void ll_evf_clear()
{
    uint32_t base = MEM(0x505C);
    if (!base || MEM(base + 0x1408) != 0xFF0F79A4) return;
    uint32_t ctx = MEM(base + 0x140C);
    if (!ctx) return;
    if (MEM(ctx + 0x28) & 1) ll_win_evf++;
    MEM(ctx + 0x28) = 0;
}

static unsigned int FAST ll_vsync_cbr(unsigned int unused)
{
    /* T3-M28: continuous mode (lossless.c restarts the encoder here) */
    lossless_live_vsync();

    if (ll_win_req)
    {
        EngDrvOut(0xC0F06084, ll_win_a);
        EngDrvOut(0xC0F06088, ll_win_b);
        /* the C0F06 block takes new values only with this ("coherent
         * update", src/fps-engio.c; Canon's LiveView list FF6EC380 ends
         * with it); without it T3-M33 changed only the shadow */
        EngDrvOut(0xC0F06000, 1);
        ll_win_req = 0;
    }
    if (ll_win_guard)
    {
        ll_evf_clear();
    }

    int i = ll_vs_count & 511;
    ll_vs_us[i] = (uint32_t) get_us_clock();
    struct ll_vs_rec *e = &ll_vs[i];
    e->flags = 0;
    e->seg = ll_seg;

    /* LiveView display buffer (1100D: YUV422_LV_BUFFER_DISPLAY_ADDR, UYVY) */
    uint32_t sy = 0, su = 0, sv = 0;
    uint32_t disp = MEM(0x2438);
    if (disp && ll_lv_pitch)
    {
        uint8_t *b = (uint8_t *) UNCACHEABLE(disp);
        for (int gy = 0; gy < 8; gy++)
        {
            for (int gx = 0; gx < 8; gx++)
            {
                uint8_t *p = b + (ll_lv_h * (2 * gy + 1) / 16) * ll_lv_pitch
                               + ((ll_lv_w * (2 * gx + 1) / 16) & ~1) * 2;
                su += p[0];
                sy += p[1];
                sv += p[2];
            }
        }
    }
    e->y = sy / 64;
    e->u = su / 64;
    e->v = sv / 64;
    e->disp = disp;

    if (ll_fix_mode && ll_rel_frame >= 0 && ll_vs_count == ll_rel_frame + 1
        && ll_prev_disp && disp && disp != ll_prev_disp && ll_lv_pitch)
    {
        if (ll_fix_mode == 1)
        {
            MEM(0x2438) = ll_prev_disp;
        }
        else
        {
            memcpy(UNCACHEABLE(disp), UNCACHEABLE(ll_prev_disp), ll_lv_pitch * ll_lv_h);
        }
        e->flags |= LLF_FIX;
    }

    if (lossless_d4_armed == 1)
    {
        e->flags |= LLF_FLIGHT;
        if (MEM(ttj4_state + 0x34))
        {
            e->flags |= LLF_DONE;
            if (ll_reset_mode && !ll_reset_done)
            {
                EngDrvOut(0xC0F13060, 0x80000000);  /* as Canon's Stop list */
                ll_reset_done = 1;
                e->flags |= LLF_RESET;
            }
        }
    }
    ll_vs_count++;

    /* only our own calls: lossless.c is shared with mlv_lite (T3-M26) */
    if (lossless_d4_armed < 5 || !ll_own)
    {
        return 0;
    }
    ll_rel_frame = ll_vs_count - 1;
    ll_prev_disp = disp;
    e->flags |= LLF_REL;
    ll_reset_done = 0;
    if (ll_reg)
    {
        EngDrvOut(ll_reg, ll_val);
    }
    if (!ll_no_isel)
    {
        EngDrvOut(0xC0F08114, ll_type);     /* PACK32_ISEL */
    }
    if (ll_cmp_raw)
    {
        edmac_raw_slurp(CACHEABLE(ll_cmp_raw), ll_pitch, ll_h);
    }
    EngDrvOut(0xC0F13060, 0);           /* release RABBIT */
    lossless_d4_released();
    ll_vsync_hits++;
    lossless_d4_armed = 1;
    return 0;
}

static void ll21_task()
{
    snprintf(ll_result, sizeof(ll_result), "running...");
    ll_log("lltest (T3-M21)\n");

    int ok = lossless_init();
    ll_log("lossless_init: %d\n", ok);
    if (!ok)
    {
        snprintf(ll_result, sizeof(ll_result), "init failed");
        return;
    }
    ll_log("mode: %s, LiveView %d\n", is_movie_mode() ? "movie" : "photo", lv);
    if (!lv)
    {
        snprintf(ll_result, sizeof(ll_result), "LiveView only");
        ll_log("LiveView off, nothing to do\n");
        return;
    }

    /* frame size from ML's raw stream, then release it, so raw_lv_vsync
     * leaves the copy channel to us */
    raw_lv_request();
    msleep(500);
    int got = raw_update_params();
    int W = raw_info.width, H = raw_info.height;
    int pitch = W * 14 / 8;
    ll_log("raw %dx%d pitch %d active %d,%d-%d,%d black %d white %d bpp %d; copy channel %x\n",
        W, H, raw_info.pitch, raw_info.active_area.x1, raw_info.active_area.y1,
        raw_info.active_area.x2, raw_info.active_area.y2,
        raw_info.black_level, raw_info.white_level, raw_info.bits_per_pixel, raw_write_chan);
    raw_lv_release();
    msleep(200);
    if (!got || raw_info.pitch != pitch || (W & 3))
    {
        ll_log("no or unexpected raw layout\n");
        snprintf(ll_result, sizeof(ll_result), "raw layout?");
        return;
    }
    ll_probe_resources(ttj4_res_direct, 6);

    int cmp_size = pitch * H;
    int out_size = (cmp_size + 0xFFF) & ~0xFFF;
    void *cmp_raw = fio_malloc(cmp_size + 0x2000);
    void *out_raw = fio_malloc(out_size + 0x1000);
    if (!cmp_raw || !out_raw)
    {
        ll_log("no memory\n");
        snprintf(ll_result, sizeof(ll_result), "no memory");
        goto end;
    }
    uint8_t *cmp = UNCACHEABLE(((uint32_t)cmp_raw + 0xFFF) & ~0xFFF);
    uint8_t *out = UNCACHEABLE(((uint32_t)out_raw + 0xFFF) & ~0xFFF);
    ll_pitch = pitch;
    ll_h = H;

    /* part A: copy sources 0-15, selectors untouched;
     * part B: copy source 5, one selector that LiveView leaves at 0 set
     * to 5 for that frame */
    static const uint32_t regs_b[] = { 0xC0F08390, 0xC0F08394, 0xC0F08398, 0xC0F0839C, 0xC0F083A0 };
    int n_a = 16, n_b = COUNT(regs_b);
    int n_ok = 0;
    for (int k = 0; k < n_a + n_b; k++)
    {
        int part_b = k >= n_a;
        ll_type = part_b ? 5 : k;
        ll_reg  = part_b ? regs_b[k - n_a] : 0;
        ll_val  = 5;
        uint32_t reg_before = ll_reg ? shamem_read(ll_reg) : 0;

        memset(cmp, 0, cmp_size);
        memset(out, 0, out_size);
        lossless_d4_variant = 5;
        lossless_d4_in_bpp = 14;
        memset(lossless_d4_diag, 0, sizeof(lossless_d4_diag));
        ll_cmp_raw = cmp;
        int hits0 = ll_vsync_hits;

        char tag[16];
        if (part_b) snprintf(tag, sizeof(tag), "B%03X", ll_reg & 0xFFF);
        else        snprintf(tag, sizeof(tag), "A%02d", ll_type);
        ll_log("%s: start (copy source %d, selector %x = %x, was %x)\n", tag, ll_type, ll_reg, ll_reg ? ll_val : 0, reg_before);

        struct memSuite *suite = CreateMemorySuite(out, out_size, 0);
        if (!suite)
        {
            ll_log("%s: no memsuite\n", tag);
            continue;
        }
        int t0 = get_ms_clock();
        /* the read DMA is drained, not encoded (T3-M19) */
        int r = lossless_compress_raw_rectangle(suite, cmp, W, 0, 0, W, H);
        int t1 = get_ms_clock();
        DeleteMemorySuite(suite);
        ll_cmp_raw = 0;
        if (ll_reg)
        {
            EngDrvOut(ll_reg, reg_before);
            ll_reg = 0;
        }

        /* the copy of that frame: wait, then stop it if it never finished */
        msleep(100);
        uint32_t cp = edmac_get_pointer(raw_write_chan) - ((uint32_t)cmp & 0x1FFFFFFF);
        int cs = edmac_get_state(raw_write_chan);
        if (cs & 1)
        {
            AbortEDmac(raw_write_chan);
        }
        if (r > 0) n_ok++;

        uint32_t *d = lossless_d4_diag;
        ll_log("%s: result %d, %d ms, vsync hook %d, released after %d ms; copy %d of %d bytes, state %x\n",
            tag, r, t1 - t0, ll_vsync_hits - hits0, (int)d[9], cp, cmp_size, cs);
        ll_log("  JPCORE size %x error %x; WR1 %d bytes state %x; waited %d ms\n",
            d[0], d[1], d[4] - d[5], d[7], d[8]);

        int n = (r > 0) ? r + 16 : (int)(d[4] - d[5]) + 4096;
        if (n < 64 * 1024) n = 64 * 1024;
        if (n > out_size) n = out_size;
        char name[32];
        snprintf(name, sizeof(name), "ML/LOGS/LL_%s.%s", tag, r > 0 ? "LJ" : "BAD");
        ll_save(name, out, n);
        snprintf(name, sizeof(name), "ML/LOGS/LL_%s.RAW", tag);
        ll_save(name, cmp, cmp_size);
    }
    lossless_d4_variant = 0;
    EngDrvOut(0xC0F08114, 5);   /* ML's default raw source */
    ll_type = 5;

    snprintf(ll_result, sizeof(ll_result), "done, %d of %d streams", n_ok, n_a + n_b);
    ll_log("%s\n", ll_result);

end:
    lossless_d4_armed = 0;
    ll_cmp_raw = 0;
    ll_reg = 0;
    if (cmp_raw) fio_free(cmp_raw);
    if (out_raw) fio_free(out_raw);
}

/* T3-M22: sustained rate.  100 single-frame compressions back to back,
 * nothing written to the card during the burst.  Each call is released
 * by the vsync hook at the next frame start; the vsync counter and its
 * timestamps show which frames were compressed, how long each part of a
 * call takes and where in the frame the encoder finishes.  Two output
 * buffers alternate; the read DMA (drained, not encoded) reads the other
 * one.  The last two streams are saved for decoding. */
#define LL22_N 160
struct ll22_rec
{
    int r;
    uint32_t t_in, t_out;   /* us, from the burst start */
    int f_in, f_rel, f_out; /* vsync counts, from the burst start */
    int eoi;
    int wait_ms, rel_ms;
};
static struct ll22_rec ll22[LL22_N];

static void ll22_task()
{
    snprintf(ll_result, sizeof(ll_result), "running...");
    ll_log("lltest (T3-M22)\n");

    int ok = lossless_init();
    ll_log("lossless_init: %d\n", ok);
    if (!ok)
    {
        snprintf(ll_result, sizeof(ll_result), "init failed");
        return;
    }
    ll_log("mode: %s, LiveView %d\n", is_movie_mode() ? "movie" : "photo", lv);
    if (!lv)
    {
        snprintf(ll_result, sizeof(ll_result), "LiveView only");
        ll_log("LiveView off, nothing to do\n");
        return;
    }

    /* frame size from ML's raw stream, then release it */
    raw_lv_request();
    msleep(500);
    int got = raw_update_params();
    int W = raw_info.width, H = raw_info.height;
    int pitch = W * 14 / 8;
    ll_log("raw %dx%d pitch %d black %d white %d\n",
        W, H, raw_info.pitch, raw_info.black_level, raw_info.white_level);
    raw_lv_release();
    msleep(200);
    if (!got || raw_info.pitch != pitch || (W & 3))
    {
        ll_log("no or unexpected raw layout\n");
        snprintf(ll_result, sizeof(ll_result), "raw layout?");
        return;
    }
    ll_probe_resources(ttj4_res_direct, 6);

    int out_size = (pitch * H + 0xFFF) & ~0xFFF;
    void *buf_raw[2] = { 0, 0 };
    uint8_t *buf[2];
    int n_ok = 0;
    for (int i = 0; i < 2; i++)
    {
        buf_raw[i] = fio_malloc(out_size + 0x1000);
        if (!buf_raw[i])
        {
            ll_log("no memory\n");
            snprintf(ll_result, sizeof(ll_result), "no memory");
            goto end;
        }
        buf[i] = UNCACHEABLE(((uint32_t)buf_raw[i] + 0xFFF) & ~0xFFF);
        memset(buf[i], 0, out_size);
    }

    ll_cmp_raw = 0;
    ll_reg = 0;
    ll_type = 5;
    lossless_d4_in_bpp = 14;
    memset(ll22, 0, sizeof(ll22));

    ll_log("burst: %d calls of one frame each, nothing written during it\n", LL22_N);
    int f0 = ll_vs_count;
    uint32_t t0 = (uint32_t) get_us_clock();
    int n = 0, fails = 0;
    for (int k = 0; k < LL22_N; k++)
    {
        struct ll22_rec *e = &ll22[k];
        uint8_t *out = buf[k & 1];
        lossless_d4_variant = 5;
        ll_rel_frame = -1;
        e->f_in = ll_vs_count - f0;
        e->t_in = (uint32_t) get_us_clock() - t0;
        /* a new memory suite per call, as in T3-M21 */
        struct memSuite *suite = CreateMemorySuite(out, out_size, 0);
        int r = suite ? lossless_compress_raw_rectangle(suite, buf[(k + 1) & 1], W, 0, 0, W, H) : -10;
        if (suite) DeleteMemorySuite(suite);
        e->t_out = (uint32_t) get_us_clock() - t0;
        e->f_out = ll_vs_count - f0;
        e->f_rel = (ll_rel_frame >= 0) ? ll_rel_frame - f0 : -1;
        e->r = r;
        e->wait_ms = lossless_d4_diag[8];
        e->rel_ms = lossless_d4_diag[9];
        e->eoi = (r > 2 && r <= out_size && out[r - 2] == 0xFF && out[r - 1] == 0xD9);
        n = k + 1;
        if (r > 0 && e->eoi)
        {
            n_ok++;
            fails = 0;
        }
        else if (++fails >= 3)
        {
            break;
        }
    }
    int f_end = ll_vs_count - f0;
    uint32_t t_end = (uint32_t) get_us_clock() - t0;
    lossless_d4_variant = 0;
    lossless_d4_armed = 0;

    /* frame period over the burst */
    int nv = f_end;
    if (nv > 511) nv = 511;
    uint32_t pmin = 0xFFFFFFFF, pmax = 0;
    for (int i = 1; i < nv; i++)
    {
        uint32_t p = ll_vs_us[(f0 + i) & 511] - ll_vs_us[(f0 + i - 1) & 511];
        if (p < pmin) pmin = p;
        if (p > pmax) pmax = p;
    }
    uint32_t pmean = (nv > 1) ? (ll_vs_us[(f0 + nv - 1) & 511] - ll_vs_us[f0 & 511]) / (nv - 1) : 0;

    ll_log("burst: %d calls, %d complete, %d us, %d vsyncs; frame period %d us (min %d, max %d)\n",
        n, n_ok, t_end, f_end, pmean, pmin, pmax);

    /* gaps between released frames */
    int gaps[5] = { 0, 0, 0, 0, 0 };
    for (int k = 1; k < n; k++)
    {
        if (ll22[k].f_rel < 0 || ll22[k - 1].f_rel < 0) continue;
        int g = ll22[k].f_rel - ll22[k - 1].f_rel;
        gaps[(g >= 1 && g <= 4) ? g : 0]++;
    }
    int span = (n > 0 && ll22[n - 1].f_rel >= 0 && ll22[0].f_rel >= 0) ? ll22[n - 1].f_rel - ll22[0].f_rel + 1 : 0;
    ll_log("released frames: %d over %d frames; gaps 1: %d, 2: %d, 3: %d, 4: %d, other: %d\n",
        n, span, gaps[1], gaps[2], gaps[3], gaps[4], gaps[0]);

    /* per call: times in us from the burst start; vs = time of the vsync
     * that released it, next = the vsync after that */
    ll_log("k result eoi | f_in f_rel f_out | t_in vs next t_out | wait rel ms\n");
    for (int k = 0; k < n; k++)
    {
        struct ll22_rec *e = &ll22[k];
        int vs = -1, nx = -1;
        if (e->f_rel >= 0 && f_end - e->f_rel < 511)
        {
            vs = ll_vs_us[(f0 + e->f_rel) & 511] - t0;
            if (e->f_rel + 1 < f_end)
                nx = ll_vs_us[(f0 + e->f_rel + 1) & 511] - t0;
        }
        ll_log("%d %d %d | %d %d %d | %d %d %d %d | %d %d\n",
            k, e->r, e->eoi, e->f_in, e->f_rel, e->f_out,
            e->t_in, vs, nx, e->t_out, e->wait_ms, e->rel_ms);
    }

    /* the last two streams: consecutive calls */
    for (int k = n - 2; k < n; k++)
    {
        if (k < 0 || ll22[k].r <= 0) continue;
        char name[32];
        snprintf(name, sizeof(name), "ML/LOGS/LL_P%d.LJ", k & 1);
        ll_save(name, buf[k & 1], MIN(ll22[k].r + 16, out_size));
        ll_log("saved %s: call %d, frame %d, %d bytes\n", name, k, ll22[k].f_rel, ll22[k].r);
    }

    snprintf(ll_result, sizeof(ll_result), "done, %d of %d over %d frames", n_ok, n, span);
    ll_log("%s\n", ll_result);

end:
    lossless_d4_variant = 0;
    lossless_d4_armed = 0;
    for (int i = 0; i < 2; i++)
    {
        if (buf_raw[i]) fio_free(buf_raw[i]);
    }
}

/* T3-M23: where the pink LiveView flashes of T3-M22 come from.  Segments
 * of 25 back-to-back calls (as T3-M22), with idle stretches between them,
 * each changing one thing:
 *   A: as T3-M22;
 *   B: the vsync hook resets RABBIT at the first vsync after completion;
 *   C: the read DMA (drained, not encoded) reads a zeroed buffer;
 *   D: the hook leaves PACK32_ISEL alone.
 * Every vsync records the LiveView image shown (mean Y, U, V) and the
 * encoder state; everything is logged after the run. */
struct ll23_seg
{
    const char *name;
    int reset, zero_src, no_isel, fix;
};

static char *ll_txt = 0;
static int ll_txt_len = 0, ll_txt_size = 0;

static void ll_txt_add(const char *fmt, ...)
{
    if (!ll_txt || ll_txt_len > ll_txt_size - 200) return;
    va_list ap;
    va_start(ap, fmt);
    ll_txt_len += vsnprintf(ll_txt + ll_txt_len, ll_txt_size - ll_txt_len, fmt, ap);
    va_end(ap);
}

static void ll_wait_vsyncs(int n)
{
    int target = ll_vs_count + n;
    for (int t = 0; t < 400 && ll_vs_count < target; t++)
    {
        msleep(10);
    }
}

/* display hook log (lossless.c): 4 words per input 20 event */
#define LL_DLOG_N 2048
static uint32_t *ll_dlog = 0;

static void ll_dlog_txt(uint32_t t0, int nd)
{
    /* flags: 1 pink at entry, 2 held, 4 release pending; Umin Umax Ymean of 16 points */
    ll_txt_add("disp: i us entry shown flags Umin Umax Y\n");
    for (int i = 0; i < nd; i++)
    {
        uint32_t *e = ll_dlog + 4 * i;
        ll_txt_add("d %d %d %x %x %d %d %d %d\n", i, e[0] - t0, e[1], e[2],
            e[3] & 0xFF, (e[3] >> 8) & 0xFF, (e[3] >> 16) & 0xFF, e[3] >> 24);
    }
}

static void ll23_task()
{
    if (ll_dlog)
    {
        /* "Display log" is on and owns ll_dlog */
        snprintf(ll_result, sizeof(ll_result), "turn Display log off first");
        return;
    }
    snprintf(ll_result, sizeof(ll_result), "running...");
    ll_log("lltest (T3-M27)\n");

    int ok = lossless_init();
    ll_log("lossless_init: %d\n", ok);
    if (!ok)
    {
        snprintf(ll_result, sizeof(ll_result), "init failed");
        return;
    }
    ll_log("mode: %s, LiveView %d\n", is_movie_mode() ? "movie" : "photo", lv);
    if (!lv)
    {
        snprintf(ll_result, sizeof(ll_result), "LiveView only");
        ll_log("LiveView off, nothing to do\n");
        return;
    }

    /* frame size from ML's raw stream, then release it */
    raw_lv_request();
    msleep(500);
    int got = raw_update_params();
    int W = raw_info.width, H = raw_info.height;
    int pitch = W * 14 / 8;
    ll_log("raw %dx%d pitch %d black %d white %d\n",
        W, H, raw_info.pitch, raw_info.black_level, raw_info.white_level);
    raw_lv_release();
    msleep(200);
    if (!got || raw_info.pitch != pitch || (W & 3))
    {
        ll_log("no or unexpected raw layout\n");
        snprintf(ll_result, sizeof(ll_result), "raw layout?");
        return;
    }

    struct vram_info *vr = get_yuv422_vram();
    ll_log("LiveView buffer %dx%d pitch %d, shown %x (vram %x)\n",
        vr->width, vr->height, vr->pitch, MEM(0x2438), vr->vram);
    ll_probe_resources(ttj4_res_direct, 6);

    int out_size = (pitch * H + 0xFFF) & ~0xFFF;
    void *buf_raw[3] = { 0, 0, 0 };
    uint8_t *buf[3] = { 0, 0, 0 };
    int n_ok = 0, n = 0;
    for (int i = 0; i < 3; i++)
    {
        buf_raw[i] = fio_malloc(out_size + 0x1000);
        if (!buf_raw[i])
        {
            ll_log("no memory for buffer %d\n", i);
            if (i < 2)
            {
                snprintf(ll_result, sizeof(ll_result), "no memory");
                goto end;
            }
            break;
        }
        buf[i] = UNCACHEABLE(((uint32_t)buf_raw[i] + 0xFFF) & ~0xFFF);
        memset(buf[i], 0, out_size);
    }
    ll_txt_size = 128 * 1024;
    ll_txt = fio_malloc(ll_txt_size);
    ll_dlog = malloc(LL_DLOG_N * 16);
    if (!ll_txt || !ll_dlog)
    {
        ll_log("no memory for the log\n");
        snprintf(ll_result, sizeof(ll_result), "no memory");
        goto end;
    }
    lossless_d4_disp_hold = 0;
    lossless_d4_display_hook();
    lossless_d4_disp_log_i = 0;
    lossless_d4_disp_log_n = LL_DLOG_N;
    lossless_d4_disp_log = ll_dlog;

    ll_cmp_raw = 0;
    ll_reg = 0;
    ll_type = 5;
    lossless_d4_in_bpp = 14;
    memset(ll22, 0, sizeof(ll22));
    memset(ll_vs, 0, sizeof(ll_vs));

    /* T3-M26: lossless.c's display hook (fix = lossless_d4_disp_hold) */
    static const struct ll23_seg segs[] = {
        { "A no hold",               0, 0, 0, 0 },
        { "B hold pink frames",      0, 0, 0, 1 },
    };
    int per_seg = 50;

    /* the LiveView buffer size, read once here; the hook samples it */
    ll_lv_w = vr->width;
    ll_lv_h = vr->height;
    ll_lv_pitch = vr->pitch;

    int f0 = ll_vs_count;
    ll_own = 1;
    uint32_t t0 = (uint32_t) get_us_clock();
    ll_seg = 0;
    ll_wait_vsyncs(25);     /* idle */

    for (int s = 0; s < COUNT(segs); s++)
    {
        if (segs[s].zero_src && !buf[2])
        {
            ll_txt_add("segment %s skipped: no zeroed buffer\n", segs[s].name);
            continue;
        }
        ll_reset_mode = segs[s].reset;
        ll_no_isel = segs[s].no_isel;
        lossless_d4_disp_hold = segs[s].fix;
        NotifyBox(10000, "Lossless test: %s", segs[s].name);
        ll_seg = s + 1;
        int fails = 0;
        for (int j = 0; j < per_seg && n < LL22_N; j++)
        {
            int k = n;
            struct ll22_rec *e = &ll22[k];
            uint8_t *out = buf[k & 1];
            uint8_t *src = segs[s].zero_src ? buf[2] : buf[(k + 1) & 1];
            lossless_d4_variant = 5;
            ll_rel_frame = -1;
            e->f_in = ll_vs_count - f0;
            e->t_in = (uint32_t) get_us_clock() - t0;
            struct memSuite *suite = CreateMemorySuite(out, out_size, 0);
            int r = suite ? lossless_compress_raw_rectangle(suite, src, W, 0, 0, W, H) : -10;
            if (suite) DeleteMemorySuite(suite);
            e->t_out = (uint32_t) get_us_clock() - t0;
            e->f_out = ll_vs_count - f0;
            e->f_rel = (ll_rel_frame >= 0) ? ll_rel_frame - f0 : -1;
            e->r = r;
            e->wait_ms = lossless_d4_diag[8];
            e->rel_ms = lossless_d4_diag[9];
            e->eoi = (r > 2 && r <= out_size && out[r - 2] == 0xFF && out[r - 1] == 0xD9);
            n++;
            if (r > 0 && e->eoi)
            {
                n_ok++;
                fails = 0;
            }
            else if (++fails >= 3)
            {
                break;
            }
        }
        lossless_d4_variant = 0;
        ll_reset_mode = 0;
        ll_no_isel = 0;
        lossless_d4_disp_hold = 0;
        ll_seg = 0;
        ll_wait_vsyncs(12);     /* idle */
        if (fails >= 3)
        {
            ll_txt_add("segment %s stopped after 3 failures\n", segs[s].name);
            break;
        }
    }
    ll_wait_vsyncs(13);         /* idle */
    int f_end = ll_vs_count - f0;
    ll_own = 0;
    lossless_d4_disp_log = 0;
    int nd = MIN(lossless_d4_disp_log_i, LL_DLOG_N);
    lossless_d4_variant = 0;
    lossless_d4_armed = 0;
    ll_lv_pitch = 0;

    ll_txt_add("segments (calls %d each): 1 = %s, 2 = %s; 0 = idle\n", per_seg,
        segs[0].name, segs[1].name);
    ll_txt_add("%d calls, %d complete, %d vsyncs\n", n, n_ok, f_end);
    ll_txt_add("k result eoi | f_in f_rel f_out | t_in t_out | wait rel ms\n");
    for (int k = 0; k < n; k++)
    {
        struct ll22_rec *e = &ll22[k];
        ll_txt_add("%d %d %d | %d %d %d | %d %d | %d %d\n",
            k, e->r, e->eoi, e->f_in, e->f_rel, e->f_out,
            e->t_in, e->t_out, e->wait_ms, e->rel_ms);
    }
    /* flags: 1 released, 2 call in progress, 4 JPCORE done, 8 RABBIT reset by the hook,
     * 16 shown frame covered (Y U V and buffer: before covering) */
    ll_txt_add("vsync: i us seg flags Y U V shown\n");
    for (int i = 0; i < f_end && i < 511; i++)
    {
        int j = (f0 + i) & 511;
        struct ll_vs_rec *v = &ll_vs[j];
        ll_txt_add("v %d %d %d %d %d %d %d %x\n", i, ll_vs_us[j] - t0, v->seg, v->flags, v->y, v->u, v->v, v->disp);
    }

    ll_txt_add("display hook: %d holds; input 20 events %d\n", lossless_d4_disp_holds, nd);
    ll_dlog_txt(t0, nd);

    /* the last two streams (segment D, or the last one run) */
    for (int k = n - 2; k < n; k++)
    {
        if (k < 0 || ll22[k].r <= 0) continue;
        char name[32];
        snprintf(name, sizeof(name), "ML/LOGS/LL_P%d.LJ", k & 1);
        ll_save(name, buf[k & 1], MIN(ll22[k].r + 16, out_size));
        ll_txt_add("saved %s: call %d, frame %d, %d bytes\n", name, k, ll22[k].f_rel, ll22[k].r);
    }

    snprintf(ll_result, sizeof(ll_result), "done, %d of %d", n_ok, n);
    NotifyBox(5000, "Lossless test: %s", ll_result);
    ll_txt_add("%s\n", ll_result);
    FILE *f = FIO_CreateFileOrAppend(LL_LOG);
    if (f)
    {
        FIO_WriteFile(f, ll_txt, ll_txt_len);
        FIO_CloseFile(f);
    }

end:
    ll_own = 0;
    lossless_d4_variant = 0;
    lossless_d4_armed = 0;
    ll_reset_mode = 0;
    ll_no_isel = 0;
    ll_fix_mode = 0;
    ll_lv_pitch = 0;
    lossless_d4_disp_hold = 1;      /* default; shared with mlv_lite */
    lossless_d4_disp_log = 0;
    for (int i = 0; i < 3; i++)
    {
        if (buf_raw[i]) fio_free(buf_raw[i]);
    }
    if (ll_txt) fio_free(ll_txt);
    ll_txt = 0;
    if (ll_dlog) free(ll_dlog);
    ll_dlog = 0;
}

/* T3-M26 "Display log": logs every display update (input 20) while on,
 * e.g. during an mlv_lite recording; written to LLDISP.LOG when turned
 * off.  The hook is shared with mlv_lite (one copy of lossless.c for all
 * modules) and keeps holding pink frames (lossless_d4_disp_hold = 1):
 * "entry" is Canon's buffer, "shown" the one after the hold and after
 * ML's display filter (another buffer when ML's preview takes over).
 * Twice a second it also samples what ML's display filters depend on
 * (src/tweaks.c display_filter_enabled, src/zebra.c zebra_should_run). */
static char dlog_result[48] = "off";
static volatile int dlog_on = 0;
static uint32_t dlog_t0 = 0;

#define LL_DSAMP_N 256
struct ll_dsamp
{
    uint32_t us;
    uint8_t gd, idle, zsr, mz, menu, gui, disp, job;
};
static struct ll_dsamp ll_ds[LL_DSAMP_N];
static volatile int ll_ds_n = 0;

extern int get_global_draw();
extern int liveview_display_idle();
extern int zebra_should_run();
extern int should_draw_zoom_overlay();
extern int menu_active_and_not_hidden();
extern int job_state_ready_to_take_pic();

static void ll_dsamp_task()
{
    while (dlog_on && ll_ds_n < LL_DSAMP_N)
    {
        struct ll_dsamp *d = &ll_ds[ll_ds_n];
        d->us = (uint32_t) get_us_clock() - dlog_t0;
        d->gd = get_global_draw();
        d->idle = liveview_display_idle();
        d->zsr = zebra_should_run();
        d->mz = should_draw_zoom_overlay();
        d->menu = menu_active_and_not_hidden();
        d->gui = gui_state;
        d->disp = lv_dispsize;
        d->job = job_state_ready_to_take_pic();
        ll_ds_n++;
        msleep(500);
    }
}

static void ll_dlog_task()
{
    if (!dlog_on)
    {
        if (!lv)
        {
            snprintf(dlog_result, sizeof(dlog_result), "LiveView only");
            return;
        }
        ll_dlog = malloc(LL_DLOG_N * 16);
        if (!ll_dlog)
        {
            snprintf(dlog_result, sizeof(dlog_result), "no memory");
            return;
        }
        lossless_init();
        lossless_d4_disp_hold = 1;
        lossless_d4_display_hook();
        dlog_t0 = (uint32_t) get_us_clock();
        lossless_d4_disp_log_i = 0;
        lossless_d4_disp_log_n = LL_DLOG_N;
        lossless_d4_disp_log = ll_dlog;
        ll_ds_n = 0;
        dlog_on = 1;
        task_create("ll_dsamp", 0x1e, 0x1000, ll_dsamp_task, 0);
        snprintf(dlog_result, sizeof(dlog_result), "ON, logging");
        return;
    }

    lossless_d4_disp_log = 0;
    dlog_on = 0;                /* stops ll_dsamp_task */
    msleep(600);
    int n = lossless_d4_disp_log_i;
    int nd = MIN(n, LL_DLOG_N);
    /* small chunks: RAW video may hold the shooting memory */
    ll_txt_size = 4096;
    ll_txt = malloc(ll_txt_size);
    FILE *f = ll_txt ? FIO_CreateFile("ML/LOGS/LLDISP.LOG") : 0;
    if (f)
    {
        ll_txt_len = 0;
        ll_txt_add("display log (T3-M27): %d input 20 events, first %d kept; %d holds\n",
            n, nd, lossless_d4_disp_holds);
        ll_txt_add("state: us global_draw lv_idle zebra_should_run magic_zoom menu gui_state lv_dispsize job_ready\n");
        for (int i = 0; i < ll_ds_n; i++)
        {
            struct ll_dsamp *d = &ll_ds[i];
            ll_txt_add("s %d %d %d %d %d %d %d %d %d\n", d->us, d->gd, d->idle, d->zsr,
                d->mz, d->menu, d->gui, d->disp, d->job);
            if (ll_txt_len > ll_txt_size - 400)
            {
                FIO_WriteFile(f, ll_txt, ll_txt_len);
                ll_txt_len = 0;
            }
        }
        ll_txt_add("disp: i us entry shown flags Umin Umax Y\n");
        for (int i = 0; i < nd; i++)
        {
            uint32_t *e = ll_dlog + 4 * i;
            ll_txt_add("d %d %d %x %x %d %d %d %d\n", i, e[0] - dlog_t0, e[1], e[2],
                e[3] & 0xFF, (e[3] >> 8) & 0xFF, (e[3] >> 16) & 0xFF, e[3] >> 24);
            if (ll_txt_len > ll_txt_size - 400 || i == nd - 1)
            {
                FIO_WriteFile(f, ll_txt, ll_txt_len);
                ll_txt_len = 0;
            }
        }
        FIO_CloseFile(f);
    }
    if (ll_txt) free(ll_txt);
    ll_txt = 0;
    free(ll_dlog);
    ll_dlog = 0;
    snprintf(dlog_result, sizeof(dlog_result), "off, %d events saved", n);
    NotifyBox(3000, "Display log: %d events saved", n);
}

static MENU_UPDATE_FUNC(dlog_update)
{
    MENU_SET_VALUE("%s", dlog_result);
}

/* T3-M32: every frame, as mlv_lite now records it: lossless_live_begin()
 * once, lossless.c's vsync hook hands each finished frame over and
 * restarts the encoder (unlock / lock, T3-M31).  No read DMA (a drain
 * buffer is given only for lossless.c's fallback, logged).  One burst
 * of 100 frames into 2 buffers alternating (each frame checked: size,
 * JPEG end marker); each frame logged; the last two frames saved. */
#define LL28_N 100
struct ll28_rec
{
    uint32_t us;
    int vs, slot, size, err, eoi;
};
static struct ll28_rec ll28[LL28_N + 4];
static volatile int ll28_n = 0;
static uint8_t *ll28_buf[3];
static int ll28_size = 0;

/* lossless.c calls this from the vsync callback: no waiting here */
static void * ll28_frame_cbr(void * done, int size, int err)
{
    if (!done)
    {
        return (ll28_n < LL28_N) ? ll28_buf[0] : NULL;
    }
    int slot = (done == ll28_buf[1]);
    if (ll28_n < LL28_N + 4)
    {
        struct ll28_rec *r = &ll28[ll28_n];
        r->us = (uint32_t) get_us_clock();
        r->vs = ll_vs_count;
        r->slot = slot;
        r->size = size;
        r->err = err;
        uint8_t *o = ll28_buf[slot];
        r->eoi = (size > 2 && size <= ll28_size && o[size - 2] == 0xFF && o[size - 1] == 0xD9);
    }
    ll28_n++;
    return (ll28_n < LL28_N) ? ll28_buf[slot ^ 1] : NULL;
}

extern uint32_t lossless_live_diag[9];

static void ll28_task()
{
    snprintf(ll_result, sizeof(ll_result), "running...");
    ll_log("lltest (T3-M32)\n");
    int ok = lossless_init();
    ll_log("lossless_init: %d\n", ok);
    if (!ok || !lv)
    {
        snprintf(ll_result, sizeof(ll_result), ok ? "LiveView only" : "init failed");
        return;
    }

    raw_lv_request();
    msleep(500);
    int got = raw_update_params();
    int W = raw_info.width, H = raw_info.height;
    int pitch = W * 14 / 8;
    ll_log("raw %dx%d pitch %d black %d white %d\n",
        W, H, raw_info.pitch, raw_info.black_level, raw_info.white_level);
    raw_lv_release();
    msleep(200);
    /* the encoder stops one line early for an odd height (T3-M24) */
    H &= ~1;
    if (!got || raw_info.pitch != pitch || (W & 3))
    {
        snprintf(ll_result, sizeof(ll_result), "raw layout?");
        return;
    }
    ll_probe_resources(ttj4_res_direct, 6);

    ll28_size = (pitch * H + 0xFFF) & ~0xFFF;
    void *raw_buf[3] = { 0, 0, 0 };
    for (int i = 0; i < 3; i++)
    {
        raw_buf[i] = fio_malloc(ll28_size + 0x1000);
        if (!raw_buf[i])
        {
            ll_log("no memory for buffer %d (RAW video must be off)\n", i);
            snprintf(ll_result, sizeof(ll_result), "no memory");
            goto end;
        }
        ll28_buf[i] = UNCACHEABLE(((uint32_t)raw_buf[i] + 0xFFF) & ~0xFFF);
        memset(ll28_buf[i], 0, ll28_size);
    }

    NotifyBox(10000, "Lossless test: 100 frames");
    msleep(1000);
    ll28_n = 0;
    int vs0 = ll_vs_count;
    uint32_t t0 = (uint32_t) get_us_clock();
    int r = lossless_live_begin(0, 0, W, H, ll28_buf[0], ll28_size, ll28_buf[2], ll28_frame_cbr);
    ll_log("begin %d\n", r);
    if (r < 0)
    {
        snprintf(ll_result, sizeof(ll_result), "begin failed %d", r);
        goto end;
    }
    for (int t = 0; t < 1000 && ll28_n < LL28_N && !lossless_live_diag[7]; t++)
    {
        msleep(10);
    }
    int frames = lossless_live_end();
    int vs = ll_vs_count - vs0;
    int n = MIN(ll28_n, LL28_N + 4);
    int n_ok = 0;
    for (int k = 0; k < n; k++)
    {
        n_ok += (ll28[k].size > 0 && !ll28[k].err && ll28[k].eoi);
    }
    ll_log("%d frames (%d valid) over %d vsyncs; busy %d, no buffer %d, restart errors %d, restart max %d us, last %d us, Evf errors %d, stalled %d, RD1 fallback %d\n",
        frames, n_ok, vs, lossless_live_diag[1], lossless_live_diag[2],
        lossless_live_diag[3], lossless_live_diag[4], lossless_live_diag[5],
        lossless_live_diag[6], lossless_live_diag[7], lossless_live_diag[8]);
    int gaps[5] = { 0, 0, 0, 0, 0 };
    for (int k = 1; k < n; k++)
    {
        gaps[MIN(MAX(ll28[k].vs - ll28[k - 1].vs, 0), 4)]++;
    }
    ll_log("  vsyncs between frames: 0: %d, 1: %d, 2: %d, 3: %d, more: %d\n",
        gaps[0], gaps[1], gaps[2], gaps[3], gaps[4]);
    for (int k = 0; k < n; k++)
    {
        struct ll28_rec *e = &ll28[k];
        ll_log("f %d %d %d %d %d %d\n", k, e->vs - vs0, e->us - t0, e->slot, e->size, e->err * 2 + e->eoi);
    }
    /* the last two frames are in the two buffers */
    for (int k = n - 2; k < n; k++)
    {
        if (k < 0 || ll28[k].size <= 0) continue;
        char name[32];
        snprintf(name, sizeof(name), "ML/LOGS/LL_I%d.LJ", k & 1);
        ll_save(name, ll28_buf[ll28[k].slot], MIN(ll28[k].size + 16, ll28_size));
        ll_log("saved %s: frame %d, %d bytes\n", name, k, ll28[k].size);
    }
    snprintf(ll_result, sizeof(ll_result), "done, %d of %d valid", n_ok, n);
    NotifyBox(5000, "Lossless test: %s", ll_result);
    ll_log("%s\n", ll_result);

end:
    for (int i = 0; i < 3; i++)
    {
        if (raw_buf[i]) fio_free(raw_buf[i]);
    }
}

/* T3-M33: crop at the source.  The encoder takes the stream as it comes
 * (it counts pixels and starts on whatever pixel is passing, T3-M19), so
 * a crop has to make the stream itself smaller: Canon's raw window
 * C0F06084 / C0F06088 (LiveView: 0x202FC / 0x3C905E8 = 1496x967, T3-M18
 * dumps; Canon's own LiveView lists FF6EC1A0 / FF6EC1D8 use the same
 * size at two column offsets; crop_rec moves the DIGIC 5 equivalent
 * C0F06800 to hide a black bar).  Four phases, each: window written at a
 * vsync, 25 vsyncs uncompressed (LiveView timing, Canon's displayed
 * image, Evf errors, ML's raw copy), then 10 frames compressed at the
 * window's size; last frame and ML's raw copy saved.  The full window is
 * restored at the end on every path. */
#define LL33_N 10
static uint8_t *ll33_buf[3];
static int ll33_size = 0;
static volatile int ll33_n = 0, ll33_ok = 0, ll33_slot = 0, ll33_last = 0;

static void * ll33_frame_cbr(void * done, int size, int err)
{
    if (!done)
    {
        return (ll33_n < LL33_N) ? ll33_buf[0] : NULL;
    }
    int slot = (done == ll33_buf[1]);
    uint8_t *o = ll33_buf[slot];
    if (size > 2 && size <= ll33_size && !err && o[size - 2] == 0xFF && o[size - 1] == 0xD9)
    {
        ll33_ok++;
    }
    ll33_slot = slot;
    ll33_last = err ? -err : size;
    ll33_n++;
    return (ll33_n < LL33_N) ? ll33_buf[slot ^ 1] : NULL;
}

static uint32_t ll33_shadow(uint32_t reg)
{
    return MEM(MEM(MEM(0xFF1D49FC) + 8) + (reg & 0x3FFFF));
}

/* stats of the vsyncs [v0, v1): interval min / max (us), mean Y U V of
 * Canon's displayed LiveView image, and how many vsyncs look pink
 * (T3-M27 test: U far from the idle value) */
static void ll33_vs_stats(const char *what, int v0, int v1)
{
    uint32_t dmin = 0xFFFFFFFF, dmax = 0;
    int sy = 0, su = 0, sv = 0, n = 0;
    for (int k = v0; k < v1; k++)
    {
        if (k > v0)
        {
            uint32_t d = ll_vs_us[k & 511] - ll_vs_us[(k - 1) & 511];
            dmin = MIN(dmin, d);
            dmax = MAX(dmax, d);
        }
        struct ll_vs_rec *e = &ll_vs[k & 511];
        sy += e->y; su += e->u; sv += e->v; n++;
    }
    n = MAX(n, 1);
    ll_log("  %s: %d vsyncs, interval %d..%d us, display Y %d U %d V %d\n",
        what, v1 - v0, (int) dmin, (int) dmax, sy / n, su / n, sv / n);
}

static int ll33_set_window(uint32_t a, uint32_t b)
{
    ll_win_a = a;
    ll_win_b = b;
    ll_win_req = 1;
    for (int t = 0; t < 30 && ll_win_req; t++)
    {
        msleep(10);
    }
    if (ll_win_req)
    {
        /* no vsync (LiveView stopped?): write it from here */
        ll_win_req = 0;
        EngDrvOut(0xC0F06084, a);
        EngDrvOut(0xC0F06088, b);
        EngDrvOut(0xC0F06000, 1);
        ll_log("  window written without a vsync\n");
        return -1;
    }
    return 0;
}

static void ll33_task()
{
    snprintf(ll_result, sizeof(ll_result), "running...");
    ll_log("lltest (T3-M34)\n");
    int ok = lossless_init();
    if (!ok || !lv)
    {
        snprintf(ll_result, sizeof(ll_result), ok ? "LiveView only" : "init failed");
        return;
    }
    uint32_t full_a = ll33_shadow(0xC0F06084);
    uint32_t full_b = ll33_shadow(0xC0F06088);
    ll_log("window %x %x\n", full_a, full_b);
    if (full_a != 0x202FC || full_b != 0x3C905E8)
    {
        /* only the movie mode LiveView window seen in T3-M18 */
        snprintf(ll_result, sizeof(ll_result), "window %x?", full_a);
        return;
    }

    struct vram_info *vr = get_yuv422_vram();
    ll_lv_w = vr->width;
    ll_lv_h = vr->height;
    ll_lv_pitch = vr->pitch;

    int n_ok = 0;
    ll33_size = (1496 * 14 / 8 * 966 + 0xFFF) & ~0xFFF;
    void *raw_buf[3] = { 0, 0, 0 };
    for (int i = 0; i < 3; i++)
    {
        raw_buf[i] = fio_malloc(ll33_size + 0x1000);
        if (!raw_buf[i])
        {
            ll_log("no memory for buffer %d (RAW video must be off)\n", i);
            snprintf(ll_result, sizeof(ll_result), "no memory");
            goto end;
        }
        ll33_buf[i] = UNCACHEABLE(((uint32_t)raw_buf[i] + 0xFFF) & ~0xFFF);
    }

    static const struct
    {
        const char *name;   /* a string: Canon's char format is broken */
        uint32_t a, b;
        int w, h;
    } ph[] = {
        { "A", 0x202FC,  0x3C905E8, 1496, 966 },  /* as Canon sets it */
        { "B", 0x1231E,  0x3C905E8, 1428, 950 },  /* optical black off */
        { "C", 0x860344, 0x35605C4, 1280, 720 },  /* centred 1280x720 */
        { "D", 0x202FC,  0x3C905E8, 1496, 966 },  /* back */
    };
    NotifyBox(10000, "Crop test: 4 phases");
    raw_lv_request();
    ll_win_evf = 0;
    ll_win_guard = 1;
    for (int p = 0; p < COUNT(ph); p++)
    {
        ll_log("phase %s: window %x %x, %dx%d\n", ph[p].name, ph[p].a, ph[p].b, ph[p].w, ph[p].h);
        int evf0 = ll_win_evf;
        int v0 = ll_vs_count;
        ll33_set_window(ph[p].a, ph[p].b);
        msleep(1000);
        int v1 = ll_vs_count;
        ll_log("  shadow %x %x, Evf errors %d\n",
            ll33_shadow(0xC0F06084), ll33_shadow(0xC0F06088), ll_win_evf - evf0);
        ll33_vs_stats("uncompressed", v0, v1);

        /* ML's raw copy: size it now sees, and whether it changes */
        int got = raw_update_params();
        uint32_t c0 = 0, c1 = 0;
        uint8_t *rb = raw_info.buffer ? UNCACHEABLE(raw_info.buffer) : NULL;
        if (rb) for (int k = 0; k < 4096; k++) c0 += rb[raw_info.pitch * (raw_info.height / 2) + k];
        msleep(100);
        if (rb) for (int k = 0; k < 4096; k++) c1 += rb[raw_info.pitch * (raw_info.height / 2) + k];
        ll_log("  ML raw: update %d, %dx%d pitch %d, black %d, frame %d, %s\n",
            got, raw_info.width, raw_info.height, raw_info.pitch, raw_info.black_level,
            raw_info.frame_size, (c0 != c1) ? "changing" : "NOT changing");
        if (rb && raw_info.frame_size > 0 && raw_info.frame_size <= 1496 * 14 / 8 * 967)
        {
            char name[32];
            snprintf(name, sizeof(name), "ML/LOGS/LL_R%s.RAW", ph[p].name);
            ll_save(name, rb, raw_info.frame_size);
        }

        /* 10 frames at the window's size */
        ll33_n = 0; ll33_ok = 0; ll33_last = 0;
        int v2 = ll_vs_count;
        int r = lossless_live_begin(0, 0, ph[p].w, ph[p].h, ll33_buf[0], ll33_size, NULL, ll33_frame_cbr);
        if (r < 0)
        {
            ll_log("  begin %d\n", r);
            continue;
        }
        for (int t = 0; t < 200 && ll33_n < LL33_N && !lossless_live_diag[7]; t++)
        {
            msleep(10);
        }
        int frames = lossless_live_end();
        int v3 = ll_vs_count;
        ll_log("  compressed: %d frames, %d valid, last %d bytes; busy %d, restart errors %d, stalled %d, Evf %d\n",
            frames, ll33_ok, ll33_last, lossless_live_diag[1], lossless_live_diag[3],
            lossless_live_diag[7], lossless_live_diag[6]);
        ll33_vs_stats("compressing", v2, v3);
        n_ok += ll33_ok;
        if (ll33_last > 0)
        {
            char name[32];
            snprintf(name, sizeof(name), "ML/LOGS/LL_C%s.LJ", ph[p].name);
            ll_save(name, ll33_buf[ll33_slot], MIN(ll33_last + 16, ll33_size));
        }
    }

end:
    if (ll33_shadow(0xC0F06084) != full_a || ll33_shadow(0xC0F06088) != full_b)
    {
        ll33_set_window(full_a, full_b);
    }
    msleep(200);
    ll_win_guard = 0;
    raw_lv_release();
    ll_log("restored %x %x; Evf errors in all %d\n",
        ll33_shadow(0xC0F06084), ll33_shadow(0xC0F06088), ll_win_evf);
    ll_lv_pitch = 0;
    for (int i = 0; i < 3; i++)
    {
        if (raw_buf[i]) fio_free(raw_buf[i]);
    }
    snprintf(ll_result, sizeof(ll_result), "done, %d of 40 valid", n_ok);
    NotifyBox(5000, "Crop test: %s", ll_result);
    ll_log("%s\n", ll_result);
}

/* T3-M39: why a replaced Huffman table fails.  T3-M38: RABBIT's mode
 * field 0x2 gives 10-bit (values >> 4, truncated), but every frame with
 * a table of our own ended in JpCoreErrorCBR (no output), while Canon's
 * table decodes at every precision.  The failing tables had 16 symbols
 * (categories 0..15) and other code lengths; Canon's has 15 (0..14).
 * Phases at 10-bit, each changing one thing against Canon's table, and
 * the JPCORE error code logged (lossless_live_err_code):
 *   K  Canon's table, written by the patch (the patch path itself)
 *   V  Canon's code lengths, our symbol order
 *   B  our code lengths, Canon's symbol order
 *   F  ours, 15 symbols 0..14 (the table we want: 5.0 against 6.9 bit
 *      per pixel on T3-M38's 10-bit frame, ljsize.py)
 *   X  F with symbol 14 replaced by 15 (is symbol 15 refused?)
 *   T  T3-M38's 16-symbol table (its error code)
 * Tables: two of BITS[16] + HUFFVAL[32] (components 1, 3 and 2, 4). */
#define LL39_TAB(b, v) b, v, b, v
#define LL39_CANON_BITS 0x00, 0x01, 0x04, 0x02, 0x03, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
#define LL39_OUR_BITS   0x00, 0x03, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
#define LL39_CANON_VALS 0x06, 0x04, 0x08, 0x05, 0x07, 0x03, 0x09, 0x00, 0x0a, 0x02, 0x01, 0x0c, 0x0b, 0x0d, 0x0e, 0x00, \
                        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
#define LL39_VALS(z, e) 0x01, 0x02, 0x03, z, e, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0d, 0x0b, 0x0c
#define LL39_PAD        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00

/* our symbol order differs between the tables only in where 0 sits */
static const uint8_t ll39_k[96] = {
    LL39_CANON_BITS, LL39_CANON_VALS, LL39_CANON_BITS, LL39_CANON_VALS,
};
static const uint8_t ll39_v[96] = {
    LL39_CANON_BITS, LL39_VALS(0x04, 0x00), 0x0e, LL39_PAD,
    LL39_CANON_BITS, LL39_VALS(0x00, 0x04), 0x0e, LL39_PAD,
};
static const uint8_t ll39_b[96] = {
    LL39_OUR_BITS, LL39_CANON_VALS, LL39_OUR_BITS, LL39_CANON_VALS,
};
static const uint8_t ll39_f[96] = {
    LL39_OUR_BITS, LL39_VALS(0x04, 0x00), 0x0e, LL39_PAD,
    LL39_OUR_BITS, LL39_VALS(0x00, 0x04), 0x0e, LL39_PAD,
};
static const uint8_t ll39_x[96] = {
    LL39_OUR_BITS, LL39_VALS(0x04, 0x00), 0x0f, LL39_PAD,
    LL39_OUR_BITS, LL39_VALS(0x00, 0x04), 0x0f, LL39_PAD,
};
/* T3-M38's 10-bit table, 16 symbols */
static const uint8_t ll39_t[96] = {
    0x00, 0x03, 0x01, 0x01, 0x01, 0x01, 0x00, 0x02, 0x00, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x02, 0x03, 0x04, 0x00, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0d, 0x0b, 0x0c, 0x0e, 0x0f,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x03, 0x01, 0x01, 0x01, 0x01, 0x00, 0x02, 0x00, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x02, 0x03, 0x00, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0d, 0x0b, 0x0c, 0x0e, 0x0f,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static void ll39_task()
{
    snprintf(ll_result, sizeof(ll_result), "running...");
    ll_log("lltest (T3-M39)\n");
    int ok = lossless_init();
    if (!ok || !lv)
    {
        snprintf(ll_result, sizeof(ll_result), ok ? "LiveView only" : "init failed");
        return;
    }
    uint32_t full_a = ll33_shadow(0xC0F06084);
    uint32_t full_b = ll33_shadow(0xC0F06088);
    ll_log("window %x %x\n", full_a, full_b);
    if (full_a != 0x202FC || full_b != 0x3C905E8)
    {
        snprintf(ll_result, sizeof(ll_result), "window %x?", full_a);
        return;
    }

    static const struct
    {
        const char *name;   /* a string: Canon's char format is broken */
        int mode;
        const uint8_t *huff;
    } ph[] = {
        { "E",   0xE08, NULL },         /* 14-bit, as recorded now */
        { "2",   0x208, NULL },         /* 10-bit, Canon's table (T3-M38) */
        { "K",   0x208, ll39_k },
        { "V",   0x208, ll39_v },
        { "B",   0x208, ll39_b },
        { "F",   0x208, ll39_f },
        { "X",   0x208, ll39_x },
        { "T",   0x208, ll39_t },
        { "Z",   0xE08, NULL },         /* back to normal */
    };

    int n_ok = 0;
    ll33_size = (1496 * 14 / 8 * 966 + 0xFFF) & ~0xFFF;
    void *raw_buf[3] = { 0, 0, 0 };
    for (int i = 0; i < 3; i++)
    {
        raw_buf[i] = fio_malloc(ll33_size + 0x1000);
        if (!raw_buf[i])
        {
            ll_log("no memory for buffer %d (RAW video must be off)\n", i);
            snprintf(ll_result, sizeof(ll_result), "no memory");
            goto end;
        }
        ll33_buf[i] = UNCACHEABLE(((uint32_t)raw_buf[i] + 0xFFF) & ~0xFFF);
    }

    NotifyBox(10000, "Precision test: %d phases", COUNT(ph));
    raw_lv_request();
    for (int p = 0; p < COUNT(ph); p++)
    {
        lossless_d4_mode = ph[p].mode;
        lossless_live_huffman = ph[p].huff;
        ll33_n = 0; ll33_ok = 0; ll33_last = 0;
        int r = lossless_live_begin(0, 0, 1496, 966, ll33_buf[0], ll33_size, NULL, ll33_frame_cbr);
        if (r < 0)
        {
            ll_log("phase %s: mode %x, begin %d\n", ph[p].name, ph[p].mode, r);
            continue;
        }
        int t = 0;
        for (t = 0; t < 200 && ll33_n < LL33_N && !lossless_live_diag[7]; t++)
        {
            msleep(10);
        }
        uint32_t reg = ll33_shadow(0xC0F13064);
        uint32_t huff = MEM(0x769F0) ^ MEM(0x769F4);
        int frames = lossless_live_end();
        ll_log("phase %s: mode %x (shadow %x), table %s (%x), %d frames in %d ms, %d valid, last %d bytes, JPCORE error %x; busy %d, restart errors %d, stalled %d, Evf %d\n",
            ph[p].name, ph[p].mode, reg, ph[p].huff ? "own" : "Canon", huff,
            frames, t * 10, ll33_ok, ll33_last, lossless_live_err_code, lossless_live_diag[1],
            lossless_live_diag[3], lossless_live_diag[7], lossless_live_diag[6]);
        n_ok += ll33_ok;
        if (ll33_last > 0)
        {
            char name[32];
            snprintf(name, sizeof(name), "ML/LOGS/LL_M%s.LJ", ph[p].name);
            ll_save(name, ll33_buf[ll33_slot], MIN(ll33_last + 16, ll33_size));
        }
        msleep(300);
    }
    raw_lv_release();

end:
    lossless_d4_mode = 0xE08;
    lossless_live_huffman = NULL;
    ll_log("table at 0x769F0 %s Canon's\n",
        memcmp((void *) 0x769F0, (void *) 0xFFABE500, 96) ? "is NOT" : "is");
    for (int i = 0; i < 3; i++)
    {
        if (raw_buf[i]) fio_free(raw_buf[i]);
    }
    snprintf(ll_result, sizeof(ll_result), "done, %d of %d valid", n_ok, COUNT(ph) * LL33_N);
    NotifyBox(5000, "Precision test: %s", ll_result);
    ll_log("%s\n", ll_result);
}

static MENU_UPDATE_FUNC(lltest_update)
{
    MENU_SET_VALUE("%s", ll_result);
}

/* Canon's engine register shadow: every value written by EngDrvOut or
 * engio_write (FF1D48C8 / FF1D4C8C) is also stored at
 * shadow + (reg & 0x3FFFF), for 0xC0F00000-0xC0F3FFFF (shamem_read) */
static char dump_result[64] = "not run";
static int dump_count = 0;

static void ll_dump_one(const char *when)
{
    uint32_t shadow = MEM(MEM(0xFF1D49FC) + 8);
    void *copy = fio_malloc(0x40000);
    if (!copy)
    {
        ll_log("dump: no memory\n");
        return;
    }
    memcpy(copy, (void *)shadow, 0x40000);  /* snapshot first, write later */

    char name[32];
    snprintf(name, sizeof(name), "ML/LOGS/SH%02d.BIN", dump_count);
    ll_save(name, copy, 0x40000);
    fio_free(copy);

    ll_log("dump %d (%s): %s, mode %s, LiveView %d, H.264 recording %d, shadow %x\n",
        dump_count, when, name, is_movie_mode() ? "movie" : "photo", lv, RECORDING_H264, shadow);

    /* every lock entry that holds resources (state 2), with its list */
    uint32_t sig = MEM(MEM(0xFF1D7A60) + 4);
    int found = 0;
    for (uint32_t a = 0x00100000; a < 0x01000000 && found < 24; a += 4)
    {
        if (MEM(a) != sig) continue;
        uint32_t state = MEM(a + 4), lst = MEM(a + 0x14), cnt = MEM(a + 0x18);
        if (state != 2 || lst < 0x1000 || lst >= 0x10000000 || cnt == 0 || cnt > 64) continue;
        found++;
        char line[400];
        int len = snprintf(line, sizeof(line), "  held by %x:", a);
        for (uint32_t k = 0; k < cnt && len < (int)sizeof(line) - 10; k++)
            len += snprintf(line + len, sizeof(line) - len, " %x", MEM(lst + 4*k));
        ll_log("%s\n", line);
    }
    dump_count++;
}

static void ll_dump_task()
{
    if (!is_camera("1100D", "1.0.5"))
    {
        snprintf(dump_result, sizeof(dump_result), "1100D 1.0.5 only");
        return;
    }
    snprintf(dump_result, sizeof(dump_result), "dumping...");
    ll_dump_one("now");
    for (int i = 10; i > 0; i--)
    {
        snprintf(dump_result, sizeof(dump_result), "second dump in %d s", i);
        msleep(1000);
    }
    ll_dump_one("10 s later");
    snprintf(dump_result, sizeof(dump_result), "done, %d dumps", dump_count);
}

static MENU_UPDATE_FUNC(dump_update)
{
    MENU_SET_VALUE("%s", dump_result);
}

static struct menu_entry lltest_menu[] = {
    {
        .name   = "Lossless test",
        .select = (void (*)(void*,int))run_in_separate_task,
        .priv   = ll39_task,
        .update = lltest_update,
        .help   = "LiveView, RAW video off: 9 phases of Huffman tables.",
        .help2  = "Files in ML/LOGS (LL*); doc/1100D/tests/T3-M39.md.",
    },
    {
        .name   = "Register dump",
        .select = (void (*)(void*,int))run_in_separate_task,
        .priv   = ll_dump_task,
        .update = dump_update,
        .help   = "Saves Canon's engine register shadow now and 10 s later (ML/LOGS/SH*.BIN).",
        .help2  = "Also logs which engine resources are held (LLTEST.LOG).",
    },
};

static unsigned int lltest_init()
{
    menu_add("Debug", lltest_menu, COUNT(lltest_menu));
    return 0;
}

static unsigned int lltest_deinit()
{
    return 0;
}

MODULE_INFO_START()
    MODULE_INIT(lltest_init)
    MODULE_DEINIT(lltest_deinit)
MODULE_INFO_END()

MODULE_CBRS_START()
    MODULE_CBR(CBR_VSYNC, ll_vsync_cbr, 0)
MODULE_CBRS_END()
