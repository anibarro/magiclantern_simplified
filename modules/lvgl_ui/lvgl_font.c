/**
 * ML's text in LVGL fonts.
 *
 * Installs a glyph backend (struct font_glyph_backend, bmp.h) on ML's
 * proportional font slots, so everything ML draws with them (bmp_printf()
 * and friends, info bars, dialogs, classic menu screens) uses anti-aliased
 * LVGL fonts, and their RBF glyphs are freed.  The slots keep their
 * height, so layouts made for them still fit; widths are the LVGL
 * font's, which ML's text functions take into account by themselves.
 *
 * The fonts are Montserrat with ML's symbols, made from the TrueType
 * fonts LVGL ships (fonts/ttf_font.py); the LVGL menu uses them too.  The two
 * monospaced terminal fonts stay RBF for now: they need a monospaced
 * replacement.  See doc/lvgl_ui/DESIGN.md section 8.8.
 *
 * Glyphs are drawn straight into bmp_vram(), from any task, using only
 * the font data and per-font tables built at install: no LVGL calls and
 * no shared buffers while drawing.
 */

#include <dryos.h>
#include <bmp.h>

#include "lvgl.h"
// LVGL's own draw units read these structs (glyph and draw task):
#include "src/draw/lv_draw_private.h"
#include "src/draw/lv_draw_label_private.h"
#include "src/draw/sw/lv_draw_sw.h"
#include "src/misc/lv_area_private.h"
#include "lvgl_port.h"
#include "lvgl_font.h"
#include "lvgl_prof.h"

LV_FONT_DECLARE(ml_font_sans_20)
LV_FONT_DECLARE(ml_font_sans_24)
LV_FONT_DECLARE(ml_font_sans_28)

// LVGL's glyph decoder, for our 2 bpp fonts (their .c files point here,
// see fonts/ttf_font.py): the 2 bit alpha values to the 8 bit mask
// LVGL draws with.  LVGL's own decoder handles every bpp, with a
// division and several branches per source byte: on EOS M that was
// ~110 us per glyph, a quarter of all render time.  Same output; other
// cases go to LVGL's.
static const uint8_t opa2[4] = { 0, 85, 170, 255 };

const void *ml_font_get_bitmap(lv_font_glyph_dsc_t *g_dsc, lv_draw_buf_t *draw_buf)
{
    const lv_font_fmt_txt_dsc_t *fdsc = g_dsc->resolved_font->dsc;
    if (g_dsc->req_raw_bitmap || g_dsc->stride || fdsc->bpp != 2
        || fdsc->bitmap_format != LV_FONT_FMT_TXT_PLAIN || draw_buf == NULL)
        return lv_font_get_bitmap_fmt_txt(g_dsc, draw_buf);

    uint32_t gid = g_dsc->gid.index;
    if (gid == 0)
        return NULL;
    const lv_font_fmt_txt_glyph_dsc_t *g = &fdsc->glyph_dsc[gid];
    int32_t w = g->box_w;
    if (w == 0 || g->box_h == 0)
        return NULL;

    // rows are packed without padding: one stream of 2 bit pixels,
    // first pixel in the high bits
    const uint8_t *in = &fdsc->glyph_bitmap[g->bitmap_index];
    uint32_t stride = lv_draw_buf_width_to_stride(w, LV_COLOR_FORMAT_A8);
    uint32_t p = 0;
    for (int32_t y = 0; y < g->box_h; y++)
    {
        uint8_t *out = (uint8_t *)draw_buf->data + y * stride;
        int32_t x = 0;
        while (x < w)
        {
            if ((p & 3) == 0 && x + 4 <= w)
            {
                // a whole source byte: 4 pixels
                uint8_t b = in[p >> 2];
                out[x] = opa2[b >> 6];
                out[x + 1] = opa2[(b >> 4) & 3];
                out[x + 2] = opa2[(b >> 2) & 3];
                out[x + 3] = opa2[b & 3];
                x += 4;
                p += 4;
            }
            else
            {
                out[x++] = opa2[(in[p >> 2] >> (6 - 2 * (p & 3))) & 3];
                p++;
            }
        }
    }
    lv_draw_buf_flush_cache(draw_buf, NULL);
    return draw_buf;
}

