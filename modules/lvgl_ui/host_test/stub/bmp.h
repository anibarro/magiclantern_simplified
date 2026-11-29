// host_test stub: just enough of src/bmp.h for the lvgl_ui module
#ifndef _bmp_h_
#define _bmp_h_

#include <stdint.h>

#define BMPPITCH 960
#define COLOR_BLACK 2
#define ICON_ML_SUBMENU -100

uint8_t *bmp_vram(void);
uint8_t *bmp_vram_real(void);
uint8_t *bmp_vram_idle(void);

#endif
