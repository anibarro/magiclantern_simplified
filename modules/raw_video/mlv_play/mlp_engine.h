/*
 * MLP4: RAW -> YUV422 develop on Canon's image engine (EOS M 2.0.2 only).
 *
 * Replays the FourIn3OutDevelopPath job that Canon's Mem1ToYuv runs for a
 * RAW photo (captured by the mlp_probe module, MLP2/MLP3), resized to the
 * clip, on every frame:
 *   lock engine resources (FF42D290) -> configure (FF42CBA4) ->
 *   the three data path selector writes Mem1ToYuv does (FF16F84C) ->
 *   start (FF42C964) -> wait for Write1 (EDMAC 0x14) -> stop -> release.
 *
 * Input:  one frame, 16 bits per pixel (Canon's lossless decoder, hw16)
 *         or ML packed 14-bit. It is repacked into a padded 14-bit buffer
 *         with one dummy row on top (the engine wants the green/blue row
 *         first, like Canon's crop that starts at row 53).
 * Output: UYVY (signed chroma, like the LCD buffer), 288 px per strip,
 *         432 rows per band, pitch 576 bytes per strip.
 *
 * Everything is checked against the ROM first (fingerprints and the ROM
 * register lists); on any mismatch or failure mlv_play keeps its CPU renderer.
 *
 * Generated with Anthropic Claude (see LLM_POLICY.md). GPL-2.0-or-later.
 */

#ifndef _mlp_engine_h_
#define _mlp_engine_h_

#include "mlp_engine_recipe.h"

/* ROM, EOS M 2.0.2 */
#define MLPE_FOD_STATE      0x55458
#define MLPE_FOD_INIT       0xFF42C298
#define MLPE_FOD_UNREG_CBR  0xFF42C468
#define MLPE_FOD_CONFIGURE  0xFF42CBA4
#define MLPE_FOD_START      0xFF42C964
#define MLPE_FOD_STOP       0xFF42C62C
#define MLPE_FOD_LOCK       0xFF42D290
#define MLPE_FOD_RELEASE    0xFF42C5E0

static const struct { uint32_t addr, instr, fnv; } mlpe_fp[] = {
    { MLPE_FOD_INIT,       0xE59F1278, 0x92B57AE8 },
    { MLPE_FOD_UNREG_CBR,  0xE92D401C, 0x0837C718 },
    { MLPE_FOD_CONFIGURE,  0xE92D47FF, 0x7082235A },
    { MLPE_FOD_START,      0xE92D4010, 0xBE34D1FD },
    { MLPE_FOD_STOP,       0xE92D4038, 0x36FA9AC0 },
    { 0xFF2C5848,          0xE92D47F0, 0xA084D703 },   /* CreateResLockEntry */
    { MLPE_FOD_LOCK,       0xE92D403E, 0x1631BADC },
    { MLPE_FOD_RELEASE,    0xE92D403E, 0x4CDDE706 },
};

/* args layout, word offsets */
#define MLPE_A_LIST8     2
#define MLPE_A_LIST12    3
#define MLPE_A_LIST16    4
#define MLPE_A_LIST20    5
#define MLPE_A_LIST24    6
#define MLPE_A_LIST28    7
#define MLPE_A_LIST32    8
#define MLPE_A_PPR       9
#define MLPE_A_OBINTEG   10
#define MLPE_A_C0F21000  11
#define MLPE_A_LUCKY     12
#define MLPE_A_LUCKY_EN  13
#define MLPE_A_RD1_ADDR  18
#define MLPE_A_RD1_OFF   19
#define MLPE_A_RD2_ADDR  24
#define MLPE_A_RD2_OFF   25
#define MLPE_A_WR1_ADDR  42
#define MLPE_A_WR1_OFF   43

/* tiling of the captured job */
#define MLPE_TILE_IN_XA   630   /* bytes: 360 px */
#define MLPE_TILE_IN_XB   588   /* bytes: 336 px (last strip) */
#define MLPE_TILE_IN_ROWS 458
#define MLPE_TILE_OUT_X   576   /* bytes: 288 px */
#define MLPE_TILE_OUT_ROWS 432
#define MLPE_STRIP_STEP   504   /* bytes: 288 px */
#define MLPE_RD2_SIZE     (512 * 192)

#define MLPE_HL(hi, lo) ((((uint32_t)(hi)) << 16) | ((uint32_t)(lo) & 0xFFFF))

struct mlpe_state
{
    int ok;                 /* 1 = usable, -1 = disabled after a failure */
    char why[64];
    void *lock;
    uint32_t args[MLP3_ARGS_WORDS];
    uint32_t *rd2;
    int rd2_from_file;
    /* geometry */
    int dec;                /* MLP5c: 2 = the engine works on a half size picture (output coordinates = clip / 2) */
    int w, h, direct;       /* clip; direct = bit depth the engine reads the frame in place at (0: padded 14-bit copy) */
    uint32_t bad_direct;    /* MLP4g: bit depths whose in-place mode failed (bit n = n bpp) */
    int strips, bands;
    int in_w, in_h, in_pitch;
    uint8_t *in;
    uint32_t *out;
    int out_w, out_h, out_pitch;
    int valid_w, valid_h;   /* MLP7b: output pixels made from real clip pixels (the rest read past the frame) */
    uint32_t *l8, *l28, *l32;
    /* last frame */
    uint32_t t_pack, t_job, t_total;
    int last_ok;
    int gain_x100, gain_applied;    /* MLP4f: level correction for reduced white level clips */
};

