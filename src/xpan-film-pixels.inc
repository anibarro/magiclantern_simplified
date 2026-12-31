/* XPan Film grain, the pixel loop: no camera calls, so
 * build_tools/xpan_grain_test.c checks it on the host and, as the camera
 * compiles it, in an ARM emulator.
 *
 * Image: rows of words U Y0 V Y1. Each luma byte y becomes
 *     clamp(y + ((texel * amp[y]) >> 8), 0, 255)
 * and chroma stays. Same result as the first version, which is kept in the
 * test as the reference. What makes it faster on the EOS M, where the image
 * is in uncached memory:
 *   - 8 words per memory access (one burst), not one;
 *   - y*256 + texel*amp in one multiply-accumulate, the new byte is bits
 *     8-15; the clamp is one test per word, as it is hardly ever needed;
 *   - the texture repeats its first 64 columns at the end of each row, so
 *     no position has to be wrapped. */
#define FILM_TEX 512u
#define FILM_BLOCK 64u                       /* pixels with one texture offset */
#define FILM_STRIDE (FILM_TEX+FILM_BLOCK)

/* The texture's rows, FILM_STRIDE apart: repeat the first columns. */
static void film_tex_wrap(int8_t *tex)
{
    for (unsigned y=0;y<FILM_TEX;y++) memcpy(tex+y*FILM_STRIDE+FILM_TEX,tex+y*FILM_STRIDE,FILM_BLOCK);
}
/* One block of a row: FILM_BLOCK pixels, in place. */
#if defined(__arm__) && !defined(__thumb__) && defined(__ARM_FEATURE_DSP)
/* 8 words at a time in r3-r10; r1 texture, r2 amp. Per word: r12 and lr
 * become y*256 + texel*amp of its two pixels; n numbers the labels. */
#define FILM_WORD(w,n) \
    "and r12," w ",#0xff00\n\t" \
    "ldr r0,[r2,r12,lsr #6]\n\t" \
    "ldrsb r11,[r1],#1\n\t" \
    "mov lr," w ",lsr #24\n\t" \
    "smlabb r12,r11,r0,r12\n\t" \
    "ldr r0,[r2,lr,lsl #2]\n\t" \
    "ldrsb r11,[r1],#1\n\t" \
    "bic " w "," w ",#0xff00\n\t" \
    "bic " w "," w ",#0xff000000\n\t" \
    "smulbb r0,r11,r0\n\t" \
    "add lr,r0,lr,lsl #8\n\t" \
    "orr r0,r12,lr\n\t" \
    "cmp r0,#0x10000\n\t" \
    "bhs 2" n "f\n" \
    "1" n ": and r12,r12,#0xff00\n\t" \
    "and lr,lr,#0xff00\n\t" \
    "orr " w "," w ",r12\n\t" \
    "orr " w "," w ",lr,lsl #16\n\t"
/* Outside 0..255 (rare): clamp both, go back. */
#define FILM_CLAMP(n) \
    "2" n ": cmp r12,#0\n\tmovlt r12,#0\n\tcmp r12,#0x10000\n\tmovge r12,#0xff00\n\t" \
    "cmp lr,#0\n\tmovlt lr,#0\n\tcmp lr,#0x10000\n\tmovge lr,#0xff00\n\tb 1" n "b\n"
static void __attribute__((naked,noinline)) film_block(uint32_t *row, const int8_t *tex, const int32_t *amp)
{
    __asm__ __volatile__(
        "push {r4-r11,lr}\n\t"
        "add r3,r1,#64\n\t"                 /* FILM_BLOCK */
        "push {r0,r3}\n"
        "3: ldmia r0,{r3-r10}\n\t"
        FILM_WORD("r3","0") FILM_WORD("r4","1") FILM_WORD("r5","2") FILM_WORD("r6","3")
        FILM_WORD("r7","4") FILM_WORD("r8","5") FILM_WORD("r9","6") FILM_WORD("r10","7")
        "ldmia sp,{r0,r11}\n\t"
        "stmia r0!,{r3-r10}\n\t"
        "str r0,[sp]\n\t"
        "cmp r1,r11\n\t"
        "blo 3b\n\t"
        "add sp,sp,#8\n\t"
        "pop {r4-r11,pc}\n"
        FILM_CLAMP("0") FILM_CLAMP("1") FILM_CLAMP("2") FILM_CLAMP("3")
        FILM_CLAMP("4") FILM_CLAMP("5") FILM_CLAMP("6") FILM_CLAMP("7"));
}
#else
static void film_block(uint32_t *row, const int8_t *tex, const int32_t *amp)
{
    for (unsigned i=0;i<FILM_BLOCK/2u;i++) {
        const uint32_t w=row[i];
        int a=(int)(w&0xff00u), b=(int)((w>>16)&0xff00u);
        a+=tex[2*i]*amp[a>>8]; b+=tex[2*i+1]*amp[b>>8];
        a=a<0 ? 0 : a>0xffff ? 0xff00 : a;
        b=b<0 ? 0 : b>0xffff ? 0xff00 : b;
        row[i]=(w&0x00ff00ffu)|((uint32_t)a&0xff00u)|(((uint32_t)b&0xff00u)<<16);
    }
}
#endif
/* Row y of the image (width a multiple of FILM_BLOCK). Every 64 x 128 block
 * has its own place in the texture, from the photo's seed. */
static void film_row(uint32_t *row, unsigned width, unsigned y, const int8_t *tex, const int32_t *amp, unsigned seed)
{
    const unsigned by=y>>7;
    for (unsigned bx=0;bx<width/FILM_BLOCK;bx++,row+=FILM_BLOCK/2u) {
        uint32_t h=(bx*0x9e3779b1u)^(by*0x85ebca77u)^seed; h^=h>>15; h*=0x2c1b3c6du; h^=h>>12;
        film_block(row,tex+((y+(h>>9))&(FILM_TEX-1u))*FILM_STRIDE+((h+bx*FILM_BLOCK)&(FILM_TEX-1u)),amp);
    }
}
