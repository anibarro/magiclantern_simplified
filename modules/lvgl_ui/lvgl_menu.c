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
#include "lvgl_font.h"
#include "lvgl_prof.h"

LV_FONT_DECLARE(ml_font_sans_24) // the menu font on low resolution LCDs

// Layout, for the 720x480 ML screen.  Heights follow the font's line
// height (layout_init()), so a bigger font (e.g. for a 320x240 class
// LCD) re-flows the menu by itself: 22 px lines give rows of 38, 9 of
// them, as before.
#define ROWS_ARRAY   16  // most rows a font could leave room for
#define TABS_MAX     7   // at most; fewer with a larger font
#define VALUE_W_MAX  260
#define RINFO_W_MAX  160 // e.g. "Av4.0", "ISO 100 f/5.6"
#define AUDIO_METERS_Y 456 // ML's audio meters may cover y >= this

// Placed by hand, not with LVGL's flex layout (6 kB): every part has a
// fixed or LVGL computed size, so its place is simple arithmetic.
#define TAB_W        96  // for 22 px lines, scales with the font
#define ROW_W        704
#define ROW_NAME_X   28  // indicator at 10, 6 wide, then a gap
#define ROW_RIGHT    692 // value, rinfo and arrow end here
#define ROW_GAP      12

// Help text that doesn't fit scrolls smoothly: wait at the top, scroll
// down, wait at the bottom, scroll back up, repeat.  An LVGL animation;
// menu.c gives us frames for it (struct menu_renderer, animate()).
#define HELP_HOLD_MS      2500
#define HELP_SCROLL_PX_S  25   // about one line per second

// The selection bar can slide to the new row instead of jumping.  Off:
// each slide frame redraws both rows (~40k px), 4-6 frames per key, ~4x
// the key press itself; on EOS M that was 20-30 ms per frame.
#define HIGHLIGHT_SLIDE   0
#define HIGHLIGHT_MS      120

// Per menu session frame timing, appended to this file on close, so
// cam tests need no notes.  Small: one line per time the menu opens.
// Only with LVGL_UI_STATS=y (Makefile).
#define STATS_LOG "ML/LOGS/LVGL_UI.LOG"

// Pick list shown when editing an entry with more than two choices,
// like classic's pickbox.  Classic shows up to 11 around the current
// one; with 22 px lines, 10 fit between the tab bar and the help bar.
#define PICK_ARRAY   10
#define PICK_W       260         // at least; wider for long choices
#define PICK_W_MAX   (720 - 16)

// Heights from the font, see layout_init()
static struct
{
    int32_t line;        // font line height
    int32_t topbar_h;    // tabs
    int32_t bottombar_h; // help: 3 lines
    int32_t row_h;
    int32_t rows;        // menu rows that fit, <= ROWS_ARRAY
    int32_t pick_item_h;
    int32_t pick_max;    // pick list items that fit, <= PICK_ARRAY
    int32_t tab_w;
    int32_t tabs;        // tabs shown, <= TABS_MAX
} geo;

static void layout_init(const lv_font_t *font)
{
    geo.line = lv_font_get_line_height(font);
    geo.topbar_h = geo.line + 26;
    geo.bottombar_h = 3 * geo.line + 14;
    geo.row_h = geo.line + 16;
    geo.pick_item_h = geo.line + 10;
    int32_t body_h = 480 - geo.topbar_h - geo.bottombar_h;
    geo.rows = MIN(body_h / geo.row_h, ROWS_ARRAY);
    geo.pick_max = MIN((body_h - 10) / geo.pick_item_h, PICK_ARRAY);
    geo.tab_w = TAB_W * geo.line / 22;
    geo.tabs = MIN(720 / geo.tab_w, TABS_MAX);
}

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
// Not a colour: palette index 0, LiveView shows through (transparent mode)
#define THEME_CLEAR       0x1000000
// On, but can't work right now; classic uses a dark green that lives in
// the runtime-modified palette range, so the nearest stable one
#define THEME_ON_DIM      0x009900 // COLOR_GREEN1

struct menu_row
{
    lv_obj_t *obj;
    lv_obj_t *indicator; // left edge; shows on / off / warning
    lv_obj_t *name;
    lv_obj_t *value;
    lv_obj_t *rinfo;     // extra info right of the value, e.g. "Av4.0"
    lv_obj_t *submenu;   // arrow: this entry has a submenu (Q or equivalent)
};

// A column (inner) in a scrollable window (box), scrolled up and down
// when it's taller than the window; see scroll_column()
struct scroller
{
    lv_obj_t *box;
    lv_obj_t *inner;
    int changed;     // text changed since the scroll was set up
    int32_t view_h;  // the scroll was set up for these sizes
    int32_t extra_h;
};

static struct
{
    int built;
    lv_obj_t *screen;
    lv_obj_t *topbar;
    lv_obj_t *tabs[TABS_MAX];
    lv_obj_t *title;     // submenu name, replaces tabs when in a submenu
    lv_obj_t *body;
    struct menu_row rows[ROWS_ARRAY];
    lv_obj_t *bottombar;
    struct scroller help;    // column of help_lines
    lv_obj_t *help_lines[3]; // help, warning, help2
    lv_obj_t *highlight;     // selection bar, behind the rows
    int32_t highlight_y;     // where it is going, -1: hidden
    lv_obj_t *page;          // a page of text, instead of rows and help
    lv_obj_t *page_title;
    struct scroller page_body; // inner: the body label
    lv_obj_t *page_footer;
    lv_obj_t *lv_warning;    // transparent mode: warning below the entry
    lv_obj_t *pick;          // pick list panel
    lv_obj_t *pick_items[PICK_ARRAY];
} ui;

#ifdef LVGL_UI_PROFILE
static char bench_line[420]; // lvgl_prof_bench(), once, for the next log line
#endif

