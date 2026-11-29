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
#include <timer.h>

#include "lvgl.h"
#include "lvgl_port.h"

// Layout, for the 720x480 ML screen
#define TOPBAR_H     48
#define BOTTOMBAR_H  80
#define ROW_H        38
#define ROWS_MAX     9   // (480 - TOPBAR_H - BOTTOMBAR_H) / ROW_H
#define TABS_MAX     7
#define VALUE_W_MAX  260
#define RINFO_W_MAX  160 // e.g. "Av4.0", "ISO 100 f/5.6"
#define AUDIO_METERS_Y 456 // ML's audio meters may cover y >= this

// Help text that doesn't fit is scrolled a line at a time: wait at
// the top, step down, wait at the bottom, step back up.  Computed from
// the clock on each redraw; menu.c redraws an open menu every 500 ms,
// so no LVGL animation (and no faster refresh) is needed.
#define HELP_HOLD_MS 2500
#define HELP_STEP_MS 1200

// Pick list shown when editing an entry with more than two choices,
// like classic's pickbox.  Classic shows up to 11 around the current
// one; 10 is what fits between the tab bar and the help bar here.
#define PICK_MAX     10
#define PICK_ITEM_H  32
#define PICK_W       260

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
    lv_obj_t *submenu;   // arrow: this entry has a submenu (Q or equivalent)
};

static struct
{
    int built;
    lv_obj_t *screen;
    lv_obj_t *tabs[TABS_MAX];
    lv_obj_t *title;     // submenu name, replaces tabs when in a submenu
    lv_obj_t *body;
    struct menu_row rows[ROWS_MAX];
    lv_obj_t *bottombar;
    lv_obj_t *help_box;      // clips help_inner, the visible lines
    lv_obj_t *help_inner;    // column of help_lines, moved to scroll
    lv_obj_t *help_lines[3]; // help, warning, help2
    int help_t0;             // when the help text last changed, ms
    lv_obj_t *pick;          // pick list panel
    lv_obj_t *pick_items[PICK_MAX];
} ui;

enum { HELP_LINE_HELP, HELP_LINE_WARNING, HELP_LINE_HELP2 };

// Protects the draw buffer against close() running in menu_task
// while redraw() runs in menu_redraw_task.
static struct semaphore *lvgl_ui_sem = NULL;
static int display_wanted = 0;

