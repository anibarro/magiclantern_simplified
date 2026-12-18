/*
 * MLP11: clip sound through Canon's SoundDev driver (EOS M 2.0.2 only).
 *
 * ML's own ASIF calls (StartASIFDMADAC, beep.c) hang this camera (CONFIG_BEEP is
 * off in platform/EOSM.202). Canon's players do not touch ASIF directly: they
 * go through SoundDev, which owns the audio IC, power and the ASIF state
 * machine. The sound-effect player (sePlay, FF1111xx) shows the whole sequence:
 *
 *   SoundDevLock(500)              FF10D108   0 = ok ("Audio Locked Busy" otherwise)
 *   SoundDevSetSpeaker()           FF10D6F0
 *   SamplingParamOut(rate, bits, channels)  FF10D4A8   (sePlay: WAV header +24/+34/+22)
 *   SetVolumeOut(vol)              FF10D51C   (sePlay default 5)
 *   SoundDevActiveOut()            FF10D174
 *   SoundDevAddBufferOut(buf, len) FF10D434   x2 before starting, then one per completion
 *   SoundDevStartOut(cbr, arg)     FF10D204   cbr(arg, buf, done_bytes); done_bytes >= len
 *                                             means that buffer has been played
 *   SoundDevStopOut(cbr, arg)      FF10D264
 *   SoundDevStandbyOut()           FF10D3E0
 *   SoundDevUnLock()               FF10D12C
 *
 * The movie player (mvpSoundOutPre FF1FCE68, mvpSoundBufferSet FF1FEBA0) uses
 * the same calls. Here a task keeps 3 buffers of 1/8 s queued, filled from the
 * AUDF blocks of the clip (its own file handles). Video follows the same real
 * time clock while sound plays (frames are skipped when behind, as in "Exact"),
 * and the sound restarts at the frame on screen after a pause, a seek or a clip
 * change, so the two cannot drift apart.
 *
 * Generated with Anthropic Claude (see LLM_POLICY.md). GPL-2.0-or-later.
 */

#ifndef _mlp_audio_h_
#define _mlp_audio_h_


static const struct { uint32_t addr, instr, fnv; } mlpa_fp[] = {
    { 0xFF10D108, 0xE92D4010, 0xF10B4E65 },   /* SoundDevLock */
    { 0xFF10D12C, 0xE92D4010, 0xCC5E5793 },   /* SoundDevUnLock */
    { 0xFF10D6F0, 0xE92D4008, 0x4B55FAA7 },   /* SoundDevSetSpeaker */
    { 0xFF10D4A8, 0xE52DE004, 0x3E21DB38 },   /* SamplingParamOut */
    { 0xFF10D51C, 0xE92D401C, 0x5D57304E },   /* SetVolumeOut */
    { 0xFF10D174, 0xE92D4010, 0xAE2E20F7 },   /* SoundDevActiveOut */
    { 0xFF10D434, 0xE92D4070, 0x3F66B7B4 },   /* SoundDevAddBufferOut */
    { 0xFF10D204, 0xE92D4070, 0xB5E8843E },   /* SoundDevStartOut */
    { 0xFF10D264, 0xE92D4070, 0x6F0EFD9A },   /* SoundDevStopOut */
    { 0xFF10D3E0, 0xE92D4010, 0xD7AD8FAC },   /* SoundDevStandbyOut */
};

#define MLPA_CALL0(a)        ((int (*)(void))(a))()
#define MLPA_CALL1(a, x)     ((int (*)(int))(a))((int)(x))
#define MLPA_CALL2(a, x, y)  ((int (*)(int, int))(a))((int)(x), (int)(y))
#define MLPA_CALL3(a, x, y, z) ((int (*)(int, int, int))(a))((int)(x), (int)(y), (int)(z))

#define MLPA_NBUF   4       /* 3 queued in the driver, 1 being filled */
#define MLPA_QUEUED 3

struct mlpa_audf { uint16_t file; uint32_t pos; uint32_t len; uint32_t start; };  /* start: byte in the stream */

static struct
{
    int ok;                     /* 1 usable, -1 disabled */
    char why[48];
    /* clip (set by the reader) */
    volatile int clip;          /* 1: a clip with sound is open */
    char filename[MAX_PATH];
    mlv_xref_t *xrefs;
    uint32_t xref_n;
    uint32_t rate, channels, bits, align;
    /* task */
    volatile int task_state;    /* 0 none, 1 running, 2 asked to stop */
    volatile int task_seen;
    struct semaphore *done_sem, *stop_sem;
    volatile uint32_t done_bytes[MLPA_NBUF];
    volatile int playing;       /* output started */
    uint8_t *raw[MLPA_NBUF], *buf[MLPA_NBUF];   /* buf: uncached, DMA */
    uint8_t *stage_raw, *stage;
    uint32_t blen;              /* bytes per buffer */
    struct mlpa_audf *audf;
    uint32_t audf_n, total;     /* total: bytes of sound in the clip */
    uint32_t cursor;            /* next byte of the stream to queue */
    /* stats */
    uint32_t starts, buffers, underruns, lock_fail, stop_timeouts, read_errors;
} mlpa;