static struct mlpe_state mlpe;
/* MLP5b: the LJ92 decoder (reader task) and the engine job (render task) use the same
 * C0F37xxx block (our data path writes); running both at once made the job time out */
static struct semaphore *mlp_hw_sem = NULL;
static int mlpe_timeouts = 0;      /* consecutive */
static uint32_t mlpe_ppr[128], mlpe_obi[98];
static int mlpe_gain_state = 0;          /* 0 not checked, 1 hardware gain works, -1 none works */
static int mlpe_gain_method = 0;
static int mlpe_gain_black = -1, mlpe_gain_white = -1;
static int mlpe_gain_tables = -1;        /* what the RAM tables hold now (method; 0 = default) */
static int mlpe_gain_y[5];               /* mean luma: [0] CPU reference, [1..3] candidates, [4] uncorrected */

static int mlpe_gain_tables_g = 0;
static uint16_t *mlpe_lut = NULL;
static int mlpe_lut_black = -1, mlpe_lut_white = -1;

static uint32_t mlpe_fnv(const void *p, uint32_t n)
{
    uint32_t h = 0x811C9DC5;
    const uint8_t *b = p;
    for (uint32_t i = 0; i < n; i++) { h ^= b[i]; h *= 0x01000193; }
    return h;
}

static uint32_t mlpe_shadow_base(void)
{
    if (MEM(0xFF2C1730) != 0xE59F1120 || MEM(0xFF2C1858) != 0x0004C330) return 0;
    uint32_t b = MEM(0x4C330 + 8);
    if (b & 0x3FFFF) return 0;
    return b;
}

static void mlpe_disable(const char *why)
{
    mlpe.ok = -1;
    snprintf(mlpe.why, sizeof(mlpe.why), "%s", why);
}

static uint32_t *mlpe_list_copy(const uint32_t *src, int pairs)
{
    uint32_t *l = malloc(pairs * 8 + 4);
    if (!l) return NULL;
    memcpy(l, src, pairs * 8 + 4);
    l[pairs * 2] = 0xFFFFFFFF;
    return l;
}

static void mlpe_list_set(uint32_t *l, uint32_t reg, uint32_t val)
{
    for (int i = 0; l[i] != 0xFFFFFFFF; i += 2)
        if (l[i] == reg) l[i + 1] = val;
}

/* once per playback; returns 1 if the engine can be used */
static int mlpe_init(void)
{
    if (mlpe.ok) return mlpe.ok > 0;

    if (!is_camera("EOSM", "2.0.2")) { mlpe_disable("not EOS M 2.0.2"); return 0; }
    for (uint32_t i = 0; i < COUNT(mlpe_fp); i++)
    {
        if (MEM(mlpe_fp[i].addr) != mlpe_fp[i].instr || mlpe_fnv((void *) mlpe_fp[i].addr, 64) != mlpe_fp[i].fnv)
        {
            mlpe_disable("ROM fingerprint mismatch");
            return 0;
        }
    }
    if (mlpe_fnv((void *) MLP3_LIST8_ROM,  MLP3_LIST8_PAIRS  * 8 + 4) != MLP3_LIST8_FNV ||
        mlpe_fnv((void *) MLP3_LIST16_ROM, MLP3_LIST16_PAIRS * 8 + 4) != MLP3_LIST16_FNV ||
        mlpe_fnv((void *) MLP3_LIST20_ROM, MLP3_LIST20_PAIRS * 8 + 4) != MLP3_LIST20_FNV)
    {
        mlpe_disable("ROM register lists differ");
        return 0;
    }
    if (!mlpe_shadow_base()) { mlpe_disable("no engine register shadow"); return 0; }

    if (!MEM(MLPE_FOD_STATE + 4))
    {
        ((void (*)(void)) MLPE_FOD_INIT)();
    }

    if (!mlpe.lock) mlpe.lock = CreateResLockEntry((uint32_t *) mlp3_args[0], mlp3_args[1]);
    if (!mlpe.lock) { mlpe_disable("CreateResLockEntry failed"); return 0; }

    if (!mlpe.rd2) mlpe.rd2 = fio_malloc(MLPE_RD2_SIZE);
    if (!mlpe.rd2) { mlpe_disable("no memory (rd2)"); return 0; }
    memset(UNCACHEABLE(mlpe.rd2), 0, MLPE_RD2_SIZE);
    /* the table the photo used (saved by the mlp_probe module); zeros otherwise */
    FILE *f = FIO_OpenFile("ML/LOGS/PH_RD2.BIN", O_RDONLY | O_SYNC);
    if (f)
    {
        mlpe.rd2_from_file = (FIO_ReadFile(f, UNCACHEABLE(mlpe.rd2), MLPE_RD2_SIZE) == MLPE_RD2_SIZE);
        FIO_CloseFile(f);
    }

    memcpy(mlpe.args, mlp3_args, sizeof(mlp3_args));
    mlpe.args[MLPE_A_LIST12]   = (uint32_t) mlp3_list12;
    mlpe.args[MLPE_A_LIST16]   = MLP3_LIST16_ROM;
    mlpe.args[MLPE_A_LIST20]   = MLP3_LIST20_ROM;
    mlpe.args[MLPE_A_LIST24]   = (uint32_t) mlp3_list24;
    mlpe.args[MLPE_A_PPR]      = (uint32_t) mlp3_tab_ppr;
    mlpe.args[MLPE_A_OBINTEG]  = (uint32_t) mlp3_tab_obinteg;
    mlpe.args[MLPE_A_C0F21000] = (uint32_t) mlp3_tab_c0f21000;
    mlpe.args[MLPE_A_LUCKY]    = 0;
    mlpe.args[MLPE_A_LUCKY_EN] = 0;
    mlpe.args[MLPE_A_RD2_ADDR] = (uint32_t) UNCACHEABLE(mlpe.rd2);
    mlpe.args[MLPE_A_RD2_OFF]  = 0;
    mlpe.args[MLPE_A_WR1_OFF]  = 0;

    mlpe.ok = 1;
    return 1;
}

