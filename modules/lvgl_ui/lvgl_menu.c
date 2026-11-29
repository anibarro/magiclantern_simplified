/**
 * lvgl_ui: draws the ML menu using LVGL.
 *
 * This is a view only.  menu.c still owns the menu tree, the
 * selection, submenu / edit modes and all key handling, so this
 * works with every cam's buttons and every existing menu, including
 * those added by other modules.  See struct menu_renderer in menu.h,
 * and doc/lvgl_ui/DESIGN.md
 *
 * Widgets are a fixed set of rows, created once, which we refill
 * on each redraw.  We only call lv_label_set_text() when text
 * changes, so LVGL only re-renders the parts that changed.
 * This keeps both RAM use (no object per menu entry) and redraw
 * time low, which matters on Digic 4.
 */

#include <module.h>
#include <dryos.h>
#include <menu.h>
#include <bmp.h>

#include "lvgl.h"
#include "lvgl_port.h"

// Layout, for the 720x480 ML screen
#define TOPBAR_H     48
#define BOTTOMBAR_H  80
#define ROW_H        38
#define ROWS_MAX     9   // (480 - TOPBAR_H - BOTTOMBAR_H) / ROW_H
#define TABS_MAX     7
#define RINFO_W      100 // room for "Av4.0", "3,0,0,0"

// Theme colours.  These are exact entries in the portable ML palette
// (see lvgl_port.c), so large areas quantize without error;
// only anti-aliased edges fall between entries.
#define THEME_BG          0x121212 // COLOR_GRAY(2)
#define THEME_PANEL       0x242424
#define THEME_ROW_SEL     0x404040
#define THEME_TEXT        0xebebeb // COLOR_WHITE
#define THEME_TEXT_DIM    0x8a8a8a
#define THEME_ACCENT      0xe76d00 // COLOR_ORANGE
#define THEME_ON          0x01ad01 // COLOR_GREEN2
#define THEME_OFF         0x525252
#define THEME_WARN        0xd1c000 // COLOR_YELLOW
#define THEME_INFO        0x009900 // COLOR_GREEN1
#define THEME_NOT_WORKING 0xea0001 // COLOR_RED

struct menu_row
{
    lv_obj_t *obj;
    lv_obj_t *indicator; // left edge; shows on / off / warning
    lv_obj_t *name;
    lv_obj_t *value;
    lv_obj_t *rinfo;     // extra info right of the value, e.g. "Av4.0"
};

static struct
{
    int built;
    lv_obj_t *screen;
    lv_obj_t *tabs[TABS_MAX];
    lv_obj_t *title;     // submenu name, replaces tabs when in a submenu
    lv_obj_t *body;
    struct menu_row rows[ROWS_MAX];
    lv_obj_t *help_lines[2]; // help, help2 / warning; like classic
} ui;

// Protects the draw buffer against close() running in menu_task
// while redraw() runs in menu_redraw_task.
static struct semaphore *lvgl_ui_sem = NULL;
static int display_wanted = 0;

static void set_text_if_changed(lv_obj_t *label, const char *text)
{
    const char *old = lv_label_get_text(label);
    if (old != NULL && strcmp(old, text) == 0)
        return;
    lv_label_set_text(label, text);
}

static void set_bg_if_changed(lv_obj_t *obj, uint32_t rgb)
{
    lv_color_t c = lv_color_hex(rgb);
    if (lv_color_eq(lv_obj_get_style_bg_color(obj, LV_PART_MAIN), c))
        return;
    lv_obj_set_style_bg_color(obj, c, LV_PART_MAIN);
}

// Setting a style invalidates the object even if the value is the
// same, so compare first, like the other set_*_if_changed()
static void set_text_colour_if_changed(lv_obj_t *label, uint32_t rgb)
{
    lv_color_t c = lv_color_hex(rgb);
    if (lv_color_eq(lv_obj_get_style_text_color(label, LV_PART_MAIN), c))
        return;
    lv_obj_set_style_text_color(label, c, LV_PART_MAIN);
}

static void set_hidden(lv_obj_t *obj, int hidden)
{
    if (!hidden == !lv_obj_is_hidden(obj))
        return;
    lv_obj_set_hidden(obj, hidden);
}

static lv_obj_t *create_label(lv_obj_t *parent, uint32_t rgb)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_color(label, lv_color_hex(rgb), LV_PART_MAIN);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(label, "");
    return label;
}

