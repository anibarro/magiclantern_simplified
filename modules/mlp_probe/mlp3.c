/*
 * MLP3 develop test (EOS M 2.0.2 only).
 *
 * Replays the RAW develop job that the MLP2 probe captured from a photo
 * (FourIn3OutDevelopPath, called by Mem1ToYuv) on a synthetic Bayer frame,
 * in playback mode, through Canon's own synchronous helper:
 *
 *   FF42D2DC  ExecuteSync(reslock, args): lock resources, configure, start,
 *             wait for Write1 complete (5 s timeout per wait), stop, unlock.
 *
 * Test A: the captured job unchanged (5232x3482 input, 32 MB + 18 MB from SRM).
 * Test B: same tile size, fewer tiles: 1280x960 input, 4 strips x 2 bands.
 *
 * Each result (return value, time, how much of the output buffer was written)
 * goes to ML/LOGS/MLP3.LOG, and the output buffers to MLP3A.YUV / MLP3B.YUV
 * for analysis on a PC. The log is reopened for every line, so it survives
 * a hang.
 *
 * Generated with Anthropic Claude (see LLM_POLICY.md). GPL-2.0-or-later.
 */

#include <module.h>
#include <dryos.h>
#include <menu.h>
#include <bmp.h>
#include <beep.h>
#include <edmac.h>
#include <timer.h>
#include <raw.h>
#include <propvalues.h>
#include <powersave.h>
#include <string.h>

#include "mlp3_recipe.h"
uint32_t mlp_shadow_base(void);
#include "mlp3_xfer.h"

static const uint32_t *const mlp3_xfers[] = { mlp3_xfer1, mlp3_xfer2, mlp3_xfer3, mlp3_xfer4 };

/* Mem1ToYuv (FF16F84C..FF16F8AC) does these read-modify-writes on the data path selector
 * between RegisterCBR and FOD Start; FF2C1730 = shadow read, FF2C1694 = write reg + shadow:
 *   C0F37010: bits 6..8  = 2
 *   C0F3702C: bits 0..5  = 1
 *   C0F37074: bits 8..13 = 0x0E   */
static uint32_t mlp3_rom_path[7];
static const uint32_t *rom_path_list(void)
{
    uint32_t sb = mlp_shadow_base();
    if (!sb) return NULL;
    uint32_t r0 = MEM(sb | 0x37010), r1 = MEM(sb | 0x3702C), r2 = MEM(sb | 0x37074);
    mlp3_rom_path[0] = 0xC0F37010; mlp3_rom_path[1] = (r0 & ~0x1C0) | 0x80;
    mlp3_rom_path[2] = 0xC0F3702C; mlp3_rom_path[3] = (r1 & ~0x3F) | 0x1;
    mlp3_rom_path[4] = 0xC0F37074; mlp3_rom_path[5] = (r2 & ~0x3F00) | 0xE00;
    mlp3_rom_path[6] = 0xFFFFFFFF;
    return mlp3_rom_path;
}
uint32_t mlp_shadow_base();   /* mlpprobe.c */

/* ROM, EOS M 2.0.2 */
#define FOD_STATE       0x55458         /* +0 event flag of a sync job, +4 IsInitialized */
#define FOD_INIT        0xFF42C298
#define FOD_TERM        0xFF42C2F8
#define FOD_UNREG_CBR   0xFF42C468
#define FOD_EXEC_SYNC   0xFF42D2DC
#define FOD_CONFIGURE   0xFF42CBA4
#define FOD_START_INT   0xFF42C964
#define FOD_STOP_INT    0xFF42C62C
#define FOD_CREATE_LOCK 0xFF2C5848      /* CreateResLockEntry */

static const struct { uint32_t addr, instr, fnv; } mlp3_fp[] = {
    { FOD_INIT,        0xE59F1278, 0x92B57AE8 },
    { FOD_TERM,        0xE92D4010, 0x295A84A5 },
    { FOD_UNREG_CBR,   0xE92D401C, 0x0837C718 },
    { FOD_EXEC_SYNC,   0xE92D43FE, 0x55D979ED },
    { FOD_CONFIGURE,   0xE92D47FF, 0x7082235A },
    { FOD_START_INT,   0xE92D4010, 0xBE34D1FD },
    { FOD_STOP_INT,    0xE92D4038, 0x36FA9AC0 },
    { FOD_CREATE_LOCK, 0xE92D47F0, 0xA084D703 },
    { 0xFF42D290, 0xE92D403E, 0x1631BADC },
    { 0xFF42C5E0, 0xE92D403E, 0x4CDDE706 },
};