static void mlpa_disable(const char *why)
{
    mlpa.ok = -1;
    snprintf(mlpa.why, sizeof(mlpa.why), "%s", why);
}

static int mlpa_check(void)
{
    if (mlpa.ok) return mlpa.ok > 0;
    if (!is_camera("EOSM", "2.0.2")) { mlpa_disable("not EOS M 2.0.2"); return 0; }
    for (uint32_t i = 0; i < COUNT(mlpa_fp); i++)
    {
        if (MEM(mlpa_fp[i].addr) != mlpa_fp[i].instr || mlpe_fnv((void *) mlpa_fp[i].addr, 32) != mlpa_fp[i].fnv)
        {
            mlpa_disable("ROM fingerprint mismatch");
            return 0;
        }
    }
    mlpa.done_sem = create_named_semaphore("mlp_snd_done", 0);
    mlpa.stop_sem = create_named_semaphore("mlp_snd_stop", 0);
    if (!mlpa.done_sem || !mlpa.stop_sem) { mlpa_disable("no semaphore"); return 0; }
    mlpa.ok = 1;
    return 1;
}

/* SoundDev callbacks (driver context): only counters and semaphores */
static volatile int mlpa_head = 0;      /* oldest buffer in the driver (they finish in order) */
static void mlpa_out_cbr(int arg, int buf, int done)
{
    /* sePlay's callback treats done < length as progress of the same buffer */
    if ((uint32_t) done < mlpa.blen) return;
    int i = mlpa_head;
    mlpa.done_bytes[i] = done;
    mlpa_head = (i + 1) % MLPA_NBUF;
    give_semaphore(mlpa.done_sem);
}

static void mlpa_stop_cbr(int arg, int x, int y)
{
    give_semaphore(mlpa.stop_sem);
}

/* AUDF blocks of the clip, with their place in the sound stream */
static int mlpa_scan(FILE **files, uint32_t nfiles)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < mlpa.xref_n; i++) if (mlpa.xrefs[i].frameType == MLV_FRAME_AUDF) n++;
    if (!n) return 0;
    mlpa.audf = malloc(n * sizeof(struct mlpa_audf));
    if (!mlpa.audf) return 0;
    uint32_t k = 0, total = 0;
    for (uint32_t i = 0; i < mlpa.xref_n && k < n && mlpa.task_state == 1; i++)
    {
        if (mlpa.xrefs[i].frameType != MLV_FRAME_AUDF) continue;
        uint32_t f = mlpa.xrefs[i].fileNumber;
        if (f >= nfiles) continue;
        mlv_audf_hdr_t h;
        FIO_SeekSkipFile(files[f], mlpa.xrefs[i].frameOffset, SEEK_SET);
        if (FIO_ReadFile(files[f], &h, sizeof(h)) != sizeof(h) || memcmp(h.blockType, "AUDF", 4)) { mlpa.read_errors++; continue; }
        uint32_t skip = sizeof(h) + h.frameSpace;
        if (h.blockSize <= skip) continue;
        struct mlpa_audf *a = &mlpa.audf[k++];
        a->file = f;
        a->pos = (uint32_t) mlpa.xrefs[i].frameOffset + skip;
        a->len = (h.blockSize - skip) / mlpa.align * mlpa.align;
        a->start = total;
        total += a->len;
    }
    mlpa.audf_n = k;
    mlpa.total = total;
    return k > 0;
}

/* copy len bytes of the stream from mlpa.cursor into dst (uncached); silence past the end */
static void mlpa_fill(FILE **files, uint8_t *dst, uint32_t len)
{
    uint32_t done = 0;
    /* first block holding the cursor */
    uint32_t lo = 0, hi = mlpa.audf_n;
    while (lo + 1 < hi) { uint32_t m = (lo + hi) / 2; if (mlpa.audf[m].start <= mlpa.cursor) lo = m; else hi = m; }
    for (uint32_t b = lo; b < mlpa.audf_n && done < len; b++)
    {
        struct mlpa_audf *a = &mlpa.audf[b];
        if (mlpa.cursor + done < a->start) break;
        uint32_t off = mlpa.cursor + done - a->start;
        if (off >= a->len) continue;
        uint32_t n = MIN(a->len - off, len - done);
        /* read into the aligned stage buffer, then copy */
        uint32_t pos = a->pos + off;
        FIO_SeekSkipFile(files[a->file], pos, SEEK_SET);
        if (FIO_ReadFile(files[a->file], mlpa.stage, n) != (int) n) { mlpa.read_errors++; break; }
        memcpy(dst + done, mlpa.stage, n);
        done += n;
    }
    if (done < len) memset(dst + done, 0, len - done);
    mlpa.cursor += len;
}