// Plain rectangle: no theme styles, not clickable or scrollable.
// We don't use LVGL input at all, menu.c handles keys.
static lv_obj_t *create_box(lv_obj_t *parent, uint32_t rgb)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(obj, lv_color_hex(rgb), LV_PART_MAIN);
    lv_obj_set_clickable(obj, false);
    lv_obj_set_scrollable(obj, false);
    return obj;
}

static void build_ui(void)
{
    ui.screen = lv_display_get_screen_active(lv_display_get_default());
    lv_obj_remove_style_all(ui.screen);
    lv_obj_set_style_bg_opa(ui.screen, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(ui.screen, lv_color_hex(THEME_BG), LV_PART_MAIN);
    lv_obj_set_scrollable(ui.screen, false);

    // Top bar: one tab per top level menu, around the selected one
    lv_obj_t *topbar = create_box(ui.screen, THEME_PANEL);
    lv_obj_set_size(topbar, 720, TOPBAR_H);
    lv_obj_set_flex_flow(topbar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(topbar, LV_FLEX_ALIGN_SPACE_EVENLY,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    for (int i = 0; i < TABS_MAX; i++)
    {
        lv_obj_t *tab = create_box(topbar, THEME_PANEL);
        lv_obj_set_size(tab, 96, TOPBAR_H - 12);
        lv_obj_set_style_radius(tab, 8, LV_PART_MAIN);
        lv_obj_t *label = create_label(tab, THEME_TEXT_DIM);
        lv_obj_center(label);
        ui.tabs[i] = tab;
    }
    ui.title = create_label(ui.screen, THEME_TEXT);
    lv_obj_align(ui.title, LV_ALIGN_TOP_LEFT, 24, 12);
    lv_obj_set_hidden(ui.title, true);

    // Body: fixed rows
    ui.body = create_box(ui.screen, THEME_BG);
    lv_obj_set_size(ui.body, 720, ROW_H * ROWS_MAX);
    lv_obj_set_pos(ui.body, 0, TOPBAR_H);
    for (int i = 0; i < ROWS_MAX; i++)
    {
        struct menu_row *row = &ui.rows[i];
        row->obj = create_box(ui.body, THEME_BG);
        lv_obj_set_size(row->obj, 704, ROW_H - 4);
        lv_obj_set_pos(row->obj, 8, i * ROW_H + 2);
        lv_obj_set_style_radius(row->obj, 8, LV_PART_MAIN);

        row->indicator = create_box(row->obj, THEME_TEXT_DIM);
        lv_obj_set_size(row->indicator, 6, ROW_H - 16);
        lv_obj_set_style_radius(row->indicator, 3, LV_PART_MAIN);
        lv_obj_align(row->indicator, LV_ALIGN_LEFT_MID, 10, 0);

        row->name = create_label(row->obj, THEME_TEXT);
        lv_obj_set_width(row->name, 420);
        lv_obj_align(row->name, LV_ALIGN_LEFT_MID, 28, 0);

        row->value = create_label(row->obj, THEME_TEXT);
        lv_obj_set_width(row->value, 240);
        lv_obj_set_style_text_align(row->value, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
        lv_obj_align(row->value, LV_ALIGN_RIGHT_MID, -12, 0);

        row->rinfo = create_label(row->obj, THEME_TEXT_DIM);
        lv_obj_set_width(row->rinfo, RINFO_W);
        lv_obj_set_style_text_align(row->rinfo, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
        lv_obj_align(row->rinfo, LV_ALIGN_RIGHT_MID, -12, 0);
    }

    // Bottom bar: help and warnings for the selected entry.
    // Two lines, ending above y = 456: ML's audio meters may be
    // drawn over the bottom of the screen, also in the menu.
    lv_obj_t *bottombar = create_box(ui.screen, THEME_PANEL);
    lv_obj_set_size(bottombar, 720, BOTTOMBAR_H);
    lv_obj_align(bottombar, LV_ALIGN_BOTTOM_MID, 0, 0);
    for (int i = 0; i < 2; i++)
    {
        ui.help_lines[i] = create_label(bottombar, THEME_TEXT_DIM);
        lv_obj_set_width(ui.help_lines[i], 680);
        lv_obj_align(ui.help_lines[i], LV_ALIGN_TOP_LEFT, 20, 6 + i * 24);
    }

    ui.built = 1;
}

// Top level menus that should appear as tabs
static int is_tab(struct menu *menu)
{
    if (IS_SUBMENU(menu))
        return 0;
    for (struct menu_entry *e = menu->children; e != NULL; e = e->next)
    {
        if (menu_entry_is_visible(e))
            return 1;
    }
    return 0; // empty menus are not shown
}

static void update_tabs(struct menu_view_state *state)
{
    int in_submenu = state->submenu != NULL;
    set_hidden(ui.title, !in_submenu);
    for (int i = 0; i < TABS_MAX; i++)
        set_hidden(ui.tabs[i], in_submenu);
    if (in_submenu)
    {
        set_text_if_changed(ui.title, state->submenu->name);
        return;
    }

    // Find the index of the selected tab, so we can centre on it
    int n_tabs = 0;
    int selected = 0;
    for (struct menu *m = state->root; m != NULL; m = m->next)
    {
        if (!is_tab(m))
            continue;
        if (m == state->selected_menu)
            selected = n_tabs;
        n_tabs++;
    }
    int first = selected - TABS_MAX / 2;
    first = MIN(first, n_tabs - TABS_MAX);
    first = MAX(first, 0);

    int i = 0;
    int slot = 0;
    for (struct menu *m = state->root; m != NULL && slot < TABS_MAX; m = m->next)
    {
        if (!is_tab(m))
            continue;
        if (i++ < first)
            continue;
        lv_obj_t *tab = ui.tabs[slot++];
        int sel = (m == state->selected_menu);
        set_hidden(tab, 0);
        set_bg_if_changed(tab, sel ? THEME_ACCENT : THEME_PANEL);
        lv_obj_t *label = lv_obj_get_child(tab, 0);
        set_text_colour_if_changed(label, sel ? THEME_TEXT : THEME_TEXT_DIM);
        set_text_if_changed(label, m->name);
    }
    for (; slot < TABS_MAX; slot++)
        set_hidden(ui.tabs[slot], 1);
}

static uint32_t indicator_colour(struct menu_display_info *info)
{
    if (info->warning_level == MENU_WARN_NOT_WORKING)
        return THEME_NOT_WORKING;
    if (info->warning_level == MENU_WARN_ADVICE)
        return THEME_WARN;
    if (info->enabled)
        return THEME_ON;
    return THEME_OFF;
}

static void set_help_line(int line, const char *text, uint32_t rgb)
{
    set_text_colour_if_changed(ui.help_lines[line], rgb);
    set_text_if_changed(ui.help_lines[line], text);
}

// Same placement and colours as classic (see menu.c display help):
// help on line 1, help2 on line 2, the warning replaces help2.
// With audio meters, only one line fits: the warning wins.
static void update_help(struct menu_view_state *state, struct menu_entry *entry,
                        struct menu_display_info *info)
{
    static char help1[MENU_MAX_HELP_LEN];
    static char help2[MENU_MAX_HELP_LEN];
    menu_get_entry_help(entry, info, help1, help2);

    if (info->warning[0] == '\0')
    {
        set_help_line(0, help1, THEME_TEXT_DIM);
        set_help_line(1, state->audio_meters ? "" : help2, THEME_TEXT_DIM);
        return;
    }

    uint32_t warn = THEME_TEXT;
    if (info->warning_level == MENU_WARN_INFO)
        warn = THEME_INFO;
    else if (info->warning_level == MENU_WARN_ADVICE)
        warn = THEME_WARN;
    else if (info->warning_level == MENU_WARN_NOT_WORKING)
        warn = THEME_ACCENT;

    if (state->audio_meters)
    {
        set_help_line(0, info->warning, warn);
        set_help_line(1, "", THEME_TEXT_DIM);
    }
    else
    {
        set_help_line(0, help1, THEME_TEXT_DIM);
        set_help_line(1, info->warning, warn);
    }
}

// Returns non-zero if this menu needs the classic renderer
static int update_rows(struct menu_view_state *state)
{
    struct menu *menu = state->submenu ? state->submenu : state->selected_menu;
    if (menu == NULL)
        return 1;

    // Scroll so the selected entry is visible
    int n_visible = 0;
    int selected = 0;
    for (struct menu_entry *e = menu->children; e != NULL; e = e->next)
    {
        if (!menu_entry_is_visible(e))
            continue;
        if (e->selected)
            selected = n_visible;
        n_visible++;
    }
    int first = selected - ROWS_MAX / 2;
    first = MIN(first, n_visible - ROWS_MAX);
    first = MAX(first, 0);

    struct menu_display_info info;
    int help_shown = 0;
    int i = 0;
    int row_i = 0;
    for (struct menu_entry *e = menu->children; e != NULL && row_i < ROWS_MAX; e = e->next)
    {
        if (!menu_entry_is_visible(e))
            continue;
        if (i++ < first)
            continue;

        menu_get_entry_display_info(e, &info);
        if (info.custom_drawing == CUSTOM_DRAW_THIS_MENU)
            return 1; // e.g. file_man; let classic handle it

        struct menu_row *row = &ui.rows[row_i++];
        set_hidden(row->obj, 0);
        set_bg_if_changed(row->obj, e->selected ? THEME_ROW_SEL : THEME_BG);
        set_bg_if_changed(row->indicator, indicator_colour(&info));
        set_text_if_changed(row->name, info.name);

        // Like classic, entries that can't work right now are dimmed.
        // In edit mode the value of the selected entry is what changes
        // with the arrow keys; mark it with the accent colour.
        uint32_t text_colour = THEME_TEXT;
        if (info.warning_level == MENU_WARN_NOT_WORKING)
            text_colour = THEME_TEXT_DIM;
        uint32_t value_colour = text_colour;
        if (e->selected && state->edit_mode)
            value_colour = THEME_ACCENT;
        set_text_colour_if_changed(row->name, text_colour);
        set_text_colour_if_changed(row->value, value_colour);
        if (e->children && !info.value[0])
            set_text_if_changed(row->value, LV_SYMBOL_RIGHT);
        else
            set_text_if_changed(row->value, info.value);

        // rinfo, if any, goes at the right edge and pushes the value left
        set_text_if_changed(row->rinfo, info.rinfo);
        int value_x = info.rinfo[0] ? -12 - RINFO_W - 8 : -12;
        if (lv_obj_get_x_aligned(row->value) != value_x)
            lv_obj_align(row->value, LV_ALIGN_RIGHT_MID, value_x, 0);

        if (e->selected)
        {
            help_shown = 1;
            update_help(state, e, &info);
        }
    }
    for (; row_i < ROWS_MAX; row_i++)
        set_hidden(ui.rows[row_i].obj, 1);
    if (!help_shown)
    {
        // e.g. empty submenu; don't leave stale text
        set_help_line(0, "", THEME_TEXT_DIM);
        set_help_line(1, "", THEME_TEXT_DIM);
    }
    return 0;
}

static int lvgl_ui_open(void)
{
    // menu_task context: just note it, redraw() does the work
    display_wanted = 1;
    return 0;
}

static void lvgl_ui_close(void)
{
    take_semaphore(lvgl_ui_sem, 0);
    display_wanted = 0;
    lvgl_port_display_stop();
    give_semaphore(lvgl_ui_sem);
}

static int lvgl_ui_redraw(int full_redraw)
{
    struct menu_view_state state;
    menu_get_view_state(&state);

    // Not handled yet, see DESIGN.md "Phases"
    if (state.junkie || state.help_active)
        return 1;

    int rc = 1;
    take_semaphore(lvgl_ui_sem, 0);
    if (!display_wanted)
        goto out;
    if (lvgl_port_init() != 0)
        goto out;
    if (!ui.built)
        build_ui();
    if (lvgl_port_display_start() != 0)
        goto out;
    if (full_redraw)
        lvgl_port_invalidate_all();

    update_tabs(&state);
    if (update_rows(&state) != 0)
        goto out; // classic draws; core sets full_redraw next time
    lvgl_port_refresh();
    rc = 0;
out:
    give_semaphore(lvgl_ui_sem);
    return rc;
}

static struct menu_renderer lvgl_renderer = {
    .name = "lvgl_ui",
    .open = lvgl_ui_open,
    .close = lvgl_ui_close,
    .redraw = lvgl_ui_redraw,
};

static unsigned int lvgl_ui_init()
{
    lvgl_ui_sem = create_named_semaphore("lvgl_ui_sem", SEM_CREATE_UNLOCKED);
    if (lvgl_ui_sem == NULL)
        return 1;
    if (menu_renderer_register(&lvgl_renderer) != 0)
        return 1;
    return 0;
}

static unsigned int lvgl_ui_deinit()
{
    menu_renderer_unregister(&lvgl_renderer);
    return 0;
}

MODULE_INFO_START()
    MODULE_INIT(lvgl_ui_init)
    MODULE_DEINIT(lvgl_ui_deinit)
MODULE_INFO_END()