// Labels in one pass.  LVGL's software renderer draws a label glyph by
// glyph: decode it into an 8 bit mask buffer, then blend that mask
// through its generic blend code into the frame (our palette hook).
// On EOS M that was ~90 us per glyph, most of the render time.  For our
// fonts we draw each glyph straight from its 2 bpp data into the frame,
// with the same clipping and the same palette mix per pixel, so the
// result is identical.  LVGL still lays the text out
// (lv_draw_label_iterate_characters(): lines, alignment, "...").
//
// The Makefile links with --wrap=lv_draw_sw_label; labels we can't
// draw this way (other fonts, rotation, selection, underline, a target
// that isn't our L8 frame) go to LVGL's own code.

// What a glyph pixel of 2 bit coverage v does to the frame, for one
// colour and opacity (one label: they don't change within it), the
// same decision as lvgl_port_l8_blend().
enum { MIX_KEEP, MIX_SRC, MIX_BLEND };

static struct
{
    uint8_t src;          // glyph colour, palette index
    lv_opa_t opa;
    uint8_t kind[4];      // MIX_*, per v
    uint8_t alpha[4];     // per v, for MIX_BLEND
    // blends found so far, per background index: out[v - 1][d] is valid
    // if bit v of known[d] is set.  Text sits on a few backgrounds, so
    // each costs one palette search per label at most.
    uint8_t known[256];
    uint8_t out[3][256];
} mix;

static void mix_start(uint8_t src, lv_opa_t opa)
{
    mix.src = src;
    mix.opa = opa;
    for (uint32_t v = 1; v < 4; v++)
    {
        uint32_t a = opa >= LV_OPA_MAX ? opa2[v] : LV_OPA_MIX2(opa2[v], opa);
        mix.alpha[v] = a;
        mix.kind[v] = a <= LV_OPA_MIN ? MIX_KEEP : a >= LV_OPA_MAX ? MIX_SRC : MIX_BLEND;
    }
    memset(mix.known, 0, sizeof(mix.known));
}

static inline uint8_t mix_pixel(uint8_t d, uint32_t v)
{
    uint32_t kind = mix.kind[v];
    if (kind == MIX_KEEP)
        return d;
    if (kind == MIX_SRC || d == mix.src)
        return mix.src;
    if (!(mix.known[d] & (1 << v)))
    {
        mix.out[v - 1][d] = lvgl_port_mix_index(mix.src, d, mix.alpha[v]);
        mix.known[d] |= 1 << v;
    }
    return mix.out[v - 1][d];
}

static void one_pass_letter_cb(lv_draw_task_t *t, lv_draw_glyph_dsc_t *glyph,
                               lv_draw_fill_dsc_t *fill, const lv_area_t *fill_area)
{
    if (fill && fill_area)
        lv_draw_sw_fill(t, fill, fill_area);
    if (glyph == NULL || glyph->format == LV_FONT_GLYPH_FORMAT_NONE || glyph->opa <= LV_OPA_MIN)
        return; // (no placeholder boxes for missing glyphs)

    // area to draw: the glyph box, clipped as lv_draw_sw_blend() does
    lv_area_t area;
    if (!lv_area_intersect(&area, glyph->letter_coords, &t->clip_area))
        return;

    const lv_font_glyph_dsc_t *g = glyph->g;
    const lv_font_fmt_txt_dsc_t *fdsc = g->resolved_font->dsc;
    const lv_font_fmt_txt_glyph_dsc_t *gd = &fdsc->glyph_dsc[g->gid.index];
    const uint8_t *bits = &fdsc->glyph_bitmap[gd->bitmap_index];
    int32_t w = gd->box_w;

    uint8_t src = lv_color_luminance(glyph->color);
    if (src != mix.src || glyph->opa != mix.opa)
        mix_start(src, glyph->opa); // (once per label)

    lv_layer_t *layer = t->target_layer;
    uint32_t stride = layer->draw_buf->header.stride;
    int32_t gx0 = glyph->letter_coords->x1;
    int32_t gy0 = glyph->letter_coords->y1;
    for (int32_t y = area.y1; y <= area.y2; y++)
    {
        uint8_t *dest = (uint8_t *)layer->draw_buf->data
                      + (y - layer->buf_area.y1) * stride - layer->buf_area.x1;
        // The glyph's pixels are one stream of 2 bit values, rows
        // packed, the first in the top bits.  Read a byte at a time;
        // most of a glyph box is empty, 4 pixels per zero byte.
        uint32_t p = (y - gy0) * w + (area.x1 - gx0);
        const uint8_t *b = &bits[p >> 2];
        int32_t shift = 6 - 2 * (p & 3);
        uint32_t byte = *b++;
        // (pointers, few live values: the loop stays in registers)
        uint8_t *d = dest + area.x1;
        uint8_t *end = dest + area.x2 + 1;
        while (d < end)
        {
            if (shift < 0)
            {
                byte = *b++;
                shift = 6;
                if (byte == 0 && end - d >= 4)
                {
                    d += 4;
                    shift = -2;
                    continue;
                }
            }
            uint32_t v = (byte >> shift) & 3;
            shift -= 2;
            if (v)
                *d = mix_pixel(*d, v);
            d++;
        }
    }
}

