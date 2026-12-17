/*
 * MLP2 develop probe (EOS M 2.0.2 only).
 *
 * Records how Canon develops a RAW still on the image engine through
 * ./DevelopPath/FourIn3OutDevelopPath.c, so that mlv_play can later replay
 * the same engine job on MLV frames (MLP3).
 *
 * Nothing is driven here. While armed, four ROM routines are hooked at their
 * first instruction (fingerprinted before hooking) and the hooks only copy
 * what Canon passes into a preallocated buffer:
 *   FF42D430  GetPathResources(reslock, args)   args block, lists, tables
 *   FF42D58C  Start(args)                       EDMAC registers of every channel in use
 *   FF42CB5C  Write1CompleteCBR                 completion time
 *   FF2C19AC  _engio_write(list)                every engine register list (with caller)
 * After the develop is over (3 s quiet) or a timeout, the hooks are removed
 * and the buffer is written to ML/LOGS/MLP2.BIN with a readable MLP2.LOG.
 *
 * The same module also carries the MLP3 develop test (mlp3.c).
 *
 * Generated with Anthropic Claude (see LLM_POLICY.md). GPL-2.0-or-later.
 */

#include <module.h>
#include <dryos.h>
#include <menu.h>
#include <bmp.h>
#include <beep.h>
#include <patch.h>
#include <edmac.h>
#include <timer.h>
#include <string.h>

/* ROM addresses, EOS M 2.0.2 */
#define FOD_GET_RES     0xFF42D430
#define FOD_START       0xFF42D58C
#define FOD_WR1_DONE    0xFF42CB5C
#define FOD_CONFIGURE   0xFF42CBA4      /* not hooked: fingerprint only (args layout) */
#define ENGIO_WRITE     0xFF2C19AC
#define LOCK_ENGINE     0xFF2C5D10      /* LockEngineResources(LockEntry *) */

/* first instruction and FNV-1a of the first 64 bytes, from the 2.0.2 ROM */
static const struct { uint32_t addr, instr, fnv; } rom_fp[] = {
    { FOD_GET_RES,   0xE92D407C, 0xFE427123 },
    { FOD_START,     0xE92D4070, 0x923F5D83 },
    { FOD_WR1_DONE,  0xE92D401C, 0x559F00D1 },
    { FOD_CONFIGURE, 0xE92D47FF, 0x7082235A },
    { ENGIO_WRITE,   0xE51FC15C, 0x2356A58B },
    { LOCK_ENGINE,   0xE92D407C, 0x8868EEDF },
};

#define ARGS_SIZE       0xE0
#define BUF_SIZE        (1024 * 1024)
#define ENGIO_LIMIT     (BUF_SIZE * 3 / 4)  /* engio lists stop here; FOD records keep the rest */
#define MAX_PAIRS       2048

/* record types */
#define REC_ARGS   'A'
#define REC_START  'S'
#define REC_DONE   'C'
#define REC_ENGIO  'E'
#define REC_LOCK   'L'

/* sub-block tags inside REC_ARGS / REC_START */
#define TAG_ARGS   0x41524753   /* "ARGS" */
#define TAG_KEYS   0x4B455953   /* "KEYS" reslock key list */
#define TAG_LIST   0x4C495354   /* "LIST" engio list at args offset */
#define TAG_TABL   0x5441424C   /* "TABL" table at args offset */
#define TAG_CHAN   0x4348414E   /* "CHAN" EDMAC channel snapshot */

struct rec_hdr
{
    uint32_t type;
    uint32_t len;       /* payload bytes after this header */
    uint32_t t_us;      /* since arming */
    uint32_t lr;        /* caller */
    uint32_t a0;
    uint32_t a1;
};

static uint8_t *buf = NULL;
static volatile uint32_t used = 0;
static volatile uint32_t dropped = 0;
static volatile int armed = 0;
static volatile int busy = 0;
static uint64_t t_arm = 0;
static volatile uint32_t n_args = 0, n_start = 0, n_done = 0, n_engio = 0, n_lock = 0;
static volatile uint32_t t_first_fod = 0;
static volatile uint32_t t_last_fod = 0;
static int hooked[3] = {0};
static const char *status = "Idle";
static char status_buf[64];

