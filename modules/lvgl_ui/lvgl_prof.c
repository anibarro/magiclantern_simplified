/**
 * Where the render time goes, for a profiling build (LVGL_UI_PROFILE=y).
 *
 * The Makefile links with --wrap=<function> for the LVGL functions
 * below, so their calls come here first; we time the real one.  Times
 * are inclusive: a fill or a label includes the blends it does, and
 * the blends include our palette blend hook.  No LVGL patch.
 *
 * The wrappers take and pass on five pointer-sized arguments and a
 * pointer result, which fits every function here whatever its real
 * signature (all take at most 5 arguments, none of them wider than a
 * pointer).  On ARM the fifth comes from the caller's stack.
 */

#include <dryos.h>
#include <timer.h>
#include <tasks.h>
#include <tskmon.h>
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
    [PROF_GLYPH]  = { "glyph pixels" },
    [PROF_LAYOUT] = { "layout" },
    [PROF_INFO]   = { "ml info" },
    [PROF_LINES]  = { "text lines" },
    [PROF_PORT_INIT] = { "port init" },
    [PROF_BUILD]  = { "build ui" },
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

// Our frame times are wall clock: they include whatever other tasks
// (Canon's LiveView, GUI...) and interrupts run meanwhile.  The bench
// below saw the same loop take 4x longer at some moments, so we measure
// it: ML's task monitor (CONFIG_TSKMON, on by default) adds up each
// task's run time at every task switch.  Every slice another task runs
// between our frame start and end is complete in that window, so its
// sum is the time taken from us.  tskmon_update_loads() reads and
// clears the counters (it also feeds ML's "Show tasks", which is then
// off, as this is a debug build).
#define STEAL_TASKS TSKMON_MAX_TASKS
static taskload_t steal_loads[STEAL_TASKS];
static uint32_t steal_kind_us[PROF_FRAME_KINDS];
static uint32_t steal_task_us[STEAL_TASKS];

void lvgl_prof_frame_start(void)
{
    tskmon_update_loads(steal_loads); // clears
}

void lvgl_prof_frame_end(int kind)
{
    tskmon_update_loads(steal_loads);
    // as tskmon indexes them
    uint32_t self = get_current_task_id() & 0xFF;
    self = self < STEAL_TASKS ? self : STEAL_TASKS - 1;
    for (int i = 0; i < STEAL_TASKS; i++)
    {
        if (i == (int)self)
            continue;
        steal_kind_us[kind] += steal_loads[i].microseconds;
        steal_task_us[i] += steal_loads[i].microseconds;
    }
}

static int format_steal(char *buf, int size)
{
    static const char *kinds[PROF_FRAME_KINDS] = { "full", "update", "anim" };
    int len = snprintf(buf, size, " others in our frames:");
    for (int k = 0; k < PROF_FRAME_KINDS && len < size; k++)
    {
        len += snprintf(buf + len, size - len, " %s %d us", kinds[k], (int)steal_kind_us[k]);
        steal_kind_us[k] = 0;
    }
    // the 4 tasks that took most
    for (int n = 0; n < 4 && len < size; n++)
    {
        int top = -1;
        for (int i = 0; i < STEAL_TASKS; i++)
        {
            if (steal_task_us[i] && (top < 0 || steal_task_us[i] > steal_task_us[top]))
                top = i;
        }
        if (top < 0)
            break;
        len += snprintf(buf + len, size - len, ", %s %d us",
                        get_task_name_from_id(top), (int)steal_task_us[top]);
        steal_task_us[top] = 0;
    }
    for (int i = 0; i < STEAL_TASKS; i++)
        steal_task_us[i] = 0;
    len = MIN(len, size - 1);
    return len + snprintf(buf + len, size - len, ";");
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
    if (len < size)
        len += format_steal(buf + len, size - len);
    return len < size ? len : size - 1;
}

// Basic costs on this cam, once: is it the CPU, our code's memory, or
// the BMP buffer?  Everything in LVGL ran uniformly slow on EOS M.
// bmp: a buffer we may scribble on (Canon's idle BMP buffer, before
// the first full frame), or NULL.
#define BENCH_BYTES (32 * 1024)

static uint32_t __attribute__((noinline)) bench_alu(uint32_t n)
{
    volatile uint32_t acc = 1;
    uint32_t a = acc;
    for (uint32_t i = 0; i < n; i++)
        a = a * 3 + i;
    acc = a;
    return acc;
}

static void __attribute__((noinline)) bench_rmw(volatile uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        p[i] = p[i] + 1;
}

#ifdef __ARM__
// The same loop as ARM code: Thumb vs ARM instruction fetch
static uint32_t __attribute__((noinline, target("arm"))) bench_alu_arm(uint32_t n)
{
    volatile uint32_t acc = 1;
    uint32_t a = acc;
    for (uint32_t i = 0; i < n; i++)
        a = a * 3 + i;
    acc = a;
    return acc;
}