// Our fonts (fonts/ttf_font.py): plain 2 bpp, no fallback font
static int is_our_font(const lv_font_t *font)
{
    return font == &ml_font_sans_20 || font == &ml_font_sans_24 || font == &ml_font_sans_28;
}

void __real_lv_draw_sw_label(lv_draw_task_t *t, const lv_draw_label_dsc_t *dsc, const lv_area_t *coords);

void __wrap_lv_draw_sw_label(lv_draw_task_t *t, const lv_draw_label_dsc_t *dsc, const lv_area_t *coords)
{
    PROF_START(PROF_LABEL);
    if (is_our_font(dsc->font) && dsc->rotation == 0 && dsc->decor == LV_TEXT_DECOR_NONE
        && dsc->sel_start == LV_DRAW_LABEL_NO_TXT_SEL
        && t->target_layer->color_format == LV_COLOR_FORMAT_L8)
    {
        if (dsc->opa > LV_OPA_MIN)
        {
            mix.opa = LV_OPA_TRANSP; // new label: mix_start() on its first glyph
            lv_draw_label_iterate_characters(t, dsc, coords, one_pass_letter_cb);
        }
    }
    else
    {
        __real_lv_draw_sw_label(t, dsc, coords);
    }
    PROF_END(PROF_LABEL);
}

// ML character codes 0x7F..0x9F are glyphs of its RBF fonts (SYM_* in
// bmp.h).  Each becomes one glyph of our fonts (cp) or, where they don't
// have one, a short ASCII text.
struct ml_symbol
{
    uint32_t cp;
    const char *text;
};

// The fonts have these code points (fonts/ttf_font.py, SYMBOLS).  RBF's
// ISO, f/, 1/, LV, DR, ETTR are small ligature glyphs; as text they read
// the same.
static const struct ml_symbol ml_symbols[] = {
    [0x7F - 0x7F] = { 0x2026, NULL },    // SYM_DOTS
    [0x80 - 0x7F] = { 0, "ISO" },        // SYM_ISO
    [0x81 - 0x7F] = { 0, "f/" },         // SYM_F_SLASH
    [0x82 - 0x7F] = { 0, "1/" },         // SYM_1_SLASH
    [0x83 - 0x7F] = { 0x00B0, NULL },    // SYM_DEGREE
    [0x84 - 0x7F] = { 0x00B5, NULL },    // SYM_MICRO
    [0x85 - 0x7F] = { 0x00B1, NULL },    // SYM_PLUSMINUS
    [0x86 - 0x7F] = { 0, "LV" },         // SYM_LV
    [0x87 - 0x7F] = { 0x2022, NULL },    // SYM_BULLET
    [0x88 - 0x7F] = { 0x00D7, NULL },    // SYM_TIMES
    [0x89 - 0x7F] = { 0, "c" },          // SYM_SMALL_C
    [0x8A - 0x7F] = { 0, "m" },          // SYM_SMALL_M
    [0x8B - 0x7F] = { 0x221E, NULL },    // SYM_INFTY
    [0x8C - 0x7F] = { 0xF071, NULL },    // SYM_WARNING, LV_SYMBOL_WARNING
    [0x8D - 0x7F] = { 0x00A9, NULL },    // SYM_COPYRIGHT
    [0x8E - 0x7F] = { 0x00AE, NULL },    // SYM_REGTRMARK
    [0x8F - 0x7F] = { 0x2122, NULL },    // SYM_TRADEMARK
    [0x90 - 0x7F] = { 0x25A1, NULL },    // SYM_THIN_BOX
    [0x91 - 0x7F] = { 0x25A0, NULL },    // SYM_THIN_FBOX
    [0x92 - 0x7F] = { 0x25A0, NULL },    // SYM_FILLRSQUARE
    [0x93 - 0x7F] = { 0x25CF, NULL },    // SYM_FILLCIRCLE
    [0x94 - 0x7F] = { 0xF04B, NULL },    // SYM_PLAYICON, LV_SYMBOL_PLAY
    [0x9E - 0x7F] = { 0, "DR" },         // SYM_DR
    [0x9F - 0x7F] = { 0, "ETTR" },       // SYM_ETTR
};