static void mlpe_free_geometry(void)
{
    if (mlpe.in)  { fio_free(mlpe.in);  mlpe.in = NULL; }
    if (mlpe.out) { fio_free(mlpe.out); mlpe.out = NULL; }
    if (mlpe.l8)  { free(mlpe.l8);  mlpe.l8 = NULL; }
    if (mlpe.l28) { free(mlpe.l28); mlpe.l28 = NULL; }
    if (mlpe.l32) { free(mlpe.l32); mlpe.l32 = NULL; }
    mlpe.w = mlpe.h = 0;
}

static void mlpe_shutdown(void)
{
    mlpe_free_geometry();
    if (mlpe.rd2) { fio_free(mlpe.rd2); mlpe.rd2 = NULL; }
    if (mlpe_lut) { free(mlpe_lut); mlpe_lut = NULL; mlpe_lut_black = mlpe_lut_white = -1; }
    /* the lock entry is kept by Canon's resource manager; nothing to free here */
    /* MLP5b: also after a failure, so one bad clip does not turn the engine off for the next ones */
    mlpe.ok = 0;
    mlpe_timeouts = 0;
    mlpe_gain_tables = -1;
}

/* tiling for a clip of w x h; returns 0 if it does not fit.
 * direct: no input buffer, Rd1 reads the 14-bit frame (pitch w * 14 / 8) in place */