// Returns 1 if the text changed
static int set_text_if_changed(lv_obj_t *label, const char *text)
{
    const char *old = lv_label_get_text(label);
    if (old != NULL && strcmp(old, text) == 0)
        return 0;
    lv_label_set_text(label, text);
    return 1;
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

// A label that never wraps past max_lines: longer text is cut with
// "...".  LVGL only does that when the label's height is limited.
static void limit_lines(lv_obj_t *label, int max_lines)
{
    int32_t line_h = lv_font_get_line_height(LV_FONT_DEFAULT);
    lv_obj_set_style_max_height(label, line_h * max_lines, LV_PART_MAIN);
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
        // long names ("File Manager") get "...", not clipped both sides
        lv_obj_set_width(label, 96 - 8);
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        limit_lines(label, 1);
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

        // Flex row: indicator, name, value, rinfo, submenu arrow.
        // Everything is one line; the name takes the space left and
        // is the first to be cut with "...", so nothing overlaps.
        lv_obj_set_flex_flow(row->obj, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row->obj, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_left(row->obj, 10, LV_PART_MAIN);
        lv_obj_set_style_pad_right(row->obj, 12, LV_PART_MAIN);
        lv_obj_set_style_pad_column(row->obj, 12, LV_PART_MAIN);

        row->indicator = create_box(row->obj, THEME_TEXT_DIM);
        lv_obj_set_size(row->indicator, 6, ROW_H - 16);
        lv_obj_set_style_radius(row->indicator, 3, LV_PART_MAIN);

        row->name = create_label(row->obj, THEME_TEXT);
        lv_obj_set_flex_grow(row->name, 1);
        limit_lines(row->name, 1);

        row->value = create_label(row->obj, THEME_TEXT);
        lv_obj_set_style_max_width(row->value, VALUE_W_MAX, LV_PART_MAIN);
        limit_lines(row->value, 1);

        row->rinfo = create_label(row->obj, THEME_TEXT_DIM);
        lv_obj_set_style_max_width(row->rinfo, RINFO_W_MAX, LV_PART_MAIN);
        limit_lines(row->rinfo, 1);

        row->submenu = create_label(row->obj, THEME_TEXT_DIM);
        lv_label_set_text(row->submenu, LV_SYMBOL_RIGHT);
    }

    // Bottom bar: help, warning and help2 for the selected entry, as a
    // column of wrapped labels (help_inner) inside a clipping window
    // (help_box).  update_help() sizes the window and scrolls the
    // column when the text doesn't fit.
    ui.bottombar = create_box(ui.screen, THEME_PANEL);
    lv_obj_set_size(ui.bottombar, 720, BOTTOMBAR_H);
    lv_obj_align(ui.bottombar, LV_ALIGN_BOTTOM_MID, 0, 0);
    ui.help_box = create_box(ui.bottombar, THEME_PANEL);
    lv_obj_set_pos(ui.help_box, 20, 4);
    lv_obj_set_size(ui.help_box, 680, BOTTOMBAR_H - 8);
    ui.help_inner = create_box(ui.help_box, THEME_PANEL);
    lv_obj_set_size(ui.help_inner, 680, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(ui.help_inner, LV_FLEX_FLOW_COLUMN);
    for (int i = 0; i < COUNT(ui.help_lines); i++)
    {
        ui.help_lines[i] = create_label(ui.help_inner, THEME_TEXT_DIM);
        lv_label_set_long_mode(ui.help_lines[i], LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(ui.help_lines[i], 680);
    }

    // Pick list: a panel of choices over the rows, created last so it
    // draws on top.  Hidden unless editing an entry with choices.
    ui.pick = create_box(ui.screen, THEME_PANEL);
    lv_obj_set_width(ui.pick, PICK_W);
    lv_obj_set_height(ui.pick, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(ui.pick, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_radius(ui.pick, 8, LV_PART_MAIN);
    lv_obj_set_style_border_width(ui.pick, 1, LV_PART_MAIN);
    lv_obj_set_style_border_color(ui.pick, lv_color_hex(THEME_OFF), LV_PART_MAIN);
    lv_obj_set_style_pad_all(ui.pick, 4, LV_PART_MAIN);
    for (int i = 0; i < PICK_MAX; i++)
    {
        lv_obj_t *item = create_box(ui.pick, THEME_PANEL);
        lv_obj_set_size(item, PICK_W - 10, PICK_ITEM_H);
        lv_obj_set_style_radius(item, 6, LV_PART_MAIN);
        lv_obj_t *label = create_label(item, THEME_TEXT);
        lv_obj_set_width(label, PICK_W - 34);
        limit_lines(label, 1);
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 12, 0);
        ui.pick_items[i] = item;
    }
    lv_obj_set_hidden(ui.pick, true);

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

// Returns 1 if the text changed
static int set_help_line(int line, const char *text, uint32_t rgb)
{
    set_text_colour_if_changed(ui.help_lines[line], rgb);
    set_hidden(ui.help_lines[line], text[0] == '\0');
    return set_text_if_changed(ui.help_lines[line], text);
}

// Line offset (in lines) of the help text at time t (ms since the text
// changed), for n_extra lines that don't fit: hold at the top, step
// down a line at a time, hold at the bottom, step back up, repeat.
static int help_scroll_lines(int t, int n_extra)
{
    int half = HELP_HOLD_MS + n_extra * HELP_STEP_MS;
    t %= 2 * half;
    if (t < half)
        return t < HELP_HOLD_MS ? 0 : MIN(n_extra, (t - HELP_HOLD_MS) / HELP_STEP_MS + 1);
    t -= half;
    return t < HELP_HOLD_MS ? n_extra : MAX(0, n_extra - ((t - HELP_HOLD_MS) / HELP_STEP_MS + 1));
}

// Scroll the help column if it's taller than the visible window.
// The window ends above AUDIO_METERS_Y when the meters are drawn.
static void scroll_help(struct menu_view_state *state)
{
    int32_t line_h = lv_font_get_line_height(LV_FONT_DEFAULT);
    int32_t box_top = 480 - BOTTOMBAR_H + 4;
    int32_t box_bottom = state->audio_meters ? AUDIO_METERS_Y : 480 - 4;
    int32_t view_h = (box_bottom - box_top) / line_h * line_h;
    if (lv_obj_get_height(ui.help_box) != view_h)
        lv_obj_set_height(ui.help_box, view_h);

    lv_obj_update_layout(ui.help_inner);
    int32_t extra_h = lv_obj_get_height(ui.help_inner) - view_h;
    int32_t y = 0;
    if (extra_h > 0)
    {
        int n_extra = (extra_h + line_h - 1) / line_h;
        int lines = help_scroll_lines(get_ms_clock() - ui.help_t0, n_extra);
        y = -MIN(lines * line_h, extra_h);
    }
    if (lv_obj_get_y(ui.help_inner) != y)
        lv_obj_set_y(ui.help_inner, y);
}

// Same text and colours as classic (see menu.c display help): help,
// then the warning, then help2.  Classic has room for two of these
// and drops the rest; we show all, scrolling if needed.
static void update_help(struct menu_view_state *state, struct menu_entry *entry,
                        struct menu_display_info *info)
{
    static char help1[MENU_MAX_HELP_LEN];
    static char help2[MENU_MAX_HELP_LEN];
    menu_get_entry_help(entry, info, help1, help2);

    uint32_t warn = THEME_TEXT;
    if (info->warning_level == MENU_WARN_INFO)
        warn = THEME_INFO;
    else if (info->warning_level == MENU_WARN_ADVICE)
        warn = THEME_WARN;
    else if (info->warning_level == MENU_WARN_NOT_WORKING)
        warn = THEME_ACCENT;

    int changed = 0;
    changed |= set_help_line(HELP_LINE_HELP, help1, THEME_TEXT_DIM);
    changed |= set_help_line(HELP_LINE_WARNING, info->warning, warn);
    changed |= set_help_line(HELP_LINE_HELP2, help2, THEME_TEXT_DIM);
    if (changed)
        ui.help_t0 = get_ms_clock(); // new text starts at the top
}

// Pick list for the selected entry in edit mode, placed so the
// current choice sits on the entry's row, inside the body area.
// Shows up to PICK_MAX choices around the current one, like classic.
static void update_pick(struct menu_view_state *state,
                        struct menu_entry *entry, int row_i)
{
    int selected = 0;
    int n = 0;
    if (entry != NULL && state->edit_mode)
        n = menu_get_entry_choices(entry, &selected);
    if (n <= 2)
    {
        set_hidden(ui.pick, 1);
        return;
    }

    int first = 0;
    if (n > PICK_MAX)
    {
        first = MAX(0, selected - PICK_MAX / 2);
        first = MIN(first, n - PICK_MAX);
    }
    int shown = MIN(n, PICK_MAX);
    for (int i = 0; i < PICK_MAX; i++)
    {
        lv_obj_t *item = ui.pick_items[i];
        set_hidden(item, i >= shown);
        if (i >= shown)
            continue;
        char text[MENU_MAX_VALUE_LEN];
        menu_get_choice_string(entry, first + i, text, sizeof(text));
        int sel = (first + i == selected);
        set_bg_if_changed(item, sel ? THEME_ACCENT : THEME_PANEL);
        lv_obj_t *label = lv_obj_get_child(item, 0);
        set_text_colour_if_changed(label, sel ? THEME_TEXT : THEME_TEXT_DIM);
        set_text_if_changed(label, text);
    }

    // 4 px padding + 1 px border around the items
    int32_t h = shown * PICK_ITEM_H + 10;
    int32_t row_y = TOPBAR_H + row_i * ROW_H + 2;
    int32_t y = row_y + (ROW_H - 4 - PICK_ITEM_H) / 2 - 5 - (selected - first) * PICK_ITEM_H;
    y = MAX(y, TOPBAR_H + 2);
    y = MIN(y, 480 - BOTTOMBAR_H - 2 - h);
    int32_t x = 720 - 8 - PICK_W;
    if (lv_obj_get_x(ui.pick) != x || lv_obj_get_y(ui.pick) != y)
        lv_obj_set_pos(ui.pick, x, y);
    set_hidden(ui.pick, 0);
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
    struct menu_entry *sel_entry = NULL;
    int sel_row = 0;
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
        set_text_if_changed(row->value, info.value);
        set_hidden(row->value, info.value[0] == '\0');
        set_text_if_changed(row->rinfo, info.rinfo);
        set_hidden(row->rinfo, info.rinfo[0] == '\0');

        // Classic marks entries with a submenu (opened with Q or the
        // cam's equivalent) with an icon at the right; we use an arrow,
        // also when the entry has a value of its own.
        set_hidden(row->submenu, e->children == NULL);

        if (e->selected)
        {
            help_shown = 1;
            update_help(state, e, &info);
            sel_entry = e;
            sel_row = row_i - 1;
        }
    }
    for (; row_i < ROWS_MAX; row_i++)
        set_hidden(ui.rows[row_i].obj, 1);
    if (!help_shown)
    {
        // e.g. empty submenu; don't leave stale text
        for (int line = 0; line < COUNT(ui.help_lines); line++)
            set_help_line(line, "", THEME_TEXT_DIM);
    }
    scroll_help(state);
    update_pick(state, sel_entry, sel_row);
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