// UTF-8 of code point cp into out (room for 4); returns the length
static int utf8_encode(uint32_t cp, char *out)
{
    if (cp < 0x80)
    {
        out[0] = cp;
        return 1;
    }
    if (cp < 0x800)
    {
        out[0] = 0xC0 | (cp >> 6);
        out[1] = 0x80 | (cp & 0x3F);
        return 2;
    }
    out[0] = 0xE0 | (cp >> 12);
    out[1] = 0x80 | ((cp >> 6) & 0x3F);
    out[2] = 0x80 | (cp & 0x3F);
    return 3;
}

const char *lvgl_font_to_utf8(const char *text, char *buf, int size)
{
    int plain = 1;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++)
        if (*p >= 0x7F)
            plain = 0;
    if (plain || size < 1)
        return text;

    int len = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++)
    {
        char tmp[8];
        const char *add = tmp;
        int n;
        if (*p < 0x7F)
        {
            tmp[0] = *p;
            n = 1;
        }
        else if (*p - 0x7F < COUNT(ml_symbols) && ml_symbols[*p - 0x7F].text != NULL)
        {
            add = ml_symbols[*p - 0x7F].text;
            n = strlen(add);
        }
        else if (*p - 0x7F < COUNT(ml_symbols) && ml_symbols[*p - 0x7F].cp != 0)
        {
            n = utf8_encode(ml_symbols[*p - 0x7F].cp, tmp);
        }
        else
        {
            tmp[0] = '?'; // Latin-1 and unused codes: not in our fonts
            n = 1;
        }
        if (len + n > size - 1)
            break;
        memcpy(buf + len, add, n);
        len += n;
    }
    buf[len] = '\0';
    return buf;
}

// ML's proportional slots and the font drawing each; slot heights are
// 23, 28, 32 (22 for FONT_SANS_23 on low resolution LCDs), line
// heights 22, 27, 30, so each fits its slot.
static const struct
{
    uint32_t slot;
    const lv_font_t *font;
} ml_font_slots[] = {
    { FONT_SANS_23, &ml_font_sans_20 },
    { FONT_SANS_28, &ml_font_sans_24 },
    { FONT_SANS_32, &ml_font_sans_28 },
};

// One font slot drawn by us, tables built at install (768 bytes)
struct ml_font
{
    const lv_font_t *font;
    const lv_font_fmt_txt_dsc_t *dsc;
    uint8_t gid[256];               // glyph of each ML code, 0: none
    uint8_t text[256];              // or, 1 + index in ml_symbols: its ASCII text
    uint8_t width[256];             // advance of each ML code, pixels
};

static struct ml_font ml_fonts[COUNT(ml_font_slots)];

static int installed = 0;