// Frame timing for STATS_LOG
enum { STATS_FULL, STATS_UPDATE, STATS_ANIM, STATS_KINDS };
#ifdef LVGL_UI_STATS
// 32 bit us: fine for menu sessions up to ~71 minutes, and avoids
// 64 bit division helpers in the module.
static struct
{
    uint32_t open_us;
    uint32_t init_us;        // lvgl_port_init() + build_ui(), first open only
    uint32_t lut_us;         // part of init_us
    uint32_t heap_peak;      // LVGL heap, peak use since init
    uint32_t heap_total;
    uint32_t l8_unhandled;   // blends not in palette space, should be 0
    uint32_t unused_draws;   // draw types cut out (lvgl_trim.c) reached, should be 0
    uint32_t overdrawn;      // redraws that found others' pixels over ours
    uint32_t buf_addr;       // draw buffer and BMP VRAM, to see
    uint32_t vram_addr;      // if they are cacheable
    uint32_t count[STATS_KINDS];
    uint32_t total_us[STATS_KINDS]; // whole frame, includes init
    uint32_t max_us[STATS_KINDS];
    uint32_t px[STATS_KINDS];
    uint32_t flushes[STATS_KINDS];
    uint32_t render_us[STATS_KINDS]; // parts of total_us, from lvgl_port
    uint32_t flush_us[STATS_KINDS];
} stats;
#endif

static uint32_t now_us(void)
{
    return (uint32_t)get_us_clock();
}

static int next_frame_ms = 0; // from the last lvgl_port_refresh()

enum { HELP_LINE_HELP, HELP_LINE_WARNING, HELP_LINE_HELP2 };

// Protects the draw buffer against close() running in menu_task
// while redraw() runs in menu_redraw_task.
static struct semaphore *lvgl_ui_sem = NULL;
static int display_wanted = 0;

// Theme colour, as LVGL should get it (see lvgl_port_colour_hex())
static lv_color_t ui_colour(uint32_t rgb)
{
    if (rgb == THEME_CLEAR)
        return lv_color_black(); // gray(0): index 0
    return lv_color_hex(lvgl_port_colour_hex(rgb));
}

// Returns 1 if the text changed
static int set_text_if_changed(lv_obj_t *label, const char *text)
{
    // ML's symbol codes (SYM_*) to UTF-8; menu_redraw_task only, so
    // one static buffer is fine
    static char utf8[512];
    text = lvgl_font_to_utf8(text, utf8, sizeof(utf8));
    const char *old = lv_label_get_text(label);
    if (old != NULL && strcmp(old, text) == 0)
        return 0;
    lv_label_set_text(label, text);
    return 1;
}

static void set_bg_if_changed(lv_obj_t *obj, uint32_t rgb)
{
    lv_color_t c = ui_colour(rgb);
    if (lv_color_eq(lv_obj_get_style_bg_color(obj, LV_PART_MAIN), c))
        return;
    lv_obj_set_style_bg_color(obj, c, LV_PART_MAIN);
}

// Setting a style invalidates the object even if the value is the
// same, so compare first, like the other set_*_if_changed()
static void set_text_colour_if_changed(lv_obj_t *label, uint32_t rgb)
{
    lv_color_t c = ui_colour(rgb);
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

// Positions and sizes are styles too, so these also compare first
static void set_x_if_changed(lv_obj_t *obj, int32_t x)
{
    if (lv_obj_get_style_x(obj, LV_PART_MAIN) != x)
        lv_obj_set_x(obj, x);
}

static void set_y_if_changed(lv_obj_t *obj, int32_t y)
{
    if (lv_obj_get_style_y(obj, LV_PART_MAIN) != y)
        lv_obj_set_y(obj, y);
}

static void set_width_if_changed(lv_obj_t *obj, int32_t w)
{
    if (lv_obj_get_style_width(obj, LV_PART_MAIN) != w)
        lv_obj_set_width(obj, w);
}

static void set_height_if_changed(lv_obj_t *obj, int32_t h)
{
    if (lv_obj_get_style_height(obj, LV_PART_MAIN) != h)
        lv_obj_set_height(obj, h);
}

static lv_obj_t *create_label(lv_obj_t *parent, uint32_t rgb)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_color(label, ui_colour(rgb), LV_PART_MAIN);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(label, "");
    return label;
}

// A label that never wraps past max_lines: longer text is cut with
// "...".  LVGL only does that when the label's height is limited.
static void limit_lines(lv_obj_t *label, int max_lines)
{
    lv_obj_set_style_max_height(label, geo.line * max_lines, LV_PART_MAIN);
}

// Plain rectangle: no theme styles, not clickable or scrollable.
// We don't use LVGL input at all, menu.c handles keys.
static lv_obj_t *create_box(lv_obj_t *parent, uint32_t rgb)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(obj, ui_colour(rgb), LV_PART_MAIN);
    lv_obj_set_clickable(obj, false);
    lv_obj_set_scrollable(obj, false);
    return obj;
}

// A window scroll_column() scrolls: LVGL's scrolling, no scrollbar
static void make_scrollable(lv_obj_t *box)
{
    lv_obj_set_scrollable(box, true);
    lv_obj_set_scrollbar_mode(box, LV_SCROLLBAR_MODE_OFF);
}

// The menu's font: on ~320x240 LCDs the 720x480 frame is scaled down
// to less than half, and 20 px text came out thin and small (DESIGN.md
// 4.3), so a size up there.  Classic uses a bolder font instead; 24 px
// is already in the module, a bold one would add its glyphs.
static const lv_font_t *menu_font(const struct menu_view_state *state)
{
    return state->low_res_display ? &ml_font_sans_24 : &ml_font_sans_20;
}

