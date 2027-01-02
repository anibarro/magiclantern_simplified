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

// ML text to UTF-8 for LVGL labels: ML's symbol codes (SYM_* in bmp.h,
// 0x7F..0x9F) become the glyph our fonts have, or a short text; other
// codes above ASCII become '?'.  Returns text itself if it has nothing
// to convert, else buf (truncated to size).
const char *lvgl_font_to_utf8(const char *text, char *buf, int size);

#endif // _lvgl_font_h_