/* args layout (FourIn3OutDevelopPath), word offsets */
#define A_LIST8     2
#define A_LIST12    3
#define A_LIST16    4
#define A_LIST20    5
#define A_LIST24    6
#define A_LIST28    7
#define A_LIST32    8
#define A_PPR       9
#define A_OBINTEG   10
#define A_C0F21000  11
#define A_LUCKY     12
#define A_LUCKY_EN  13
#define A_RD1_ADDR  18
#define A_RD1_OFF   19
#define A_RD2_ADDR  24
#define A_RD2_OFF   25
#define A_WR1_ADDR  42
#define A_WR1_OFF   43

/* captured geometry (photo) */
#define PH_W        5232
#define PH_H        3482
#define PH_PITCH    9240                /* Canon buffer pitch (5280 px); 9156 made the A stripes slant */
#define PH_RD1_OFF  0x7794C             /* 53 rows + 48 px */
#define PH_RD1_SPAN 32663400            /* last byte + 1 Rd1 reads, from the buffer start */
#define TILE_IN_XA  630                 /* bytes: 360 px */
#define TILE_IN_XB  588                 /* bytes: 336 px (last strip) */
#define TILE_IN_ROWS 458
#define TILE_OUT_X  576
#define TILE_OUT_ROWS 432
#define STRIP_STEP  504                 /* bytes: 288 px */
#define RD2_SIZE    (512 * 192)

/* test B geometry */

#define OUT_MARK    0xA5A5A5A5

static volatile int mlp3_busy = 0;
static const char *mlp3_status = "Idle";
static char mlp3_status_buf[80];

/* ------------------------------------------------------------------ */

static uint32_t mlp3_fnv(const void *p, uint32_t n)
{
    uint32_t h = 0x811C9DC5;
    const uint8_t *b = p;
    for (uint32_t i = 0; i < n; i++)
    {
        h ^= b[i];
        h *= 0x01000193;
    }
    return h;
}

static void mlog(const char *fmt, ...)
{
    char line[300];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    FILE *f = FIO_CreateFileOrAppend("ML/LOGS/MLP3.LOG");
    if (f)
    {
        FIO_WriteFile(f, line, MIN(n, (int) sizeof(line) - 1));
        FIO_CloseFile(f);
    }
}