static void build_tables(struct ml_font *f, const lv_font_t *font)
{
    f->font = font;
    f->dsc = font->dsc;
    memset(f->gid, 0, sizeof(f->gid));
    memset(f->width, 0, sizeof(f->width));
    memset(f->text, 0, sizeof(f->text));

    // single glyphs first: ASCII and the symbols that have one
    for (int ch = 0x20; ch <= 0xFF; ch++)
    {
        uint32_t cp = '?'; // Latin-1 and unknown codes: not in our fonts
        if (ch < 0x7F)
            cp = ch;
        else if (ch - 0x7F < COUNT(ml_symbols))
        {
            const struct ml_symbol *s = &ml_symbols[ch - 0x7F];
            if (s->text != NULL)
            {
                f->text[ch] = 1 + (ch - 0x7F);
                continue;
            }
            if (s->cp != 0)
                cp = s->cp;
        }

        lv_font_glyph_dsc_t g;
        if (!lv_font_get_glyph_dsc(f->font, &g, cp, 0) || g.is_placeholder)
            lv_font_get_glyph_dsc(f->font, &g, '?', 0);
        f->gid[ch] = g.gid.index;
        f->width[ch] = MIN(g.adv_w, 127); // RBF widths are signed chars
    }
    // then symbols drawn as ASCII text
    for (int ch = 0x7F; ch <= 0xFF; ch++)
    {
        if (f->text[ch] == 0)
            continue;
        int w = 0;
        for (const char *p = ml_symbols[f->text[ch] - 1].text; *p; p++)
            w += f->width[(uint8_t)*p];
        f->width[ch] = MIN(w, 127);
    }
    f->width['\t'] = MIN(4 * f->width[' '], 127);
}

// Pixel alpha (0..255) of a glyph bitmap, packed MSB first, no padding
static inline uint32_t glyph_alpha(const uint8_t *bitmap, int bpp, int i)
{
    int per_byte = 8 / bpp;
    int shift = 8 - bpp * (i % per_byte + 1);
    uint32_t mask = (1 << bpp) - 1;
    uint32_t v = (bitmap[i / per_byte] >> shift) & mask;
    return v * 255 / mask;
}

// Alpha at glyph pixel (gx, gy), 0 outside the glyph box
static inline uint32_t alpha_at(const lv_font_fmt_txt_glyph_dsc_t *g, const uint8_t *bitmap,
                                int bpp, int gx, int gy)
{
    if (gx < 0 || gy < 0 || gx >= g->box_w || gy >= g->box_h)
        return 0;
    return glyph_alpha(bitmap, bpp, gy * g->box_w + gx);
}

// Drawing area: the cell, within the BMP limits
struct clip
{
    int x1, y1, x2, y2; // inclusive
};

static inline void put(uint8_t *vram, const struct clip *c, int x, int y,
                       uint8_t colour, uint32_t a)
{
    if (a == 0 || x < c->x1 || x > c->x2 || y < c->y1 || y > c->y2)
        return;
    uint8_t *p = vram + y * BMPPITCH + x;
    *p = lvgl_port_mix_index(colour, *p, a);
}

// A 2 bpp glyph, as our fonts are.  ML's text can be redrawn often
// (XPan's HUD: ~120 glyphs per click of the dial), and the generic loop
// needs several divisions per pixel, library calls on ARMv5.  The mixes
// repeat (one colour, mostly one background), so the last one of each
// alpha is kept.
static void draw_bits2(uint8_t *vram, const struct clip *c, int x0, int y0,
                       int w, int h, const uint8_t *bitmap, uint8_t fg)
{
    int gx1 = MAX(c->x1 - x0, 0);
    int gx2 = MIN(c->x2 - x0, w - 1);
    int gy1 = MAX(c->y1 - y0, 0);
    int gy2 = MIN(c->y2 - y0, h - 1);
    int mixed_over[3] = { -1, -1, -1 }; // background of mixed[v]
    uint8_t mixed[3] = { 0, 0, 0 };
    for (int gy = gy1; gy <= gy2; gy++)
    {
        uint8_t *p = vram + (y0 + gy) * BMPPITCH + x0 + gx1;
        int i = gy * w + gx1;
        for (int gx = gx1; gx <= gx2; gx++, i++, p++)
        {
            int v = (bitmap[i >> 2] >> (6 - 2 * (i & 3))) & 3;
            if (v == 0)
                continue;
            if (v == 3)
            {
                *p = fg;
                continue;
            }
            if (mixed_over[v] != *p)
            {
                mixed_over[v] = *p;
                mixed[v] = lvgl_port_mix_index(fg, *p, v * 85);
            }
            *p = mixed[v];
        }
    }
}