/* Canon's engine register shadow (shamem_read FF2C1730: [0x4C330+8] | (reg & 0x3FFFF)) */
#define SHAMEM_SIZE 0x40000
static uint8_t *shadow_buf = NULL;
static volatile int shadow_taken = 0;

/* MLP2e: the photo's RD2 table and every EDMAC channel, at start and ~10 ms later */
#define RD2_BYTES   (512 * 192)
#define N_EDMAC_SNAP 48
#define EDMAC_SNAP_WORDS (N_EDMAC_SNAP * 20)
static uint8_t *rd2_buf = NULL;
static volatile int rd2_taken = 0;
static uint32_t *edmac_snap = NULL;     /* [2][N_EDMAC_SNAP][20] */
static volatile int edmac_snaps = 0;

static void snap_edmac(uint32_t *dst)
{
    for (int ch = 0; ch < N_EDMAC_SNAP; ch++)
    {
        uint32_t *d = dst + ch * 20;
        uint32_t base = edmac_get_base(ch);
        d[0] = ch;
        d[1] = base;
        if (base && base != 0xFFFFFFFF)
        {
            for (int r = 0; r < 16; r++) d[2 + r] = MEM(base + 4 * r);
            d[18] = edmac_get_connection(ch, EDMAC_DIR_READ);
            d[19] = edmac_get_connection(ch, EDMAC_DIR_WRITE);
        }
    }
}

uint32_t mlp_shadow_base()
{
    if (MEM(0xFF2C1730) != 0xE59F1120 || MEM(0xFF2C1858) != 0x0004C330) return 0;
    uint32_t b = MEM(0x4C330 + 8);
    if (b & (SHAMEM_SIZE - 1)) return 0;
    return b;
}

static inline uint32_t now_us()
{
    return (uint32_t)(get_us_clock() - t_arm);
}

static uint32_t fnv64(uint32_t addr)
{
    uint32_t h = 0x811C9DC5;
    const uint8_t *p = (const uint8_t *) addr;
    for (int i = 0; i < 64; i++)
    {
        h ^= p[i];
        h *= 0x01000193;
    }
    return h;
}

static int ptr_ok(uint32_t p, uint32_t len)
{
    if (p & 1) return 0;
    if (p >= 0x1000 && p + len < 0x20000000) return 1;
    if (p >= 0x40001000 && p + len < 0x60000000) return 1;
    /* Canon keeps many fixed register lists in ROM */
    if (p >= 0xF8000000 && p + len > p) return 1;
    return 0;
}

/* ISR-safe reservation in the record buffer */
static void *reserve(uint32_t n, uint32_t limit)
{
    n = (n + 3) & ~3;
    void *p = NULL;
    uint32_t old = cli();
    if (buf && used + n <= limit)
    {
        p = buf + used;
        used += n;
    }
    else
    {
        dropped++;
    }
    sei(old);
    return p;
}

static uint32_t engio_pairs(const uint32_t *list)
{
    uint32_t n = 0;
    while (n < MAX_PAIRS && list[2 * n] != 0xFFFFFFFF)
    {
        n++;
    }
    return n;
}

/* sub-block writer: tag, offset in args, length, data */
static uint8_t *put_block(uint8_t *p, uint32_t tag, uint32_t off, const void *src, uint32_t len)
{
    uint32_t *h = (uint32_t *) p;
    h[0] = tag;
    h[1] = off;
    h[2] = len;
    memcpy(p + 12, src, len);
    return p + 12 + ((len + 3) & ~3);
}

static uint32_t block_size(uint32_t len)
{
    return 12 + ((len + 3) & ~3);
}

