/**
 * ML's text in LVGL fonts, see lvgl_font.c
 */

#ifndef _lvgl_font_h_
#define _lvgl_font_h_

// From then on ML's proportional fonts (FONT_SANS_23 / 28 / 32, i.e.
// FONT_MED, FONT_MED_LARGE, FONT_LARGE) are drawn with LVGL fonts, and
// their RBF glyphs are freed.  Returns 0 on success.
int lvgl_font_install(void);

// Back to the RBF fonts (reloaded from the card)
void lvgl_font_uninstall(void);

#endif // _lvgl_font_h_