static void draw_one(const struct ml_font *f, uint8_t *vram, const struct clip *c,
                     int pen_x, int cell_y, int cell_h, int gid,
                     uint8_t fg, uint8_t bg, int shadow)
{
    if (gid == 0)
        return;
    const lv_font_fmt_txt_glyph_dsc_t *g = &f->dsc->glyph_dsc[gid];
    const uint8_t *bitmap = f->dsc->glyph_bitmap + g->bitmap_index;
    int bpp = f->dsc->bpp;
    const lv_font_t *font = f->font;

    // the font's line centred in the cell; glyph box from the baseline,
    // as lv_draw_label() places it
    int line_top = cell_y + (cell_h - font->line_height) / 2;
    int x0 = pen_x + g->ofs_x;
    int y0 = line_top + font->line_height - font->base_line - g->box_h - g->ofs_y;

    if (shadow)
    {
        // outline: bg where any neighbour is covered, like RBF's shadow
        for (int gy = -1; gy <= g->box_h; gy++)
        {
            for (int gx = -1; gx <= g->box_w; gx++)
            {
                uint32_t m = 0;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++)
                        m = MAX(m, alpha_at(g, bitmap, bpp, gx + dx, gy + dy));
                put(vram, c, x0 + gx, y0 + gy, bg, m);
            }
        }
    }

    if (bpp == 2)
    {
        draw_bits2(vram, c, x0, y0, g->box_w, g->box_h, bitmap, fg);
        return;
    }
    for (int gy = 0; gy < g->box_h; gy++)
        for (int gx = 0; gx < g->box_w; gx++)
            put(vram, c, x0 + gx, y0 + gy, fg, glyph_alpha(bitmap, bpp, gy * g->box_w + gx));
}

static void draw_glyph(void *data, int x, int y, int ch, int w, int h, uint32_t fontspec)
{
    const struct ml_font *f = data;
    uint8_t *vram = bmp_vram();
    if (vram == NULL || w <= 0)
        return;

    uint8_t fg = FONT_FG(fontspec);
    uint8_t bg = FONT_BG(fontspec);
    int shadow = (fontspec & SHADOW_MASK) && bg != NO_BG_ERASE;

    // like RBF: nothing outside the cell; condensed (justified text)
    // skips the first column
    struct clip c = {
        .x1 = MAX(x + ((fontspec & FONT_CONDENSED) ? 1 : 0), BMP_W_MINUS),
        .y1 = MAX(y, BMP_H_MINUS + 1),
        .x2 = MIN(x + w - 1, BMP_W_PLUS - 1),
        .y2 = MIN(y + h - 1, BMP_H_PLUS - 1),
    };
    if (c.x1 > c.x2 || c.y1 > c.y2)
        return;

    if (!(fontspec & SHADOW_MASK) && bg != NO_BG_ERASE)
    {
        for (int yy = c.y1; yy <= c.y2; yy++)
            memset(vram + yy * BMPPITCH + c.x1, bg, c.x2 - c.x1 + 1);
    }

    if (f->text[ch] != 0)
    {
        int pen = x;
        for (const char *p = ml_symbols[f->text[ch] - 1].text; *p; p++)
        {
            draw_one(f, vram, &c, pen, y, h, f->gid[(uint8_t)*p], fg, bg, shadow);
            pen += f->width[(uint8_t)*p];
        }
        return;
    }
    draw_one(f, vram, &c, x, y, h, f->gid[ch], fg, bg, shadow);
}

static const struct font_glyph_backend lvgl_glyph_backend = {
    .draw_glyph = draw_glyph,
};

int lvgl_font_install(void)
{
    if (installed)
        return 0;
    lvgl_port_palette_init();
    for (int i = 0; i < COUNT(ml_fonts); i++)
    {
        build_tables(&ml_fonts[i], ml_font_slots[i].font);
        if (font_set_glyph_backend(ml_font_slots[i].slot, &lvgl_glyph_backend,
                                   &ml_fonts[i], ml_fonts[i].width) != 0)
        {
            DryosDebugMsg(0, 15, "[lvgl_ui] font slot %d stays RBF", i);
        }
    }
    installed = 1;
    return 0;
}

void lvgl_font_uninstall(void)
{
    if (!installed)
        return;
    for (int i = 0; i < COUNT(ml_fonts); i++)
        font_set_glyph_backend(ml_font_slots[i].slot, NULL, NULL, NULL);
    installed = 0;
}
