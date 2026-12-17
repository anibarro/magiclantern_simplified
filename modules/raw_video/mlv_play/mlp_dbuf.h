/*
 * MLP7: double buffered LCD output (EOS M 2.0.2 only), against tearing.
 *
 * The resizer used to write each frame straight into the buffer the LCD is
 * scanning, so the top of the screen showed the new frame and the bottom the
 * old one. Here each frame goes into one of two buffers of our own and the
 * display is pointed at it with Canon's SetImageVramParameter, the call that
 * ImagePlayer uses to show a picture (RefreshImageVram FF400470):
 *
 *   FF12FC54(addr, -, -, width, height, cbr, cbr_arg)
 *     -> FF12FA5C posts event 26 (40 byte parameter) to the display state machine
 *     -> FF128888 checks it (address even and non zero, x multiple of 8,
 *        x+w <= 720, y+h <= 480 on the LCD), stores the address at 0x3E650+0x118
 *        (YUV422_LV_BUFFER_DISPLAY_ADDR) and the callback at +0x140/+0x148,
 *        which the display calls once the new buffer is in use.
 *        A rejected parameter calls the callback at once without storing the
 *        address, so the address is compared after the callback.
 *
 * MLP10: SetImageVramParameter only stores the parameters. ImagePlayer then
 * calls EnableImagePhysicalScreenParameter (FF12FD4C, sync), which posts
 * event 27; its handler FF12B0D0 writes the display registers (C0F14000
 * block) and stores the callback at 0x3E650+0x80, which the vsync handler
 * calls once the hardware uses the new buffer. MLP7 never posted event 27,
 * so the flip only happened when Canon enabled the screen for its own reasons
 * (callback after more than 200 ms, "display refused"). Here the async form
 * AsyncEnableImagePhysicalScreenParameter FF12FD80(cbr, arg) is used: it
 * returns 13 ("skip") while the display state machine is busy, then we retry.
 *
 * The buffer that is not on screen is written only after the previous flip
 * has been confirmed (enable callback at vsync), so the display never reads a
 * half written frame and there is no tearing.
 *
 * Generated with Anthropic Claude (see LLM_POLICY.md). GPL-2.0-or-later.
 */

#ifndef _mlp_dbuf_h_
#define _mlp_dbuf_h_

#define MLPD_DISP_ADDR  (*(volatile uint32_t *)(0x3E650 + 0x118))
#define MLPD_SET_VRAM   0xFF12FC54
#define MLPD_ENABLE     0xFF12FD80      /* AsyncEnableImagePhysicalScreenParameter */

static const struct { uint32_t addr, instr, fnv; } mlpd_fp[] = {
    { MLPD_SET_VRAM, 0xE92D4030, 0x5486EC60 },
    { 0xFF12FA5C,    0xE92D4FF8, 0x7F59FFAC },   /* posts event 26 */
    { 0xFF128888,    0xE92D43F0, 0x154A17FB },   /* event 26 handler */
    { MLPD_ENABLE,   0xE92D40F8, 0xF035FF34 },   /* posts event 27 */
};

struct mlpd_state
{
    int ok;                 /* 1 = usable, -1 = disabled */
    char why[48];
    int active;             /* the display shows one of our buffers */
    void *raw[2];
    uint8_t *buf[2];        /* CACHEABLE, 4 KB aligned */
    uint32_t key[2];        /* layout drawn around the picture in each buffer */
    int cur;                /* buffer on screen */
    uint32_t orig;          /* Canon's buffer before we started */
    void *canon_vram;       /* what get_yuv422_vram() gave then */
    int w, h;
    struct semaphore *sem;
    int pending;            /* flip requested, callback not seen yet */
    /* stats */
    uint32_t flips, waits, timeouts, rejects;
    uint32_t wait_us_max;
    uint32_t enable_retries, enable_fails, flip_cbrs;
};

static struct mlpd_state mlpd;

/* called from the vsync handler once the display uses the new buffer */
static void mlpd_cbr(int arg)
{
    give_semaphore(mlpd.sem);
}

static void mlpd_flip_cbr(int arg)
{
    mlpd.flip_cbrs++;
}

static void mlpd_disable(const char *why)
{
    mlpd.ok = -1;
    snprintf(mlpd.why, sizeof(mlpd.why), "%s", why);
}

static int mlpd_set(uint32_t addr)
{
    int (*set)(uint32_t, int, int, int, int, void (*)(int), int) = (void *) MLPD_SET_VRAM;
    int (*enable)(void (*)(int), int) = (void *) MLPD_ENABLE;
    set(addr, 0, 0, mlpd.w, mlpd.h, mlpd_flip_cbr, 0);
    /* apply it at the next vsync */
    for (int i = 0; i < 25; i++)
    {
        if (enable(mlpd_cbr, 0) == 0)
        {
            mlpd.pending = 1;
            return 1;
        }
        mlpd.enable_retries++;
        msleep(2);
    }
    mlpd.enable_fails++;
    return 0;
}

