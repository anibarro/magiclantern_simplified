/**
 * Where the render time goes, for a profiling build (LVGL_UI_PROFILE=y).
 *
 * The Makefile links with --wrap=<function> for the LVGL functions
 * below, so their calls come here first; we time the real one.  Times
 * are inclusive: a fill or a label includes the blends it does, and
 * the blends include our palette blend hook.  No LVGL patch.
 *
 * The wrappers take and pass on four pointer-sized arguments and a
 * pointer result: on ARM (and the 64 bit host) the first arguments and
 * the result are in registers, so this fits every function here,
 * whatever its real signature (all take at most 3 arguments).
 */

#include <dryos.h>
#include <timer.h>
#include "lvgl_prof.h"

static struct
{
    const char *name;
    uint32_t calls;
    uint32_t us;
    int depth; // only the outermost of nested calls counts (layout)
} prof[] = {
    [PROF_FILL]   = { "fill" },
    [PROF_BORDER] = { "border" },
    [PROF_LABEL]  = { "label" },
    [PROF_BLEND]  = { "blend" },
    [PROF_HOOK]   = { "l8 hook" },
    [PROF_GLYPH]  = { "glyph" },
    [PROF_LAYOUT] = { "layout" },
    [PROF_INFO]   = { "ml info" },
};

uint32_t lvgl_prof_start(int what)
{
    return prof[what].depth++ ? 0 : (uint32_t)get_us_clock();
}

void lvgl_prof_end(int what, uint32_t t0)
{
    if (--prof[what].depth)
        return;
    prof[what].calls++;
    prof[what].us += (uint32_t)get_us_clock() - t0;
}

int lvgl_prof_format(char *buf, int size)
{
    int len = snprintf(buf, size, " prof:");
    for (int i = 0; i < PROF_COUNT && len < size; i++)
    {
        len += snprintf(buf + len, size - len, " %s %d x %d us;",
                        prof[i].name, (int)prof[i].calls, (int)prof[i].us);
        prof[i].calls = prof[i].us = 0;
    }
    return len < size ? len : size - 1;
}

#define PROF_WRAP(what, name) \
    void *__real_##name(void *a, void *b, void *c, void *d); \
    void *__wrap_##name(void *a, void *b, void *c, void *d) \
    { \
        uint32_t t0 = lvgl_prof_start(what); \
        void *r = __real_##name(a, b, c, d); \
        lvgl_prof_end(what, t0); \
        return r; \
    }

PROF_WRAP(PROF_FILL, lv_draw_sw_fill)
PROF_WRAP(PROF_BORDER, lv_draw_sw_border)
PROF_WRAP(PROF_LABEL, lv_draw_sw_label)
PROF_WRAP(PROF_BLEND, lv_draw_sw_blend)
PROF_WRAP(PROF_HOOK, lvgl_port_l8_blend)
PROF_WRAP(PROF_GLYPH, lv_font_get_bitmap_fmt_txt)
PROF_WRAP(PROF_LAYOUT, lv_obj_update_layout)