static int mlp3_checks_ok()
{
    for (uint32_t i = 0; i < COUNT(mlp3_fp); i++)
    {
        if (MEM(mlp3_fp[i].addr) != mlp3_fp[i].instr || mlp3_fnv((void *) mlp3_fp[i].addr, 64) != mlp3_fp[i].fnv)
        {
            mlog("fingerprint mismatch at %08x\n", mlp3_fp[i].addr);
            return 0;
        }
    }
    if (mlp3_fnv((void *) MLP3_LIST8_ROM,  MLP3_LIST8_PAIRS  * 8 + 4) != MLP3_LIST8_FNV ||
        mlp3_fnv((void *) MLP3_LIST16_ROM, MLP3_LIST16_PAIRS * 8 + 4) != MLP3_LIST16_FNV ||
        mlp3_fnv((void *) MLP3_LIST20_ROM, MLP3_LIST20_PAIRS * 8 + 4) != MLP3_LIST20_FNV)
    {
        mlog("ROM register lists differ from the captured ones\n");
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* synthetic 14-bit Bayer frame */

#define PAT_BLACK   2048
#define PAT_WHITE   15000
#define PAT_LIT     10000

static int pat_value(int stripe, int x, int y, int w)
{
    int px = x & 1, py = y & 1;
    switch (stripe)
    {
        case 0: return PAT_BLACK + (int)((int64_t)(PAT_WHITE - PAT_BLACK) * x / w);    /* grey ramp */
        case 1: return (!py && !px) ? PAT_LIT : PAT_BLACK;                              /* site (0,0) only */
        case 2: return (py != px) ? PAT_LIT : PAT_BLACK;                                /* sites (0,1), (1,0) */
        case 3: return (py && px) ? PAT_LIT : PAT_BLACK;                                /* site (1,1) only */
        case 4: return ((x / 64) & 1) ? 12000 : PAT_BLACK;                              /* 64 px bars */
        default: return 6000;                                                           /* flat grey */
    }
}

static void pack_row(uint8_t *row, int stripe, int y, int w)
{
    struct raw_pixblock *p = (struct raw_pixblock *) row;
    for (int x = 0; x < w; x += 8, p++)
    {
        int v[8];
        for (int i = 0; i < 8; i++) v[i] = pat_value(stripe, x + i, y, w);
        p->a = v[0];
        p->b_hi = v[1] >> 12; p->b_lo = v[1] & 0xFFF;
        p->c_hi = v[2] >> 10; p->c_lo = v[2] & 0x3FF;
        p->d_hi = v[3] >> 8;  p->d_lo = v[3] & 0xFF;
        p->e_hi = v[4] >> 6;  p->e_lo = v[4] & 0x3F;
        p->f_hi = v[5] >> 4;  p->f_lo = v[5] & 0xF;
        p->g_hi = v[6] >> 2;  p->g_lo = v[6] & 0x3;
        p->h = v[7];
    }
}

/* six horizontal stripes; rows are built once per (stripe, parity) and copied */
static int fill_pattern(uint8_t *dst, int w, int h, int pitch)
{
    uint8_t *tpl = malloc(pitch * 12);
    if (!tpl) return 0;
    for (int s = 0; s < 6; s++)
        for (int par = 0; par < 2; par++)
            pack_row(tpl + (s * 2 + par) * pitch, s, par, w);

    int stripe_h = (h / 6) & ~1;
    for (int y = 0; y < h; y++)
    {
        int s = MIN(y / stripe_h, 5);
        memcpy(dst + y * pitch, tpl + (s * 2 + (y & 1)) * pitch, pitch);
    }
    free(tpl);
    return 1;
}

/* ------------------------------------------------------------------ */
/* register lists */

static uint32_t *list_copy(const uint32_t *src, int pairs)
{
    uint32_t *l = malloc(pairs * 8 + 4);
    if (!l) return NULL;
    memcpy(l, src, pairs * 8 + 4);
    l[pairs * 2] = 0xFFFFFFFF;
    return l;
}

static int list_set(uint32_t *l, uint32_t reg, uint32_t val)
{
    int n = 0;
    for (int i = 0; l[i] != 0xFFFFFFFF; i += 2)
    {
        if (l[i] == reg)
        {
            l[i + 1] = val;
            n++;
        }
    }
    if (!n) mlog("  patch: %08x not in list\n", reg);
    return n;
}

#define HL(hi, lo) ((((uint32_t)(hi)) << 16) | ((uint32_t)(lo) & 0xFFFF))

/* scale the captured tiling (288x432 output tiles) to TB_XN+1 strips x TB_YN_IN+1 bands */
static void patch_geom(uint32_t *l8, uint32_t *l28, uint32_t *l32, int TB_W, int TB_H, int TB_XN, int TB_YN_IN, int TB_YN_OUT)
{
    int pitch = TB_W * 14 / 8;
    int out_pitch = TILE_OUT_X * (TB_XN + 1);
    int out_w = 288 * (TB_XN + 1);
    int out_h = TILE_OUT_ROWS * (TB_YN_IN + 1);

    list_set(l8, 0xC0F08554, HL(TB_H, TB_W));
    list_set(l8, 0xC0F08590, HL(TB_YN_IN, TB_XN));
    list_set(l8, 0xC0F0D010, HL(TB_YN_IN, TB_XN));
    list_set(l8, 0xC0F0D098, TB_XN);
    list_set(l8, 0xC0F2E114, HL(TB_YN_IN, TB_XN));
    list_set(l8, 0xC0F2E610, out_w - 1);
    list_set(l8, 0xC0F1A00C, HL(out_h - 1, out_w - 1));
    list_set(l8, 0xC0F04F10, TB_XN);

    /* Rd1 (EDMAC 0x1A) */
    list_set(l8, 0xC0F26A0C, HL(TB_YN_IN, TB_XN));
    list_set(l8, 0xC0F26A18, pitch - TILE_IN_XB);
    list_set(l8, 0xC0F26A1C, STRIP_STEP - TILE_IN_XA - (TILE_IN_ROWS - 1) * pitch);
    list_set(l8, 0xC0F26A20, pitch - TILE_IN_XA);
    list_set(l8, 0xC0F26A24, STRIP_STEP - TILE_IN_XA - (TILE_IN_ROWS - 1) * pitch);
    list_set(l8, 0xC0F26A28, -(TILE_IN_ROWS - TILE_OUT_ROWS - 1) * pitch - TILE_IN_XB - STRIP_STEP * TB_XN);

    /* Wr1 (EDMAC 0x14) */
    list_set(l8, 0xC0F2640C, HL(TB_YN_OUT, TB_XN));
    list_set(l8, 0xC0F26418, out_pitch - TILE_OUT_X);
    list_set(l8, 0xC0F2641C, -(TILE_OUT_ROWS - 1) * out_pitch);
    list_set(l8, 0xC0F26420, out_pitch - TILE_OUT_X);
    list_set(l8, 0xC0F26424, -(TILE_OUT_ROWS - 1) * out_pitch);

    /* the later RAM lists rewrite some of these */
    list_set(l28, 0xC0F2E610, HL(out_h - 1, out_w - 1));
    list_set(l32, 0xC0F0854C, HL(TB_H / 2, (TB_W + 24) / 2));
}

/* ------------------------------------------------------------------ */

static void *fod_lock = NULL;

static void log_fod_state(const char *when)
{
    uint32_t *s = (uint32_t *) FOD_STATE;
    mlog("  FOD state %s: flag %08x init %d ids %d,%d,%d cbr[w1] %08x(%08x)\n",
        when, s[0], s[1], s[2], s[3], s[4], s[13], s[14]);
}

static void scan_output(const uint32_t *out, uint32_t words, uint32_t *first, uint32_t *last, uint32_t *count)
{
    *first = 0xFFFFFFFF; *last = 0; *count = 0;
    for (uint32_t i = 0; i < words; i++)
    {
        if (out[i] != OUT_MARK)
        {
            if (*first == 0xFFFFFFFF) *first = i * 4;
            *last = i * 4 + 3;
            (*count)++;
        }
    }
}

static int dump_file(const char *name, const void *data, uint32_t size)
{
    FILE *f = FIO_CreateFile(name);
    if (!f) return 0;
    int r = FIO_WriteFile(f, data, size);
    FIO_CloseFile(f);
    return r == (int) size;
}

#define FOD_LOCK        0xFF42D290      /* LockEngineResources wrapper */
#define FOD_RELEASE     0xFF42C5E0      /* UnLockEngineResources wrapper */
#define N_POLL          40              /* up to 40 x 50 ms */

static const uint32_t poll_ch[3] = { 0x1A, 0x1B, 0x14 };
static uint32_t clk_lv[8];
static int clk_lv_ok = 0;

static void read_clk(uint32_t *r)
{
    for (int i = 0; i < 8; i++) r[i] = MEM(0xC0F01000 + 4 * i);
}

static void log_clk(const char *tag, const char *when, const uint32_t *r)
{
    mlog("%s: C0F01000.. %s: %08x %08x %08x %08x %08x %08x %08x %08x\n", tag, when,
        r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]);
}

static void log_chan(const char *tag, uint32_t ch)
{
    struct edmac_info e = edmac_get_info(ch);
    mlog("%s: ch %02x addr %08x ptr %08x state %d conn r%d w%d flags %08x | xa %d xb %d ya %d yb %d xn %d yn %d off1 %d/%d off2 %d/%d off3 %d\n",
        tag, ch, edmac_get_address(ch), edmac_get_pointer(ch), edmac_get_state(ch),
        edmac_get_connection(ch, EDMAC_DIR_READ), edmac_get_connection(ch, EDMAC_DIR_WRITE), edmac_get_flags(ch),
        e.xa, e.xb, e.ya, e.yb, e.xn, e.yn, e.off1a, e.off1b, e.off2a, e.off2b, e.off3);
}

/* Canon's sync helper (FF42D2DC) split into its steps, so the DMA progress can be watched */
/* write the photo's values of a register group; returns a list with the old values (caller frees) */
static uint32_t *xfer_apply(const uint32_t *l)
{
    uint32_t sb = mlp_shadow_base();
    int n = 0;
    while (l[2 * n] != 0xFFFFFFFF) n++;
    uint32_t *old = malloc(n * 8 + 4);
    uint32_t *w = malloc(n * 8 + 4);
    if (!old || !w || !sb)
    {
        if (old) free(old);
        if (w) free(w);
        return NULL;
    }
    for (int i = 0; i < n; i++)
    {
        old[2 * i] = l[2 * i];
        old[2 * i + 1] = MEM(sb | (l[2 * i] & 0x3FFFF));
        w[2 * i] = l[2 * i];
        w[2 * i + 1] = l[2 * i + 1];
    }
    old[2 * n] = w[2 * n] = 0xFFFFFFFF;
    engio_write(w);
    free(w);
    return old;
}

/* MLP3f tried C0F01008=1 and the photo's C0F01000/04/24 here: no output, and writing
 * C0F01000/04 turned the display off afterwards. Do not write the clock registers again. */
static const uint32_t *mlp3_clk = NULL;

/* returns the number of output words written; nx = how many photo register groups to transfer */
static int run_job(const char *tag, uint32_t *args, uint32_t *out, uint32_t out_size, uint32_t wr1_size, const char *dump_name, int nx, int polls)
{
    int  (*lock)(void *)       = (void *) FOD_LOCK;
    int  (*release)(void *)    = (void *) FOD_RELEASE;
    void (*configure)(void *)  = (void *) FOD_CONFIGURE;
    void (*start)(void *)      = (void *) FOD_START_INT;
    void (*stop)(void *)       = (void *) FOD_STOP_INT;
    void (*unreg)(int)         = (void *) FOD_UNREG_CBR;

    for (int i = 0; i < 7; i++) unreg(i);

    for (uint32_t i = 0; i < out_size / 4; i++) out[i] = OUT_MARK;
    sync_caches();

    mlog("%s: Rd1 %08x+%x Rd2 %08x Wr1 %08x (%d bytes expected)\n", tag,
        args[A_RD1_ADDR], args[A_RD1_OFF], args[A_RD2_ADDR], args[A_WR1_ADDR], wr1_size);
    log_fod_state("before");
    uint32_t clk[8];
    read_clk(clk);
    log_clk(tag, "playback", clk);

    mlog("%s: locking (if nothing follows, the camera hung here)\n", tag);
    int lr = lock(fod_lock);
    mlog("%s: lock returned %d\n", tag, lr);
    if (lr & 1)
    {
        return 0;
    }
    read_clk(clk);
    log_clk(tag, "locked", clk);
    uint32_t *clk_restore = mlp3_clk ? xfer_apply(mlp3_clk) : NULL;
    if (mlp3_clk)
    {
        read_clk(clk);
        log_clk(tag, clk_restore ? "photo clocks" : "photo clocks FAILED", clk);
    }

    configure(args);
    for (int i = 0; i < 3; i++) log_chan(tag, poll_ch[i]);

    /* nx is a bit mask: bit i = group i+1 (1-4 photo diffs, 5 = Mem1ToYuv path RMW, 6 = photo C0F37xxx) */
    uint32_t *restore[6] = { NULL, NULL, NULL, NULL, NULL, NULL };
    for (int i = 0; i < 6; i++)
    {
        if (!(nx & (1 << i))) continue;
        const uint32_t *l = i < 4 ? mlp3_xfers[i] : i == 4 ? rom_path_list() : mlp3_xfer6;
        restore[i] = l ? xfer_apply(l) : NULL;
        mlog("%s: register group %d %s\n", tag, i + 1, restore[i] ? "written" : "FAILED");
        if (i == 4 && l) mlog("%s: path C0F37010 %08x C0F3702C %08x C0F37074 %08x\n", tag, l[1], l[3], l[5]);
    }

    /* engine register shadow after configure: compare with the photo's (SHAD_PH.BIN from MLP2d) */
    uint32_t sb = mlp_shadow_base();
    uint8_t *shadow = (sb && tag[1] == '0') ? malloc(0x40000) : NULL;
    if (shadow) memcpy(shadow, (void *) sb, 0x40000);

    static uint32_t ptr[N_POLL][3];
    static uint8_t  st[N_POLL][3];
    uint32_t clk_run[8];
    int n = 0;

    mlog("%s: starting\n", tag);
    uint64_t t0 = get_us_clock();
    start(args);
    /* MLP3j: exact job time = until Wr1 (EDMAC 0x14) stops */
    uint32_t t_wr = 0;
    while ((t_wr = (uint32_t)(get_us_clock() - t0)) < 500000 && edmac_get_state(0x14) == 1) {}
    mlog("%s: Wr1 finished after %d us (state %d)\n", tag, t_wr, edmac_get_state(0x14));
    for (n = 0; n < polls && n < N_POLL; n++)
    {
        msleep(50);
        for (int i = 0; i < 3; i++)
        {
            ptr[n][i] = edmac_get_pointer(poll_ch[i]);
            st[n][i] = edmac_get_state(poll_ch[i]);
        }
        if (n == 0) read_clk(clk_run);
        if (!st[n][0] && !st[n][1] && !st[n][2]) { n++; break; }
    }
    uint32_t dt = (uint32_t)(get_us_clock() - t0);
    for (int i = 0; i < 3; i++) log_chan(tag, poll_ch[i]);

    stop(args);
    for (int i = 5; i >= 0; i--)
    {
        if (restore[i])
        {
            engio_write(restore[i]);
            free(restore[i]);
        }
    }
    if (clk_restore)
    {
        engio_write(clk_restore);
        free(clk_restore);
    }
    int rr = release(fod_lock);

    mlog("%s: %d polls in %d us, release %d\n", tag, n, dt, rr);
    if (shadow)
    {
        char name[32];
        snprintf(name, sizeof(name), "ML/LOGS/SHAD_%s.BIN", tag);
        mlog("%s: shadow %08x -> %s %s\n", tag, sb, name, dump_file(name, shadow, 0x40000) ? "saved" : "FAILED");
        free(shadow);
    }
    log_clk(tag, "running", clk_run);
    for (int k = 0; k < n; k++)
    {
        if (k < 4 || k == n - 1 || ptr[k][0] != ptr[k-1][0] || ptr[k][1] != ptr[k-1][1] || ptr[k][2] != ptr[k-1][2])
        {
            mlog("%s: t%4d ms  1A %08x %d  1B %08x %d  14 %08x %d\n", tag, (k + 1) * 50,
                ptr[k][0], st[k][0], ptr[k][1], st[k][1], ptr[k][2], st[k][2]);
        }
    }

    sync_caches();
    uint32_t first, last, count;
    scan_output(out, out_size / 4, &first, &last, &count);
    mlog("%s: output written %d words, first byte %d, last byte %d\n",
        tag, count, first == 0xFFFFFFFF ? -1 : (int) first, (int) last);
    log_fod_state("after");

    if (count)
    {
        mlog("%s: first words %08x %08x %08x %08x %08x %08x %08x %08x\n", tag,
            out[first / 4], out[first / 4 + 1], out[first / 4 + 2], out[first / 4 + 3],
            out[first / 4 + 4], out[first / 4 + 5], out[first / 4 + 6], out[first / 4 + 7]);
        snprintf(mlp3_status_buf, sizeof(mlp3_status_buf), "%s: saving %s...", tag, dump_name);
        mlp3_status = mlp3_status_buf;
        int dumped = dump_file(dump_name, out, MIN(out_size, wr1_size + 65536));
        mlog("%s: %s %s\n", tag, dump_name, dumped ? "saved" : "write FAILED");
    }
    return count;
}

static void build_common_args(uint32_t *args, uint32_t *rd2)
{
    memcpy(args, mlp3_args, sizeof(mlp3_args));
    args[A_LIST12]   = (uint32_t) mlp3_list12;
    args[A_LIST16]   = MLP3_LIST16_ROM;
    args[A_LIST20]   = MLP3_LIST20_ROM;
    args[A_LIST24]   = (uint32_t) mlp3_list24;
    args[A_LIST28]   = (uint32_t) mlp3_list28;
    args[A_LIST32]   = (uint32_t) mlp3_list32;
    args[A_PPR]      = (uint32_t) mlp3_tab_ppr;
    args[A_OBINTEG]  = (uint32_t) mlp3_tab_obinteg;
    args[A_C0F21000] = (uint32_t) mlp3_tab_c0f21000;
    args[A_LUCKY]    = 0;
    args[A_LUCKY_EN] = 0;
    args[A_RD2_ADDR] = (uint32_t) UNCACHEABLE(rd2);
    args[A_RD2_OFF]  = 0;
    args[A_WR1_OFF]  = 0;
}

static int mlp3_good_xfer = -1;
static const uint32_t *mlp3_good_clk = NULL;

static void test_a(uint32_t *args, uint32_t *rd2)
{
    uint32_t in_size  = PH_PITCH * PH_H + 0x100;
    uint32_t wr1_size = TILE_OUT_X * 18 * TILE_OUT_ROWS * 4;
    uint8_t *in = srm_malloc(in_size);
    uint32_t *out = srm_malloc(wr1_size + 65536);
    if (!in || !out)
    {
        mlog("A: skipped, no SRM memory (in %x out %x)\n", in, out);
        if (in) srm_free(in);
        if (out) srm_free(out);
        return;
    }
    mlog("A: SRM in %08x out %08x\n", in, out);
    mlp3_status = "A: drawing test frame...";
    if (!fill_pattern(UNCACHEABLE(in), PH_W, PH_H, PH_PITCH))
    {
        mlog("A: skipped, no memory for pattern rows\n");
        goto end;
    }

    build_common_args(args, rd2);
    args[A_LIST8]    = MLP3_LIST8_ROM;          /* exactly as captured */
    args[A_RD1_ADDR] = (uint32_t) UNCACHEABLE(in);
    args[A_RD1_OFF]  = PH_RD1_OFF;
    args[A_WR1_ADDR] = (uint32_t) UNCACHEABLE(out);

    /* Rd1 spans a little past the frame (Canon's buffer did too); reads only */
    mlog("A: Rd1 reads up to byte %d, buffer %d\n", PH_RD1_SPAN, in_size);

    static const struct { const uint32_t *clk; int nx; } var[] = {
        { NULL, 0x10 }, { NULL, 0x30 }, { NULL, 0x3F },
    };
    for (int v = 0; v < (int) COUNT(var); v++)
    {
        char tag[4] = { 'P', '0' + v, 0, 0 };
        snprintf(mlp3_status_buf, sizeof(mlp3_status_buf), "%s: engine running...", tag);
        mlp3_status = mlp3_status_buf;
        mlp3_clk = var[v].clk;
        mlog("%s: register groups mask %x\n", tag, var[v].nx);
        if (run_job(tag, args, UNCACHEABLE(out), wr1_size + 65536, wr1_size, "ML/LOGS/MLP3A.YUV", var[v].nx, 20))
        {
            mlp3_good_xfer = var[v].nx;
            mlp3_good_clk = var[v].clk;
            mlog("%s: OUTPUT!\n", tag);
            break;
        }
    }
    mlp3_clk = NULL;

end:
    srm_free(out);
    srm_free(in);
}

/* generic job: w x h 14-bit input, xn+1 strips of 288 px, yn_out+1 bands of 432 rows */
static void test_geom(const char *T, const char *dump, uint32_t *args, uint32_t *rd2, int TB_W, int TB_H, int TB_XN, int TB_YN_IN, int TB_YN_OUT)
{
    int TB_PITCH = TB_W * 14 / 8;
    uint32_t in_size  = TB_PITCH * TB_H;
    uint32_t wr1_size = TILE_OUT_X * (TB_XN + 1) * TILE_OUT_ROWS * (TB_YN_OUT + 1);
    uint32_t out_size = wr1_size * 2 + 65536;
    uint8_t *in = fio_malloc(in_size);
    uint32_t *out = fio_malloc(out_size);
    uint32_t *l8  = list_copy((const uint32_t *) MLP3_LIST8_ROM, MLP3_LIST8_PAIRS);
    uint32_t *l28 = list_copy(mlp3_list28, (COUNT(mlp3_list28) - 1) / 2);
    uint32_t *l32 = list_copy(mlp3_list32, (COUNT(mlp3_list32) - 1) / 2);
    if (!in || !out || !l8 || !l28 || !l32)
    {
        mlog("%s: skipped, no memory\n", T);
        goto end;
    }
    mlog("%s: %dx%d in, %d strips x %d bands -> %dx%d out\n", T, TB_W, TB_H, TB_XN + 1, TB_YN_OUT + 1, 288 * (TB_XN + 1), TILE_OUT_ROWS * (TB_YN_OUT + 1));
    mlp3_status = "drawing test frame...";
    if (!fill_pattern(UNCACHEABLE(in), TB_W, TB_H, TB_PITCH))
    {
        mlog("%s: skipped, no memory for pattern rows\n", T);
        goto end;
    }

    patch_geom(l8, l28, l32, TB_W, TB_H, TB_XN, TB_YN_IN, TB_YN_OUT);

    build_common_args(args, rd2);
    args[A_LIST8]    = (uint32_t) l8;
    args[A_LIST28]   = (uint32_t) l28;
    args[A_LIST32]   = (uint32_t) l32;
    args[A_RD1_ADDR] = (uint32_t) UNCACHEABLE(in);
    args[A_RD1_OFF]  = 53 * TB_PITCH + 84;
    args[A_WR1_ADDR] = (uint32_t) UNCACHEABLE(out);

    mlp3_status = "engine running...";
    if (mlp3_good_xfer < 0)
    {
        mlog("%s: skipped (no output from A)\n", T);
        goto end;
    }
    int nx = mlp3_good_xfer;
    mlp3_clk = mlp3_good_clk;
    mlog("%s: with register groups mask %x\n", T, nx);
    run_job(T, args, UNCACHEABLE(out), out_size, wr1_size, dump, nx, 20);
    mlp3_clk = NULL;

end:
    if (l32) free(l32);
    if (l28) free(l28);
    if (l8)  free(l8);
    if (out) fio_free(out);
    if (in)  fio_free(in);
}

static void mlp3_task()
{
    mlp3_busy = 1;

    /* MLP3g: run with Live View paused (livecomp ran its engine job there),
     * not in Canon playback, where MLP3b-f got no output.
     * Armed from the ML menu: wait until the menu is closed and Live View runs. */
    int stable = 0;
    for (int i = 0; i < 600 && stable < 15; i++)
    {
        msleep(100);
        if (ml_shutdown_requested) { mlp3_busy = 0; return; }
        stable = (lv && !gui_menu_shown()) ? stable + 1 : 0;
        snprintf(mlp3_status_buf, sizeof(mlp3_status_buf), "Armed: close the menu (%d s)", (600 - i) / 10);
        mlp3_status = mlp3_status_buf;
    }
    if (stable < 15)
    {
        mlp3_status = "Not run: menu not closed within 60 s";
        mlp3_busy = 0;
        return;
    }
    PauseLiveView();
    msleep(500);

    FIO_RemoveFile("ML/LOGS/MLP3.LOG");
    mlog("MLP3j develop test (Live View paused), EOS M 2.0.2. play mode %d, lv %d, lv_paused %d\n", is_play_mode(), lv, LV_PAUSED);
    if (clk_lv_ok) log_clk("-", "live view", clk_lv);

    uint32_t *args = malloc(MLP3_ARGS_WORDS * 4);
    uint32_t *rd2 = fio_malloc(RD2_SIZE);
    if (!args || !rd2)
    {
        mlog("no memory\n");
        mlp3_status = "No memory";
        goto end;
    }
    memset(UNCACHEABLE(rd2), 0, RD2_SIZE);

    /* MLP3h: use the photo's RD2 table if the MLP2e probe saved one */
    FILE *rf = FIO_OpenFile("ML/LOGS/PH_RD2.BIN", O_RDONLY | O_SYNC);
    if (rf)
    {
        int r = FIO_ReadFile(rf, UNCACHEABLE(rd2), RD2_SIZE);
        FIO_CloseFile(rf);
        mlog("RD2 table from PH_RD2.BIN: %d bytes, first words %08x %08x %08x %08x\n", r,
            ((uint32_t *) UNCACHEABLE(rd2))[0], ((uint32_t *) UNCACHEABLE(rd2))[1],
            ((uint32_t *) UNCACHEABLE(rd2))[2], ((uint32_t *) UNCACHEABLE(rd2))[3]);
    }
    else
    {
        mlog("RD2 table: zeros (no PH_RD2.BIN)\n");
    }

    /* what the photo's Rd2 buffer holds now (for reference only) */
    uint32_t *old_rd2 = (uint32_t *) 0x41084504;
    mlog("photo Rd2 area now: %08x %08x %08x %08x %08x %08x %08x %08x\n",
        old_rd2[0], old_rd2[1], old_rd2[2], old_rd2[3], old_rd2[4], old_rd2[5], old_rd2[6], old_rd2[7]);

    int was_init = MEM(FOD_STATE + 4);
    if (MEM(FOD_STATE) != 0)
    {
        mlog("a FourIn3Out job seems to be running (flag %08x); not starting\n", MEM(FOD_STATE));
        mlp3_status = "Engine busy, try again";
        goto end;
    }
    if (!was_init)
    {
        ((void (*)(void)) FOD_INIT)();
        mlog("FOD path initialized by MLP3\n");
    }

    if (!fod_lock)
    {
        fod_lock = CreateResLockEntry((uint32_t *) mlp3_args[0], mlp3_args[1]);
        mlog("reslock %08x (%d keys from %08x)\n", fod_lock, mlp3_args[1], mlp3_args[0]);
    }
    if (!fod_lock)
    {
        mlp3_status = "CreateResLockEntry failed";
        goto term;
    }

    test_a(args, rd2);
    test_geom("B", "ML/LOGS/MLP3B.YUV", args, rd2, 1280, 960, 3, 1, 0);
    /* MLP3j: clip-sized job, 1736x584 clip padded to 1824x960 -> 1728x864 out.
     * In A and B Rd1 stayed busy after Wr1 had its bands: the engine had more input bands
     * than Wr1 took. Here input bands = output bands, so Rd1 should finish too. */
    test_geom("C", "ML/LOGS/MLP3C.YUV", args, rd2, 1824, 960, 5, 1, 1);

    snprintf(mlp3_status_buf, sizeof(mlp3_status_buf), "Done, see ML/LOGS/MLP3.LOG");
    mlp3_status = mlp3_status_buf;
    mlog("done\n");
    beep();

term:
    if (!was_init)
    {
        ((void (*)(void)) FOD_TERM)();
    }
end:
    if (rd2) fio_free(rd2);
    if (args) free(args);
    ResumeLiveView();
    mlp3_busy = 0;
}

static MENU_SELECT_FUNC(mlp3_run)
{
    if (mlp3_busy) return;
    if (!is_camera("EOSM", "2.0.2"))
    {
        mlp3_status = "EOS M 2.0.2 only";
        return;
    }
    if (!mlp3_checks_ok())
    {
        mlp3_status = "ROM check failed (see MLP3.LOG)";
        return;
    }
    read_clk(clk_lv);
    clk_lv_ok = 1;
    mlp3_status = "Armed: close the menu";
    task_create("mlp3_test", 0x1e, 0x4000, mlp3_task, 0);
}

static MENU_UPDATE_FUNC(mlp3_update)
{
    MENU_SET_VALUE("%s", mlp3_status);
}

static struct menu_entry mlp3_menu[] =
{
    {
        .name       = "MLP3 develop test",
        .select     = mlp3_run,
        .update     = mlp3_update,
        .icon_type  = IT_ACTION,
        .help       = "Arm in Live View, close the menu. Pauses LV, runs Canon's photo develop on a test frame.",
        .help2      = "Screen freezes ~15 s, then LV resumes. Results in ML/LOGS/MLP3.LOG, MLP3A/B.YUV.",
    },
};

void mlp3_add_menu()
{
    menu_add("Debug", mlp3_menu, COUNT(mlp3_menu));
}