/* wait for the last flip; 0 on timeout (display stuck or the call ignored) */
static int mlpd_wait(void)
{
    if (!mlpd.pending) return 1;
    uint64_t t0 = get_us_clock();
    int r = take_semaphore(mlpd.sem, 200);
    uint32_t dt = (uint32_t)(get_us_clock() - t0);
    if (dt > 1000) mlpd.waits++;
    mlpd.wait_us_max = MAX(mlpd.wait_us_max, dt);
    if (r != 0)
    {
        mlpd.timeouts++;
        return 0;
    }
    mlpd.pending = 0;
    return 1;
}

static int mlpd_init(int w, int h)
{
    if (mlpd.ok) return mlpd.ok > 0 && mlpd.w == w && mlpd.h == h;
    if (!is_camera("EOSM", "2.0.2")) { mlpd_disable("not EOS M 2.0.2"); return 0; }
    for (uint32_t i = 0; i < COUNT(mlpd_fp); i++)
    {
        if (MEM(mlpd_fp[i].addr) != mlpd_fp[i].instr || mlpe_fnv((void *) mlpd_fp[i].addr, 64) != mlpd_fp[i].fnv)
        {
            mlpd_disable("ROM fingerprint mismatch");
            return 0;
        }
    }
    /* the LCD only (FF128888 limits); HDMI keeps the single buffer */
    if (w != 720 || h != 480) { mlpd_disable("not the LCD layout"); return 0; }
    if (!mlpd.sem) mlpd.sem = create_named_semaphore("mlp_flip", 0);
    if (!mlpd.sem) { mlpd_disable("no semaphore"); return 0; }
    for (int i = 0; i < 2; i++)
    {
        if (!mlpd.raw[i]) mlpd.raw[i] = fio_malloc(w * h * 2 + 0x1000);
        if (!mlpd.raw[i]) { mlpd_disable("no memory"); return 0; }
        mlpd.buf[i] = CACHEABLE((uint8_t *)(((uintptr_t) mlpd.raw[i] + 0xFFF) & ~0xFFF));
        mlpd.key[i] = 0;
    }
    mlpd.w = w;
    mlpd.h = h;
    mlpd.ok = 1;
    return 1;
}

/* the buffer to draw the next frame into; NULL = use Canon's buffer */
static uint8_t *mlpd_back(void *canon_vram, int w, int h, uint32_t **key)
{
    if (!mlpd_init(w, h)) return 0;
    if (!mlpd_wait())
    {
        mlpd_disable("flip not confirmed");
        return 0;
    }
    if (!mlpd.active)
    {
        mlpd.orig = MLPD_DISP_ADDR;
        if (!mlpd.orig) { mlpd_disable("no display buffer"); return 0; }
        mlpd.canon_vram = canon_vram;
        mlpd.cur = 1;   /* so the first frame goes to buffer 0 */
    }
    int b = mlpd.cur ^ 1;
    *key = &mlpd.key[b];
    return mlpd.buf[b];
}

/* show the buffer that mlpd_back returned (after its DMA writes are done) */
static int mlpd_flip(void)
{
    int b = mlpd.cur ^ 1;
    uint32_t addr = (uint32_t) UNCACHEABLE(mlpd.buf[b]);
    if (!mlpd_set(addr) && !mlpd.flips)
    {
        mlpd_disable("display busy");
        return 0;
    }
    mlpd.active = 1;
    if (!mlpd.flips)
    {
        /* the first time: check the display took it */
        if (!mlpd_wait() || MLPD_DISP_ADDR != addr)
        {
            mlpd.rejects++;
            mlpd.active = 0;
            mlpd_disable("display refused our buffer");
            /* MLP8d: it may still switch later: point it back at Canon's buffer */
            mlpd_set(mlpd.orig);
            mlpd_wait();
            for (int i = 0; i < 50 && MLPD_DISP_ADDR != mlpd.orig; i++) msleep(10);
            mlpd.pending = 0;
            for (int i = 0; i < 2; i++) mlpd.raw[i] = 0;   /* never free: the display may read them */
            return 0;
        }
    }
    mlpd.cur = b;
    mlpd.flips++;
    return 1;
}

/* back to Canon's buffer, with the last frame copied into it; called when the
 * player stops or another renderer takes over (they draw into Canon's buffer) */
static void mlpd_stop(void)
{
    if (!mlpd.active) return;
    int ok = mlpd_wait();
    if (CACHEABLE(mlpd.canon_vram) == CACHEABLE((void *) mlpd.orig))
    {
        /* Canon's buffer is the 720x480 one ML draws into: no old frame flashes */
        memcpy(CACHEABLE(mlpd.canon_vram), mlpd.buf[mlpd.cur], mlpd.w * mlpd.h * 2);
        sync_caches();
    }
    mlpd_set(mlpd.orig);
    ok = mlpd_wait() && ok;
    mlpd.active = 0;
    if (!ok || MLPD_DISP_ADDR != mlpd.orig)
    {
        /* the display may still read our buffers: keep them */
        mlpd.timeouts++;
        mlpd_disable("restore not confirmed");
        for (int i = 0; i < 2; i++) mlpd.raw[i] = 0;
    }
}

static void mlpd_shutdown(void)
{
    mlpd_stop();
    for (int i = 0; i < 2; i++)
    {
        if (mlpd.raw[i]) { free(mlpd.raw[i]); mlpd.raw[i] = 0; }
    }
    if (mlpd.ok > 0) mlpd.ok = 0;
}

#endif
