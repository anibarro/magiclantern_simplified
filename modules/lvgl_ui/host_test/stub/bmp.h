// host_test stub: just enough of src/bmp.h for the lvgl_ui module
#ifndef _bmp_h_
#define _bmp_h_

#include <stdint.h>

#define BMPPITCH 960
#define COLOR_BLACK 2
#define ICON_ML_SUBMENU -100

// ML font symbol codes, as in src/bmp.h (a few, for the test menus)
#define SYM_DEGREE      "\x83"
#define SYM_MICRO       "\x84"
#define SYM_TIMES       "\x88"
#define SYM_PLUSMINUS   "\x85"
#define SYM_INFTY       "\x8B"
#define SYM_COPYRIGHT   "\x8D"
#define SYM_THIN_FBOX   "\x91"
#define SYM_WARNING     "\x8C"

uint8_t *bmp_vram(void);
uint8_t *bmp_vram_real(void);
uint8_t *bmp_vram_idle(void);

// The host test's buffer is exactly 720 x 480 (no HDMI margins)
#define BMP_W_PLUS   720
#define BMP_W_MINUS  0
#define BMP_H_PLUS   480
#define BMP_H_MINUS  0

// Fontspecs and the glyph backend API, as in src/bmp.h
#define COLOR_WHITE  1
#define NO_BG_ERASE  0xFF
#define FONT(font,fg,bg) (((font) & 0xFFFF0000) | ((bg) & 0xFF) << 8 | ((fg) & 0xFF))
#define FONT_DYN(font_id,fg,bg) FONT((font_id)<<16,fg,bg)
#define FONT_ID(font) (((font) >> 16) & 0x7)
#define FONT_BG(font) (((font) & 0xFF00) >> 8)
#define FONT_FG(font) (((font) & 0x00FF) >> 0)
#define FONT_MONO_12  FONT_DYN(0, COLOR_WHITE, COLOR_BLACK)
#define FONT_MONO_20  FONT_DYN(1, COLOR_WHITE, COLOR_BLACK)
#define FONT_SANS_23  FONT_DYN(2, COLOR_WHITE, COLOR_BLACK)
#define FONT_SANS_28  FONT_DYN(3, COLOR_WHITE, COLOR_BLACK)
#define FONT_SANS_32  FONT_DYN(4, COLOR_WHITE, COLOR_BLACK)
#define SHADOW_MASK    0x00080000
#define SHADOW_FONT(fnt) ((fnt) | SHADOW_MASK)
#define FONT_CONDENSED 0x00100000

struct font_glyph_backend
{
    void (*draw_glyph)(void *data, int x, int y, int ch, int w, int h, uint32_t fontspec);
};
int font_set_glyph_backend(uint32_t fontspec, const struct font_glyph_backend *backend,
                           void *data, const uint8_t *widths);

#endif
