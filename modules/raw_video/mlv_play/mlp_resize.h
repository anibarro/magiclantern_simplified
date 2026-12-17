/*
 * MLP5: YUV422 resize on Canon's resizer (EOS M 2.0.2 only).
 *
 * Canon's ResizeYuv driver (driver state at 0x555F0, set up at boot by sasInit
 * -> FF360CA4 -> FF4332D4 with the resource list FF925E2C, 23 entries) has a
 * synchronous entry point FF43334C that the still pipeline uses (sasResize,
 * Ta10 resize). It takes 11 words:
 *   0 source address, 1 source line width (pixels), 2 source width, 3 source height,
 *   4 destination address, 5 destination line width (pixels), 6 width, 7 height,
 *   8, 9 aspect correction (0: none), 10 flag (0)
 * It computes the rates per axis (FF4335B4: pre-reduction 1/2..1/16 plus an
 * n/m fraction, m and n up to 1023, trimming the input a little if needed),
 * centres the result in the destination rectangle, then
 *   SetParameterResizeYuv (FF4324A4, locks the engine resources)
 *   -> RequestResizeYuv (FF432D80) -> waits up to 2 s -> FF433114 (release).
 * Lines wider than the resizer's line buffer are split by the driver
 * (ConvertParameterOfInputAndOutput, FF431D94).
 *
 * SetParameterResizeYuv waits for the resource lock without a timeout, so the
 * same resources are locked and released here first with a 100 ms timeout:
 * if they are held by something else the CPU copy is used instead of hanging.
 *
 * Generated with Anthropic Claude (see LLM_POLICY.md). GPL-2.0-or-later.
 */

#ifndef _mlp_resize_h_
#define _mlp_resize_h_

#define MLPR_DRV        0x555F0
#define MLPR_SYNC       0xFF43334C
#define MLPR_ASYNC_LOCK 0xFF2C60F0
#define MLPR_UNLOCK     0xFF2C5EB4
#define MLPR_RES_LIST   0xFF925E2C
#define MLPR_RES_COUNT  23

static const struct { uint32_t addr, instr, fnv; } mlpr_fp[] = {
    { MLPR_SYNC,       0xE92D40F0, 0xD1A9FBBF },
    { 0xFF4324A4,      0xE92D40F8, 0x01FBB628 },   /* SetParameterResizeYuv */
    { 0xFF432D80,      0xE92D40F8, 0xF0F414C5 },   /* RequestResizeYuv */
    { 0xFF433114,      0xE92D4038, 0xE05A5961 },   /* finish / release */
    { MLPR_ASYNC_LOCK, 0xE92D41FC, 0x7F6CECA1 },
    { MLPR_UNLOCK,     0xE92D47FC, 0xB2A5177B },
    { 0xFF2C5848,      0xE92D47F0, 0xA084D703 },   /* CreateResLockEntry */
};

struct mlpr_state
{
    int ok;                 /* 1 = usable, -1 = disabled */
    char why[48];
    void *entry;
    struct semaphore *sem;
    int pending;            /* a lock request that timed out and may still be granted */
    /* stats */
    uint32_t n, errors, busy;
    uint64_t us;
    uint32_t us_max;
    int last_err;
    int state_before, state_after;
    int sw, sh, dw, dh;
};

static struct mlpr_state mlpr;

static void mlpr_disable(const char *why)
{
    mlpr.ok = -1;
    snprintf(mlpr.why, sizeof(mlpr.why), "%s", why);
}

static void mlpr_lock_cbr(int arg)
{
    give_semaphore(mlpr.sem);
}

