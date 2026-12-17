/* Host test for modules/raw_video/mlv_play/mlp_render.h
 * - packed 10/12/14-bit extraction against a bit-by-bit reference
 * - 14-bit extraction against the core's struct raw_pixblock layout
 * - rendered UYVY words against a straightforward reference renderer
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../../modules/raw_video/mlv_play/mlp_render.h"

/* core layout, copied from src/raw.h for the cross-check */
struct raw_pixblock
{
    unsigned int b_hi: 2;
    unsigned int a: 14;
    unsigned int c_hi: 4;
    unsigned int b_lo: 12;
    unsigned int d_hi: 6;
    unsigned int c_lo: 10;
    unsigned int e_hi: 8;
    unsigned int d_lo: 8;
    unsigned int f_hi: 10;
    unsigned int e_lo: 6;
    unsigned int g_hi: 12;
    unsigned int f_lo: 4;
    unsigned int h: 14;
    unsigned int g_lo: 2;
} __attribute__((packed,aligned(2)));

static int core_get14(void *buf, int pitch, int x, int y)
{
    struct raw_pixblock *p = (void *)((char *)buf + y * pitch + (x / 8) * 14);
    switch (x % 8) {
        case 0: return p->a;
        case 1: return p->b_lo | (p->b_hi << 12);
        case 2: return p->c_lo | (p->c_hi << 10);
        case 3: return p->d_lo | (p->d_hi << 8);
        case 4: return p->e_lo | (p->e_hi << 6);
        case 5: return p->f_lo | (p->f_hi << 4);
        case 6: return p->g_lo | (p->g_hi << 2);
        case 7: return p->h;
    }
    return 0;
}

/* ML packing: MSB-first bit stream over little-endian 16-bit words */
static void pack(uint16_t *words, const uint32_t *px, int n, int bpp)
{
    for (int i = 0; i < n; i++)
        for (int b = 0; b < bpp; b++)
        {
            int bit = (px[i] >> (bpp - 1 - b)) & 1;
            int pos = i * bpp + b;
            if (bit) words[pos >> 4] |= (uint16_t)(1u << (15 - (pos & 15)));
        }
}

static uint32_t rnd_state = 12345;
static uint32_t rnd(void) { rnd_state = rnd_state * 1103515245u + 12345u; return rnd_state >> 8; }

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 20) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static uint32_t ref_word(const uint32_t *img, int xres, int yr, int xr, int bpp_val_shift,
                         const struct mlp_lut *lut, int gray)
{
    (void) bpp_val_shift;
    uint32_t r  = img[yr * xres + xr];
    uint32_t g1 = img[yr * xres + xr + 1];
    uint32_t g2 = img[(yr + 1) * xres + xr];
    uint32_t b  = img[(yr + 1) * xres + xr + 1];
    if (gray) return mlp_gray(lut->g[g1 >> lut->shift]);
    return mlp_uyvy(lut->rb[r >> lut->shift], lut->g[((g1 + g2) / 2) >> lut->shift], lut->rb[b >> lut->shift]);
}