/* engio lists and tables referenced by the args block (offsets as in Canon's configure routine) */
static const uint32_t list_offs[] = { 8, 12, 16, 20, 24, 28, 32 };
static const struct { uint32_t off, len; } table_offs[] = {
    { 36, 512 },        /* PPR table (256 halfwords) */
    { 40, 0x188 },      /* -> C0F0E000 */
    { 44, 0x7E0 },      /* -> C0F21000 */
    { 48, 0x1000 },     /* Lucky -> C0F20000 */
};

static void hook_get_res(uint32_t *regs, uint32_t *stack, uint32_t pc)
{
    if (!armed) return;
    const uint32_t *args = (const uint32_t *) regs[1];
    if (!ptr_ok((uint32_t) args, ARGS_SIZE)) return;

    /* size everything first */
    uint32_t total = block_size(ARGS_SIZE);
    uint32_t keys = args[1];
    int keys_ok = keys && keys <= 64 && ptr_ok(args[0], keys * 4);
    if (keys_ok) total += block_size(keys * 4);
    uint32_t pairs[COUNT(list_offs)];
    for (uint32_t i = 0; i < COUNT(list_offs); i++)
    {
        uint32_t lp = args[list_offs[i] / 4];
        pairs[i] = ptr_ok(lp, 8) ? engio_pairs((const uint32_t *) lp) : 0;
        if (pairs[i]) total += block_size(pairs[i] * 8);
    }
    for (uint32_t i = 0; i < COUNT(table_offs); i++)
    {
        uint32_t tp = args[table_offs[i].off / 4];
        if (ptr_ok(tp, table_offs[i].len)) total += block_size(table_offs[i].len);
    }

    struct rec_hdr *h = reserve(sizeof(*h) + total, BUF_SIZE);
    if (!h) return;
    h->type = REC_ARGS;
    h->len = total;
    h->t_us = now_us();
    h->lr = regs[13];
    h->a0 = regs[0];
    h->a1 = regs[1];

    uint8_t *p = (uint8_t *)(h + 1);
    p = put_block(p, TAG_ARGS, 0, args, ARGS_SIZE);
    if (keys_ok) p = put_block(p, TAG_KEYS, 0, (const void *) args[0], keys * 4);
    for (uint32_t i = 0; i < COUNT(list_offs); i++)
    {
        if (pairs[i]) p = put_block(p, TAG_LIST, list_offs[i], (const void *) args[list_offs[i] / 4], pairs[i] * 8);
    }
    for (uint32_t i = 0; i < COUNT(table_offs); i++)
    {
        uint32_t tp = args[table_offs[i].off / 4];
        if (ptr_ok(tp, table_offs[i].len)) p = put_block(p, TAG_TABL, table_offs[i].off, (const void *) tp, table_offs[i].len);
    }

    n_args++;
    t_last_fod = h->t_us;
    if (!t_first_fod) t_first_fod = h->t_us;
}

/* channel blocks in the args: RD1..RD4, WR1..WR3; ch at +0, flags +8, connection +12, address +16, offset +20 */
static const uint32_t chan_offs[] = { 56, 80, 104, 128, 152, 176, 200 };

struct chan_snap
{
    uint32_t args_off;
    uint32_t ch;
    uint32_t regs[16];          /* EDMAC register block */
    struct edmac_info info;
    uint32_t state;
};

