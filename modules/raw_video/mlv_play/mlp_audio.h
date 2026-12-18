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
 *   SoundDevStartOut(cbr, arg)     FF10D204   cbr(arg, a, b) once per finished buffer (MLP11d)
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

#define MLPA_NBUF   6       /* 6 x 1/8 s, all in the driver's stock (it holds 10) */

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
    volatile int playing;       /* output started */
    uint8_t *raw[MLPA_NBUF], *buf[MLPA_NBUF];   /* buf: uncached, DMA */
    uint8_t *stage_raw, *stage;
    uint32_t blen;              /* bytes per buffer */
    struct mlpa_audf *audf;
    uint32_t audf_n, total;     /* total: bytes of sound in the clip */
    uint32_t cursor;            /* next byte of the stream to queue */
    /* stats */
    uint32_t starts, buffers, underruns, lock_fail, stop_timeouts, read_errors;
    /* MLP11d diagnostics */
    volatile uint32_t cb_n, cb_a0, cb_b0, cb_a, cb_b;   /* completion callbacks and their args */
    uint32_t t_call[6];         /* ms spent in lock, speaker, params, active, queue, start (last start) */
    uint32_t added, t_start;    /* buffers handed to the driver since start, start time */
    uint32_t by_time;           /* refills decided by the clock (no callback yet) */
    char wait_why[24];          /* why it is not playing right now */
    uint32_t svc_t, svc_gap;    /* longest pause between two services while playing (ms) */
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
/* MLP11d (ROM): SoundDevStartOut -> ACTRL_PlayStart stores (cbr, arg); actrlPlayStartCBR
 * FF4747AC gets (obj, type, a, b) from the ASIF DMA interrupt; for type 2 it calls
 * cbr(arg, a, b) and then posts event 5, which hands the next stocked buffer to the DMA
 * (actrlGetNextBuffInfo FF4746D4, stock of up to 10, "Stock is 0" when empty).
 * So every call means one buffer finished; a and b are only logged. */
