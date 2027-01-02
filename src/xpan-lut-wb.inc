/* White balance and ISO of the LUT (Custom LUT > Use LUT WB, Use LUT ISO).
 * Included by xpan-workflow.inc; build_tools/xpan_ui_test.c runs it against a
 * simulated camera. Called by the idle worker with the value of the LUT in
 * use, or 0 when the camera's setting is the user's own. The user's setting
 * is saved before the first change (xpan-canon-keep.inc) and put back after. */

/* In A+ and the scene modes Canon uses Auto whatever was set, and says so:
 * that is not the user's setting and can't be changed. */
static int workflow_settable(void)
{
    return is_movie_mode() || shooting_mode==SHOOTMODE_M || shooting_mode==SHOOTMODE_AV ||
        shooting_mode==SHOOTMODE_TV || shooting_mode==SHOOTMODE_P || shooting_mode==SHOOTMODE_BULB;
}
/* Canon's WB shift goes to 0 while the LUT's is held: it would tint the film. */
static volatile int lut_wb;              /* Kelvin value held now, 0: none */
int xpan_native_look_wb_held(void) { return lut_wb!=0; }
static void workflow_white_balance(int kelvin)
{
    static int asked_ms,tries;
    if (!workflow_settable()) return;
    int mode=WB_KELVIN,gm=0,ba=0;
    if (!kelvin && !previous_wb.saved) { lut_wb=0; return; }
    if (kelvin && !previous_wb.saved) {
        if (!lens_info.raw_picstyle) return;     /* Canon's settings not read yet */
        previous_wb.mode=lens_info.wb_mode; previous_wb.kelvin=lens_info.kelvin;
        previous_wb.gm=lens_info.wbs_gm; previous_wb.ba=lens_info.wbs_ba;
        previous_wb.saved=1; workflow_keep_canon();
    }
    if (kelvin!=lut_wb) { tries=0; lut_wb=kelvin; }
    if (!kelvin) { mode=previous_wb.mode; kelvin=previous_wb.kelvin; gm=previous_wb.gm; ba=previous_wb.ba; }
    int done=(int)lens_info.wb_mode==mode && (mode!=WB_KELVIN || (int)lens_info.kelvin==kelvin) &&
        lens_info.wbs_gm==gm && lens_info.wbs_ba==ba;
    /* Canon may refuse the old setting (Custom without its photo): let go. */
    if (!lut_wb && (done || tries>=6)) { memset(&previous_wb,0,sizeof(previous_wb)); workflow_keep_canon(); tries=0; return; }
    if (done) { tries=0; return; }
    int now=get_ms_clock();
    if (tries && now-asked_ms<(tries<6 ? 500:5000)) return;
    tries++; asked_ms=now;
    if (mode==WB_KELVIN) lens_set_kelvin(kelvin);
    else {
        lens_set_kelvin_value_only(kelvin);      /* the value the Kelvin setting had */
        prop_request_change(PROP_WB_MODE_LV,&mode,4);
        prop_request_change(PROP_WB_MODE_PH,&mode,4);
    }
    if (lens_info.wbs_gm!=gm) lens_set_wbs_gm(gm);
    if (lens_info.wbs_ba!=ba) lens_set_wbs_ba(ba);
}

/* Canon's code nearest to a film speed: 1/3 stops as on the film boxes (100,
 * 125, 160, 200..), or full stops. Below ISO 100 it is the camera's lowest. */
static int workflow_iso_code(int iso,int full)
{
    static const struct { int iso,code; } step[]={ {100,72},{125,75},{160,77} };
    int best=72,best_ratio=0x7fffffff;
    for (int k=0; k<9; k++) for (int i=0; i<(full ? 1:3); i++) {
        int v=step[i].iso<<k,ratio=v>iso ? v*64/iso:iso*64/v;
        if (ratio<best_ratio) { best_ratio=ratio; best=step[i].code+8*k; }
    }
    return COERCE(best,MIN_ISO,MAX_ISO);
}
static volatile int lut_iso;             /* ISO of the film held now, 0: none */
int xpan_native_look_iso_held(void) { return lut_iso!=0; }
static void workflow_iso(int iso)
{
    static int asked_ms,tries,full,was_movie;
    if (!workflow_settable()) return;
    if (!iso && !previous_iso.saved) { lut_iso=0; return; }
    if (iso && !previous_iso.saved) {
        if (!lens_info.raw_picstyle) return;     /* Canon's settings not read yet */
        previous_iso.raw=lens_info.raw_iso; previous_iso.saved=1; workflow_keep_canon();
    }
    int movie=is_movie_mode();
    if (iso!=lut_iso || movie!=was_movie) { tries=full=0; lut_iso=iso; was_movie=movie; }
    int raw=iso ? workflow_iso_code(iso,full):previous_iso.raw;
    if ((int)lens_info.raw_iso==raw) {
        tries=0;
        if (!iso) { previous_iso.saved=0; workflow_keep_canon(); }
        return;
    }
    /* The user's ISO refused: let go. Movie mode has a shorter range and may
     * set ISO on its own, so there the old one waits for the photo mode. */
    if (!iso && tries>=6) {
        if (!movie) { previous_iso.saved=0; workflow_keep_canon(); tries=0; }
        return;
    }
    int now=get_ms_clock();
    if (tries && now-asked_ms<(tries<6 ? 500:5000)) return;
    /* Canon's own menu has full stops only: if it refuses the steps between,
     * the nearest full stop. */
    if (iso && !full && tries>=3) { full=1; raw=workflow_iso_code(iso,1); }
    tries++; asked_ms=now;
    /* Not lens_set_rawiso: it may wait for the camera, and this task must not. */
    prop_request_change(PROP_ISO,&raw,4);
}