// ARM946 (Digic 4 / 5) memory protection: CP15 control, the cacheable
// and bufferable bits per region, and the 8 regions (base, size,
// enable).  Only readable from ARM code.
static void __attribute__((noinline, target("arm"))) read_mpu(uint32_t r[12])
{
    asm volatile ("mrc p15, 0, %0, c1, c0, 0" : "=r"(r[0])); // control: bit 2 D, 12 I cache
    asm volatile ("mrc p15, 0, %0, c2, c0, 0" : "=r"(r[1])); // data cacheable, bit per region
    asm volatile ("mrc p15, 0, %0, c2, c0, 1" : "=r"(r[2])); // instruction cacheable
    asm volatile ("mrc p15, 0, %0, c3, c0, 0" : "=r"(r[3])); // data bufferable (write back)
    asm volatile ("mrc p15, 0, %0, c6, c0, 0" : "=r"(r[4]));
    asm volatile ("mrc p15, 0, %0, c6, c1, 0" : "=r"(r[5]));
    asm volatile ("mrc p15, 0, %0, c6, c2, 0" : "=r"(r[6]));
    asm volatile ("mrc p15, 0, %0, c6, c3, 0" : "=r"(r[7]));
    asm volatile ("mrc p15, 0, %0, c6, c4, 0" : "=r"(r[8]));
    asm volatile ("mrc p15, 0, %0, c6, c5, 0" : "=r"(r[9]));
    asm volatile ("mrc p15, 0, %0, c6, c6, 0" : "=r"(r[10]));
    asm volatile ("mrc p15, 0, %0, c6, c7, 0" : "=r"(r[11]));
}
#endif

static uint32_t bench_us(void)
{
    return (uint32_t)get_us_clock();
}

int lvgl_prof_bench(char *buf, int size, uint8_t *bmp)
{
    uint8_t *heap = malloc(BENCH_BYTES);
    if (heap == NULL)
        return 0;
    uint32_t t[8];
    t[0] = bench_us();
    bench_alu(100000);
    t[1] = bench_us();
    bench_rmw(heap, BENCH_BYTES);
    t[2] = bench_us();
    memset(heap, 0, BENCH_BYTES);
    t[3] = bench_us();
    for (int i = 0; i < 1000; i++)
        bench_us();
    t[4] = bench_us();
    if (bmp)
    {
        bench_rmw(bmp, BENCH_BYTES);
        t[5] = bench_us();
        memset(bmp, 0, BENCH_BYTES);
        t[6] = bench_us();
    }
    else
        t[6] = t[5] = t[4];
    uint32_t t_arm = 0;
    uint32_t mpu[12] = { 0 };
#ifdef __ARM__
    t[7] = bench_us();
    bench_alu_arm(100000);
    t_arm = bench_us() - t[7];
    read_mpu(mpu);
#endif
    free(heap);
    int len = snprintf(buf, size,
                       " bench (us): alu 100k %d (arm %d), heap rmw 32k %d, heap memset 32k %d, 1000 clock reads %d, bmp rmw 32k %d, bmp memset 32k %d, heap %x, code %x;",
                       (int)(t[1] - t[0]), (int)t_arm, (int)(t[2] - t[1]), (int)(t[3] - t[2]),
                       (int)(t[4] - t[3]), (int)(t[5] - t[4]), (int)(t[6] - t[5]),
                       (int)(uintptr_t)heap, (int)(uintptr_t)&bench_alu);
    len = MIN(len, size - 1);
    len += snprintf(buf + len, size - len,
                    " mpu: ctrl %x dcache %x icache %x wbuf %x regions %x %x %x %x %x %x %x %x;",
                    (int)mpu[0], (int)mpu[1], (int)mpu[2], (int)mpu[3],
                    (int)mpu[4], (int)mpu[5], (int)mpu[6], (int)mpu[7],
                    (int)mpu[8], (int)mpu[9], (int)mpu[10], (int)mpu[11]);
    return MIN(len, size - 1);
}

#define PROF_WRAP(what, name) \
    void *__real_##name(void *a, void *b, void *c, void *d, void *e); \
    void *__wrap_##name(void *a, void *b, void *c, void *d, void *e) \
    { \
        uint32_t t0 = lvgl_prof_start(what); \
        void *r = __real_##name(a, b, c, d, e); \
        lvgl_prof_end(what, t0); \
        return r; \
    }

PROF_WRAP(PROF_FILL, lv_draw_sw_fill)
PROF_WRAP(PROF_BORDER, lv_draw_sw_border)
// PROF_LABEL: timed in lvgl_font.c, which wraps lv_draw_sw_label
PROF_WRAP(PROF_BLEND, lv_draw_sw_blend)
PROF_WRAP(PROF_HOOK, lvgl_port_l8_blend)
// PROF_GLYPH: timed in lvgl_font.c, our glyph drawing
PROF_WRAP(PROF_LAYOUT, lv_obj_update_layout)
PROF_WRAP(PROF_LINES, lv_text_get_next_line)