static int mlpr_init(void)
{
    if (mlpr.ok) return mlpr.ok > 0;
    if (mlpr.pending)
    {
        /* an old lock request: release it if it was granted meanwhile */
        if (take_semaphore(mlpr.sem, 10) != 0) { mlpr_disable("resizer resources busy"); return 0; }
        ((int (*)(void *)) MLPR_UNLOCK)(mlpr.entry);
        mlpr.pending = 0;
    }
    if (!is_camera("EOSM", "2.0.2")) { mlpr_disable("not EOS M 2.0.2"); return 0; }
    for (uint32_t i = 0; i < COUNT(mlpr_fp); i++)
    {
        if (MEM(mlpr_fp[i].addr) != mlpr_fp[i].instr || mlpe_fnv((void *) mlpr_fp[i].addr, 64) != mlpr_fp[i].fnv)
        {
            mlpr_disable("ROM fingerprint mismatch");
            return 0;
        }
    }
    if (mlpe_fnv((void *) MLPR_RES_LIST, MLPR_RES_COUNT * 4) != 0x6942C6BB)
    {
        mlpr_disable("ROM resource list differs");
        return 0;
    }
    /* set up at boot: semaphores Resize1/Resize2 and the driver's lock entry */
    if (!MEM(MLPR_DRV + 36) || !MEM(MLPR_DRV + 40) || !MEM(MLPR_DRV + 108))
    {
        mlpr_disable("driver not initialized");
        return 0;
    }
    if (!mlpr.sem) mlpr.sem = create_named_semaphore("mlp_rsz", 0);
    if (!mlpr.entry) mlpr.entry = CreateResLockEntry((uint32_t *) MLPR_RES_LIST, MLPR_RES_COUNT);
    if (!mlpr.sem || !mlpr.entry) { mlpr_disable("no lock entry"); return 0; }
    mlpr.ok = 1;
    return 1;
}

/* lock and release the resizer's resources; 0 if they stay busy */
static int mlpr_resources_free(void)
{
    int (*alock)(void *, void (*)(int), int) = (void *) MLPR_ASYNC_LOCK;
    int (*unlock)(void *) = (void *) MLPR_UNLOCK;
    if (alock(mlpr.entry, mlpr_lock_cbr, 0) & 1)
    {
        return 0;
    }
    if (take_semaphore(mlpr.sem, 100) != 0)
    {
        /* still queued: released in mlpr_shutdown if it was granted later */
        mlpr.pending = 1;
        return 0;
    }
    unlock(mlpr.entry);
    return 1;
}

/* YUV422 (UYVY) src rectangle -> dst rectangle; addresses as the CPU sees them.
 * Returns 1 when the resizer wrote the picture. */
static int mlpr_resize(void *src, int src_line_px, int sw, int sh, void *dst, int dst_line_px, int dw, int dh)
{
    if (!mlpr_init()) return 0;
    int state = MEM(MLPR_DRV + 12);
    mlpr.state_before = state;
    if (state == 3 || state == 4)
    {
        /* aborted by someone; the driver refuses new jobs in this state */
        mlpr.busy++;
        return 0;
    }
    if (!mlpr_resources_free())
    {
        mlpr.busy++;
        if (mlpr.pending) mlpr_disable("resizer resources busy");
        return 0;
    }

    uint32_t p[11] = {
        (uint32_t) UNCACHEABLE(src), src_line_px, sw, sh,
        (uint32_t) UNCACHEABLE(dst), dst_line_px, dw, dh,
        0, 0, 0,
    };
    uint64_t t0 = get_us_clock();
    int r = ((int (*)(uint32_t *)) MLPR_SYNC)(p);
    uint32_t t = (uint32_t)(get_us_clock() - t0);
    mlpr.state_after = MEM(MLPR_DRV + 12);
    mlpr.sw = sw; mlpr.sh = sh; mlpr.dw = dw; mlpr.dh = dh;
    if (r)
    {
        /* rate calculation refused this geometry */
        mlpr.errors++;
        mlpr.last_err = r;
        return 0;
    }
    if (t > 1500000)
    {
        /* waited the full 2 s: nothing came out */
        mlpr_disable("resize timed out");
        return 0;
    }
    mlpr.n++;
    mlpr.us += t;
    mlpr.us_max = MAX(mlpr.us_max, t);
    return 1;
}

static void mlpr_shutdown(void)
{
    if (mlpr.pending && mlpr.entry && mlpr.sem)
    {
        if (take_semaphore(mlpr.sem, 50) == 0)
        {
            ((int (*)(void *)) MLPR_UNLOCK)(mlpr.entry);
            mlpr.pending = 0;
        }
    }
    mlpr.ok = 0;      /* retried on the next clip, also after a failure */
}

#endif