static void hook_start(uint32_t *regs, uint32_t *stack, uint32_t pc)
{
    if (!armed) return;
    const uint32_t *args = (const uint32_t *) regs[0];
    if (!ptr_ok((uint32_t) args, ARGS_SIZE)) return;

    uint32_t n = 0;
    for (uint32_t i = 0; i < COUNT(chan_offs); i++)
    {
        if (args[chan_offs[i] / 4 + 4] && args[chan_offs[i] / 4] < 0x40) n++;
    }

    uint32_t total = block_size(ARGS_SIZE) + n * block_size(sizeof(struct chan_snap));
    struct rec_hdr *h = reserve(sizeof(*h) + total, BUF_SIZE);
    if (!h) return;
    h->type = REC_START;
    h->len = total;
    h->t_us = now_us();
    h->lr = regs[13];
    h->a0 = regs[0];
    h->a1 = n;

    uint8_t *p = (uint8_t *)(h + 1);
    p = put_block(p, TAG_ARGS, 0, args, ARGS_SIZE);
    for (uint32_t i = 0; i < COUNT(chan_offs); i++)
    {
        uint32_t ch = args[chan_offs[i] / 4];
        if (!args[chan_offs[i] / 4 + 4] || ch >= 0x40) continue;
        struct chan_snap s;
        memset(&s, 0, sizeof(s));
        s.args_off = chan_offs[i];
        s.ch = ch;
        uint32_t base = edmac_get_base(ch);
        if (base)
        {
            for (int r = 0; r < 16; r++) s.regs[r] = MEM(base + 4 * r);
            s.info = edmac_get_info(ch);
            s.state = edmac_get_state(ch);
        }
        p = put_block(p, TAG_CHAN, chan_offs[i], &s, sizeof(s));
    }

    if (rd2_buf && !rd2_taken && args[24] && ptr_ok(args[24], RD2_BYTES))
    {
        memcpy(rd2_buf, (void *) (args[24] | 0x40000000), RD2_BYTES);
        rd2_taken = 1;
    }
    if (edmac_snap && edmac_snaps == 0)
    {
        snap_edmac(edmac_snap);
        edmac_snaps = 1;
    }

    /* first develop: snapshot every engine register Canon has written (for MLP3 diffing) */
    if (shadow_buf && !shadow_taken)
    {
        uint32_t sb = mlp_shadow_base();
        if (sb)
        {
            memcpy(shadow_buf, (void *) sb, SHAMEM_SIZE);
            shadow_taken = 1;
        }
    }

    n_start++;
    t_last_fod = h->t_us;
}

static void hook_wr1_done(uint32_t *regs, uint32_t *stack, uint32_t pc)
{
    if (!armed) return;
    struct rec_hdr *h = reserve(sizeof(*h), BUF_SIZE);
    if (!h) return;
    h->type = REC_DONE;
    h->len = 0;
    h->t_us = now_us();
    h->lr = regs[13];
    h->a0 = regs[0];
    h->a1 = 0;
    n_done++;
    t_last_fod = h->t_us;
}

static void hook_engio(uint32_t *regs, uint32_t *stack, uint32_t pc)
{
    if (!armed) return;
    const uint32_t *list = (const uint32_t *) regs[0];
    if (!ptr_ok((uint32_t) list, 8)) return;
    uint32_t pairs = engio_pairs(list);
    struct rec_hdr *h = reserve(sizeof(*h) + pairs * 8, ENGIO_LIMIT);
    if (!h) return;
    h->type = REC_ENGIO;
    h->len = pairs * 8;
    h->t_us = now_us();
    h->lr = regs[13];
    h->a0 = (uint32_t) list;
    h->a1 = pairs;
    memcpy(h + 1, list, pairs * 8);
    n_engio++;
}

/* every path driver locks its engine resources first: this shows which path a photo uses */
static void hook_lock(uint32_t *regs, uint32_t *stack, uint32_t pc)
{
    if (!armed) return;
    uint32_t le = regs[0];
    uint32_t total = 64 + 32 * 4;
    struct rec_hdr *h = reserve(sizeof(*h) + total, ENGIO_LIMIT);
    if (!h) return;
    h->type = REC_LOCK;
    h->len = total;
    h->t_us = now_us();
    h->lr = regs[13];
    h->a0 = le;
    h->a1 = 0;
    uint8_t *p = (uint8_t *)(h + 1);
    if (ptr_ok(le, 64)) memcpy(p, (void *) le, 64); else memset(p, 0, 64);
    memcpy(p + 64, stack, 32 * 4);      /* caller frames, to rebuild the call chain */
    n_lock++;
}