static void mlpa_out_cbr(int arg, int a, int b)
{
    if (!mlpa.cb_n) { mlpa.cb_a0 = a; mlpa.cb_b0 = b; }
    mlpa.cb_a = a; mlpa.cb_b = b;
    mlpa.cb_n++;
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
    for (uint32_t i = 0; i < mlpa.xref_n && k < n; i++)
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

    uint32_t t = get_ms_clock();
    #define MLPA_T(k) do { uint32_t n_ = get_ms_clock(); mlpa.t_call[k] = n_ - t; t = n_; } while (0)
    int r = MLPA_CALL1(0xFF10D108, 500);
    MLPA_T(0);
    if (r != 0) { mlpa.lock_fail++; return 0; }
    MLPA_CALL0(0xFF10D6F0); MLPA_T(1);
    MLPA_CALL3(0xFF10D4A8, mlpa.rate, mlpa.bits, mlpa.channels); MLPA_T(2);
    MLPA_CALL1(0xFF10D51C, COERCE(mlv_play_volume, 0, 10));
    MLPA_CALL0(0xFF10D174); MLPA_T(3);
    /* all buffers go to the driver's stock (it holds up to 10) */
    for (int i = 0; i < MLPA_NBUF; i++)
    {
        mlpa_fill(files, mlpa.buf[i], mlpa.blen);
        MLPA_CALL2(0xFF10D434, mlpa.buf[i], mlpa.blen);
    }
    MLPA_T(4);
    mlpa.added = MLPA_NBUF;
    mlpa.cb_n = 0;
    mlpa.t_start = get_ms_clock();
    MLPA_CALL2(0xFF10D204, mlpa_out_cbr, 0); MLPA_T(5);
    #undef MLPA_T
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


/* MLP11c: no task of its own: task_create returned 5 (CreateTask at 0x7048: the kernel
 * refused, likely the task limit; MLP9's thumbnail task failed the same way). The OSD
 * task calls this every 20 ms while a clip with sound is open. */
static FILE **mlpa_files = 0;
static uint32_t mlpa_nfiles = 0, mlpa_gen = ~0;
static int mlpa_vol = -1, mlpa_logged = 0;
static volatile int mlpa_phase = 0;   /* phase 0 idle, 1 to open, 2 ready, 3 failed */
static volatile int mlpa_close_req = 0;
static uint32_t mlpa_t0 = 0;

static void mlpa_release(void)
{
    mlpa_stop();
    if (mlpa_files) { mlv_play_close_chunks(mlpa_files, mlpa_nfiles); mlpa_files = 0; }
    if (mlpa.audf) { free(mlpa.audf); mlpa.audf = 0; }
    mlpa_phase = 0;
}

static void mlpa_service(void)
{
    if (mlpa.playing)
    {
        uint32_t now = get_ms_clock();
        if (mlpa.svc_t) mlpa.svc_gap = MAX(mlpa.svc_gap, now - mlpa.svc_t);
        mlpa.svc_t = now;
    }
    else mlpa.svc_t = 0;
    if (mlpa_close_req)
    {
        mlpa_release();
        mlpa_close_req = 0;
        return;
    }
    if (!mlpa.clip) return;
    if (mlpa_phase == 1)
    {
        mlpa_files = mlv_play_load_chunks(mlpa.filename, &mlpa_nfiles);
        int ok = mlpa_files && mlpa_nfiles;
        mlpa.task_state = 1;
        if (ok) ok = mlpa_scan(mlpa_files, mlpa_nfiles);
        mlpa.xrefs = 0;     /* the reader frees them; only mlpa.audf is used from now on */
        if (!ok) snprintf(mlpa.why, sizeof(mlpa.why), "%s", mlpa_files ? "no sound blocks" : "cannot open the clip");
        mlpu_log("  MLP11d sound: files %d, %d sound blocks, %d bytes, %s\n", mlpa_nfiles, mlpa.audf_n, mlpa.total, ok ? "ok" : mlpa.why);
        mlpa_phase = ok ? 2 : 3;
        mlpa_gen = ~0; mlpa_vol = -1; mlpa_logged = 0; mlpa_t0 = get_ms_clock();
        return;
    }
    if (mlpa_phase != 2) return;

    int want = !mlv_play_render_abort && mlv_play_sound && !mlv_play_paused && !mlv_play_should_stop() && !mlpu_grid_active
               && mlpu_fps1000 && mlpu_shown_gen == mlv_play_seek_gen;
    if (!want)
    {
        snprintf(mlpa.wait_why, sizeof(mlpa.wait_why), "%s",
                 !mlv_play_sound ? "sound off" : mlv_play_paused ? "paused" : mlpu_grid_active ? "grid" :
                 !mlpu_fps1000 ? "no fps" : mlpu_shown_gen != mlv_play_seek_gen ? "seeking" : "stopping");
    }
    if (!want && !mlpa_logged && get_ms_clock() - mlpa_t0 > 2000)
    {
        mlpa_logged = 1;
        mlpu_log("  MLP11d sound waits: paused %d, stop %d, grid %d, fps %d, shown gen %d / %d\n",
                 mlv_play_paused, mlv_play_should_stop(), mlpu_grid_active, mlpu_fps1000, mlpu_shown_gen, mlv_play_seek_gen);
    }
    if (mlpa.playing && (!want || mlpa_gen != mlv_play_seek_gen)) mlpa_stop();
    if (!want) return;
    if (!mlpa.playing)
    {
        static uint32_t retry_t = 0;
        if (get_ms_clock() - retry_t < 200) return;
        retry_t = get_ms_clock();
        mlpa_gen = mlv_play_seek_gen;
        if (!mlpa_start(mlpa_files, mlpu_cur_frame, mlpu_fps1000)) return;
        mlpa_vol = mlv_play_volume;
        mlpa.wait_why[0] = 0;
        if (mlpa.starts <= 3) mlpu_log("  MLP11d sound start %d at frame %d of %d, byte %d of %d, calls ms %d %d %d %d %d %d\n",
            mlpa.starts, mlpu_cur_frame, mlpu_total_frames, mlpa.cursor, mlpa.total,
            mlpa.t_call[0], mlpa.t_call[1], mlpa.t_call[2], mlpa.t_call[3], mlpa.t_call[4], mlpa.t_call[5]);
    }
    if (mlpa_vol != (int) mlv_play_volume)
    {
        mlpa_vol = mlv_play_volume;
        MLPA_CALL1(0xFF10D51C, COERCE(mlpa_vol, 0, 10));
    }
    /* refill the buffers the driver has finished, in order (they play in order).
     * Finished = completion callbacks; if none arrive, the clock decides, keeping one
     * buffer of margin so a buffer still on the DMA is never overwritten. */
    uint32_t played = (uint32_t)((uint64_t)(get_ms_clock() - mlpa.t_start) * mlpa.rate * mlpa.align / 1000 / mlpa.blen);
    uint32_t done = mlpa.cb_n;
    if (!done && played > 1) { done = played - 1; }
    else if (done > played + 1) done = played + 1;      /* never trust more than the clock allows */
    if (played > mlpa.added + 1)
    {
        /* we fell behind: the driver ran out of buffers; start again at the frame on screen */
        mlpa.underruns++;
        mlpa_stop();
        return;
    }
    while (mlpa.added < done + MLPA_NBUF)
    {
        int i = mlpa.added % MLPA_NBUF;
        mlpa_fill(mlpa_files, mlpa.buf[i], mlpa.blen);
        MLPA_CALL2(0xFF10D434, mlpa.buf[i], mlpa.blen);
        mlpa.added++;
        mlpa.buffers++;
        if (!mlpa.cb_n) mlpa.by_time++;
    }
}

/* reader: the clip is open and its WAVI block was read */
static void mlpa_clip_open(const char *filename, mlv_xref_t *xrefs, uint32_t n, mlv_wavi_hdr_t *wavi)
{
    if (mlv_play_render_abort || mlpa.clip || !mlv_play_sound || !mlpa_check()) return;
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
    mlpa.starts = mlpa.buffers = mlpa.underruns = mlpa.lock_fail = mlpa.stop_timeouts = mlpa.read_errors = mlpa.by_time = 0;
    mlpa.cb_n = 0; mlpa.wait_why[0] = 0; mlpa.svc_gap = 0;
    mlpa_active_hint = 1;
    mlpa_phase = 1;
    mlpa.clip = 1;
    /* the OSD task scans the sound blocks while the index still exists */
    for (int i = 0; i < 300 && mlpa_phase == 1; i++) msleep(10);
    if (mlpa_phase == 1) { mlpa_active_hint = 0; mlpa.clip = 0; mlpa_phase = 0; mlpa.xrefs = 0; snprintf(mlpa.why, sizeof(mlpa.why), "scan timeout"); }
}

/* Probe only metadata, and only for clips with indexed audio payloads. */
static void mlpa_prepare(const char *filename, FILE **files, uint32_t nfiles, mlv_xref_t *xrefs, uint32_t n)
{
    if (!is_camera("EOSM", "2.0.2") || mlpa.ok < 0) return;
    uint32_t i = 0;
    while (i < n && xrefs[i].frameType != MLV_FRAME_AUDF) i++;
    if (i == n) return;
    for (i = 0; i < n; i++)
    {
        const mlv_xref_t *x = &xrefs[i];
        mlv_wavi_hdr_t wavi;
        if (x->frameType != MLV_FRAME_UNSPECIFIED || x->fileNumber >= nfiles) continue;
        FILE *f = files[x->fileNumber];
        if (FIO_SeekSkipFile(f, x->frameOffset, SEEK_SET) < 0) continue;
        if (FIO_ReadFile(f, &wavi, sizeof(wavi)) != sizeof(wavi) ||
            memcmp(wavi.blockType, "WAVI", 4) || wavi.blockSize < sizeof(wavi)) continue;
        mlpa_clip_open(filename, xrefs, n, &wavi);
        if (mlpa.clip) break;
    }
}

/* reader: before the index is freed */
static void mlpa_clip_close(void)
{
    if (!mlpa.clip) return;
    mlpa.clip = 0;
    mlpa_active_hint = 0;
    mlpa_close_req = 1;
    for (int i = 0; i < 200 && mlpa_close_req && !(mlv_play_render_abort && !mlpa_phase); i++) msleep(10);
    if (mlpa_close_req) { mlpa_close_req = 0; if (mlpa_phase) mlpa.stop_timeouts++; }
}

static int mlpa_log_line(char *line, int len)
{
    return snprintf(line, len,
        "  MLP11d sound: %s%s | %d Hz %d ch, %d B | %d starts, %d refills (%d by clock), underruns %d, lock fails %d, stop timeouts %d, read errors %d | cbr %d (%x,%x .. %x,%x) | service gap max %d ms | last wait %s\n",
        !mlv_play_sound ? "off" : mlpa.ok < 0 ? "OFF: " : mlpa.starts ? "on" : "not used: ",
        mlpa.why, mlpa.rate, mlpa.channels, mlpa.blen,
        mlpa.starts, mlpa.buffers, mlpa.by_time, mlpa.underruns, mlpa.lock_fail, mlpa.stop_timeouts, mlpa.read_errors,
        mlpa.cb_n, mlpa.cb_a0, mlpa.cb_b0, mlpa.cb_a, mlpa.cb_b, mlpa.svc_gap, mlpa.wait_why[0] ? mlpa.wait_why : "-");
}

#endif
