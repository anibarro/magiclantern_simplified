/* White balance of the LUT (Custom LUT > Use LUT WB). Included by
 * xpan-workflow.inc; build_tools/xpan_ui_test.c runs it against a simulated
 * camera. Called by the idle worker with the Kelvin value of the LUT in use,
 * or 0 when the camera's white balance is the user's own. The user's setting
 * is saved before the first change (xpan-canon-keep.inc) and put back after.
 * Canon's WB shift goes to 0 meanwhile: it would tint the film. */
static volatile int lut_wb;              /* Kelvin value held now, 0: none */
int xpan_native_look_wb_held(void) { return lut_wb!=0; }
static void workflow_white_balance(int kelvin)
{
    static int asked_ms,tries;
    /* In A+ and the scene modes Canon uses Auto whatever was set, and says
     * so: that is not the user's setting and can't be changed. */
    if (!is_movie_mode() && shooting_mode!=SHOOTMODE_M && shooting_mode!=SHOOTMODE_AV &&
        shooting_mode!=SHOOTMODE_TV && shooting_mode!=SHOOTMODE_P && shooting_mode!=SHOOTMODE_BULB) return;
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