static int mlpe_setup_geometry(int w, int h, int direct)
{
    /* MLP4g: input bit depth; the unpack block mode C0F08074 uses the same codes as
     * raw_twk's DSUNPACK/PACK16 modes (10: 0x000, 12: 0x010, 14: 0x020, 16: 0x120);
     * the photo recipe has 0x020 (14-bit), Canon's small develop recipe 0x120 (16-bit). */
    int bpp = direct ? direct : 14;
    int unpack_mode = bpp == 10 ? 0x000 : bpp == 12 ? 0x010 : bpp == 16 ? 0x120 : 0x020;
    int XA = 360 * bpp / 8, XB = 336 * bpp / 8, STEP = 288 * bpp / 8;
    if (mlpe.w == w && mlpe.h == h && mlpe.direct == direct && mlpe.out) return 1;
    mlpe_free_geometry();

    /* strips of 288 output px (rounded to nearest), bands of 432 output rows (rounded up) */
    int strips = (w + 143) / 288;
    int bands  = (h + 1 + MLPE_TILE_OUT_ROWS - 1) / MLPE_TILE_OUT_ROWS;
    if (strips < 1 || strips > 18 || bands < 1 || bands > 8) return 0;

    int in_w = MAX(w, 288 * strips + 48);
    in_w = (in_w + 31) & ~31;
    int in_h = MAX(h + 1, MLPE_TILE_OUT_ROWS * bands + (MLPE_TILE_IN_ROWS - MLPE_TILE_OUT_ROWS)) + 2;
    int pitch = direct ? w * bpp / 8 : in_w * 14 / 8;

    mlpe.in  = direct ? NULL : fio_malloc(pitch * in_h);
    mlpe.out_w = 288 * strips;
    mlpe.out_h = MLPE_TILE_OUT_ROWS * bands;
    mlpe.out_pitch = MLPE_TILE_OUT_X * strips;
    mlpe.out = fio_malloc(mlpe.out_pitch * mlpe.out_h);
    mlpe.l8  = mlpe_list_copy((const uint32_t *) MLP3_LIST8_ROM, MLP3_LIST8_PAIRS);
    mlpe.l28 = mlpe_list_copy(mlp3_list28, (COUNT(mlp3_list28) - 1) / 2);
    mlpe.l32 = mlpe_list_copy(mlp3_list32, (COUNT(mlp3_list32) - 1) / 2);
    if ((!direct && !mlpe.in) || !mlpe.out || !mlpe.l8 || !mlpe.l28 || !mlpe.l32)
    {
        mlpe_free_geometry();
        return 0;
    }
    /* padding stays zero (below black: shows as black) */
    if (mlpe.in) memset(UNCACHEABLE(mlpe.in), 0, pitch * in_h);

    /* same register edits as MLP3 test C (1728x864 out from 1824x960 in, verified on camera) */
    int xn = strips - 1, yn = bands - 1;
    uint32_t *l8 = mlpe.l8;
    int out_pitch = mlpe.out_pitch;
    mlpe_list_set(l8, 0xC0F08554, MLPE_HL(in_h, in_w));
    mlpe_list_set(l8, 0xC0F08590, MLPE_HL(yn, xn));
    mlpe_list_set(l8, 0xC0F0D010, MLPE_HL(yn, xn));
    mlpe_list_set(l8, 0xC0F0D098, xn);
    mlpe_list_set(l8, 0xC0F2E114, MLPE_HL(yn, xn));
    mlpe_list_set(l8, 0xC0F2E610, mlpe.out_w - 1);
    mlpe_list_set(l8, 0xC0F1A00C, MLPE_HL(mlpe.out_h - 1, mlpe.out_w - 1));
    mlpe_list_set(l8, 0xC0F04F10, xn);
    /* Rd1 (EDMAC 0x1A) */
    mlpe_list_set(l8, 0xC0F26A0C, MLPE_HL(yn, xn));
    mlpe_list_set(l8, 0xC0F08074, unpack_mode);
    mlpe_list_set(l8, 0xC0F26A10, MLPE_HL(MLPE_TILE_IN_ROWS - 1, XB));
    mlpe_list_set(l8, 0xC0F26A14, MLPE_HL(MLPE_TILE_IN_ROWS - 1, XA));
    mlpe_list_set(l8, 0xC0F26A18, pitch - XB);
    mlpe_list_set(l8, 0xC0F26A1C, STEP - XA - (MLPE_TILE_IN_ROWS - 1) * pitch);
    mlpe_list_set(l8, 0xC0F26A20, pitch - XA);
    mlpe_list_set(l8, 0xC0F26A24, STEP - XA - (MLPE_TILE_IN_ROWS - 1) * pitch);
    mlpe_list_set(l8, 0xC0F26A28, -(MLPE_TILE_IN_ROWS - MLPE_TILE_OUT_ROWS - 1) * pitch - XB - STEP * xn);
    /* Wr1 (EDMAC 0x14) */
    mlpe_list_set(l8, 0xC0F2640C, MLPE_HL(yn, xn));
    mlpe_list_set(l8, 0xC0F26418, out_pitch - MLPE_TILE_OUT_X);
    mlpe_list_set(l8, 0xC0F2641C, -(MLPE_TILE_OUT_ROWS - 1) * out_pitch);
    mlpe_list_set(l8, 0xC0F26420, out_pitch - MLPE_TILE_OUT_X);
    mlpe_list_set(l8, 0xC0F26424, -(MLPE_TILE_OUT_ROWS - 1) * out_pitch);
    mlpe_list_set(mlpe.l28, 0xC0F2E610, MLPE_HL(mlpe.out_h - 1, mlpe.out_w - 1));
    mlpe_list_set(mlpe.l32, 0xC0F0854C, MLPE_HL(in_h / 2, (in_w + 24) / 2));

    mlpe.args[MLPE_A_LIST8]    = (uint32_t) mlpe.l8;
    mlpe.args[MLPE_A_LIST28]   = (uint32_t) mlpe.l28;
    mlpe.args[MLPE_A_LIST32]   = (uint32_t) mlpe.l32;
    mlpe.args[MLPE_A_RD1_ADDR] = mlpe.in ? (uint32_t) UNCACHEABLE(mlpe.in) : 0;   /* direct: set per frame */
    mlpe.args[MLPE_A_RD1_OFF]  = 0;
    mlpe.args[MLPE_A_WR1_ADDR] = (uint32_t) UNCACHEABLE(mlpe.out);

    mlpe.w = w; mlpe.h = h; mlpe.direct = direct;
    mlpe.strips = strips; mlpe.bands = bands;
    mlpe.in_w = in_w; mlpe.in_h = in_h; mlpe.in_pitch = pitch;
    return 1;
}

/* 8 pixels -> ML/Canon 14-bit packed block (7 16-bit words) */
static inline void mlpe_pack8(struct raw_pixblock *p, const uint16_t *v, int shift)
{
    uint32_t a = v[0] >> shift, b = v[1] >> shift, c = v[2] >> shift, d = v[3] >> shift;
    uint32_t e = v[4] >> shift, f = v[5] >> shift, g = v[6] >> shift, h = v[7] >> shift;
    uint16_t *o = (uint16_t *) p;
    /* same bit layout as struct raw_pixblock (src/raw.h) */
    o[0] = (a << 2) | (b >> 12);
    o[1] = ((b & 0xFFF) << 4) | (c >> 10);
    o[2] = ((c & 0x3FF) << 6) | (d >> 8);
    o[3] = ((d & 0xFF) << 8) | (e >> 6);
    o[4] = ((e & 0x3F) << 10) | (f >> 4);
    o[5] = ((f & 0xF) << 12) | (g >> 2);
    o[6] = ((g & 0x3) << 14) | h;
}

