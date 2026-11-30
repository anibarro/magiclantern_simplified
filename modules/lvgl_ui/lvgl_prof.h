/**
 * Render time profile, see lvgl_prof.c.  Without LVGL_UI_PROFILE the
 * macros compile to nothing.
 */

#ifndef _lvgl_prof_h_
#define _lvgl_prof_h_

#include <stdint.h>

enum
{
    PROF_FILL, PROF_BORDER, PROF_LABEL, PROF_BLEND, PROF_HOOK,
    PROF_GLYPH, PROF_LAYOUT, PROF_INFO, PROF_COUNT
};

#ifdef LVGL_UI_PROFILE
uint32_t lvgl_prof_start(int what);
void lvgl_prof_end(int what, uint32_t t0);
// Appends the counters since the last call to buf, and clears them
int lvgl_prof_format(char *buf, int size);
// Times basic operations (CPU, heap, BMP buffer) into buf, once
int lvgl_prof_bench(char *buf, int size, uint8_t *bmp);
#define PROF_START(what) uint32_t prof_t0_##what = lvgl_prof_start(what)
#define PROF_END(what) lvgl_prof_end(what, prof_t0_##what)
#else
#define PROF_START(what) do { } while (0)
#define PROF_END(what) do { } while (0)
#endif

#endif // _lvgl_prof_h_