/* start playing at this video frame; 0 on failure */
static int mlpa_start(FILE **files, uint32_t frame, uint32_t fps1000)
{
    uint64_t sample = fps1000 ? (uint64_t) frame * mlpa.rate * 1000 / fps1000 : 0;
    mlpa.cursor = (uint32_t) MIN(sample * mlpa.align, (uint64_t) mlpa.total);

    if (MLPA_CALL1(0xFF10D108, 500) != 0) { mlpa.lock_fail++; return 0; }
    MLPA_CALL0(0xFF10D6F0);
    MLPA_CALL3(0xFF10D4A8, mlpa.rate, mlpa.bits, mlpa.channels);
    MLPA_CALL1(0xFF10D51C, COERCE(mlv_play_volume, 0, 10));
    MLPA_CALL0(0xFF10D174);
    while (!take_semaphore(mlpa.done_sem, 1));      /* drop old signals */
    for (int i = 0; i < MLPA_QUEUED; i++)
    {
        mlpa_fill(files, mlpa.buf[i], mlpa.blen);
        mlpa.done_bytes[i] = 0;
        MLPA_CALL2(0xFF10D434, mlpa.buf[i], mlpa.blen);
    }
    mlpa.done_bytes[MLPA_QUEUED] = mlpa.blen;        /* the spare one is free */
    mlpa_head = 0;
    MLPA_CALL2(0xFF10D204, mlpa_out_cbr, 0);
    mlpa.playing = 1;
    mlpa.starts++;
    return 1;
}

static void mlpa_stop(void)
{
    if (!mlpa.playing) return;
    while (!take_semaphore(mlpa.stop_sem, 1));
    MLPA_CALL2(0xFF10D264, mlpa_stop_cbr, 0);
    if (take_semaphore(mlpa.stop_sem, 500) != 0) mlpa.stop_timeouts++;
    MLPA_CALL0(0xFF10D3E0);
    MLPA_CALL0(0xFF10D12C);
    mlpa.playing = 0;
}


static void mlpa_task(void *unused)
{
    mlpa.task_seen = 1;
    uint32_t nfiles = 0;
    FILE **files = mlv_play_load_chunks(mlpa.filename, &nfiles);
    int ok = files && nfiles;
    if (ok) ok = mlpa_scan(files, nfiles);
    if (!ok) snprintf(mlpa.why, sizeof(mlpa.why), "%s", files ? "no sound blocks" : "cannot open the clip");

    mlpu_log("  MLP11b sound task: files %d, %d sound blocks, %d bytes, %s\n", nfiles, mlpa.audf_n, mlpa.total, ok ? "ok" : mlpa.why);

    uint32_t gen = ~0;
    int next = MLPA_QUEUED, vol = -1, logged = 0;
    uint32_t t0 = get_ms_clock();
    while (ok && mlpa.task_state == 1)
    {
        int want = mlv_play_sound && !mlv_play_paused && !mlv_play_should_stop() && !mlpu_grid_active
                   && mlpu_fps1000 && mlpu_shown_gen == mlv_play_seek_gen;
        if (!want && !logged && get_ms_clock() - t0 > 2000)
        {
            logged = 1;
            mlpu_log("  MLP11b sound waits: paused %d, stop %d, grid %d, fps %d, shown gen %d / %d\n",
                     mlv_play_paused, mlv_play_should_stop(), mlpu_grid_active, mlpu_fps1000, mlpu_shown_gen, mlv_play_seek_gen);
        }
        if (mlpa.playing && vol != (int) mlv_play_volume)
        {
            vol = mlv_play_volume;
            MLPA_CALL1(0xFF10D51C, COERCE(vol, 0, 10));
        }
        if (mlpa.playing && (!want || gen != mlv_play_seek_gen))
        {
            mlpa_stop();
        }
        if (!want) { msleep(20); continue; }
        if (!mlpa.playing)
        {
            gen = mlv_play_seek_gen;
            if (!mlpa_start(files, mlpu_cur_frame, mlpu_fps1000)) { msleep(200); continue; }
            vol = mlv_play_volume;
            next = MLPA_QUEUED;
            if (mlpa.starts <= 3) mlpu_log("  MLP11b sound start %d at frame %d, byte %d\n", mlpa.starts, mlpu_cur_frame, mlpa.cursor);
        }
        /* refill each buffer the driver has finished */
        if (take_semaphore(mlpa.done_sem, 20) != 0) continue;
        for (int k = 0; k < MLPA_NBUF; k++)
        {
            int i = (next + k) % MLPA_NBUF;
            if (mlpa.done_bytes[i] < mlpa.blen) continue;
            mlpa_fill(files, mlpa.buf[i], mlpa.blen);
            mlpa.done_bytes[i] = 0;
            MLPA_CALL2(0xFF10D434, mlpa.buf[i], mlpa.blen);
            mlpa.buffers++;
            next = (i + 1) % MLPA_NBUF;
            break;
        }
    }
    mlpa_stop();
    if (files) mlv_play_close_chunks(files, nfiles);
    if (mlpa.audf) { free(mlpa.audf); mlpa.audf = 0; }
    mlpa.task_state = 0;
}