/*
 * MLP2c: hooks on the two FOD entry points and on LockEngineResources (all task context).
 * MLP2 also hooked _engio_write and the Write1 completion (interrupts) and hung the camera.
 * MLP2b: only the two task-context entry points are hooked. The first build also
 * hooked _engio_write and the Write1 completion (both run in interrupts); the camera
 * hung BUSY during the capture, so those stay off until the cause is known.
 */
#define N_HOOKS 3
static const uint32_t hook_addr[N_HOOKS] = { FOD_GET_RES, FOD_START, LOCK_ENGINE };
static const patch_hook_function_cbr hook_fn[N_HOOKS] = { hook_get_res, hook_start, hook_lock };
static const char *hook_desc[N_HOOKS] = { "MLP2: FOD GetPathResources", "MLP2: FOD Start", "MLP2: LockEngineResources" };
static const uint32_t hook_instr[N_HOOKS] = { 0xE92D407C, 0xE92D4070, 0xE92D407C };

static void unhook_all()
{
    armed = 0;
    for (int i = N_HOOKS - 1; i >= 0; i--)
    {
        if (hooked[i])
        {
            unpatch_memory(hook_addr[i]);
            hooked[i] = 0;
        }
    }
}

static int fingerprints_ok()
{
    for (uint32_t i = 0; i < COUNT(rom_fp); i++)
    {
        if (MEM(rom_fp[i].addr) != rom_fp[i].instr || fnv64(rom_fp[i].addr) != rom_fp[i].fnv)
        {
            return 0;
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* output */

static FILE *log_f = NULL;

static void plog(const char *fmt, ...)
{
    char line[400];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (log_f && n > 0) FIO_WriteFile(log_f, line, MIN(n, (int) sizeof(line) - 1));
}

static void log_args(const uint32_t *a)
{
    plog("  args: reslock keys %08x n=%d  lists 8:%08x 12:%08x 16:%08x 20:%08x 24:%08x 28:%08x 32:%08x\n",
        a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8]);
    plog("  tables PPR %08x obinteg %08x C0F21000 %08x lucky %08x luckyEnable %d hi16 %d\n",
        a[9], a[10], a[11], a[12], a[13] & 0xFFFF, a[13] >> 16);
    static const char *names[] = { "RD1", "RD2", "RD3", "RD4", "WR1", "WR2", "WR3" };
    for (uint32_t i = 0; i < COUNT(chan_offs); i++)
    {
        const uint32_t *c = &a[chan_offs[i] / 4];
        plog("  %s ch %02x w1 %08x flags %08x conn %d addr %08x off %08x\n", names[i], c[0], c[1], c[2], c[3], c[4], c[5]);
    }
}

static void write_output()
{
    if (rd2_taken)
    {
        FILE *rf = FIO_CreateFile("ML/LOGS/PH_RD2.BIN");
        if (rf)
        {
            FIO_WriteFile(rf, rd2_buf, RD2_BYTES);
            FIO_CloseFile(rf);
        }
    }
    if (edmac_snaps)
    {
        FILE *ef = FIO_CreateFile("ML/LOGS/PH_EDMAC.BIN");
        if (ef)
        {
            FIO_WriteFile(ef, edmac_snap, EDMAC_SNAP_WORDS * 4 * 2);
            FIO_CloseFile(ef);
        }
    }
    if (shadow_taken)
    {
        FILE *sf = FIO_CreateFile("ML/LOGS/SHAD_PH.BIN");
        if (sf)
        {
            FIO_WriteFile(sf, shadow_buf, SHAMEM_SIZE);
            FIO_CloseFile(sf);
        }
    }

    FILE *f = FIO_CreateFile("ML/LOGS/MLP2.BIN");
    if (f)
    {
        FIO_WriteFile(f, buf, used);
        FIO_CloseFile(f);
    }

    log_f = FIO_CreateFile("ML/LOGS/MLP2.LOG");
    if (!log_f) return;

    plog("MLP2e develop probe, EOS M 2.0.2 (hooks: FOD GetPathResources, FOD Start, LockEngineResources)\n");
    plog("records: args %d start %d locks %d, bytes %d, dropped %d; shadow %s (base %08x), rd2 %d, edmac snaps %d\n",
        n_args, n_start, n_lock, used, dropped, shadow_taken ? "saved to SHAD_PH.BIN" : "not taken", mlp_shadow_base(), rd2_taken, edmac_snaps);

    uint32_t pos = 0;
    uint32_t engio_shown = 0;
    while (pos + sizeof(struct rec_hdr) <= used)
    {
        struct rec_hdr *h = (struct rec_hdr *)(buf + pos);
        uint8_t *payload = (uint8_t *)(h + 1);
        uint32_t next = pos + sizeof(*h) + ((h->len + 3) & ~3);
        if (next > used) break;

        if (h->type == REC_ENGIO)
        {
            /* the lists around a develop matter; show them all, but only the first pairs */
            if (engio_shown < 4000)
            {
                const uint32_t *l = (const uint32_t *) payload;
                plog("%8d E lr %08x list %08x pairs %d: %08x=%08x %08x=%08x\n", h->t_us, h->lr, h->a0, h->a1,
                    h->a1 > 0 ? l[0] : 0, h->a1 > 0 ? l[1] : 0, h->a1 > 1 ? l[2] : 0, h->a1 > 1 ? l[3] : 0);
                engio_shown++;
            }
        }
        else if (h->type == REC_LOCK)
        {
            const uint32_t *w = (const uint32_t *) payload;
            const uint32_t *st = w + 16;
            plog("%8d L lr %08x entry %08x [%08x %08x %08x %08x %08x %08x] stk %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x\n",
                h->t_us, h->lr, h->a0, w[0], w[1], w[2], w[3], w[4], w[5],
                st[0], st[1], st[2], st[3], st[4], st[5], st[6], st[7], st[8], st[9], st[10], st[11]);
        }
        else if (h->type == REC_DONE)
        {
            plog("%8d C Write1 complete\n", h->t_us);
        }
        else if (h->type == REC_ARGS || h->type == REC_START)
        {
            plog("%8d %c lr %08x r0 %08x r1 %08x len %d\n", h->t_us, h->type, h->lr, h->a0, h->a1, h->len);
            uint32_t q = 0;
            while (q + 12 <= h->len)
            {
                uint32_t *b = (uint32_t *)(payload + q);
                uint32_t tag = b[0], off = b[1], len = b[2];
                const uint32_t *d = &b[3];
                if (tag == TAG_ARGS)
                {
                    log_args(d);
                }
                else if (tag == TAG_LIST)
                {
                    plog("  list @%d: %d pairs, first %08x=%08x\n", off, len / 8, d[0], d[1]);
                }
                else if (tag == TAG_TABL)
                {
                    plog("  table @%d: %d bytes, first words %08x %08x\n", off, len, d[0], d[1]);
                }
                else if (tag == TAG_KEYS)
                {
                    plog("  reslock keys:");
                    for (uint32_t k = 0; k < len / 4; k++) plog(" %x", d[k]);
                    plog("\n");
                }
                else if (tag == TAG_CHAN)
                {
                    const struct chan_snap *s = (const struct chan_snap *) d;
                    plog("  chan @%d ch %02x state %d regs: %08x %08x %08x %08x %08x %08x %08x %08x\n",
                        s->args_off, s->ch, s->state, s->regs[0], s->regs[1], s->regs[2], s->regs[3],
                        s->regs[4], s->regs[5], s->regs[6], s->regs[7]);
                    plog("     xa %d xb %d ya %d yb %d off1a %d off1b %d off2a %d off2b %d off3 %d\n",
                        s->info.xa, s->info.xb, s->info.ya, s->info.yb,
                        s->info.off1a, s->info.off1b, s->info.off2a, s->info.off2b, s->info.off3);
                }
                q += 12 + ((len + 3) & ~3);
            }
        }
        pos = next;
    }
    plog("end\n");
    FIO_CloseFile(log_f);
    log_f = NULL;
}

/* ------------------------------------------------------------------ */

static void probe_task()
{
    busy = 1;

    /* wait for a develop: up to 60 s for the first one, then 3 s without new develop activity */
    while (1)
    {
        msleep(10);
        if (edmac_snaps == 1)
        {
            snap_edmac(edmac_snap + EDMAC_SNAP_WORDS);
            edmac_snaps = 2;
        }
        uint32_t t = now_us();
        if (ml_shutdown_requested) break;
        /* fixed window: 25 s, or 5 s after the first develop */
        if (t > 25000000) break;
        if (t_first_fod && t - t_first_fod > 5000000) break;
        snprintf(status_buf, sizeof(status_buf), "Armed %ds: %d develops, %d locks", (25000000 - t) / 1000000, n_args, n_lock);
        status = status_buf;
    }

    unhook_all();
    msleep(200);

    if (!ml_shutdown_requested)
    {
        status = "Saving...";
        write_output();
        snprintf(status_buf, sizeof(status_buf), "Saved: %d develops, %d locks (MLP2.LOG)", n_args, n_lock);
        status = status_buf;
        beep();
    }

    free(buf);
    buf = NULL;
    if (shadow_buf) free(shadow_buf);
    shadow_buf = NULL;
    if (rd2_buf) free(rd2_buf);
    rd2_buf = NULL;
    if (edmac_snap) free(edmac_snap);
    edmac_snap = NULL;
    busy = 0;
}

static MENU_SELECT_FUNC(probe_arm)
{
    if (busy) return;

    if (!is_camera("EOSM", "2.0.2"))
    {
        status = "EOS M 2.0.2 only";
        return;
    }
    if (!fingerprints_ok())
    {
        status = "ROM fingerprint mismatch";
        return;
    }

    buf = malloc(BUF_SIZE);
    if (!buf)
    {
        status = "No memory (1 MB)";
        return;
    }
    shadow_buf = malloc(SHAMEM_SIZE);
    shadow_taken = 0;
    rd2_buf = malloc(RD2_BYTES);
    rd2_taken = 0;
    edmac_snap = malloc(EDMAC_SNAP_WORDS * 4 * 2);
    if (edmac_snap) memset(edmac_snap, 0, EDMAC_SNAP_WORDS * 4 * 2);
    edmac_snaps = 0;
    used = dropped = 0;
    n_args = n_start = n_done = n_engio = n_lock = 0;
    t_last_fod = t_first_fod = 0;
    t_arm = get_us_clock();

    for (int i = 0; i < N_HOOKS; i++)
    {
        if (patch_hook_function(hook_addr[i], hook_instr[i], hook_fn[i], hook_desc[i]))
        {
            unhook_all();
            free(buf);
            buf = NULL;
            status = "Hook failed";
            return;
        }
        hooked[i] = 1;
    }

    armed = 1;
    status = "Armed: take a RAW photo";
    task_create("mlp2_probe", 0x1e, 0x2000, probe_task, 0);
}

static MENU_UPDATE_FUNC(probe_update)
{
    MENU_SET_VALUE("%s", status);
}

static struct menu_entry probe_menu[] =
{
    {
        .name       = "MLP2 develop probe",
        .select     = probe_arm,
        .update     = probe_update,
        .icon_type  = IT_ACTION,
        .help       = "Arm, then take one RAW photo (photo mode) right away (25 s window).",
        .help2      = "Logs Canon's develop recipe to ML/LOGS/MLP2.LOG/.BIN. Drives nothing.",
    },
};

void mlp3_add_menu();   /* mlp3.c */

static unsigned int probe_init()
{
    menu_add("Debug", probe_menu, COUNT(probe_menu));
    mlp3_add_menu();
    return 0;
}

static unsigned int probe_deinit()
{
    unhook_all();
    return 0;
}

MODULE_INFO_START()
    MODULE_INIT(probe_init)
    MODULE_DEINIT(probe_deinit)
MODULE_INFO_END()