/* MLP4f: level LUT for clips that do not use the full 14-bit range
 * (mlv_lite's reduced bit depth lossless modes lower the white level, e.g. 3817):
 * 14-bit value -> black + (v - black) * (16200 - black) / (white - black). */
#define MLPE_REF_WHITE 16200
static int mlpe_needs_gain(int black14, int white14)
{
    return white14 > black14 && white14 < 12000;
}
static const uint16_t *mlpe_get_lut(int black14, int white14)
{
    if (!mlpe_needs_gain(black14, white14)) return NULL;
    if (!mlpe_lut) mlpe_lut = malloc(16384 * 2);
    if (!mlpe_lut) return NULL;
    if (mlpe_lut_black != black14 || mlpe_lut_white != white14)
    {
        int range = white14 - black14;
        for (int v = 0; v < 16384; v++)
        {
            int o = black14 + (v - black14) * (MLPE_REF_WHITE - black14) / range;
            mlpe_lut[v] = COERCE(o, 0, 16383);
        }
        mlpe_lut_black = black14; mlpe_lut_white = white14;
    }
    return mlpe_lut;
}

static inline void mlpe_pack8_lut(struct raw_pixblock *p, const uint16_t *v, const uint16_t *lut)
{
    uint16_t t[8];
    for (int i = 0; i < 8; i++) t[i] = lut[v[i] >> 2];
    mlpe_pack8(p, t, 0);
}

/* frame -> padded engine input; bpp 16 (values in the top bits) or 14 packed */
static int mlpe_fill_input(const void *frame, int w, int h, int bpp, const uint16_t *lut)
{
    uint8_t *dst = CACHEABLE(mlpe.in) + mlpe.in_pitch;   /* row 0 stays dummy */
    if (bpp == 16)
    {
        const uint16_t *src = CACHEABLE(frame);
        int blocks = w / 8;
        for (int y = 0; y < h; y++)
        {
            struct raw_pixblock *p = (struct raw_pixblock *) (dst + y * mlpe.in_pitch);
            const uint16_t *s = src + y * w;
            if (lut)
                for (int k = 0; k < blocks; k++, s += 8)
                    mlpe_pack8_lut(p + k, s, lut);
            else
                for (int k = 0; k < blocks; k++, s += 8)
                    mlpe_pack8(p + k, s, 2);
        }
    }
    else if (bpp == 12)
    {
        /* ML 12-bit packed: MSB-first bit stream in 16-bit words, 8 px in 6 words; << 2 to 14 bits */
        const uint16_t *src = CACHEABLE(frame);
        int blocks = w / 8;
        int row_words = w * 12 / 16;
        for (int y = 0; y < h; y++)
        {
            uint16_t *o = (uint16_t *)(dst + y * mlpe.in_pitch);
            const uint16_t *i = src + y * row_words;
            for (int k = 0; k < blocks; k++, i += 6, o += 7)
            {
                uint32_t w0 = i[0], w1 = i[1], w2 = i[2], w3 = i[3], w4 = i[4], w5 = i[5];
                uint32_t a = (w0 >> 4) << 2;
                uint32_t b = (((w0 & 0xF) << 8) | (w1 >> 8)) << 2;
                uint32_t c = (((w1 & 0xFF) << 4) | (w2 >> 12)) << 2;
                uint32_t d = (w2 & 0xFFF) << 2;
                uint32_t e = (w3 >> 4) << 2;
                uint32_t f = (((w3 & 0xF) << 8) | (w4 >> 8)) << 2;
                uint32_t g = (((w4 & 0xFF) << 4) | (w5 >> 12)) << 2;
                uint32_t hh = (w5 & 0xFFF) << 2;
                o[0] = (a << 2) | (b >> 12);
                o[1] = ((b & 0xFFF) << 4) | (c >> 10);
                o[2] = ((c & 0x3FF) << 6) | (d >> 8);
                o[3] = ((d & 0xFF) << 8) | (e >> 6);
                o[4] = ((e & 0x3F) << 10) | (f >> 4);
                o[5] = ((f & 0xF) << 12) | (g >> 2);
                o[6] = ((g & 0x3) << 14) | hh;
            }
        }
    }
    else
    {
        return 0;
    }
    /* write back for the engine's DMA */
    sync_caches();
    return 1;
}

/* MLP5c: reduced white level clips. 16-bit frame -> half size padded 14-bit input with the
 * level LUT: keeps one 2x2 Bayer quad out of every 4x4 (rows 0,1 of each 4, same for columns),
 * so the CFA order stays and the CPU touches a quarter of the pixels. The LCD shows ~720 px
 * anyway; Canon's resizer scales the rest. */
