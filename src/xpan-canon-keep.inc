/* The user's own Canon settings, which XPan changes while it is ON and puts
 * back when it is switched OFF. Included by xpan-workflow.inc; no camera
 * calls, so build_tools/xpan_ui_test.c checks the packing on the host. */
static struct {
    int saved,neutral_saved,neutral_restored;
    uint32_t style,colour,chromatism;
    uint8_t alo[3];
    int htp,contrast,saturation,tone;
} previous_base;
static int aspect_saved;
static uint32_t previous_aspect;
/* The user's own Canon settings while XPan has its base applied, kept in ML's
 * config file. Canon remembers the forced ones over a power cycle, so without
 * this a restart with XPan ON would take those for the user's, and switching
 * XPan OFF could not bring the real ones back.
 * canon.a: bit 0 saved, 1 Neutral sliders saved, 2 aspect saved, 3 HTP,
 * 8-15 style, 16-17 colour space, 20-23 chromatic aberration, 24-29 aspect.
 * canon.b: ALO bytes. canon.c: Neutral contrast, saturation, tone + 16. */
static CONFIG_INT("xpan.canon.a",canon_kept_a,0);
static CONFIG_INT("xpan.canon.b",canon_kept_b,0);
static CONFIG_INT("xpan.canon.c",canon_kept_c,0);
static int workflow_slider(int v) { return COERCE(v,-15,15)+16; }
static void workflow_keep_canon(void)
{
    int a=0,b=0,c=0;
    if (previous_base.saved) {
        a=1|(previous_base.htp ? 8:0)|((previous_base.style&0xff)<<8)|((previous_base.colour&3)<<16)|
            ((previous_base.chromatism&15)<<20);
        b=previous_base.alo[0]|(previous_base.alo[1]<<8)|(previous_base.alo[2]<<16);
        if (previous_base.neutral_saved) {
            a|=2;
            c=workflow_slider(previous_base.contrast)|(workflow_slider(previous_base.saturation)<<8)|
                (workflow_slider(previous_base.tone)<<16);
        }
    }
    if (aspect_saved) a|=4|((previous_aspect&63)<<24);
    canon_kept_a=a; canon_kept_b=b; canon_kept_c=c;
}
/* Once, before the first check of the Canon settings. Values that cannot
 * have been written by workflow_keep_canon are ignored. */
static void workflow_recall_canon(void)
{
    int a=canon_kept_a,b=canon_kept_b,c=canon_kept_c,style=(a>>8)&0xff,colour=(a>>16)&3;
    if (a<0) return;
    if ((a&1) && !previous_base.saved && style>=0x21 && (style<=0x23 || (style>=0x81 && style<=0x87)) && colour) {
        previous_base.style=style; previous_base.colour=colour; previous_base.htp=(a>>3)&1;
        previous_base.chromatism=(a>>20)&15;
        previous_base.alo[0]=b; previous_base.alo[1]=b>>8; previous_base.alo[2]=b>>16;
        int contrast=(c&0xff)-16,saturation=((c>>8)&0xff)-16,tone=((c>>16)&0xff)-16;
        if ((a&2) && ABS(contrast)<=4 && ABS(saturation)<=4 && ABS(tone)<=4) {
            previous_base.contrast=contrast; previous_base.saturation=saturation; previous_base.tone=tone;
            previous_base.neutral_saved=1;
        }
        previous_base.saved=1;
    }
    if ((a&4) && !aspect_saved) { previous_aspect=(a>>24)&63; aspect_saved=1; }
}