static void test_format(int bpp, int xres, int yres)
{
    int n = xres * yres;
    uint32_t *img = malloc(n * sizeof(uint32_t));
    uint32_t max = (bpp == 32) ? 0xFFFFFFFF : (1u << bpp) - 1;
    for (int i = 0; i < n; i++) img[i] = rnd() & max;

    int row_bytes = mlp_row_bytes(xres, bpp);
    uint8_t *buf = calloc(row_bytes * yres + 64, 1);
    for (int y = 0; y < yres; y++)
    {
        if (bpp == 16)
            for (int x = 0; x < xres; x++) ((uint16_t *)(buf + y * row_bytes))[x] = img[y * xres + x];
        else
            pack((uint16_t *)(buf + y * row_bytes), &img[y * xres], xres, bpp);
    }

    /* single pixel extraction */
    if (bpp != 16)
    {
        uint32_t mask = (1u << bpp) - 1;
        for (int y = 0; y < yres; y++)
            for (int x = 0; x < xres; x++)
            {
                uint32_t b0 = x * bpp;
                uint32_t v = mlp_px_packed((uint16_t *)(buf + y * row_bytes), b0 >> 4, 32 - (b0 & 15) - bpp, mask);
                CHECK(v == img[y * xres + x], "bpp %d px %d,%d got %u want %u", bpp, x, y, v, img[y * xres + x]);
                if (bpp == 14)
                {
                    int c = core_get14(buf, row_bytes, x, y);
                    CHECK((uint32_t) c == v, "core layout 14-bit px %d,%d core %d mlp %u", x, y, c, v);
                }
            }
    }

    /* full render: 720-wide display, arbitrary scale with out-of-range columns */
    struct mlp_lut *lut = calloc(1, sizeof(*lut));
    int black = (bpp == 16) ? 2048 << 2 : 2048 >> (14 - bpp);
    int white = (bpp == 16) ? 15000 << 2 : 15000 >> (14 - bpp);
    if (bpp == 16) { black = 2048 << 2; white = 15000 << 2; }
    CHECK(mlp_lut_update(lut, bpp, black, white, log2f) == 1, "lut build");
    CHECK(mlp_lut_update(lut, bpp, black, white, log2f) == 0, "lut cached");
    CHECK(lut->g[(white >> lut->shift)] >= 250, "white is bright (%d)", lut->g[(white >> lut->shift)]);
    CHECK(lut->g[(black >> lut->shift)] == 0, "black is black");

    int words = 360;
    int raw_x[360];
    for (int k = 0; k < words; k++) raw_x[k] = (k * 2 * xres) / 700 - 8; /* some <0 and >xres-2 */
    struct mlp_col cols[360];
    mlp_cols_build(cols, raw_x, words, xres, bpp);

    for (int gray = 0; gray < 2; gray++)
        for (int yr = 0; yr + 1 < yres; yr += 2)
        {
            uint32_t out[360];
            mlp_render_line(out, (uint16_t *)(buf + yr * row_bytes), (uint16_t *)(buf + (yr + 1) * row_bytes),
                            cols, words, bpp, lut, gray);
            for (int k = 0; k < words; k++)
            {
                int xr = raw_x[k];
                uint32_t want = (xr < 0 || xr > xres - 2) ? 0 : ref_word(img, xres, yr, xr & ~1, 0, lut, gray);
                CHECK(out[k] == want, "bpp %d gray %d row %d word %d got %08x want %08x", bpp, gray, yr, k, out[k], want);
            }
        }

    printf("bpp %2d %dx%d ok\n", bpp, xres, yres);
    free(img); free(buf); free(lut);
}

static void test_yuv(void)
{
    /* gray input gives U = V = 0 (DIGIC 4/5 signed packing) */
    for (int v = 0; v < 256; v++)
    {
        uint32_t w = mlp_uyvy(v, v, v);
        int y = (w >> 8) & 0xFF;
        int u = (int8_t)(w & 0xFF), vv = (int8_t)((w >> 16) & 0xFF);
        CHECK(((w >> 24) & 0xFF) == (uint32_t) y, "Y twice");
        CHECK(abs(y - v) <= 1 && abs(u) <= 1 && abs(vv) <= 1, "gray %d -> y %d u %d v %d", v, y, u, vv);
    }
    uint32_t red = mlp_uyvy(255, 0, 0);
    CHECK((int8_t)((red >> 16) & 0xFF) > 100, "red has V > 0");
    uint32_t blue = mlp_uyvy(0, 0, 255);
    CHECK((int8_t)(blue & 0xFF) > 100, "blue has U > 0");
}

int main(void)
{
    test_yuv();
    int sizes[][2] = { {1736, 16}, {1280, 12}, {2520, 10}, {64, 6} };
    int bpps[] = { 10, 12, 14, 16 };
    for (unsigned b = 0; b < 4; b++)
        for (unsigned s = 0; s < 4; s++)
            test_format(bpps[b], sizes[s][0], sizes[s][1]);
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("all ok\n");
    return 0;
}
