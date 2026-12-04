/* RAM guard: watch RAM that the 1100D firmware should not use.
 *
 * Test module for doc/1100D/MEMORY.md (T1).  With the core's DbgMgr
 * patch (boot-d45-am.c, ROM_DBGMGR_ARGS), 0x318000-0x3B0000 should be
 * free.  This module fills that range with a known pattern and checks
 * it every second; any change is logged, with the camera state, to
 * ML/LOGS/RAMGUARD.LOG.  ML puts nothing there yet.
 *
 * 1100D 1.0.5 only.
 */

#include <module.h>
#include <dryos.h>
#include <menu.h>
#include <propvalues.h>
#include <gui-common.h>
#include <fio-ml.h>
#include <string.h>

#define GUARD_START      0x318000   /* end of Canon's file system cache */
#define GUARD_FREE_END   0x350000   /* old DbgMgr buffer base */
#define GUARD_END        0x3B0000   /* new DbgMgr buffer base */
#define DBGMGR_SIZE      0x20000
#define DBGMGR_SPLIT     0x10000
#define KUWA             0x4157554B /* DbgMgr buffer magic */
#define PAGE             0x1000
#define BLOCK            0x4000     /* period of the power-on DRAM pattern */
#define NPAGES           ((GUARD_END - GUARD_START) / PAGE)
#define UNCACHED_PTR(a)  ((volatile uint32_t *)((a) | 0x40000000))
#define LOG_FILE         "ML/LOGS/RAMGUARD.LOG"

enum { PAGE_OFF, PAGE_GUARDED, PAGE_CHANGED };

static uint8_t page_state[NPAGES];
static int pages_guarded = 0;
static int pages_changed = 0;
static int pages_skipped = 0;
static int dbgmgr_moved = 0;
static int check_ms = 0;
static int started_ms = 0;

static void log_printf(const char *fmt, ...)
{
    char line[160];
    int s = (get_ms_clock() - started_ms) / 1000;
    int n = snprintf(line, sizeof(line), "%5d:%02d ", s / 60, s % 60);
    va_list ap;
    va_start(ap, fmt);
    n += vsnprintf(line + n, sizeof(line) - n, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(line) - 2)
        n = sizeof(line) - 2;
    line[n++] = '\n';

    FILE *f = FIO_CreateFileOrAppend(LOG_FILE);
    if (f)
    {
        FIO_WriteFile(f, line, n);
        FIO_CloseFile(f);
    }
}

static uint32_t pattern(uint32_t addr)
{
    return addr ^ 0xA55AC33C;
}

/* never written since power-on: the first and last 4 kB of each 16 kB
 * block read nearly all zero bytes (MEMORY.md section 2) */
static int block_untouched(uint32_t addr)
{
    volatile uint8_t *p = (volatile uint8_t *)UNCACHED_PTR(addr);
    int zeros_head = 0, zeros_tail = 0;
    for (int i = 0; i < 0x1000; i++)
    {
        zeros_head += (p[i] == 0);
        zeros_tail += (p[BLOCK - 0x1000 + i] == 0);
    }
    return zeros_head > 0x1000 * 9 / 10 && zeros_tail > 0x1000 * 9 / 10;
}

static const char *state_str(void)
{
    static char s[64];
    snprintf(s, sizeof(s), "lv=%d rec=%d play=%d movie=%d mode=%d gui=%d",
        lv, RECORDING, is_play_mode(), is_movie_mode(), shooting_mode, gui_state);
    return s;
}

static void check_dbgmgr(void)
{
    volatile uint32_t *new_hdr = UNCACHED_PTR(GUARD_END);
    volatile uint32_t *old_hdr = UNCACHED_PTR(GUARD_FREE_END);

    /* header: [0] magic, [3] size - split - 0x80, [0x12] split (FF1EC430) */
    dbgmgr_moved = new_hdr[0] == KUWA
                && new_hdr[3] == DBGMGR_SIZE - DBGMGR_SPLIT - 0x80
                && new_hdr[0x12] == DBGMGR_SPLIT;

    log_printf("DbgMgr at %X: %s (magic %08X, %X, %X); at %X: magic %08X, %X",
        GUARD_END, dbgmgr_moved ? "yes" : "NO",
        new_hdr[0], new_hdr[3], new_hdr[0x12],
        GUARD_FREE_END, old_hdr[0], old_hdr[3]);
}