static int mlpe_fill_input_dec2(const void *frame, int w2, int h2, int src_w, const uint16_t *lut)
{
    uint8_t *dst = CACHEABLE(mlpe.in) + mlpe.in_pitch;   /* row 0 stays dummy */
    const uint16_t *src = CACHEABLE(frame);
    int blocks = w2 / 8;
    for (int y = 0; y < h2; y++)
    {
        int yi = ((y >> 1) << 2) + (y & 1);
        const uint32_t *s = (const uint32_t *)(src + yi * src_w);
        uint16_t *o = (uint16_t *)(dst + y * mlpe.in_pitch);
        for (int k = 0; k < blocks; k++, s += 8, o += 7)
        {
            /* pixels 0,1 / 4,5 / 8,9 / 12,13 of 16: words 0, 2, 4, 6 */
            uint32_t p0 = s[0], p1 = s[2], p2 = s[4], p3 = s[6];
            uint32_t a = lut[(p0 & 0xFFFF) >> 2], b = lut[p0 >> 18];
            uint32_t c = lut[(p1 & 0xFFFF) >> 2], d = lut[p1 >> 18];
            uint32_t e = lut[(p2 & 0xFFFF) >> 2], f = lut[p2 >> 18];
            uint32_t g = lut[(p3 & 0xFFFF) >> 2], h = lut[p3 >> 18];
            o[0] = (a << 2) | (b >> 12);
            o[1] = ((b & 0xFFF) << 4) | (c >> 10);
            o[2] = ((c & 0x3FF) << 6) | (d >> 8);
            o[3] = ((d & 0xFF) << 8) | (e >> 6);
            o[4] = ((e & 0x3F) << 10) | (f >> 4);
            o[5] = ((f & 0xF) << 12) | (g >> 2);
            o[6] = ((g & 0x3) << 14) | h;
        }
    }
    sync_caches();
    return 1;
}

/* one develop job; returns 1 when Write1 completed */
static int mlpe_run_job(void)
{
    int  (*lock)(void *)       = (void *) MLPE_FOD_LOCK;
    int  (*release)(void *)    = (void *) MLPE_FOD_RELEASE;
    void (*configure)(void *)  = (void *) MLPE_FOD_CONFIGURE;
    void (*start)(void *)      = (void *) MLPE_FOD_START;
    void (*stop)(void *)       = (void *) MLPE_FOD_STOP;
    void (*unreg)(int)         = (void *) MLPE_FOD_UNREG_CBR;

    if (MEM(MLPE_FOD_STATE) != 0)
    {
        return 0;   /* a Canon job is running */
    }
    if (mlp_hw_sem && take_semaphore(mlp_hw_sem, 500) != 0)
    {
        return 0;
    }
    for (int i = 0; i < 7; i++) unreg(i);

    if (lock(mlpe.lock) & 1)
    {
        if (mlp_hw_sem) give_semaphore(mlp_hw_sem);
        return 0;
    }
    configure(mlpe.args);

    /* Mem1ToYuv's data path selector writes (FF16F84C..FF16F8AC); restored afterwards */
    uint32_t sb = mlpe_shadow_base();
    uint32_t r0 = MEM(sb | 0x37010), r1 = MEM(sb | 0x3702C), r2 = MEM(sb | 0x37074);
    uint32_t path[7] = {
        0xC0F37010, (r0 & ~0x1C0) | 0x80,
        0xC0F3702C, (r1 & ~0x3F) | 0x1,
        0xC0F37074, (r2 & ~0x3F00) | 0xE00,
        0xFFFFFFFF,
    };
    uint32_t old_path[7] = { 0xC0F37010, r0, 0xC0F3702C, r1, 0xC0F37074, r2, 0xFFFFFFFF };
    engio_write(path);

    uint64_t t0 = get_us_clock();
    start(mlpe.args);
    /* 1728x864 took 13.4 ms on camera; give it 300 ms */
    int done = 0;
    /* MLP4e: sleep through most of the job (~13 ms) so the reader task gets the CPU,
     * then poll; msleep has a 10 ms tick */
    msleep(10);
    while (get_us_clock() - t0 < 300000)
    {
        if (edmac_get_state(0x14) != 1) { done = 1; break; }
    }
    mlpe.t_job = (uint32_t)(get_us_clock() - t0);

    stop(mlpe.args);
    engio_write(old_path);
    release(mlpe.lock);
    if (mlp_hw_sem) give_semaphore(mlp_hw_sem);
    return done;
}

/* MLP5d: hardware gain for reduced white level clips, checked on the clip's first frame.
 * Candidates, both tables the develop job loads every time (configure FF42CBA4):
 *   1: PPR table -> C0F08D1C (lens shading gain, 16-bit entries, 512 = 1.0), photo table x gain
 *   2: PPR table, flat 512 x gain
 *   3: obinteg table -> C0F0E000: the four channel gains at words 21/25/29/33 (0x400 = 1.0)
 * A candidate is used only if its picture matches the exact CPU (level LUT) result. */
