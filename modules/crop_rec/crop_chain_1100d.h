/* 1100D 1.0.5: Canon's 1x LiveView register lists for a smaller raw
 * window (T3-M92, doc/1100D/LIVEVIEW_PREVIEW.md).
 *
 * Every size in Canon's lists follows from the raw window (W columns,
 * D + 1 lines), OPE's margins and the number of lines on screen.  The
 * scalers are ratios out / in = num / den (both up to 255), written as
 * (256 / num) << 16 | num << 8 | den (V of the small output: no top
 * field).  The formulas give Canon's own values for 1x (1496 x 968) and,
 * for the display and small outputs, for x5 (checked on a PC). */
#ifndef _crop_chain_1100d_h_
#define _crop_chain_1100d_h_

struct crop_cfg
{
    int x0, y0;         /* window start in Canon's 1x window: pixels, lines */
    int w, d;           /* columns, last line - first line */
    int ml, mr, mt, mb; /* OPE: margins of its output window */
    int out_lines;      /* lines written to the LiveView buffer */
    int dec;            /* vertical decimation after the scaler */
    int stats;          /* 1: also the statistics block (0x8B50) */
    int disp_w;         /* pixels per line written to the LiveView buffer,
                           0 = all 720; narrower needs the buffer offset
                           Canon's own narrow modes use (crop_rec) */
};

static inline int crop_disp_w(const struct crop_cfg * c)
{
    return c->disp_w ? c->disp_w : 720;
}

/* 0 if the ratio does not fit */
static inline uint32_t crop_scaler(int out, int in)
{
    int a = out, b = in;
    while (b)
    {
        int t = a % b;
        a = b;
        b = t;
    }
    int num = out / a, den = in / a;
    if (num > 255 || den > 255 || num > den)
    {
        return 0;
    }
    return ((uint32_t) (256 / num) << 16) | (num << 8) | den;
}

#define CROP_HL(h, l) ((((uint32_t) (h)) << 16) | (uint32_t) (l))

/* Canon's 1x values: registers whose lists this changes */
static const uint32_t crop_canon[][2] =
{
    { 0xC0F06084, 0x000202FC }, { 0xC0F06088, 0x03C905E8 },
    { 0xC0F080B0, 0x03C705D7 }, { 0xC0F08548, 0x03C705D7 },
    { 0xC0F08184, 0x000003C7 }, { 0xC0F08188, 0x000005D7 },
    { 0xC0F08194, 0x000005D7 }, { 0xC0F08198, 0x000005D7 },
    { 0xC0F08B64, 0x03C705D7 }, { 0xC0F08B68, 0x05D2004A },
    { 0xC0F08B6C, 0x03C40014 },
    { 0xC0F0D014, 0x03C705D8 }, { 0xC0F0D018, 0x00000629 },
    { 0xC0F0D040, 0x0016009C }, { 0xC0F0D044, 0x03C60624 },
    { 0xC0F2500C, 0x00000587 }, { 0xC0F25054, 0x00000587 },
    { 0xC0F112D4, 0x03AF0588 }, { 0xC0F112C8, 0x00081E3B },
    { 0xC0F11314, 0x03AF02CF }, { 0xC0F11308, 0x00026B76 },
    { 0xC0F11310, 0x03570000 }, { 0xC0F11588, 0x00000003 },
    { 0xC0F11590, 0x00D502CF }, { 0xC0F11450, 0x00D502CF },
    { 0xC0F04310, 0x00D505A0 },
    /* bytes to skip after each line: 1440 - the line (value 0 in 1x) */
    { 0xC0F04318, 0x00000000 },
    { 0xC0F11348, 0x0010103B }, { 0xC0F11388, 0x0000103B },
    { 0xC0F11354, 0x00FF0588 }, { 0xC0F11394, 0x03AF0587 },
};
#define CROP_REGS ((int) (sizeof(crop_canon) / sizeof(crop_canon[0])))

static inline void crop_window(const struct crop_cfg * c, uint32_t * a,
    uint32_t * b)
{
    int line = 2 + c->y0;
    int col = 0x2FC + c->x0 / 2;
    *a = CROP_HL(line, col);
    *b = CROP_HL(line + c->d, col + c->w / 2);
}

/* the value of register crop_canon[i] for this window; 0 = not possible */
static inline uint32_t crop_value(const struct crop_cfg * c, int i)
{
    int lines = c->d + 1;
    int wo = c->w - c->ml - c->mr;              /* OPE's output */
    int ho = lines - c->mt - c->mb;
    int r = c->out_lines * c->dec;              /* before decimation */
    int dw = crop_disp_w(c);
    uint32_t a, b;
    crop_window(c, &a, &b);

    switch (crop_canon[i][0])
    {
        case 0xC0F06084: return a;
        case 0xC0F06088: return b;
        case 0xC0F080B0:
        case 0xC0F08548: return CROP_HL(c->d, c->w - 1);
        case 0xC0F08184: return c->d;
        case 0xC0F08188:
        case 0xC0F08194:
        case 0xC0F08198: return c->w - 1;
        case 0xC0F08B64: return c->stats ? CROP_HL(c->d, c->w - 1)
                                         : crop_canon[i][1];
        case 0xC0F08B68: return c->stats ? CROP_HL(c->w - 6, 0x4A)
                                         : crop_canon[i][1];
        case 0xC0F08B6C: return c->stats ? CROP_HL(c->d - 3, 0x14)
                                         : crop_canon[i][1];
        case 0xC0F0D014: return CROP_HL(c->d, c->w);
        case 0xC0F0D018: return c->w + 81;
        case 0xC0F0D040: return CROP_HL(c->mt, 81 + c->ml);
        case 0xC0F0D044: return CROP_HL(c->mt + ho, 81 + c->ml + wo);
        case 0xC0F2500C:
        case 0xC0F25054: return wo - 1;
        case 0xC0F112D4: return CROP_HL(ho - 1, wo);
        case 0xC0F112C8: return crop_scaler(dw, wo);
        case 0xC0F11314: return CROP_HL(ho - 1, dw - 1);
        case 0xC0F11308: return crop_scaler(r, ho);
        case 0xC0F11310: return CROP_HL(r - 1, 0);
        case 0xC0F11588: return c->dec - 1;
        case 0xC0F11590:
        case 0xC0F11450: return CROP_HL(c->out_lines - 1, dw - 1);
        case 0xC0F04310: return CROP_HL(c->out_lines - 1, 2 * dw);
        case 0xC0F04318: return 1440 - 2 * dw;
        case 0xC0F11348: return crop_scaler(384, wo);
        case 0xC0F11388: return crop_scaler(256, ho) & 0xFFFF;
        case 0xC0F11354: return CROP_HL(255, wo);
        case 0xC0F11394: return CROP_HL(ho - 1, wo - 1);
    }
    return 0;
}

#endif