static void guard_setup(void)
{
    /* 0x318000-0x350000: only blocks nobody wrote since power-on */
    for (uint32_t b = GUARD_START; b < GUARD_FREE_END; b += BLOCK)
    {
        if (!block_untouched(b))
        {
            log_printf("block %X already written before ML started: not guarded", b);
            pages_skipped += BLOCK / PAGE;
            continue;
        }
        for (uint32_t a = b; a < b + BLOCK; a += PAGE)
            page_state[(a - GUARD_START) / PAGE] = PAGE_GUARDED;
    }

    /* 0x350000-0x3B0000: Canon's old log buffer, free only if DbgMgr moved */
    if (dbgmgr_moved)
    {
        for (uint32_t a = GUARD_FREE_END; a < GUARD_END; a += PAGE)
            page_state[(a - GUARD_START) / PAGE] = PAGE_GUARDED;
    }

    for (int i = 0; i < NPAGES; i++)
    {
        if (page_state[i] != PAGE_GUARDED)
            continue;
        uint32_t a = GUARD_START + i * PAGE;
        volatile uint32_t *p = UNCACHED_PTR(a);
        for (int w = 0; w < PAGE / 4; w++)
            p[w] = pattern(a + w * 4);
        pages_guarded++;
    }

    log_printf("guarding %d kB (%d pages skipped); %s",
        pages_guarded * PAGE / 1024, pages_skipped, state_str());
}

static void guard_check(void)
{
    for (int i = 0; i < NPAGES; i++)
    {
        if (page_state[i] != PAGE_GUARDED)
            continue;
        uint32_t a = GUARD_START + i * PAGE;
        volatile uint32_t *p = UNCACHED_PTR(a);
        for (int w = 0; w < PAGE / 4; w++)
        {
            uint32_t v = p[w];
            if (v != pattern(a + w * 4))
            {
                page_state[i] = PAGE_CHANGED;
                pages_changed++;
                log_printf("CHANGED page %X: %08X = %08X; %s",
                    a, a + w * 4, v, state_str());
                break;
            }
        }
    }
}

static void ramguard_task(void)
{
    /* let Canon's start-up settle before looking */
    msleep(5000);
    started_ms = get_ms_clock();

    log_printf("ramguard start; %s", state_str());
    check_dbgmgr();
    guard_setup();

    char last_state[64] = "";
    int last_alive = 0;

    while (1)
    {
        msleep(1000);

        int t0 = get_ms_clock();
        guard_check();
        check_ms = get_ms_clock() - t0;

        /* record what the camera did, so the log says what was covered */
        const char *st = state_str();
        int now = get_ms_clock();
        if (strcmp(st, last_state) != 0 || now - last_alive > 10 * 60 * 1000)
        {
            log_printf("%s; changed %d pages; check %d ms", st, pages_changed, check_ms);
            snprintf(last_state, sizeof(last_state), "%s", st);
            last_alive = now;
        }
    }
}

static MENU_UPDATE_FUNC(ramguard_update)
{
    MENU_SET_VALUE("%d kB, %d changed", pages_guarded * PAGE / 1024, pages_changed);
    MENU_SET_WARNING(pages_changed ? MENU_WARN_ADVICE : MENU_WARN_INFO,
        "DbgMgr moved: %s. Check takes %d ms. Log: " LOG_FILE,
        dbgmgr_moved ? "yes" : "NO", check_ms);
}

static struct menu_entry ramguard_menu[] =
{
    {
        .name   = "RAM guard",
        .update = ramguard_update,
        .icon_type = IT_ALWAYS_ON,
        .help   = "Watches 0x318000-0x3B0000, RAM the 1100D firmware should not use.",
    },
};

static unsigned int ramguard_init(void)
{
    if (!is_camera("1100D", "1.0.5"))
        return CBR_RET_ERROR;

    /* the ML core itself may live there (layout 1, MEMORY.md) */
    uint32_t core = (uint32_t)&menu_add;
    if (core >= GUARD_START && core < GUARD_END)
        return CBR_RET_ERROR;

    menu_add("Debug", ramguard_menu, COUNT(ramguard_menu));
    task_create("ramguard_task", 0x1e, 0x1000, ramguard_task, 0);
    return 0;
}

static unsigned int ramguard_deinit(void)
{
    return 0;
}

MODULE_INFO_START()
    MODULE_INIT(ramguard_init)
    MODULE_DEINIT(ramguard_deinit)
MODULE_INFO_END()