static void mlpe_set_tables(int method, int gain_x1000)
{
    if (mlpe_gain_tables == method && (method == 0 || mlpe_gain_tables_g == gain_x1000)) return;
    mlpe_gain_tables_g = gain_x1000;
    memcpy(mlpe_ppr, mlp3_tab_ppr, sizeof(mlpe_ppr));
    memcpy(mlpe_obi, mlp3_tab_obinteg, sizeof(mlpe_obi));
    if (method == 1 || method == 2)
    {
        for (int i = 0; i < 128; i++)
        {
            uint32_t lo = method == 1 ? (mlpe_ppr[i] & 0xFFFF) : 512;
            uint32_t hi = method == 1 ? (mlpe_ppr[i] >> 16) : 512;
            lo = MIN(lo * gain_x1000 / 1000, 0xFFFF);
            hi = MIN(hi * gain_x1000 / 1000, 0xFFFF);
            mlpe_ppr[i] = lo | (hi << 16);
        }
    }
    else if (method == 3)
    {
        static const int idx[4] = { 21, 25, 29, 33 };
        for (int i = 0; i < 4; i++)
        {
            mlpe_obi[idx[i]] = MIN(mlpe_obi[idx[i]] * gain_x1000 / 1000, 0xFFFF);
        }
    }
    mlpe.args[MLPE_A_PPR]     = (uint32_t) mlpe_ppr;
    mlpe.args[MLPE_A_OBINTEG] = (uint32_t) mlpe_obi;
    mlpe_gain_tables = method;
    sync_caches();
}

/* mean luma of the visible output (Y = odd bytes), sparse */
static int mlpe_mean_y(int w, int h)
{
    const uint8_t *o = (const uint8_t *) UNCACHEABLE(mlpe.out);
    w = MIN(w, mlpe.out_w); h = MIN(h, mlpe.out_h);
    uint32_t sum = 0, n = 0;
    for (int y = 8; y < h - 8; y += 8)
        for (int x = 8; x < w - 8; x += 16)
        {
            sum += o[y * mlpe.out_pitch + 2 * x + 1];
            n++;
        }
    return n ? (int)(sum / n) : 0;
}

/* returns 1 if mlpe.out holds the (exact) picture of this 16-bit frame */
static int mlpe_check_gain(const void *frame, int w, int h, int black14, int white14, const uint16_t *lut)
{
    int g = (MLPE_REF_WHITE - black14) * 1000 / (white14 - black14);
    if (!mlpe_setup_geometry(w, h, 0)) return 0;
    mlpe.dec = 1;

    /* candidates on the uncorrected frame */
    if (!mlpe_fill_input(frame, w, h, 16, NULL)) return 0;
    mlpe_set_tables(0, 1000);
    mlpe_gain_y[4] = mlpe_run_job() ? mlpe_mean_y(w, h) : -1;
    int ok[4] = { 0 };
    for (int m = 1; m <= 3; m++)
    {
        mlpe_set_tables(m, g);
        ok[m] = mlpe_run_job();
        mlpe_gain_y[m] = ok[m] ? mlpe_mean_y(w, h) : -1;
    }

    /* reference: exact levels on the CPU, default tables; stays in mlpe.out */
    mlpe_set_tables(0, 1000);
    if (!mlpe_fill_input(frame, w, h, 16, lut)) return 0;
    if (!mlpe_run_job()) return 0;
    int ref = mlpe_gain_y[0] = mlpe_mean_y(w, h);

    /* too dark to tell (lens cap, night): check again on a later frame (5 tries) */
    static int tries = 0;
    static int tries_key = -1;
    if (tries_key != white14) { tries_key = white14; tries = 0; }
    if (ref < 40 || mlpe_gain_y[4] < 0)
    {
        if (++tries >= 5) mlpe_gain_state = -1;
        return 1;
    }

    int tol = MAX(4, ref / 16);
    mlpe_gain_state = -1;
    for (int m = 1; m <= 3; m++)
    {
        if (ok[m] && ABS(mlpe_gain_y[m] - ref) <= tol && ABS(mlpe_gain_y[4] - ref) > tol)
        {
            mlpe_gain_state = 1;
            mlpe_gain_method = m;
            break;
        }
    }
    return 1;
}

/* reader side: 1 if this clip's levels can be corrected on the engine (decode to 14-bit then) */
static int mlpe_hw_gain_ready(int black14, int white14)
{
    return mlpe.ok > 0 && mlpe_gain_state == 1 && black14 == mlpe_gain_black && white14 == mlpe_gain_white;
}

