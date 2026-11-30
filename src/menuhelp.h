#ifndef _menuhelp_h_
#define _menuhelp_h_

void menu_help_go_to_page(int page);
void menu_help_go_to_label(void* label, int delta);
void menu_help_section_print(
        void *                  priv,
        int                     x,
        int                     y,
        int                     selected
);

void menu_help_next_page();
void menu_help_prev_page();
void draw_beta_warning();
// The same warning, for menu renderers (struct menu_view_state)
struct menu_text_page;
const struct menu_text_page *beta_warning_page();
void menu_help_redraw();

#endif // _menuhelp_h_
