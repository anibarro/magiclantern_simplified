/* src/xpan-halation.inc without its ARM assembly, for xpan_halation_test.c in
 * the emulator: both builds must give the same image. */
#define HAL_PLAIN
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#define MIN(a,b) ((a)<(b) ? (a):(b))
#include "../src/xpan-halation.inc"
void plain_run(uint32_t *img, unsigned width, unsigned rows, int pct, int mono);
void plain_run(uint32_t *img, unsigned width, unsigned rows, int pct, int mono)
{
    static struct hal_tables t;
    static uint32_t acc[HAL_STRIDE*HAL_MH/2], tail[HAL_TSTRIDE*HAL_TH/2];
    static struct hal_node r[HAL_NODES];
    static struct hal_job j;
    j.acc=(uint16_t *)acc; j.tail=(uint16_t *)tail; j.t=&t;
    hal_tables_init(&t);
    hal_set_strength(&j,pct,mono);
    if (hal_fits(width,rows)) hal_run(&j,img,width,rows,r);
}