/* develop one frame into mlpe.out; returns 1 on success */
static int mlpe_develop(const void *frame, int w, int h, int bpp, int black, int white)
{
    if (!mlpe_init()) return 0;
    if (bpp != 10 && bpp != 12 && bpp != 14 && bpp != 16) return 0;
    if (w % 8) return 0;
    /* levels on the 14-bit scale */
    int black14 = bpp == 16 ? black >> 2 : bpp == 12 ? black << 2 : bpp == 10 ? black << 4 : black;
    int white14 = bpp == 16 ? white >> 2 : bpp == 12 ? white << 2 : bpp == 10 ? white << 4 : white;
    int needs_gain = mlpe_needs_gain(black14, white14);
    mlpe.gain_x100 = needs_gain ? (MLPE_REF_WHITE - black14) * 100 / (white14 - black14) : 100;
    if (needs_gain && (black14 != mlpe_gain_black || white14 != mlpe_gain_white))
    {
        /* new levels: check the hardware gain again */
        mlpe_gain_state = 0; mlpe_gain_method = 0;
        mlpe_gain_black = black14; mlpe_gain_white = white14;
    }
    /* MLP5d: hardware gain (tables) when it was verified for these levels */
    int hw_gain = needs_gain && mlpe_gain_state == 1;
    mlpe_set_tables(hw_gain ? mlpe_gain_method : 0, mlpe.gain_x100 * 10);
    if (hw_gain && bpp != 16)
    {
        /* frames decoded straight to 14-bit: same fast path as every other clip */
        mlpe.gain_applied = 2;
    }
    if (needs_gain && bpp == 16 && mlpe_gain_state == 0)
    {
        const uint16_t *l = mlpe_get_lut(black14, white14);
        if (l && w <= 4096 && h <= 3000)
        {
            uint64_t tc = get_us_clock();
            int ok = mlpe_check_gain(frame, w, h, black14, white14, l);
            mlpe.t_job = mlpe.t_total = (uint32_t)(get_us_clock() - tc);
            mlpe.t_pack = 0;
            mlpe.gain_applied = 1;
            mlpe.last_ok = ok;
            if (ok) return 1;
        }
    }
    const uint16_t *lut = (bpp == 16 && !hw_gain) ? mlpe_get_lut(black14, white14) : NULL;
    if (!(hw_gain && bpp != 16)) mlpe.gain_applied = (lut != NULL);
    /* MLP4g: every bit depth in place (no CPU copy), unless it needs the level LUT
     * or its in-place mode failed before; then the padded 14-bit copy (12/16 only) */
    int direct = (!lut && !(mlpe.bad_direct & (1 << bpp))) ? bpp : 0;
    if (hw_gain && bpp == 16) direct = 0;    /* the few 16-bit frames before the reader switches to 14-bit */
    if (!direct && bpp == 10) return 0;

    /* MLP5c: level LUT on 16-bit frames: half size picture (see mlpe_fill_input_dec2) */
    int dec = (lut && bpp == 16 && (((uintptr_t) frame) & 3) == 0 && w >= 256 && h >= 128) ? 2 : 1;
    int gw = dec == 2 ? (w / 2) & ~7 : w;
    int gh = dec == 2 ? (h / 2) & ~1 : h;
    if (!mlpe_setup_geometry(gw, gh, direct)) return 0;
    mlpe.dec = dec;

    uint64_t t0 = get_us_clock();
    if (direct)
    {
        /* 14-bit: no copy. Rd1 starts at row 1 (the engine wants a green/blue row first)
         * and column 8 (keeps the address 4-byte aligned: 14 + odd row pitch).
         * It reads past the right edge and the last row; those output pixels are not shown. */
        int row = w * bpp / 8;
        mlpe.args[MLPE_A_RD1_ADDR] = (uint32_t) UNCACHEABLE(frame);
        mlpe.args[MLPE_A_RD1_OFF]  = row + ((row & 3) ? bpp : 0);   /* + 8 px keeps 4-byte alignment */
    }
    else if (dec == 2)
    {
        mlpe_fill_input_dec2(frame, gw, gh, w, lut);
    }
    else if (!mlpe_fill_input(frame, w, h, bpp, lut))
    {
        return 0;
    }
    mlpe.t_pack = (uint32_t)(get_us_clock() - t0);

    /* MLP7b: the engine's filters need input around each output pixel: a strip of
     * 288 output px reads 336..360 input px, a band of 432 rows reads 458 rows.
     * The last output columns and rows therefore come from beyond the clip (the next
     * row's start, or whatever follows the frame): magenta edges. Show only the part
     * made from real pixels; in place, Rd1 also starts 1 row and maybe 8 px in. */
    {
        int col0 = 0;
        if (direct)
        {
            int row = gw * direct / 8;
            col0 = (row & 3) ? 8 : 0;
        }
        mlpe.valid_w = MAX(gw - col0 - (MLPE_TILE_IN_XB * 8 / 14 - 288), 64) & ~1;
        mlpe.valid_h = MAX(gh - 1 - (MLPE_TILE_IN_ROWS - MLPE_TILE_OUT_ROWS), 32) & ~1;
    }

    int ok = mlpe_run_job();
    mlpe.t_total = (uint32_t)(get_us_clock() - t0);
    mlpe.last_ok = ok;
    if (!ok)
    {
        if (direct && direct != 14)
        {
            /* this in-place mode does not work: use the copy path for this bit depth from now on */
            mlpe.bad_direct |= 1 << direct;
            mlpe_free_geometry();
        }
        else if (++mlpe_timeouts >= 3)
        {
            /* three in a row: give up for this clip (tried again on the next one) */
            mlpe_disable("engine job timed out");
        }
    }
    else
    {
        mlpe_timeouts = 0;
    }
    return ok;
}

#endif
