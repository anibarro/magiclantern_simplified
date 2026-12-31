/* Test of src/xpan-film-pixels.inc (Film grain): the same result as the
 * first version of the loop, bit for bit, on the host and, built for the
 * camera, in an emulator (xpan_halation_arm_test.py). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../src/xpan-film-pixels.inc"
#define COERCE(x,lo,hi) ((x)<(lo) ? (lo) : (x)>(hi) ? (hi) : (x))
#define WIDTH 5184u
#define ROWS 24u

/* --- the reference: do not optimize --- */
static int8_t ref_tex[FILM_TEX*FILM_TEX];
static int16_t ref_amp[256];
static void ref_row(uint32_t *row, unsigned y, unsigned seed)
{
    const unsigned by=y>>7;
    for (unsigned bx=0;bx<WIDTH/64u;bx++) {
        uint32_t h=(bx*0x9e3779b1u)^(by*0x85ebca77u)^seed; h^=h>>15; h*=0x2c1b3c6du; h^=h>>12;
        unsigned ox=h&(FILM_TEX-1),oy=(h>>9)&(FILM_TEX-1);
        const int8_t *tex=ref_tex+(((y+oy)&(FILM_TEX-1))*FILM_TEX);
        for (unsigned x=bx*64u;x<bx*64u+64u;x+=2) {
            uint32_t w=row[x>>1];                 /* U Y0 V Y1 */
            int y0=(w>>8)&255,y1=w>>24;
            y0+=(tex[(x+ox)&(FILM_TEX-1)]*ref_amp[y0])>>8;
            y1+=(tex[(x+1+ox)&(FILM_TEX-1)]*ref_amp[y1])>>8;
            y0=COERCE(y0,0,255); y1=COERCE(y1,0,255);
            row[x>>1]=(w&0x00ff00ffu)|((uint32_t)y0<<8)|((uint32_t)y1<<24);
        }
    }
}
static uint32_t seed=1;
static uint32_t rnd(void) { seed^=seed<<13; seed^=seed>>17; seed^=seed<<5; return seed; }
static int test(void)
{
    static uint32_t a[WIDTH/2u+16u], b[WIDTH/2u+16u];
    static int8_t tex[FILM_STRIDE*FILM_TEX];
    static int32_t amp[256];
    for (unsigned i=0;i<FILM_TEX*FILM_TEX;i++) {
        const uint32_t r=rnd();
        ref_tex[i]=(int8_t)((r&255u)<8u ? ((r&256u) ? 127:-127) : (int)((r>>9)&63u)+(int)((r>>15)&63u)-63);
        tex[i/FILM_TEX*FILM_STRIDE+i%FILM_TEX]=ref_tex[i];
    }
    film_tex_wrap(tex);
    /* the camera's strongest grain (96 at mid grey, 14 at the ends), flat maximum */
    for (unsigned pass=0;pass<3u;pass++) {
        for (int y=0;y<256;y++) amp[y]=ref_amp[y]=(int16_t)(pass==0 ? 14+82*4*y*(255-y)/65025 : pass==1 ? 256 : (int)(rnd()%512u));
        for (unsigned k=0;k<ROWS;k++) {
            const unsigned y=k*149u%3456u, photo=rnd();
            for (unsigned i=0;i<WIDTH/2u+16u;i++) a[i]=b[i]=(k%3u==0) ? rnd() : (k%3u==1) ? (rnd()&0x07ff07ffu) : (rnd()|0xf800f800u);
            film_row(a,WIDTH,y,tex,amp,photo);
            ref_row(b,y,photo);
            if (memcmp(a,b,sizeof(a))) return -1;
        }
    }
    return 0;
}
#ifdef __arm__
int arm_main(void) { return test(); }
#endif
int main(void)
{
    const int bad=test();
    printf(bad ? "FAIL: film grain is not the reference's result\n" : "ok: film grain as the reference, bit for bit\n");
    return bad ? 1:0;
}