static void build_ui(const lv_font_t *font)
{
    layout_init(font);
    ui.screen = lv_display_get_screen_active(lv_display_get_default());
    lv_obj_remove_style_all(ui.screen);
    // inherited by every label
    lv_obj_set_style_text_font(ui.screen, font, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(ui.screen, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(ui.screen, ui_colour(THEME_BG), LV_PART_MAIN);
    lv_obj_set_scrollable(ui.screen, false);

    // Top bar: one tab per top level menu, around the selected one
    // (spread evenly, see update_tabs())
    lv_obj_t *topbar = create_box(ui.screen, THEME_PANEL);
    lv_obj_set_size(topbar, 720, geo.topbar_h);
    ui.topbar = topbar;
    for (int i = 0; i < TABS_MAX; i++)
    {
        lv_obj_t *tab = create_box(topbar, THEME_PANEL);
        lv_obj_set_size(tab, geo.tab_w, geo.topbar_h - 12);
        lv_obj_set_y(tab, 6);
        lv_obj_set_style_radius(tab, 8, LV_PART_MAIN);
        lv_obj_t *label = create_label(tab, THEME_TEXT_DIM);
        // long names ("File Manager") get "...", not clipped both sides
        lv_obj_set_width(label, geo.tab_w - 8);
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        limit_lines(label, 1);
        lv_obj_center(label);
        ui.tabs[i] = tab;
    }
    ui.title = create_label(topbar, THEME_TEXT);
    lv_obj_align(ui.title, LV_ALIGN_TOP_LEFT, 24, 12);
    lv_obj_set_hidden(ui.title, true);

    // Body: fixed rows
    ui.body = create_box(ui.screen, THEME_BG);
    lv_obj_set_size(ui.body, 720, geo.row_h * geo.rows);
    lv_obj_set_pos(ui.body, 0, geo.topbar_h);

    // Selection bar: one box behind the (transparent) rows, so it can
    // slide between them; see update_highlight()
    ui.highlight = create_box(ui.body, THEME_ROW_SEL);
    lv_obj_set_size(ui.highlight, ROW_W, geo.row_h - 4);
    lv_obj_set_x(ui.highlight, 8);
    lv_obj_set_style_radius(ui.highlight, 8, LV_PART_MAIN);
    lv_obj_set_hidden(ui.highlight, true);
    ui.highlight_y = -1;

    for (int i = 0; i < geo.rows; i++)
    {
        struct menu_row *row = &ui.rows[i];
        row->obj = create_box(ui.body, THEME_BG);
        lv_obj_set_style_bg_opa(row->obj, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_size(row->obj, ROW_W, geo.row_h - 4);
        lv_obj_set_pos(row->obj, 8, i * geo.row_h + 2);

        // One line: indicator, name, value, rinfo, submenu arrow,
        // placed by layout_row()
        row->indicator = create_box(row->obj, THEME_TEXT_DIM);
        lv_obj_set_size(row->indicator, 6, geo.row_h - 16);
        lv_obj_set_pos(row->indicator, 10, 6);
        lv_obj_set_style_radius(row->indicator, 3, LV_PART_MAIN);

        row->name = create_label(row->obj, THEME_TEXT);
        lv_obj_set_x(row->name, ROW_NAME_X);
        limit_lines(row->name, 1);

        row->value = create_label(row->obj, THEME_TEXT);
        lv_obj_set_style_max_width(row->value, VALUE_W_MAX, LV_PART_MAIN);
        limit_lines(row->value, 1);

        row->rinfo = create_label(row->obj, THEME_TEXT_DIM);
        lv_obj_set_style_max_width(row->rinfo, RINFO_W_MAX, LV_PART_MAIN);
        limit_lines(row->rinfo, 1);

        row->submenu = create_label(row->obj, THEME_TEXT_DIM);
        lv_label_set_text(row->submenu, LV_SYMBOL_RIGHT);

        // the labels are one line high, centred
        lv_obj_t *labels[] = { row->name, row->value, row->rinfo, row->submenu };
        for (int j = 0; j < COUNT(labels); j++)
            lv_obj_set_y(labels[j], (geo.row_h - 4 - geo.line) / 2);
    }

    // Bottom bar: help, warning and help2 for the selected entry, as a
    // column of wrapped labels inside a clipping window (ui.help).
    // layout_help() stacks them, scroll_help() sizes the window and
    // scrolls the column when the text doesn't fit.
    ui.bottombar = create_box(ui.screen, THEME_PANEL);
    lv_obj_set_size(ui.bottombar, 720, geo.bottombar_h);
    lv_obj_align(ui.bottombar, LV_ALIGN_BOTTOM_MID, 0, 0);
    ui.help.box = create_box(ui.bottombar, THEME_PANEL);
    lv_obj_set_pos(ui.help.box, 20, 4);
    lv_obj_set_size(ui.help.box, 680, geo.bottombar_h - 8);
    make_scrollable(ui.help.box);
    ui.help.inner = create_box(ui.help.box, THEME_PANEL);
    lv_obj_set_width(ui.help.inner, 680);
    for (int i = 0; i < COUNT(ui.help_lines); i++)
    {
        ui.help_lines[i] = create_label(ui.help.inner, THEME_TEXT_DIM);
        lv_label_set_long_mode(ui.help_lines[i], LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(ui.help_lines[i], 680);
    }

    // Page of text (struct menu_text_page), e.g. a module's About page,
    // over the rows and the help bar.  The body scrolls like the help
    // when it's too long, the footer stays at the bottom; see
    // update_page().
    ui.page = create_box(ui.screen, THEME_BG);
    lv_obj_set_pos(ui.page, 0, geo.topbar_h);
    lv_obj_set_size(ui.page, 720, 480 - geo.topbar_h);
    ui.page_title = create_label(ui.page, THEME_ACCENT);
    lv_obj_set_pos(ui.page_title, 20, 8);
    lv_obj_set_width(ui.page_title, 680);
    limit_lines(ui.page_title, 1);
    ui.page_body.box = create_box(ui.page, THEME_BG);
    lv_obj_set_pos(ui.page_body.box, 20, geo.line + 16);
    lv_obj_set_width(ui.page_body.box, 680);
    make_scrollable(ui.page_body.box);
    ui.page_body.inner = create_label(ui.page_body.box, THEME_TEXT);
    ui.page_footer = create_label(ui.page, THEME_TEXT_DIM);
    lv_obj_set_x(ui.page_footer, 20);
    lv_obj_t *wrapped[] = { ui.page_body.inner, ui.page_footer };
    for (int i = 0; i < COUNT(wrapped); i++)
    {
        lv_label_set_long_mode(wrapped[i], LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(wrapped[i], 680);
    }
    lv_obj_set_hidden(ui.page, true);

    // LiveView transparent mode: the selected entry's warning, if any,
    // in a box right below it (classic: a line at the bottom)
    ui.lv_warning = create_box(ui.screen, THEME_PANEL);
    lv_obj_set_size(ui.lv_warning, ROW_W, geo.line + 8);
    lv_obj_set_x(ui.lv_warning, 8);
    lv_obj_set_style_radius(ui.lv_warning, 8, LV_PART_MAIN);
    lv_obj_t *warning = create_label(ui.lv_warning, THEME_WARN);
    lv_obj_set_width(warning, ROW_W - 24);
    limit_lines(warning, 1);
    lv_obj_align(warning, LV_ALIGN_LEFT_MID, 12, 0);
    lv_obj_set_hidden(ui.lv_warning, true);

    // Pick list: a panel of choices over the rows, created last so it
    // draws on top.  Hidden unless editing an entry with choices.
    ui.pick = create_box(ui.screen, THEME_PANEL);
    lv_obj_set_width(ui.pick, PICK_W); // height: update_pick()
    lv_obj_set_style_radius(ui.pick, 8, LV_PART_MAIN);
    lv_obj_set_style_border_width(ui.pick, 1, LV_PART_MAIN);
    lv_obj_set_style_border_color(ui.pick, ui_colour(THEME_OFF), LV_PART_MAIN);
    lv_obj_set_style_pad_all(ui.pick, 4, LV_PART_MAIN);
    for (int i = 0; i < geo.pick_max; i++)
    {
        lv_obj_t *item = create_box(ui.pick, THEME_PANEL);
        lv_obj_set_size(item, PICK_W - 10, geo.pick_item_h);
        lv_obj_set_y(item, i * geo.pick_item_h);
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
    int first = selected - geo.tabs / 2;
    first = MIN(first, n_tabs - geo.tabs);
    first = MAX(first, 0);

    int i = 0;
    int slot = 0;
    for (struct menu *m = state->root; m != NULL && slot < geo.tabs; m = m->next)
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
    // Spread the shown ones evenly, equal gaps between and at both ends
    int32_t gap = (720 - slot * geo.tab_w) / (slot + 1);
    for (int j = 0; j < slot; j++)
        set_x_if_changed(ui.tabs[j], gap + j * (geo.tab_w + gap));
    for (; slot < TABS_MAX; slot++)
        set_hidden(ui.tabs[slot], 1);
}

// On / off, like classic's icons.  Warnings don't change it: classic
// shows advice only as yellow text in the help area (as we do), and
// dims the icon of entries that can't work right now.
static uint32_t indicator_colour(struct menu_display_info *info)
{
    if (!info->enabled)
        return THEME_OFF;
    if (info->warning_level == MENU_WARN_NOT_WORKING)
        return THEME_ON_DIM;
    return THEME_ON;
}

// Returns 1 if the text changed
static int set_help_line(int line, const char *text, uint32_t rgb)
{
    set_text_colour_if_changed(ui.help_lines[line], rgb);
    set_hidden(ui.help_lines[line], text[0] == '\0');
    int changed = set_text_if_changed(ui.help_lines[line], text);
    ui.help.changed |= changed; // the scroll restarts from the top
    return changed;
}

static void anim_set_y(void *obj, int32_t y)
{
    lv_obj_set_y(obj, y);
}

// Stack the shown help lines; their heights are LVGL's, from the
// wrapped text, so after lv_obj_update_layout()
static void layout_help(void)
{
    int32_t y = 0;
    for (int i = 0; i < COUNT(ui.help_lines); i++)
    {
        lv_obj_t *label = ui.help_lines[i];
        if (lv_obj_is_hidden(label))
            continue;
        set_y_if_changed(label, y);
        y += lv_obj_get_height(label);
    }
    set_height_if_changed(ui.help.inner, y);
}

// One line, left to right: indicator, name, value, rinfo, arrow.  The
// value, rinfo and arrow are as wide as their text (up to a maximum)
// and end at the right; the name takes the space left, so it's the
// first to be cut with "..." and nothing overlaps.  Needs the labels'
// sizes, so after lv_obj_update_layout().
static void layout_row(struct menu_row *row)
{
    lv_obj_t *right[] = { row->submenu, row->rinfo, row->value };
    int32_t x = ROW_RIGHT;
    for (int i = 0; i < COUNT(right); i++)
    {
        if (lv_obj_is_hidden(right[i]))
            continue;
        x -= lv_obj_get_width(right[i]);
        set_x_if_changed(right[i], x);
        x -= ROW_GAP;
    }
    set_width_if_changed(row->name, MAX(x - ROW_NAME_X, 0));
}

// LVGL's own scrolling: the window (box) is a scrollable object,
// moved by the animation below (no scrollbar, no touch: keys only)
static void scroll_set_y(void *box, int32_t y)
{
    lv_obj_scroll_to_y(box, y, LV_ANIM_OFF);
}

// Scroll a column if it's taller than its window, view_h (whole lines):
// an endless animation, set up again only when the text or sizes change.
static void scroll_column(struct scroller *s, int32_t view_h, int32_t content_h)
{
    set_height_if_changed(s->box, view_h);
    int32_t extra_h = content_h - view_h;
    if (!s->changed && view_h == s->view_h && extra_h == s->extra_h)
        return; // keep the running animation, if any
    s->changed = 0;
    s->view_h = view_h;
    s->extra_h = extra_h;

    lv_anim_delete(s->box, scroll_set_y);
    lv_obj_scroll_to_y(s->box, 0, LV_ANIM_OFF); // new text starts at the top
    if (extra_h <= 0)
        return;

    uint32_t scroll_ms = extra_h * 1000 / HELP_SCROLL_PX_S;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s->box);
    lv_anim_set_exec_cb(&a, scroll_set_y);
    lv_anim_set_values(&a, 0, extra_h);
    lv_anim_set_delay(&a, HELP_HOLD_MS);
    lv_anim_set_duration(&a, scroll_ms);
    lv_anim_set_reverse_delay(&a, HELP_HOLD_MS);
    lv_anim_set_reverse_duration(&a, scroll_ms);
    lv_anim_set_repeat_delay(&a, HELP_HOLD_MS);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

// While hidden: no animation frames for it; it restarts when shown
static void stop_scroll(struct scroller *s)
{
    lv_anim_delete(s->box, scroll_set_y);
    s->changed = 1;
}

static int32_t whole_lines(int32_t h)
{
    return MAX(h, 0) / geo.line * geo.line;
}

// The help window ends above AUDIO_METERS_Y when the meters are drawn
static void scroll_help(struct menu_view_state *state)
{
    int32_t box_top = 480 - geo.bottombar_h + 4;
    int32_t box_bottom = state->audio_meters ? AUDIO_METERS_Y : 480 - 4;
    scroll_column(&ui.help, whole_lines(box_bottom - box_top),
                  lv_obj_get_style_height(ui.help.inner, LV_PART_MAIN));
}

// Show a page of text instead of the rows and help, or (NULL) hide it.
// Below the tabs (a menu's page, e.g. a module's About), or over the
// whole screen (state->page, e.g. the first-run warning).
static void update_page(struct menu_view_state *state, const struct menu_text_page *page)
{
    int32_t page_top = state->page ? 0 : geo.topbar_h;
    int was_shown = !lv_obj_is_hidden(ui.page);
    int help_was_shown = !lv_obj_is_hidden(ui.bottombar);
    set_hidden(ui.page, page == NULL);
    set_hidden(ui.body, page != NULL);
    // no help bar in transparent mode, like classic
    set_hidden(ui.bottombar, page != NULL || state->lv_transparent_mode);
    if (help_was_shown && lv_obj_is_hidden(ui.bottombar))
        stop_scroll(&ui.help);
    if (page == NULL)
    {
        if (was_shown)
            stop_scroll(&ui.page_body);
        return;
    }
    set_hidden(ui.pick, 1);
    set_y_if_changed(ui.page, page_top);
    set_height_if_changed(ui.page, 480 - page_top);

    const char *footer = page->footer ? page->footer : "";
    set_text_if_changed(ui.page_title, page->title ? page->title : "");
    ui.page_body.changed |= set_text_if_changed(ui.page_body.inner, page->body ? page->body : "");
    set_text_if_changed(ui.page_footer, footer);
    set_hidden(ui.page_footer, footer[0] == '\0');

    // the footer as high as its text, at the bottom; the body window
    // takes the space between the title and the footer
    lv_obj_update_layout(ui.screen);
    int32_t page_h = 480 - page_top;
    int32_t body_bottom = page_h - 8;
    if (footer[0])
    {
        int32_t footer_y = page_h - 8 - lv_obj_get_height(ui.page_footer);
        set_y_if_changed(ui.page_footer, footer_y);
        body_bottom = footer_y - 12;
    }
    int32_t body_top = geo.line + 16;
    scroll_column(&ui.page_body, whole_lines(body_bottom - body_top),
                  lv_obj_get_height(ui.page_body.inner));
}

// Slide the selection bar to row_i (-1: no selection, hide it).
// Jumps instead when it wasn't shown, or the list scrolled under it.
static void update_highlight(int row_i, int jump)
{
    int32_t y = row_i < 0 ? -1 : row_i * geo.row_h + 2;
    if (y == ui.highlight_y)
        return;
    lv_anim_delete(ui.highlight, anim_set_y);
    set_hidden(ui.highlight, y < 0);
    if (y < 0 || ui.highlight_y < 0 || jump || !HIGHLIGHT_SLIDE)
    {
        if (y >= 0)
            lv_obj_set_y(ui.highlight, y);
        ui.highlight_y = y;
        return;
    }

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, ui.highlight);
    lv_anim_set_exec_cb(&a, anim_set_y);
    lv_anim_set_values(&a, lv_obj_get_y(ui.highlight), y);
    lv_anim_set_duration(&a, HIGHLIGHT_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
    ui.highlight_y = y;
}

static uint32_t warning_colour(struct menu_display_info *info)
{
    if (info->warning_level == MENU_WARN_INFO)
        return THEME_INFO;
    if (info->warning_level == MENU_WARN_ADVICE)
        return THEME_WARN;
    if (info->warning_level == MENU_WARN_NOT_WORKING)
        return THEME_ACCENT;
    return THEME_TEXT;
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

    set_help_line(HELP_LINE_HELP, help1, THEME_TEXT_DIM);
    set_help_line(HELP_LINE_WARNING, info->warning, warning_colour(info));
    set_help_line(HELP_LINE_HELP2, help2, THEME_TEXT_DIM);
}

// LiveView transparent mode: the selected entry's warning below it
static void update_lv_warning(struct menu_view_state *state,
                              struct menu_display_info *info, int row_i)
{
    int show = state->lv_transparent_mode && info != NULL && info->warning[0];
    set_hidden(ui.lv_warning, !show);
    if (!show)
        return;
    lv_obj_t *label = lv_obj_get_child(ui.lv_warning, 0);
    set_text_colour_if_changed(label, warning_colour(info));
    set_text_if_changed(label, info->warning);
    set_y_if_changed(ui.lv_warning, geo.topbar_h + (row_i + 1) * geo.row_h);
}

// The screen area that is ours: others draw on the rest
// (see lvgl_port_set_owned_area())
static void update_owned_area(struct menu_view_state *state)
{
    if (!state->lv_transparent_mode)
    {
        // ML's audio meters draw over the bottom rows on the Audio tab
        int32_t bottom = state->audio_meters ? AUDIO_METERS_Y : 480;
        lvgl_port_set_owned_area(0, 0, 720 - 1, bottom - 1);
        return;
    }
    // only the selected entry and its warning; the rest is LiveView,
    // with ML's overlays drawn by others
    if (ui.highlight_y < 0)
    {
        lvgl_port_set_owned_area(0, 0, -1, -1);
        return;
    }
    int32_t y1 = geo.topbar_h + ui.highlight_y;
    int32_t y2 = y1 + geo.row_h - 4 - 1;
    if (!lv_obj_is_hidden(ui.lv_warning))
        y2 = y1 - 2 + geo.row_h + geo.line + 8 - 1;
    lvgl_port_set_owned_area(8, y1, 8 + ROW_W - 1, y2);
}

// Pick list for the selected entry in edit mode, placed so the
// current choice sits on the entry's row, inside the body area.
// Shows up to geo.pick_max choices around the current one, like classic.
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
    if (n > geo.pick_max)
    {
        first = MAX(0, selected - geo.pick_max / 2);
        first = MIN(first, n - geo.pick_max);
    }
    int shown = MIN(n, geo.pick_max);

    // as wide as the longest choice, so none is cut with "..."
    const lv_font_t *font = lv_obj_get_style_text_font(
        lv_obj_get_child(ui.pick_items[0], 0), LV_PART_MAIN);
    int32_t w = PICK_W;
    for (int i = 0; i < n; i++)
    {
        char text[MENU_MAX_VALUE_LEN];
        lv_point_t size;
        menu_get_choice_string(entry, i, text, sizeof(text));
        lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX,
                         LV_TEXT_FLAG_NONE);
        w = MAX(w, size.x + 36); // label: 34 narrower than the list
    }
    w = MIN(w, PICK_W_MAX);
    set_width_if_changed(ui.pick, w);

    for (int i = 0; i < geo.pick_max; i++)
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
        set_width_if_changed(item, w - 10);
        set_width_if_changed(label, w - 34);
        set_text_if_changed(label, text);
    }

    // 4 px padding + 1 px border around the items
    int32_t h = shown * geo.pick_item_h + 10;
    int32_t row_y = geo.topbar_h + row_i * geo.row_h + 2;
    int32_t y = row_y + (geo.row_h - 4 - geo.pick_item_h) / 2 - 5 - (selected - first) * geo.pick_item_h;
    y = MAX(y, geo.topbar_h + 2);
    y = MIN(y, 480 - geo.bottombar_h - 2 - h);
    int32_t x = 720 - 8 - w;
    set_x_if_changed(ui.pick, x);
    set_y_if_changed(ui.pick, y);
    set_height_if_changed(ui.pick, h);
    set_hidden(ui.pick, 0);
}

// LiveView transparent mode (state->lv_transparent_mode): only the
// selected entry, as a card over LiveView; the rest of the screen is
// transparent, and others draw there (see update_owned_area())
static void update_mode(struct menu_view_state *state)
{
    int lv = state->lv_transparent_mode;
    set_bg_if_changed(ui.screen, lv ? THEME_CLEAR : THEME_BG);
    set_bg_if_changed(ui.body, lv ? THEME_CLEAR : THEME_BG);
    set_hidden(ui.topbar, lv || state->page != NULL);
}

// Returns non-zero if this menu needs the classic renderer
static int update_rows(struct menu_view_state *state)
{
    int lv = state->lv_transparent_mode;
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
    int first = selected - geo.rows / 2;
    first = MIN(first, n_visible - geo.rows);
    first = MAX(first, 0);

    struct menu_display_info info;
    int help_shown = 0;
    struct menu_entry *sel_entry = NULL;
    int sel_row = 0;
    int i = 0;
    int row_i = 0;
    for (struct menu_entry *e = menu->children; e != NULL && row_i < geo.rows; e = e->next)
    {
        if (!menu_entry_is_visible(e))
            continue;
        if (i++ < first)
            continue;

        PROF_START(PROF_INFO);
        menu_get_entry_display_info(e, &info);
        PROF_END(PROF_INFO);
        // (in transparent mode classic doesn't custom draw either)
        if (info.custom_drawing == CUSTOM_DRAW_THIS_MENU && !lv)
        {
            if (info.page == NULL)
                return 1; // e.g. file_man; let classic handle it
            update_page(state, info.page);
            return 0;
        }

        // transparent mode: only the selected entry, at its place
        struct menu_row *row = &ui.rows[row_i++];
        set_hidden(row->obj, lv && !e->selected);
        int text_row = e->icon_type == IT_TEXT;     // not an option
        set_hidden(row->indicator, text_row);
        set_bg_if_changed(row->indicator, indicator_colour(&info));
        set_text_if_changed(row->name, info.name);

        // Like classic, entries that can't work right now are dimmed.
        // In edit mode the value of the selected entry is what changes
        // with the arrow keys; mark it with the accent colour.
        uint32_t text_colour = THEME_TEXT;
        if (info.warning_level == MENU_WARN_NOT_WORKING || text_row)
            text_colour = THEME_TEXT_DIM;
        uint32_t value_colour = text_row ? THEME_TEXT : text_colour;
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
            update_lv_warning(state, &info, row_i - 1);
            sel_entry = e;
            sel_row = row_i - 1;
        }
    }
    if (sel_entry == NULL)
        update_lv_warning(state, NULL, 0);
    int rows_shown = row_i;
    for (; row_i < geo.rows; row_i++)
        set_hidden(ui.rows[row_i].obj, 1);
    if (!help_shown)
    {
        // e.g. empty submenu; don't leave stale text
        for (int line = 0; line < COUNT(ui.help_lines); line++)
            set_help_line(line, "", THEME_TEXT_DIM);
    }

    update_page(state, NULL);

    // LVGL sizes the labels for the new texts, then we place them
    lv_obj_update_layout(ui.screen);
    for (row_i = 0; row_i < rows_shown; row_i++)
        layout_row(&ui.rows[row_i]);
    layout_help();

    // Slide the bar only when moving within the same view; if the
    // menu changed or the list scrolled, the rows moved under it.
    static struct menu *last_menu = NULL;
    static int last_first = -1;
    int jump = (menu != last_menu || first != last_first || lv);
    last_menu = menu;
    last_first = first;
    update_highlight(sel_entry != NULL ? sel_row : -1, jump);

    if (!lv_obj_is_hidden(ui.bottombar))
        scroll_help(state);
    update_pick(state, sel_entry, sel_row);
    return 0;
}

#ifdef LVGL_UI_STATS
static void stats_add(int kind, uint32_t t0_us)
{
    uint32_t us = now_us() - t0_us;
    struct lvgl_port_stats port;
    lvgl_port_take_stats(&port);
    stats.count[kind]++;
    stats.total_us[kind] += us;
    stats.max_us[kind] = MAX(stats.max_us[kind], us);
    stats.px[kind] += port.px;
    stats.flushes[kind] += port.flushes;
    stats.render_us[kind] += port.render_us;
    stats.flush_us[kind] += port.flush_us;
    stats.lut_us += port.lut_us;
    stats.l8_unhandled += port.l8_unhandled;
    stats.unused_draws += port.unused_draws;
    stats.overdrawn += port.overdrawn;
}

// "12.3" from us, as ms with one decimal; ML's snprintf has no
// floats (and no %u: all values here fit in an int)
static char *fmt_ms(char *buf, uint32_t us)
{
    snprintf(buf, 16, "%d.%d", (int)(us / 1000), (int)(us / 100 % 10));
    return buf;
}

// which build wrote a log line, to compare ARM and Thumb timings
#ifdef __thumb__
#define INSTRUCTION_SET "thumb"
#else
#define INSTRUCTION_SET "arm"
#endif

// One line per menu session in STATS_LOG, e.g.
// "thumb, 12345 ms open, cpu 3.1%, init 0.0 (lut 0.0), heap 30000 / 65536, vram 4..., buf 0...:
//  full 2 x 41.2 ms (max 60.1) 345600 px 10 fl, menu 1.0 render 30.1 flush 10.1; ..."
// Times after the px count are averages per frame, parts of the first:
// menu is ML's side (update functions, our widget updates).
// Called from menu_task, outside our lock.  The buffers are static:
// menu_task has an 8 kB stack, and close() is its only caller.
static void stats_write(uint32_t end_us)
{
    static const char *names[STATS_KINDS] = { "full", "update", "anim" };
    static char line[1400];
    static char t[5][16];
    uint32_t open_ms = MAX((end_us - stats.open_us) / 1000, 1);
    uint32_t busy_us = 0;
    for (int k = 0; k < STATS_KINDS; k++)
        busy_us += stats.total_us[k];
    // permille of CPU time, from busy us / open ms
    uint32_t permille = busy_us / open_ms;
    // No "%%": Canon's vsnprintf takes an argument for it, which
    // shifts all later ones (ML code passes a dummy 0 instead)
    int len = snprintf(line, sizeof(line),
                       "%s, %d ms open, cpu %d.%d%s, init %s (lut %s), heap %d / %d, l8 unhandled %d, unused draws %d, overdrawn %d, vram %x, buf %x:",
                       INSTRUCTION_SET, (int)open_ms,
                       (int)(permille / 10), (int)(permille % 10), "%",
                       fmt_ms(t[0], stats.init_us), fmt_ms(t[1], stats.lut_us),
                       (int)stats.heap_peak, (int)stats.heap_total, (int)stats.l8_unhandled, (int)stats.unused_draws, (int)stats.overdrawn,
                       (int)stats.vram_addr, (int)stats.buf_addr);
    // libc snprintf returns the untruncated length; keep within line
    len = MIN(len, (int)sizeof(line) - 1);
    for (int k = 0; k < STATS_KINDS; k++)
    {
        uint32_t n = MAX(stats.count[k], 1);
        uint32_t parts = stats.render_us[k] + stats.flush_us[k];
        uint32_t menu_us = stats.total_us[k] - MIN(parts, stats.total_us[k]);
        len += snprintf(line + len, sizeof(line) - len,
                        " %s %d x %s ms (max %s) %d px %d fl, menu %s render %s flush %s;",
                        names[k], (int)stats.count[k],
                        fmt_ms(t[0], stats.total_us[k] / n), fmt_ms(t[1], stats.max_us[k]),
                        (int)(stats.px[k] / n), (int)(stats.flushes[k] / n),
                        fmt_ms(t[2], menu_us / n),
                        fmt_ms(t[3], stats.render_us[k] / n), fmt_ms(t[4], stats.flush_us[k] / n));
        len = MIN(len, (int)sizeof(line) - 1);
    }
#ifdef LVGL_UI_PROFILE
    len += lvgl_prof_format(line + len, sizeof(line) - len);
    len = MIN(len, (int)sizeof(line) - 1);
    len += snprintf(line + len, sizeof(line) - len, "%s", bench_line);
    len = MIN(len, (int)sizeof(line) - 1);
    bench_line[0] = '\0';
#endif
    len += snprintf(line + len, sizeof(line) - len, "\n");
    len = MIN(len, (int)sizeof(line) - 1);

    FILE *f = FIO_CreateFileOrAppend(STATS_LOG);
    if (f == NULL)
        return;
    FIO_WriteFile(f, line, len);
    FIO_CloseFile(f);
}
#else
#define stats_add(kind, t0_us) ((void)(t0_us))
#endif

static int lvgl_ui_open(void)
{
    // menu_task context: just note it, redraw() does the work
    take_semaphore(lvgl_ui_sem, 0);
#ifdef LVGL_UI_STATS
    memset(&stats, 0, sizeof(stats));
    stats.open_us = now_us();
#endif
    display_wanted = 1;
    next_frame_ms = 0;
    give_semaphore(lvgl_ui_sem);
    return 0;
}

static void lvgl_ui_close(void)
{
    take_semaphore(lvgl_ui_sem, 0);
    display_wanted = 0;
    next_frame_ms = 0;
#ifdef LVGL_UI_STATS
    lvgl_port_heap_usage(&stats.heap_peak, &stats.heap_total);
    stats.buf_addr = lvgl_port_draw_buf_addr();
    int frames = stats.count[STATS_FULL] + stats.count[STATS_UPDATE];
#endif
    lvgl_port_display_stop();
    give_semaphore(lvgl_ui_sem);

#ifdef LVGL_UI_STATS
    // file IO after releasing the lock; menu_redraw_task won't touch
    // the stats again until the next open()
    if (frames > 0)
        stats_write(now_us());
#endif
}

static int lvgl_ui_redraw(int full_redraw)
{
    uint32_t t0 = now_us();
    PROF_FRAME_START();
    // zeroed: a core older than this module leaves newer fields unset
    struct menu_view_state state = { 0 };
    menu_get_view_state(&state);

    // Not handled yet, see DESIGN.md "Phases"
    if (state.junkie || state.help_active)
        return 1;

    int rc = 1;
    take_semaphore(lvgl_ui_sem, 0);
    next_frame_ms = 0;
    if (!display_wanted)
        goto out;
    if (!ui.built)
    {
#ifdef LVGL_UI_STATS
        uint32_t t_init = now_us();
#endif
        PROF_START(PROF_PORT_INIT);
        int port_rc = lvgl_port_init();
        PROF_END(PROF_PORT_INIT);
        if (port_rc != 0)
            goto out;
        PROF_START(PROF_BUILD);
        build_ui(menu_font(&state));
        PROF_END(PROF_BUILD);
#ifdef LVGL_UI_STATS
        stats.init_us = now_us() - t_init;
#endif
#ifdef LVGL_UI_PROFILE
        // before the first full frame: the idle buffer is ours to scribble
        lvgl_prof_bench(bench_line, sizeof(bench_line),
                        state.double_buffered ? bmp_vram_idle() : NULL);
#endif
    }
    lvgl_port_set_double_buffered(state.double_buffered);
    if (lvgl_port_display_start() != 0)
        goto out;
#ifdef LVGL_UI_STATS
    stats.vram_addr = (uint32_t)(uintptr_t)bmp_vram();
#endif
    if (full_redraw)
    {
        lvgl_port_invalidate_all();
        ui.highlight_y = -1; // nothing to slide from
    }

    update_mode(&state);
    if (state.page != NULL)
    {
        // nothing of the menu, just the page
        update_lv_warning(&state, NULL, 0);
        update_highlight(-1, 1);
        update_page(&state, state.page);
    }
    else
    {
        update_tabs(&state);
        if (update_rows(&state) != 0)
            goto out; // classic draws; core sets full_redraw next time
    }
    update_owned_area(&state);
    next_frame_ms = lvgl_port_refresh(1); // and check others didn't draw over us
    stats_add(full_redraw ? STATS_FULL : STATS_UPDATE, t0);
    PROF_FRAME_END(full_redraw ? STATS_FULL : STATS_UPDATE);
    rc = 0;
out:
    give_semaphore(lvgl_ui_sem);
    return rc;
}

// ms until LVGL wants another frame (animations), 0 for none
static int lvgl_ui_frame_delay(void)
{
    return next_frame_ms;
}

// Animation frame: no menu updates, just LVGL's timers and rendering
static int lvgl_ui_animate(void)
{
    uint32_t t0 = now_us();
    PROF_FRAME_START();
    take_semaphore(lvgl_ui_sem, 0);
    next_frame_ms = 0;
    if (display_wanted && ui.built)
    {
        next_frame_ms = lvgl_port_refresh(0); // animation: only what changed
        stats_add(STATS_ANIM, t0);
        PROF_FRAME_END(STATS_ANIM);
    }
    int delay = next_frame_ms;
    give_semaphore(lvgl_ui_sem);
    return delay;
}

static struct menu_renderer lvgl_renderer = {
    .name = "lvgl_ui",
    .open = lvgl_ui_open,
    .close = lvgl_ui_close,
    .redraw = lvgl_ui_redraw,
    .frame_delay = lvgl_ui_frame_delay,
    .animate = lvgl_ui_animate,
};

static unsigned int lvgl_ui_init()
{
    lvgl_ui_sem = create_named_semaphore("lvgl_ui_sem", SEM_CREATE_UNLOCKED);
    if (lvgl_ui_sem == NULL)
        return 1;
    if (menu_renderer_register(&lvgl_renderer) != 0)
        return 1;
    // all of ML's text in the same fonts as the menu
    lvgl_font_install();
    return 0;
}

static unsigned int lvgl_ui_deinit()
{
    menu_renderer_unregister(&lvgl_renderer);
    lvgl_font_uninstall();
    return 0;
}

MODULE_INFO_START()
    MODULE_INIT(lvgl_ui_init)
    MODULE_DEINIT(lvgl_ui_deinit)
MODULE_INFO_END()