/* reader: the clip is open and its WAVI block was read */
static void mlpa_clip_open(const char *filename, mlv_xref_t *xrefs, uint32_t n, mlv_wavi_hdr_t *wavi)
{
    if (mlpa.task_state || !mlv_play_sound || !mlpa_check()) return;
    if (wavi->format != 1 || wavi->bitsPerSample != 16 || !wavi->channels || wavi->channels > 2
        || wavi->samplingRate < 8000 || wavi->samplingRate > 48000)
    {
        snprintf(mlpa.why, sizeof(mlpa.why), "format %d, %d bit, %d ch", wavi->format, wavi->bitsPerSample, wavi->channels);
        return;
    }
    mlpa.rate = wavi->samplingRate;
    mlpa.channels = wavi->channels;
    mlpa.bits = 16;
    mlpa.align = 2 * mlpa.channels;
    /* 1/8 s per buffer, whole samples, 32 byte multiple */
    mlpa.blen = (mlpa.rate / 8 * mlpa.align) & ~31;
    for (int i = 0; i < MLPA_NBUF; i++)
    {
        if (!mlpa.raw[i]) mlpa.raw[i] = fio_malloc(48000 / 8 * 4 + 64);
        if (!mlpa.raw[i]) { mlpa_disable("no memory"); return; }
        mlpa.buf[i] = UNCACHEABLE((uint8_t *)(((uintptr_t) mlpa.raw[i] + 31) & ~31));
    }
    if (!mlpa.stage_raw) mlpa.stage_raw = fio_malloc(48000 / 8 * 4 + 64);
    if (!mlpa.stage_raw) { mlpa_disable("no memory"); return; }
    mlpa.stage = UNCACHEABLE((uint8_t *)(((uintptr_t) mlpa.stage_raw + 31) & ~31));
    snprintf(mlpa.filename, sizeof(mlpa.filename), "%s", filename);
    mlpa.xrefs = xrefs;
    mlpa.xref_n = n;
    mlpa.why[0] = 0;
    mlpa.starts = mlpa.buffers = mlpa.underruns = mlpa.lock_fail = mlpa.stop_timeouts = mlpa.read_errors = 0;
    mlpa.task_state = 1;
    mlpa.task_seen = 0;
    mlpa.clip = 1;
    int r = task_create("mlp_snd_task", 0x17, 0x4000, mlpa_task, 0);
    mlpu_log("  MLP11b sound: %d Hz %d ch, task_create %x\n", mlpa.rate, mlpa.channels, r);
    /* make sure it runs (MLP9's thumbnail task never did) */
    for (int i = 0; i < 50 && mlpa.task_state == 1 && !mlpa.task_seen; i++) msleep(10);
    if (!mlpa.task_seen) { mlpu_log("  MLP11b sound task did not start\n"); mlpa.task_state = 0; mlpa.clip = 0; snprintf(mlpa.why, sizeof(mlpa.why), "task did not start"); }
}

/* reader: before the index is freed */
static void mlpa_clip_close(void)
{
    if (!mlpa.task_state) { mlpa.clip = 0; return; }
    mlpa.task_state = 2;
    for (int i = 0; i < 200 && mlpa.task_state; i++) msleep(10);
    mlpa.clip = 0;
}

static int mlpa_log_line(char *line, int len)
{
    return snprintf(line, len,
        "  MLP11 sound: %s%s | %d Hz %d ch, %d B buffers | %d starts, %d buffers, lock fails %d, stop timeouts %d, read errors %d\n",
        !mlv_play_sound ? "off" : mlpa.ok < 0 ? "OFF: " : mlpa.starts ? "on" : "not used: ",
        mlpa.why, mlpa.rate, mlpa.channels, mlpa.blen,
        mlpa.starts, mlpa.buffers, mlpa.lock_fail, mlpa.stop_timeouts, mlpa.read_errors);
}

#endif
